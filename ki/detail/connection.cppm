// .cppm, not .ixx, as a workaround for Windows: Visual Studio takes every .ixx file for a public interface.
module ki:detail.connection;

import std;
import ki.asio;
import ki.detail.client_address;
import ki.detail.http1_parser;
import :request;
import :response;
import :server;

namespace ki::detail {

class Connection;

inline constexpr std::size_t read_size = std::size_t{16} << 10U;

struct Listener {
    // executor runs the connections; the acceptor and timer are on a strand of it.
    asio::any_io_executor executor;
    asio::ip::tcp::acceptor acceptor;
    asio::steady_timer retry;
};

// ServerState is shared by a server's handles, listeners and connections. mutex guards what is below it.
struct ServerState {
    Handler handler{};
    ServerOptions options{};
    // registration_errors, when set, returns the errors that keep the server from listening.
    std::function<std::vector<Error>()> registration_errors{};
    std::atomic<bool> stopping = false;
    ProxyTrust trust{};
    std::optional<Error> invalid_option{};
    std::atomic<bool> warned_of_proxy = false;

    std::mutex mutex{};
    std::uint64_t next_id = 0;
    // Weak, because the application's executor owns these and may be gone before the last handle.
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

// Progress adds what the system accepts of one write to what was sent of the response, as it happens, because the
// executor can end the write at any time.
struct Progress {
    Sent& sent;
    Status status;
    std::size_t framing_left;  // the head and chunk size, which come before the body
    std::size_t body_left;

    void add(std::size_t n) {
        sent.status = status;
        const auto framing = std::min(n, framing_left);
        framing_left -= framing;
        const auto body = std::min(n - framing, body_left);
        body_left -= body;
        sent.body_bytes += body;
    }
};

// Connection serves the requests of one client in turn. Everything in it runs on the socket's strand.
class Connection : public std::enable_shared_from_this<Connection> {
public:
    // Defined here because GCC 15 crashes on a constructor that sets Asio members in another file. Inline because
    // Visual Studio's linker does not find it otherwise.
    inline Connection(std::shared_ptr<ServerState> server, asio::ip::tcp::socket socket, asio::ip::tcp::endpoint peer,
                      std::uint64_t id)
        : server_{std::move(server)},
          socket_{std::move(socket)},
          peer_{std::move(peer)},
          id_{id},
          parser_{{.max_header_bytes = server_->options.max_header_bytes,
                   .max_header_count = server_->options.max_header_count,
                   .max_target = server_->options.max_target}},
          buffer_(read_size),
          read_done_{socket_.get_executor(), std::chrono::steady_clock::time_point::max()},
          watchdog_{socket_.get_executor()} {}
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    Connection(Connection&&) = delete;
    Connection& operator=(Connection&&) = delete;
    // Defined here because GCC 15 leaves Asio members undestroyed, so sockets open, if it is in another file.
    ~Connection() {
        const std::scoped_lock lock{server_->mutex};
        server_->connections.erase(id_);
    }

    static asio::awaitable<void> run(std::shared_ptr<Connection> self);

    [[nodiscard]] asio::any_io_executor executor() { return socket_.get_executor(); }
    // drain closes the connection now if it is idle, and otherwise after the current response.
    void drain();
    // stop cancels the current handler and closes the connection.
    void stop();

private:
    class Body;
    class Writer;
    enum class Next : std::uint8_t { request, close };

    // read_head waits for the next request's head, and is false when the connection should end instead.
    asio::awaitable<bool> read_head();
    asio::awaitable<Next> serve_request();
    void find_client(Request& request);
    // answer replies with error in place of what the handler had prepared, and reports whether that was sent. It clears
    // keep_alive if the connection must close.
    asio::awaitable<bool> answer(const RequestHead& head, const Headers& prepared, const Error& error, bool& keep_alive,
                                 Sent& on_wire);
    asio::awaitable<void> refuse(Status status);
    asio::awaitable<void> close();

    // start_read begins a read unless one is outstanding or there is unparsed input.
    void start_read();
    // more_input waits until there is input to parse, reporting the end of the connection as an error.
    asio::awaitable<Result> more_input();
    // more_body is more_input for a reader of the body. It also ends when a response starts and has parsed what
    // arrived.
    asio::awaitable<Result> more_body();
    asio::awaitable<Result> wait_for_input(bool for_body);
    // parse_body parses what has arrived of the current request's body.
    Result parse_body();
    // time_left is what the current handler's time limit leaves, if it has one, and out_of_time whether that is
    // nothing.
    [[nodiscard]] std::optional<std::chrono::steady_clock::duration> time_left() const;
    [[nodiscard]] bool out_of_time() const;
    // must_stop is whether the current handler's writes should fail.
    asio::awaitable<bool> must_stop();
    // write_all sends parts, and records in progress, if given, how much of them the system accepted.
    asio::awaitable<Result> write_all(std::span<asio::const_buffer> parts, Progress* progress = nullptr);

    using Deadline = std::optional<std::chrono::steady_clock::time_point>;
    // set_deadline closes the connection unless deadline is moved or reset within limit.
    void set_deadline(Deadline& deadline, std::chrono::steady_clock::duration limit);
    [[nodiscard]] Deadline next_deadline() const;
    void wait_until(std::chrono::steady_clock::time_point time);
    void cancel_request(CancelCause cause);

    std::shared_ptr<ServerState> server_;
    asio::ip::tcp::socket socket_;
    asio::ip::tcp::endpoint peer_;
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
    // Apart, because a handler may read the request while it writes the response.
    Deadline read_deadline_{};
    Deadline write_deadline_{};
    bool watching_ = false;
    bool timed_out_ = false;

    bool first_ = true;
    bool idle_ = true;
    bool client_left_ = false;
    std::optional<std::reference_wrapper<Context>> context_{};  // the current request's, while its handler runs
    std::optional<CancelCause> late_cause_{};  // what stopped the connection after the handler returned
    asio::cancellation_signal cancel_{};
};

}  // namespace ki::detail
