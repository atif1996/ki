#pragma once

#include <ki/headers.hpp>
#include <ki/status.hpp>

#include <llhttp.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace ki::detail {

struct ParserLimits {
    std::size_t max_header_bytes = 0;
    std::size_t max_header_count = 0;
    std::size_t max_target = 0;
};

// RequestHead is a request without its body.
struct RequestHead {
    std::string method{};
    std::string target{};
    Headers headers{};
    bool http_1_0 = false;
    bool keep_alive = false;
    // has_body is whether body bytes follow, by length or chunked.
    bool has_body = false;
};

// Http1Parser reads one HTTP/1.x request at a time from bytes given in pieces of any size. It is the only code
// that uses llhttp, which runs in its strict mode. A request whose length is ambiguous fails, so that ki and a
// proxy in front of it never disagree on where a request ends.
class Http1Parser {
public:
    enum class Event : std::uint8_t {
        need_input,  // everything given was used, and the request goes on
        head,        // head() is complete; parse the rest for the body
        complete,    // the request ended; what was not used belongs to the next
        failed,      // error_status() says how to answer; the connection cannot go on
    };

    struct Parsed {
        Event event = Event::need_input;
        std::size_t used = 0;
    };

    explicit Http1Parser(ParserLimits limits);
    // llhttp's state points back to this object.
    Http1Parser(const Http1Parser&) = delete;
    Http1Parser& operator=(const Http1Parser&) = delete;
    Http1Parser(Http1Parser&&) = delete;
    Http1Parser& operator=(Http1Parser&&) = delete;
    ~Http1Parser() = default;

    // reset prepares for the next request.
    void reset();
    // parse reads input up to the next event, appending decoded body bytes to body.
    Parsed parse(std::string_view input, std::string& body);

    [[nodiscard]] RequestHead& head() noexcept { return head_; }
    [[nodiscard]] Status error_status() const noexcept { return error_status_; }

private:
    static Http1Parser& self(llhttp_t* parser) noexcept;
    static const llhttp_settings_t& settings() noexcept;

    int fail(Status status) noexcept;
    // count adds header, trailer or chunk extension bytes, failing past the limit.
    int count(std::size_t bytes) noexcept;
    int on_url(std::string_view part);
    int on_field(std::string_view part);
    int on_value(std::string_view part);
    int on_field_end();
    int on_head_end();

    ParserLimits limits_;
    llhttp_t parser_{};
    RequestHead head_{};
    std::string name_{};
    std::string value_{};
    std::optional<std::reference_wrapper<std::string>> body_{};  // while parsing
    std::size_t header_bytes_ = 0;
    std::size_t header_count_ = 0;
    bool head_done_ = false;
    bool complete_ = false;
    bool failed_ = false;
    Status error_status_ = Status::bad_request;
};

}  // namespace ki::detail
