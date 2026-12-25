#pragma once

#include <ki/ki.hpp>

#include <asio/as_tuple.hpp>
#include <asio/buffer.hpp>
#include <asio/co_spawn.hpp>
#include <asio/connect.hpp>
#include <asio/detached.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/steady_timer.hpp>
#include <asio/this_coro.hpp>
#include <asio/use_awaitable.hpp>
#include <asio/use_future.hpp>
#include <asio/write.hpp>

#include <atomic>
#include <chrono>
#include <future>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace ki::testing {

using namespace std::chrono_literals;
using asio::ip::tcp;

// patience is how long a test waits for something that should happen promptly, on a slow and busy machine.
inline constexpr std::chrono::seconds patience{20};

// TestServer runs a server on a loopback port of its own. Connections persist unless told otherwise, so that tests
// can see what a request does to the next.
class TestServer {
public:
    template <typename H>
    explicit TestServer(H&& handler, ServerOptions options = {}, int threads = 2, bool keep_alive = true)
        : server{std::forward<H>(handler), with_errors(std::move(options), keep_alive)} {
        const auto bound = server.listen(io.get_executor(), {asio::ip::address_v4::loopback(), 0});
        if (!bound) {
            throw std::runtime_error(bound.error().message);
        }
        endpoint = *bound;
        for (int n = 0; n < threads; ++n) {
            threads_.emplace_back([this] { io.run(); });
        }
    }
    TestServer(const TestServer&) = delete;
    TestServer& operator=(const TestServer&) = delete;
    TestServer(TestServer&&) = delete;
    TestServer& operator=(TestServer&&) = delete;
    ~TestServer() {
        if (!stopped_) {
            (void)shutdown(0ms);
        }
        // Whatever is left must end by itself; a test that hangs here has found a leak.
        for (auto& thread : threads_) {
            thread.join();
        }
    }

    std::future<Result> begin_shutdown(std::chrono::steady_clock::duration limit) {
        stopped_ = true;
        return asio::co_spawn(io, server.shutdown(limit), asio::use_future);
    }
    Result shutdown(std::chrono::steady_clock::duration limit) { return begin_shutdown(limit).get(); }

    std::vector<Error> errors() {
        const std::scoped_lock lock{mutex_};
        return errors_;
    }

    asio::io_context io;
    Server server;
    tcp::endpoint endpoint{};

private:
    ServerOptions with_errors(ServerOptions options, bool keep_alive) {
        options.keep_alive = keep_alive;
        options.on_error = [this, then = std::move(options.on_error)](const Error& error) {
            {
                const std::scoped_lock lock{mutex_};
                errors_.push_back(error);
            }
            if (then) {
                then(error);
            }
        };
        return options;
    }

    std::mutex mutex_{};
    std::vector<Error> errors_{};
    std::vector<std::thread> threads_{};
    bool stopped_ = false;
};

struct Reply {
    int status = 0;
    Headers headers{};
    std::string body{};
    // ended is whether the body ended as its framing says; false when the connection closed first.
    bool ended = false;

    [[nodiscard]] std::string header(std::string_view name) const {
        return std::string{headers.get(name).value_or("")};
    }
};

// Client sends exactly the bytes a test gives it, and reads responses with none of ki's own code.
class Client {
public:
    explicit Client(const tcp::endpoint& endpoint) : socket_{io_} { socket_.connect(endpoint); }

    void send(std::string_view bytes) { asio::write(socket_, asio::buffer(bytes)); }
    // try_send is false once the server has closed the connection.
    bool try_send(std::string_view bytes) {
        std::error_code error;
        asio::write(socket_, asio::buffer(bytes), error);
        return !error;
    }
    void close() { socket_.close(); }
    void close_sending() { socket_.shutdown(tcp::socket::shutdown_send); }
    void reset() {
        socket_.set_option(asio::socket_base::linger{true, 0});
        socket_.close();
    }
    tcp::socket& socket() { return socket_; }

