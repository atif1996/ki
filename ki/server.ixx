export module ki:server;

import std;
import ki.asio;
import ki.http;
import :client_address;
import :handler;
import :router;

export namespace ki {

namespace detail {
struct ServerState;
}  // namespace detail

// ServerOptions limits what a client may send and how long it may take.
struct ServerOptions {
    // max_header_bytes limits all headers together, with trailers and chunk extensions. Beyond it the answer is 431.
    std::size_t max_header_bytes = std::size_t{64} << 10U;
    // max_header_count limits the number of headers. Beyond it the answer is 431.
    std::size_t max_header_count = 100;
    // max_target limits the length of the request target. Beyond it the answer is 414.
    std::size_t max_target = std::size_t{8} << 10U;
    // max_body limits the request body. Beyond it the answer is 413. ki::body_limit changes it for a route.
    std::uint64_t max_body = std::uint64_t{16} << 20U;

    // keep_alive lets a connection carry more than one request. If false, each connection closes after one response,
    // which is safest behind a proxy. If true, make idle_timeout longer than the proxy's.
    bool keep_alive = false;

    // header_timeout limits how long a request's headers may take to arrive.
    std::chrono::steady_clock::duration header_timeout = std::chrono::seconds{10};
    // idle_timeout limits the wait for the next request when keep_alive is true.
    std::chrono::steady_clock::duration idle_timeout = std::chrono::seconds{60};
    // stall_timeout limits how long a body may go without progress, in either direction. Progress in sending is seen
    // only in steps, sometimes of over 1 MB, so a client that receives less within the limit can be cut off.
    std::chrono::steady_clock::duration stall_timeout = std::chrono::seconds{30};
    // request_timeout limits a whole request, transfers included. If empty, there is no limit.
    std::optional<std::chrono::steady_clock::duration> request_timeout{};

    // client_address says how to find the user's address and scheme behind a proxy: ki::TrustSender,
    // ki::TrustedProxies, or ki::DirectClients if there is none. listen fails if it is invalid.
    ClientAddress client_address{};

    // on_error is called with failures that a client does not see in full, such as a handler's exception or a response
    // cut short, and once if X-Forwarded-For arrives and client_address does not say to use it. It may be called from
    // any thread running the server. What it throws is ignored.
    std::function<void(const Error&)> on_error{};
};

// Server serves HTTP/1.1 with a handler, usually a Router. It has no TLS, so use it behind a proxy that does, or on one
// machine.
//
// The application may run the executor on several threads. A request's handler never runs on two at once.
//
// Copies share one server, which serves until shutdown or until its executor stops.
class Server {
public:
    // The constructor freezes router. listen fails if router has registration errors, including routes added since.
    explicit Server(const Router& router, ServerOptions options = {});
    explicit Server(const HostRouter& router, ServerOptions options = {});
    explicit Server(Handler handler, ServerOptions options = {});

    // listen accepts connections on endpoint and returns the address in use, with the port chosen if endpoint's is 0.
    // Call it again to listen on more addresses.
    [[nodiscard]] std::expected<asio::ip::tcp::endpoint, Error> listen(asio::any_io_executor executor,
                                                                       const asio::ip::tcp::endpoint& endpoint);

    // shutdown stops accepting connections and waits up to limit for requests in progress. It then cancels the rest and
    // returns an error. Keep the executor running until cancelled handlers have returned.
    asio::awaitable<Result> shutdown(std::chrono::steady_clock::duration limit);

private:
    std::shared_ptr<detail::ServerState> state_;
};

}  // namespace ki
