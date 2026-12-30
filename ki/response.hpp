#pragma once

#include <ki/error.hpp>
#include <ki/export.hpp>
#include <ki/headers.hpp>
#include <ki/mime.hpp>
#include <ki/status.hpp>
#include <ki/transport.hpp>

#include <asio/awaitable.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

// KI_LIFETIMEBOUND makes Clang warn when a call's result outlives this argument.
#if __has_cpp_attribute(clang::lifetimebound)
#define KI_LIFETIMEBOUND [[clang::lifetimebound]]
#else
#define KI_LIFETIMEBOUND
#endif

namespace ki {

class Response;

// BodyWriter sends the body of a response in parts. Do not keep it after the handler returns. If the response could not
// be started, every call fails and sends nothing.
//
// A handler may return a call instead of awaiting it. Data must exist until the write ends, except a temporary string,
// which write keeps.
class BodyWriter {
public:
    KI_EXPORT asio::awaitable<Result> write(std::span<const std::byte> data KI_LIFETIMEBOUND);
    KI_EXPORT asio::awaitable<Result> write(std::string_view text KI_LIFETIMEBOUND);
    template <typename Text>
        requires std::same_as<std::remove_const_t<Text>, std::string>
    asio::awaitable<Result> write(Text&& text) {
        return write_owned(std::forward<Text>(text));
    }
    // flush sends what was written so far, or the headers alone.
    KI_EXPORT asio::awaitable<Result> flush();

private:
    friend class Response;
    BodyWriter(Response& response, Result started) : response_{&response}, started_{std::move(started)} {}
    KI_EXPORT asio::awaitable<Result> write_owned(std::string text);

    Response* response_;
    Result started_;
};

// Response is the reply to one request. If the handler writes nothing, the client gets 200 with no body. The headers
// can change until writer or write_header fixes them.
class Response {
public:
    enum class State : std::uint8_t { headers_pending, headers_fixed, finished };

    KI_EXPORT explicit Response(std::unique_ptr<detail::ResponseTransport> transport);

    [[nodiscard]] Status status() const noexcept { return status_; }
    [[nodiscard]] State state() const noexcept { return state_; }
    [[nodiscard]] bool headers_sent() const noexcept { return head_sent_; }
    [[nodiscard]] std::uint64_t bytes_written() const noexcept { return bytes_written_; }
    [[nodiscard]] const Headers& headers() const noexcept { return headers_; }

    // set_headers replaces every header. Start from a copy of headers() to keep what middleware set:
    //
    //     auto headers = res.headers();
    //     (void)headers.set("Cache-Control", "no-store");
    //     auto set = res.set_headers(std::move(headers));
    //
    // It fails and changes nothing if a header is invalid or the headers are fixed.
    [[nodiscard]] KI_EXPORT Result set_headers(Headers headers);
    // set_content_type sets the type of a response without a body, such as one to HEAD. It fails and changes nothing if
    // type is invalid or the headers are fixed.
    [[nodiscard]] KI_EXPORT Result set_content_type(ContentType type);

    // write_header fixes the status and headers of a response without a body. A second call fails and changes nothing.
    [[nodiscard]] KI_EXPORT Result write_header(Status status);
    // writer starts a response with a body of the given type, and fixes the status and headers. If they were already
    // fixed, or type is invalid, nothing changes and the writer's calls fail.
    [[nodiscard]] KI_EXPORT BodyWriter writer(Status status, ContentType type);
    // text answers 200 with body as plain text. body must exist until it is sent, except a temporary string, which text
    // keeps.
    KI_EXPORT asio::awaitable<Result> text(std::string_view body KI_LIFETIMEBOUND);
    template <typename Text>
        requires std::same_as<std::remove_const_t<Text>, std::string>
    asio::awaitable<Result> text(Text&& body) {
        return text_owned(std::forward<Text>(body));
    }
    // finish ends the response. The server calls it after the handler returns.
    KI_EXPORT asio::awaitable<Result> finish();

private:
    friend class BodyWriter;
    // write and flush take started by value because a BodyWriter may be gone before they run.
    asio::awaitable<Result> write(Result started, std::span<const std::byte> data);
    asio::awaitable<Result> flush(Result started);
    asio::awaitable<Result> write_owned(Result started, std::string text);
    KI_EXPORT asio::awaitable<Result> text_owned(std::string body);
    [[nodiscard]] Result require_pending() const;
    asio::awaitable<Result> send_head();

    std::unique_ptr<detail::ResponseTransport> transport_;
    Headers headers_;
    Status status_ = Status::ok;
    State state_ = State::headers_pending;
    bool head_sent_ = false;
    std::uint64_t bytes_written_ = 0;
};

}  // namespace ki
