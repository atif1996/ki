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

// BodyWriter sends the body of a response in one or more parts. It refers to the response, so it must not be kept after
// the handler returns. If the response could not be started, every call fails with the reason and sends nothing.
//
// A handler may return a call instead of awaiting it. write keeps a string that it is given as a temporary; any other
// data must exist until the write ends.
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

// Response is the reply to one request. It moves through three states: a handler may change the headers only while
// headers_pending; writer or write_header ends that; nothing may be written once finished. A handler that calls neither
// answers 200 with no body. Status and bytes written are always tracked, so middleware reads them directly instead of
// wrapping the response.
class Response {
public:
    enum class State : std::uint8_t { headers_pending, headers_fixed, finished };

    KI_EXPORT explicit Response(std::unique_ptr<detail::ResponseTransport> transport);

    [[nodiscard]] Status status() const noexcept { return status_; }
    [[nodiscard]] State state() const noexcept { return state_; }
    [[nodiscard]] bool headers_sent() const noexcept { return head_sent_; }
    [[nodiscard]] std::uint64_t bytes_written() const noexcept { return bytes_written_; }
    [[nodiscard]] const Headers& headers() const noexcept { return headers_; }

    // set_headers replaces every header. Pass a changed copy of headers(), not a new list, or what middleware set, such
    // as trace IDs and cookies, is lost:
    //
    //     auto headers = res.headers();
    //     (void)headers.set("Cache-Control", "no-store");
    //     auto set = res.set_headers(std::move(headers));
    //
    // It fails and changes nothing if a header is invalid, or after writer or write_header fixed them.
    [[nodiscard]] KI_EXPORT Result set_headers(Headers headers);
    // set_content_type is for a response without a body, such as one to HEAD; writer sets the type of a body.
    // It fails and changes nothing if type does not name a type and subtype, or after writer or write_header fixed the
    // headers.
    [[nodiscard]] KI_EXPORT Result set_content_type(ContentType type);

    // write_header fixes the status and the headers of a response without a body; a second call fails and changes
    // nothing. They are sent when the response finishes.
    [[nodiscard]] KI_EXPORT Result write_header(Status status);
    // writer starts a response with a body. It fixes the status and the headers, with type as the Content-Type, and
    // sends nothing yet. If the headers were already fixed, or type does not name a type and subtype, nothing changes
    // and the writer's calls fail.
    [[nodiscard]] KI_EXPORT BodyWriter writer(Status status, ContentType type);
    // text answers 200 with body as plain text. It keeps a string that it is given as a temporary.
    KI_EXPORT asio::awaitable<Result> text(std::string_view body KI_LIFETIMEBOUND);
    template <typename Text>
        requires std::same_as<std::remove_const_t<Text>, std::string>
    asio::awaitable<Result> text(Text&& body) {
        return text_owned(std::forward<Text>(body));
    }
    // finish ends the response; the server calls it after the handler returns, and later calls do nothing.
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
