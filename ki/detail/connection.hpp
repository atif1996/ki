#pragma once

#include <ki/detail/http1_parser.hpp>
#include <ki/request.hpp>
#include <ki/response.hpp>
#include <ki/server.hpp>

#include <asio/buffer.hpp>
#include <asio/cancellation_signal.hpp>
#include <asio/steady_timer.hpp>

#include <atomic>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ki::detail {

class Connection;

struct Listener {
    // executor runs the connections; the acceptor and timer are on a strand of it.
    asio::any_io_executor executor;
    asio::ip::tcp::acceptor acceptor;
    asio::steady_timer retry;
};

// ServerState is shared by a server's handles, listeners and connections. It refers to the last two weakly: they
// belong to coroutines on the application's executor, which may be gone before the last handle. mutex guards what
// is below it.
struct ServerState {
    Handler handler{};
    ServerOptions options{};
    std::vector<Error> errors{};
    std::atomic<bool> stopping = false;

    std::mutex mutex{};
    std::uint64_t next_id = 0;
    std::map<std::uint64_t, std::weak_ptr<Connection>> connections{};
    std::vector<std::weak_ptr<Listener>> listeners{};

    void report(const Error& error) const {
        if (options.on_error) {
            try {
                options.on_error(error);
            } catch (...) {  // NOLINT(bugprone-empty-catch): there is nobody left to tell
            }
        }
    }
};

// Connection serves the requests of one client in turn. Everything in it runs on the socket's strand.
//
// One read of the socket is outstanding at most, and it is not tied to who waits for it: while a handler works on
// a request that has fully arrived, the same read notices the client leaving or takes in the next request.
class Connection : public std::enable_shared_from_this<Connection> {
public:
    Connection(std::shared_ptr<ServerState> server, asio::ip::tcp::socket socket, std::uint64_t id);
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    Connection(Connection&&) = delete;
    Connection& operator=(Connection&&) = delete;
    ~Connection();

    static asio::awaitable<void> run(std::shared_ptr<Connection> self);

    [[nodiscard]] asio::any_io_executor executor() { return socket_.get_executor(); }
    // drain closes the connection now if it is idle, and otherwise after the current response.
    void drain();
    // stop cancels the current handler and closes the connection.
    void stop();

private:
    class Body;
    class Writer;
    enum class Next : std::uint8_t { request, close, abort };
    // Sent is how much of a response is on its way: nothing yet, or a head after which the body's end is marked, or
    // one after which only the connection closing ends it.
    enum class Sent : std::uint8_t { nothing, framed, until_close };

    // read_head waits for the next request's head, and is false when the connection should end instead.
    asio::awaitable<bool> read_head();
    asio::awaitable<Next> serve_request();
    // answer replies with error in place of what the handler had prepared.
    asio::awaitable<Next> answer(const RequestHead& head, const Headers& prepared, const Error& error, bool keep_alive);
    asio::awaitable<void> refuse(Status status);
    asio::awaitable<void> close(Next how);

    // start_read begins a read unless one is outstanding or there is unparsed input.
    void start_read();
    // more_input waits until there is input to parse, reporting the end of the connection as an error.
    asio::awaitable<Result> more_input();
    // parse_body parses what has arrived of the current request's body.
    Result parse_body();
    // time_left is what the current handler's time limit leaves, if it has one.
    [[nodiscard]] std::optional<std::chrono::steady_clock::duration> time_left() const;
    // must_stop is whether the current handler's writes should fail.
    asio::awaitable<bool> must_stop();
    asio::awaitable<Result> write_all(std::span<asio::const_buffer> parts);

    // set_deadline closes the connection unless it is moved or cleared within limit.
    void set_deadline(std::chrono::steady_clock::duration limit);
    void clear_deadline() noexcept { deadline_.reset(); }
    void wait_until(std::chrono::steady_clock::time_point time);
    void cancel_request(CancelCause cause);

    std::shared_ptr<ServerState> server_;
    asio::ip::tcp::socket socket_;
    std::uint64_t id_;

    Http1Parser parser_;
    std::vector<char> buffer_;
    std::string_view input_{};  // the part of buffer_ not yet parsed
    asio::steady_timer read_done_;
    bool reading_ = false;
    std::error_code read_error_{};

    std::string body_{};
    std::size_t body_taken_ = 0;
    bool request_complete_ = false;
    bool expects_continue_ = false;

    asio::steady_timer watchdog_;
    std::optional<std::chrono::steady_clock::time_point> deadline_{};
    bool watching_ = false;
    bool timed_out_ = false;

    bool first_ = true;
    bool idle_ = true;
    bool client_left_ = false;
    std::optional<std::reference_wrapper<Context>> context_{};  // the current request's, while its handler runs
    asio::cancellation_signal cancel_{};
};

}  // namespace ki::detail