    // receive takes in more bytes, and is false at the end of the connection.
    bool receive(std::chrono::steady_clock::duration limit = patience) {
        std::optional<std::size_t> got;
        std::error_code failure;
        socket_.async_read_some(asio::buffer(chunk_), [&](std::error_code error, std::size_t n) {
            failure = error;
            got = n;
        });
        io_.restart();
        io_.run_for(limit);
        if (!got) {
            socket_.cancel();
            io_.restart();
            io_.run();
            throw std::runtime_error("nothing arrived in time");
        }
        was_reset = was_reset || (failure && failure != asio::error::eof);
        data_.append(chunk_.data(), *got);
        return !failure;
    }

    // line takes one line, without its end, or nothing if the connection ends first.
    std::optional<std::string> line() {
        while (true) {
            if (const auto end = data_.find("\r\n"); end != std::string::npos) {
                auto text = data_.substr(0, end);
                data_.erase(0, end + 2);
                return text;
            }
            if (!receive()) {
                return std::nullopt;
            }
        }
    }

    // read takes the next response; for one to HEAD, say so, since its body is not sent.
    Reply read(bool to_head = false) {
        Reply reply;
        const auto first = line();
        if (!first) {
            return reply;
        }
        reply.status = std::stoi(first->substr(9, 3));
        for (auto field = line(); field && !field->empty(); field = line()) {
            const auto colon = field->find(": ");
            if (!reply.headers.add(field->substr(0, colon), field->substr(colon + 2))) {
                throw std::runtime_error("invalid header: " + *field);
            }
        }
        if (to_head || reply.status == 100 || reply.status == 204 || reply.status == 304) {
            reply.ended = true;
        } else if (reply.headers.contains("Transfer-Encoding")) {
            read_chunks(reply);
        } else if (reply.headers.contains("Content-Length")) {
            reply.ended = take(std::stoull(reply.header("Content-Length")), reply.body);
        } else {
            while (receive()) {
            }
            reply.body = std::exchange(data_, {});
            reply.ended = !was_reset;
        }
        return reply;
    }

    Reply request(std::string_view bytes) {
        send(bytes);
        return read(bytes.starts_with("HEAD "));
    }

    // closed waits for the server to close the connection, and is false if it sends something first.
    bool closed(std::chrono::steady_clock::duration limit = patience) {
        return data_.empty() && !receive(limit) && data_.empty();
    }

    // unread is what arrived and was not taken.
    [[nodiscard]] std::string_view unread() const { return data_; }

    bool was_reset = false;

private:
    bool take(std::size_t n, std::string& to) {
        while (data_.size() < n) {
            if (!receive()) {
                to += std::exchange(data_, {});
                return false;
            }
        }
        to += data_.substr(0, n);
        data_.erase(0, n);
        return true;
    }

    void read_chunks(Reply& reply) {
        while (const auto size = line()) {
            const auto n = std::stoull(*size, nullptr, 16);
            std::string end;
            if (!take(n, reply.body) || !take(2, end) || end != "\r\n") {
                return;
            }
            if (n == 0) {
                reply.ended = true;
                return;
            }
        }
    }

    asio::io_context io_;
    tcp::socket socket_;
    std::string data_{};
    std::array<char, 65536> chunk_{};
};

inline std::string get(std::string_view target, std::string_view headers = {}) {
    return "GET " + std::string{target} + " HTTP/1.1\r\nHost: test\r\n" + std::string{headers} + "\r\n";
}

inline std::string post(std::string_view target, std::string_view body, std::string_view headers = {}) {
    return "POST " + std::string{target} + " HTTP/1.1\r\nHost: test\r\nContent-Length: " + std::to_string(body.size()) +
           "\r\n" + std::string{headers} + "\r\n" + std::string{body};
}

inline asio::awaitable<std::error_code> pause(std::chrono::steady_clock::duration time) {
    asio::steady_timer timer{co_await asio::this_coro::executor, time};
    const auto [error] = co_await timer.async_wait(asio::as_tuple(asio::use_awaitable));
    co_return error;
}

// eventually waits for a condition that another thread will make true.
template <typename F>
bool eventually(F&& condition, std::chrono::steady_clock::duration limit = patience) {
    const auto end = std::chrono::steady_clock::now() + limit;
    while (!condition()) {
        if (std::chrono::steady_clock::now() > end) {
            return false;
        }
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

}  // namespace ki::testing
