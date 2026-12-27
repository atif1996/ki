#pragma once

#include <ki/error.hpp>
#include <ki/export.hpp>
#include <ki/handler.hpp>
#include <ki/router.hpp>

#include <asio/any_io_executor.hpp>
#include <asio/awaitable.hpp>
#include <asio/ip/tcp.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>

namespace ki {

namespace detail {
struct ServerState;
}

// ServerOptions are a server's limits. The sizes bound what a client can make the server hold, and the times bound
// how long a client that does nothing can keep a connection.
struct ServerOptions {
    // max_header_bytes covers names, values, trailers and chunk extensions; past it, or past max_header_count, the
    // answer is 431.
    std::size_t max_header_bytes = std::size_t{64} << 10U;
    std::size_t max_header_count = 100;
    // max_target is the longest request-target; past it the answer is 414.
    std::size_t max_target = std::size_t{8} << 10U;
    // max_body is the largest request body; past it the answer is 413. ki::body_limit changes it for a route.
    std::uint64_t max_body = std::uint64_t{16} << 20U;

    // keep_alive lets a connection carry further requests. Off, every response ends its connection, so nothing left
    // over from one request can be read as another, which matters most behind a proxy that shares a connection among
    // its users. If on behind such a proxy, make idle_timeout longer than the proxy's.
    bool keep_alive = false;

    // header_timeout is how long a request's headers may take to arrive, from their first byte or, on a new
    // connection, from when it was accepted.
    std::chrono::steady_clock::duration header_timeout = std::chrono::seconds{10};
    // idle_timeout is how long a connection may wait for its next request, with keep_alive.
    std::chrono::steady_clock::duration idle_timeout = std::chrono::seconds{60};
    // stall_timeout is how long a body may go without a byte moving, in either direction. A transfer that keeps
    // moving is not ended by it, but the system shows a response moving only in steps, of 64 KB on Windows and
    // sometimes over 1 MB elsewhere, so a client must receive that much within the limit.
    std::chrono::steady_clock::duration stall_timeout = std::chrono::seconds{30};
    // request_timeout, when set, is ki::timeout around every request, transfers included.
    std::optional<std::chrono::steady_clock::duration> request_timeout{};

    // on_error is told of failures a client does not see in full: a handler's exception, an Error with a cause, a
    // response cut short, and failing to accept connections. It may be called from any thread running the server.
    // What it throws is ignored.
    std::function<void(const Error&)> on_error{};
};

// Server serves HTTP/1.1 connections with a handler, usually a Router. The application owns the io_context, or
// other executor, and runs it on as many threads as it likes: each connection has its own strand, so a request's
// handler never runs on two threads at once, while different requests do.
//
// Use plain HTTP only behind a proxy that terminates TLS, or on one machine.
//
// Like Router, a Server is a handle to shared state. It serves until shutdown, or until its executor stops.
class Server {
public:
    // The router is frozen, and listen fails if it has registration errors. A route added after that is one; added
    // after listen, it is only in the router's errors().
    KI_EXPORT explicit Server(const Router& router, ServerOptions options = {});
    KI_EXPORT explicit Server(const HostRouter& router, ServerOptions options = {});
    KI_EXPORT explicit Server(Handler handler, ServerOptions options = {});

    // listen accepts connections on endpoint and returns the address in use, which names the port chosen when
    // endpoint's is 0. Call it again to listen on several addresses.
    [[nodiscard]] KI_EXPORT std::expected<asio::ip::tcp::endpoint, Error> listen(
        asio::any_io_executor executor, const asio::ip::tcp::endpoint& endpoint);

    // shutdown stops accepting, closes idle connections and waits for requests in progress. When limit passes it
    // cancels what is left, closes those connections and returns an error. A cancelled handler that has not
    // returned yet still needs its executor, so keep that running until the application's own work is done.
    KI_EXPORT asio::awaitable<Result> shutdown(std::chrono::steady_clock::duration limit);

private:
    std::shared_ptr<detail::ServerState> state_;
};

}  // namespace ki
