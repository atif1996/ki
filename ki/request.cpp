module ki;

import std;
import ki.detail.client_address;
import ki.detail.media_type;
import ki.detail.strings;

namespace ki {
namespace {

// declared_length is the body's Content-Length, or 0 when there is none to go by.
std::uint64_t declared_length(const Headers& headers) noexcept {
    const auto text = headers.get("Content-Length").value_or("");
    std::uint64_t length = 0;
    const auto [end, error] = std::from_chars(std::to_address(text.begin()), std::to_address(text.end()), length);
    return error == std::errc{} ? length : 0;
}

}  // namespace

Request::Request(std::string method, std::string target, Headers headers, std::unique_ptr<detail::BodySource> body,
                 asio::ip::tcp::endpoint peer)
    : method_{std::move(method)},
      target_{std::move(target)},
      peer_{std::move(peer)},
      client_{detail::plain(peer_.address())},
      headers_{std::move(headers)},
      body_{std::move(body)} {
    if (auto parsed = url::parse_target(method_, target_)) {
        form_ = parsed->form;
        raw_path_ = parsed->path;
        raw_query_ = parsed->query;
        authority_ = parsed->authority;
    } else {
        target_error_ = std::move(parsed.error());
        const std::string_view whole{target_};
        const auto question = std::min(whole.find('?'), whole.size());
        raw_path_ = detail::sub(whole, 0, question);
        if (question < whole.size()) {
            raw_query_ = detail::sub(whole, question + 1);
        }
    }
    if (url::needs_unescape(raw_path(), url::Component::path)) {
        if (auto decoded = url::unescape(raw_path(), url::Component::path)) {
            decoded_path_ = std::move(*decoded);
        } else if (!target_error_) {
            target_error_ = std::move(decoded.error());
        }
    }
}

void Request::set_path_value(std::string_view key, std::string_view value) {
    auto& params = route_.url_params;
    for (std::size_t i = params.keys.size(); i-- > 0;) {
        if (params.keys[i] == key) {
            params.values[i] = std::string{value};
            return;
        }
    }
    params.add(key, value);
}

const ParsedQuery& Request::parsed_query() const {
    if (query_) {
        return *query_;
    }
    return query_.emplace(QueryValues::parse(raw_query()));
}

const QueryValues& Request::query() const { return parsed_query().values; }

const std::optional<Error>& Request::query_error() const { return parsed_query().error; }

bool Request::has_content_type(ContentType type) const {
    const auto sent = headers_.get("Content-Type");
    if (!sent) {
        return false;
    }
    const auto actual = detail::media_type(*sent);
    const auto wanted = detail::media_type(type.view());
    return actual && wanted && *actual == *wanted;
}

asio::awaitable<std::expected<std::size_t, Error>> Request::read(std::span<std::byte> buffer) {
    if (!body_) {
        co_return std::size_t{0};
    }
    const auto too_large =
        std::unexpected(Error{.status = Status::content_too_large, .message = "request body too large"});
    if (body_read_ == 0 && declared_length(headers_) > body_limit_) {
        co_return too_large;
    }
    auto n = co_await body_->read(buffer);
    if (n) {
        body_read_ += *n;
        if (body_read_ > body_limit_) {
            co_return too_large;
        }
    }
    co_return n;
}

asio::awaitable<std::expected<std::string, Error>> Request::read_all(std::size_t limit) {
    std::string body;
    std::array<std::byte, std::size_t{16} * 1024> chunk{};
    for (;;) {
        auto n = co_await read(chunk);
        if (!n) {
            co_return std::unexpected(std::move(n.error()));
        }
        if (*n == 0) {
            co_return body;
        }
        if (body.size() + *n > limit) {
            co_return std::unexpected(Error{.status = Status::content_too_large, .message = "request body too large"});
        }
        const auto bytes = std::span{chunk}.first(*n);
        for (const std::byte b : bytes) {
            body.push_back(static_cast<char>(b));
        }
    }
}

asio::awaitable<ParsedForm> Request::read_form(FormOptions options) {
    ParsedForm out;
    const auto record = [&out](std::optional<Error> error) {
        if (error && !out.error) {
            out.error = std::move(error);
        }
    };

    if (method_ == "POST" || method_ == "PUT" || method_ == "PATCH") {
        if (const auto content_type = headers_.get("Content-Type")) {
            auto type = detail::media_type(*content_type);
            if (!type) {
                record(std::move(type.error()));
            } else if (*type == mime::form.view()) {
                auto body = co_await read_all(options.max_body);
                if (!body) {
                    record(std::move(body.error()));
                } else {
                    auto parsed = QueryValues::parse(*body, options.query);
                    out.post_form = std::move(parsed.values);
                    record(std::move(parsed.error));
                }
            }
        }
    }

    out.form.append(out.post_form);
    out.form.append(query());
    record(query_error());
    co_return out;
}

void Request::set_client(const std::optional<asio::ip::address>& address) {
    client_ = address.transform(detail::plain);
}

}  // namespace ki
