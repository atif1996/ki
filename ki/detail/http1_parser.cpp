#include <ki/detail/http1_parser.hpp>

#include <ki/url.hpp>

#include <algorithm>
#include <utility>

namespace ki::detail {
namespace {

bool is_chunked(std::string_view coding) noexcept {
    return std::ranges::equal(coding, std::string_view{"chunked"},
                              [](char a, char b) { return (a >= 'A' && a <= 'Z' ? a - 'A' + 'a' : a) == b; });
}

// valid_host checks a Host value with the rules for a target's authority. An empty value is valid: it is what a
// client sends when its target has no authority.
bool valid_host(std::string_view host) {
    if (host.empty()) {
        return true;
    }
    if (host.find_first_of("/?") != std::string_view::npos) {
        return false;
    }
    return url::parse_target("GET", "http://" + std::string{host}).has_value();
}

}  // namespace

Http1Parser::Http1Parser(ParserLimits limits) : limits_{limits} { reset(); }

void Http1Parser::reset() {
    llhttp_init(&parser_, HTTP_REQUEST, &settings());
    parser_.data = this;
    head_ = {};
    name_.clear();
    value_.clear();
    header_bytes_ = 0;
    header_count_ = 0;
    head_done_ = false;
    complete_ = false;
    failed_ = false;
    error_status_ = Status::bad_request;
}

Http1Parser& Http1Parser::self(llhttp_t* parser) noexcept { return *static_cast<Http1Parser*>(parser->data); }

const llhttp_settings_t& Http1Parser::settings() noexcept {
    static const llhttp_settings_t table = [] {
        llhttp_settings_t s{};
        llhttp_settings_init(&s);
        s.on_url = [](llhttp_t* p, const char* at, std::size_t n) { return self(p).on_url({at, n}); };
        s.on_header_field = [](llhttp_t* p, const char* at, std::size_t n) { return self(p).on_field({at, n}); };
        s.on_header_value = [](llhttp_t* p, const char* at, std::size_t n) { return self(p).on_value({at, n}); };
        s.on_header_value_complete = [](llhttp_t* p) { return self(p).on_field_end(); };
        s.on_headers_complete = [](llhttp_t* p) { return self(p).on_head_end(); };
        s.on_chunk_extension_name = [](llhttp_t* p, const char*, std::size_t n) { return self(p).count(n); };
        s.on_chunk_extension_value = [](llhttp_t* p, const char*, std::size_t n) { return self(p).count(n); };
        s.on_body = [](llhttp_t* p, const char* at, std::size_t n) {
            self(p).body_->get().append(at, n);
            return 0;
        };
        s.on_message_complete = [](llhttp_t* p) {
            self(p).complete_ = true;
            return static_cast<int>(HPE_PAUSED);
        };
        return s;
    }();
    return table;
}

int Http1Parser::fail(Status status) noexcept {
    error_status_ = status;
    return HPE_USER;
}

int Http1Parser::count(std::size_t bytes) noexcept {
    header_bytes_ += bytes;
    return header_bytes_ > limits_.max_header_bytes ? fail(Status::request_header_fields_too_large) : 0;
}

int Http1Parser::on_url(std::string_view part) {
    if (head_.target.size() + part.size() > limits_.max_target) {
        return fail(Status::uri_too_long);
    }
    head_.target += part;
    return 0;
}

int Http1Parser::on_field(std::string_view part) {
    if (!head_done_) {
        name_ += part;
    }
    return count(part.size());
}

int Http1Parser::on_value(std::string_view part) {
    if (!head_done_) {
        value_ += part;
    }
    return count(part.size());
}

int Http1Parser::on_field_end() {
    if (++header_count_ > limits_.max_header_count) {
        return fail(Status::request_header_fields_too_large);
    }
    // Trailers are checked against the limits and then dropped.
    if (!head_done_ && !head_.headers.add(name_, value_)) {
        return fail(Status::bad_request);
    }
    name_.clear();
    value_.clear();
    return 0;
}

int Http1Parser::on_head_end() {
    // A client of HTTP/1.0 could take a response that was cut short for a complete one.
    if (parser_.http_major != 1 || parser_.http_minor != 1) {
        return fail(Status::http_version_not_supported);
    }
    head_.method = llhttp_method_name(static_cast<llhttp_method_t>(parser_.method));

    const auto lengths = head_.headers.get_all("Content-Length");
    const auto codings = head_.headers.get_all("Transfer-Encoding");
    if (!codings.empty()) {
        if (!lengths.empty() || codings.size() > 1) {
            return fail(Status::bad_request);
        }
        if (!is_chunked(codings.front())) {
            return fail(Status::not_implemented);
        }
    }
    const auto hosts = head_.headers.get_all("Host");
    if (hosts.size() != 1 || !valid_host(hosts.front())) {
        return fail(Status::bad_request);
    }

    head_.has_body = !codings.empty() || parser_.content_length > 0;
    // ki speaks no other protocol. A client that asked to upgrade may already be sending one, so nothing after
    // its request is read as HTTP.
    head_.keep_alive = parser_.upgrade == 0 && llhttp_should_keep_alive(&parser_) != 0;
    head_done_ = true;
    return HPE_PAUSED;
}

Http1Parser::Parsed Http1Parser::parse(std::string_view input, std::string& body) {
    if (complete_) {
        return {.event = Event::complete, .used = 0};
    }
    if (failed_) {
        return {.event = Event::failed, .used = 0};
    }
    const bool in_head = !head_done_;
    body_ = body;
    llhttp_resume(&parser_);
    const auto error = llhttp_execute(&parser_, input.data(), input.size());
    body_.reset();
    const auto used =
        error == HPE_OK ? input.size() : static_cast<std::size_t>(llhttp_get_error_pos(&parser_) - input.data());
    if (complete_) {
        return {.event = Event::complete, .used = used};
    }
    if (error == HPE_PAUSED && in_head) {
        return {.event = Event::head, .used = used};
    }
    if (error != HPE_OK) {
        failed_ = true;
        if (error == HPE_PAUSED_H2_UPGRADE) {
            error_status_ = Status::http_version_not_supported;
        }
        return {.event = Event::failed, .used = used};
    }
    return {.event = Event::need_input, .used = used};
}

}  // namespace ki::detail
