#pragma once

#include <ki/error.hpp>
#include <ki/export.hpp>
#include <ki/headers.hpp>
#include <ki/mime.hpp>
#include <ki/status.hpp>
#include <ki/transport.hpp>

#include <asio/awaitable.hpp>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <span>
#include <string_view>
#include <utility>

namespace ki {

class Response;

// BodyWriter sends the body of a response in one or more parts. It refers to the response, so it must not be kept after
// the handler returns. If the response could not be started, every call fails with the reason and sends nothing.
class BodyWriter {
public:
    KI_EXPORT asio::awaitable<Result> write(std::span<const std::byte> data);
    KI_EXPORT asio::awaitable<Result> write(std::string_view text);
    // flush sends what was written so far, or the headers alone.
    KI_EXPORT asio::awaitable<Result> flush();

private:
    friend class Response;
    BodyWriter(Response& response, Result started) : response_{&response}, started_{std::move(started)} {}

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

    // set_headers sets each name and value of a braced list or a map, or none of them if one is invalid. They replace
    // the values that their names had before, except that Set-Cookie adds to them, since each one is another cookie.
    // For any other header with several values, pass them all in one std::multimap or std::vector of pairs.
    template <class Fields = std::initializer_list<std::pair<std::string_view, std::string_view>>>
    [[nodiscard]] Result set_headers(const Fields& fields) {
        auto changed = headers_;
        for (const auto& [name, value] : fields) {
            if (!is_set_cookie(name)) {
                changed.remove(name);
            }
        }
        for (const auto& [name, value] : fields) {
            if (auto added = changed.add(name, value); !added) {
                return added;
            }
        }
        return replace_headers(std::move(changed));
    }
    [[nodiscard]] KI_EXPORT Result remove_header(std::string_view name);
    // set_content_type is for a response without a body, such as one to HEAD; writer sets the type of a body.
    [[nodiscard]] KI_EXPORT Result set_content_type(ContentType type);

    // write_header fixes the status and the headers of a response without a body; a second call fails and changes
    // nothing. They are sent when the response finishes.
    [[nodiscard]] KI_EXPORT Result write_header(Status status);
    // writer starts a response with a body. It fixes the status and the headers, with type as the Content-Type, and
    // sends nothing yet. If the headers were already fixed, or type is not a valid header value, nothing changes and
    // the writer's calls fail.
    [[nodiscard]] KI_EXPORT BodyWriter writer(Status status, ContentType type);
    // text answers 200 with body as plain text.
    KI_EXPORT asio::awaitable<Result> text(std::string_view body);
    // finish ends the response; the server calls it after the handler returns, and later calls do nothing.
    KI_EXPORT asio::awaitable<Result> finish();

private:
    friend class BodyWriter;
    asio::awaitable<Result> write(std::span<const std::byte> data);
    asio::awaitable<Result> flush();
    [[nodiscard]] KI_EXPORT static bool is_set_cookie(std::string_view name) noexcept;
    [[nodiscard]] KI_EXPORT Result replace_headers(Headers headers);
    [[nodiscard]] Result require_pending(std::string_view action) const;
    asio::awaitable<Result> send_head();

    std::unique_ptr<detail::ResponseTransport> transport_;
    Headers headers_;
    Status status_ = Status::ok;
    State state_ = State::headers_pending;
    bool head_sent_ = false;
    std::uint64_t bytes_written_ = 0;
};

}  // namespace ki
