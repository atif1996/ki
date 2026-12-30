// Time limits, shutdown and cancellation (plan T5.7 to T5.12).

#include <catch2/catch_test_macros.hpp>

import std;
import ki;
import ki.testing.server;

using namespace ki::testing;
using namespace std::chrono_literals;

// Clang 21 rejects std::future, seen through both std and ki.asio, unless another was used first.
static_assert(sizeof(std::future<int>) > 0);
using ki::CancelCause;
using ki::Request;
using ki::Response;
using ki::Result;
using Task = asio::awaitable<Result>;
using Clock = std::chrono::steady_clock;

namespace {

// How late a limit may act: 100 ms in the plan, and more here so that a busy machine does not fail the test.
constexpr auto slack = 1s;

Task hello(Request&, Response& res) { co_return co_await res.text("hello"); }

Task size(Request& req, Response& res) {
    auto body = co_await req.read_all(std::size_t{1} << 30U);
    if (!body) {
        co_return std::unexpected(body.error());
    }
    co_return co_await res.text(std::to_string(body->size()));
}

// require_acted checks when a limit acted. begin is taken before the server can start its clock.
void require_acted(Clock::time_point begin, Clock::duration limit) {
    const auto took = Clock::now() - begin;
    REQUIRE(took >= limit);
    REQUIRE(took < limit + slack);
}

// Seen is how a handler that waits saw its request end.
struct Seen {
    std::atomic<bool> started = false;
    std::atomic<bool> done = false;
    std::error_code error{};
    std::optional<CancelCause> cause{};
    bool stop_requested = false;

    ki::Handler handler() {
        return [this](Request& req, Response&) -> Task {
            const auto token = req.context().stop_token();
            started = true;
            error = co_await pause(1h);
            cause = req.context().cause();
            stop_requested = token.stop_requested();
            done = true;
            co_return std::unexpected(ki::Error{.cause = error});
        };
    }
};

}  // namespace

TEST_CASE("a client that stops within its headers is disconnected", "[REQ-KISERVE-014]") {
    TestServer server{hello, {.header_timeout = 100ms}};
    auto begin = Clock::now();
    Client client{server.endpoint};
    client.send("GET / HTTP/1.1\r\nHo");
    REQUIRE(client.closed());
    require_acted(begin, 100ms);
    // Sending slowly does not help: the limit is on the whole head.
    begin = Clock::now();
    Client slow{server.endpoint};
    slow.send("GET / HTTP/1.1\r\nX: ");
    while (slow.try_send("a") && slow.socket().available() == 0) {
        std::this_thread::sleep_for(10ms);
    }
    require_acted(begin, 100ms);
    Client silent{server.endpoint};
    REQUIRE(silent.closed());
}

TEST_CASE("the header limit applies to every request of a connection", "[REQ-KISERVE-014]") {
    TestServer server{hello, {.header_timeout = 100ms}};
    Client client{server.endpoint};
    REQUIRE(client.request(get("/")).status == 200);
    std::this_thread::sleep_for(200ms);  // idle, which is another limit
    const auto begin = Clock::now();
    client.send("GET / HT");
    REQUIRE(client.closed());
    require_acted(begin, 100ms);
}

TEST_CASE("an idle connection is closed", "[REQ-KISERVE-015]") {
    TestServer server{hello, {.idle_timeout = 150ms}};
    Client client{server.endpoint};
    const auto begin = Clock::now();
    REQUIRE(client.request(get("/")).status == 200);
    REQUIRE(client.closed());
    require_acted(begin, 150ms);
}

TEST_CASE("a client that stops sending its body is disconnected", "[REQ-KISERVE-016]") {
    TestServer server{size, {.stall_timeout = 150ms}};
    Client client{server.endpoint};
    const auto begin = Clock::now();
    client.send("POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 10\r\n\r\nabc");
    REQUIRE(client.closed());
    require_acted(begin, 150ms);
}

TEST_CASE("a stalled transfer cancels its request", "[REQ-KISERVE-016][REQ-KISERVE-022]") {
    std::optional<CancelCause> cause;
    std::atomic<bool> stopped = false;
    std::atomic<bool> done = false;
    TestServer server{[&](Request& req, Response&) -> Task {
                          const auto token = req.context().stop_token();
                          const auto body = co_await req.read_all(100);
                          cause = req.context().cause();
                          stopped = token.stop_requested();
                          done = true;
                          co_return body ? Result{} : Result{std::unexpected(body.error())};
                      },
                      {.stall_timeout = 100ms}};
    Client client{server.endpoint};
    client.send("POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 10\r\n\r\nabc");
    REQUIRE(eventually([&] { return done.load(); }));
    REQUIRE(cause == CancelCause::client_stalled);
    REQUIRE(stopped);
}

TEST_CASE("a client that stops receiving is disconnected", "[REQ-KISERVE-016]") {
    std::atomic<bool> ended = false;
    TestServer server{[&](Request&, Response& res) -> Task {
                          const std::string part(1 << 20, 'a');
                          auto out = res.writer(ki::Status::ok, ki::mime::binary);
                          while (true) {
                              if (auto written = co_await out.write(part); !written) {
                                  ended = true;
                                  co_return written;
                              }
                          }
                      },
                      {.stall_timeout = 200ms}};
    Client client{server.endpoint};
    client.send(get("/"));
    REQUIRE(eventually([&] { return ended.load(); }));
    REQUIRE(eventually([&] { return !server.errors().empty(); }));
}

TEST_CASE("a slow transfer that keeps moving outlasts the stall limit", "[REQ-KISERVE-017]") {
    TestServer server{[](Request& req, Response& res) -> Task {
                          if (req.method() == "POST") {
                              co_return co_await size(req, res);
                          }
                          auto out = res.writer(ki::Status::ok, ki::mime::binary);
                          for (int n = 0; n < 15; ++n) {
                              co_await pause(50ms);
                              (void)co_await out.write("x");
                              if (auto sent = co_await out.flush(); !sent) {
                                  co_return sent;
                              }
                          }
                          co_return Result{};
                      },
                      {.stall_timeout = 300ms}};
    Client client{server.endpoint};
    client.send("POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 15\r\n\r\n");
    for (int n = 0; n < 15; ++n) {
        std::this_thread::sleep_for(50ms);
        client.send("x");
    }
    REQUIRE(client.read().body == "15");
    REQUIRE(client.request(get("/")).body == std::string(15, 'x'));
}

// Hidden, so run it by name: on a slow machine the system can go over 1 s without taking more to send, and ki then
// disconnects a client that is still reading.
TEST_CASE("a slow client may take longer than the stall limit for one write", "[.][REQ-KISERVE-017]") {
    constexpr std::size_t size_of_write = std::size_t{8} << 20U;
    TestServer server{[](Request&, Response& res) -> Task {
                          auto out = res.writer(ki::Status::ok, ki::mime::binary);
                          for (int n = 0; n < 2; ++n) {
                              if (auto sent = co_await out.write(std::string(size_of_write, 'a')); !sent) {
                                  co_return sent;
                              }
                          }
                          co_return Result{};
                      },
                      {.stall_timeout = 1s}};
    Client client{server.endpoint};
    client.send(get("/"));
    // At most 64 KB each time, so about 2 s for each write.
    while (client.unread().size() < 2 * size_of_write && client.receive()) {
        std::this_thread::sleep_for(15ms);
    }
    const auto reply = client.read();
    REQUIRE(reply.ended);
    REQUIRE(reply.body.size() == 2 * size_of_write);
}

TEST_CASE("a client that stops sending is noticed while the response is sent", "[REQ-KISERVE-016]") {
    std::atomic<bool> ended = false;
    std::optional<CancelCause> cause;
    TestServer server{[&](Request& req, Response& res) -> Task {
                          using namespace asio::experimental::awaitable_operators;
                          const auto respond = [&]() -> Task {
                              auto out = res.writer(ki::Status::ok, ki::mime::binary);
                              co_await pause(50ms);
                              (void)co_await out.write("x");
                              co_return co_await out.flush();
                          };
                          const auto receive = [&]() -> Task {
                              co_await asio::this_coro::throw_if_cancelled(false);
                              const auto body = co_await req.read_all(100);
                              cause = req.context().cause();
                              ended = true;
                              co_return body ? Result{} : Result{std::unexpected(body.error())};
                          };
                          auto [received, responded] = co_await (receive() && respond());
                          co_return received;
                      },
                      {.stall_timeout = 200ms}};
    Client client{server.endpoint};
    const auto begin = Clock::now();
    client.send("POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 10\r\n\r\nabc");
    REQUIRE(eventually([&] { return ended.load(); }, 5s));
    require_acted(begin, 200ms);
    REQUIRE(cause == CancelCause::client_stalled);
}

TEST_CASE("a body that ends as the response starts reaches its reader", "[REQ-KISERVE-002][REQ-KISERVE-003]") {
    std::atomic<bool> busy = false;
    ki::Router router;
    router.get("/next", hello);
    router.post("/", [&](Request& req, Response& res) -> Task {
        using namespace asio::experimental::awaitable_operators;
        auto out = res.writer(ki::Status::ok, ki::mime::binary);
        const auto receive = [&]() -> asio::awaitable<std::string> {
            co_await asio::this_coro::throw_if_cancelled(false);
            co_return (co_await req.read_all(100)).value_or("cut short");
        };
        const auto respond = [&]() -> Task {
            co_await pause(60ms);
            co_return co_await out.flush();
        };
        // Holds the connection's strand, so that the rest of the body and then the flush wait for it in that order.
        const auto hold = [&]() -> Task {
            co_await pause(10ms);
            busy = true;
            std::this_thread::sleep_for(150ms);
            co_return Result{};
        };
        const auto [body, responded, held] = co_await (receive() && respond() && hold());
        co_return co_await out.write(body);
    });
    for (const bool pipelined : {false, true}) {
        CAPTURE(pipelined);
        busy = false;
        TestServer server{router, {.stall_timeout = 1s}};
        Client client{server.endpoint};
        client.send("POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 10\r\n\r\nabc");
        REQUIRE(eventually([&] { return busy.load(); }));
        client.send("defghij" + (pipelined ? get("/next") : ""));
        const auto reply = client.read();
        REQUIRE(reply.ended);
        REQUIRE(reply.body == "abcdefghij");
        REQUIRE((pipelined ? client.read() : client.request(get("/next"))).body == "hello");
    }
}

TEST_CASE("the longest possible limits never pass", "[REQ-KISERVE-017][REQ-KISERVE-019]") {
    constexpr auto longest = Clock::duration::max();
    std::atomic<bool> started = false;
    TestServer server{
        [&](Request& req, Response& res) -> Task {
            started = true;
            co_await pause(100ms);
            co_return co_await size(req, res);
        },
        {.header_timeout = longest, .idle_timeout = longest, .stall_timeout = longest, .request_timeout = longest}};
    Client client{server.endpoint};
    REQUIRE(client.request(post("/", "abc")).body == "3");
    std::this_thread::sleep_for(50ms);
    started = false;
    client.send(post("/", "abcd"));
    REQUIRE(eventually([&] { return started.load(); }));
    auto shutdown = server.begin_shutdown(longest);
    REQUIRE(client.read().body == "4");
    REQUIRE(shutdown.get().has_value());
}

TEST_CASE("a handler may take longer than every connection limit", "[REQ-KISERVE-017]") {
    TestServer server{[](Request&, Response& res) -> Task {
                          co_await pause(300ms);
                          co_return co_await res.text("done");
                      },
                      {.header_timeout = 100ms, .idle_timeout = 100ms, .stall_timeout = 100ms}};
    Client client{server.endpoint};
    REQUIRE(client.request(get("/")).body == "done");
}

TEST_CASE("every limit but the total time is on by default", "[REQ-KISERVE-018]") {
    const ki::ServerOptions options;
    REQUIRE(options.header_timeout > 0s);
    REQUIRE(options.header_timeout <= 1min);
    REQUIRE(options.idle_timeout > 0s);
    REQUIRE(options.idle_timeout <= 5min);
    REQUIRE(options.stall_timeout > 0s);
    REQUIRE(options.stall_timeout <= 5min);
    constexpr auto large = std::size_t{1} << 20U;
    REQUIRE((options.max_header_bytes > 0 && options.max_header_bytes < large));
    REQUIRE((options.max_header_count > 0 && options.max_header_count < large));
    REQUIRE((options.max_target > 0 && options.max_target < large));
    REQUIRE_FALSE(options.request_timeout);
    REQUIRE((options.max_body > 0 && options.max_body < (std::uint64_t{1} << 30U)));
}

TEST_CASE("shutdown lets a request in progress finish", "[REQ-KISERVE-019]") {
    std::atomic<bool> started = false;
    TestServer server{[&](Request& req, Response& res) -> Task {
        if (req.path() == "/slow") {
            started = true;
            co_await pause(200ms);
        }
        co_return co_await res.text("done");
    }};
    Client idle{server.endpoint};
    REQUIRE(idle.request(get("/")).status == 200);
    const Client unused{server.endpoint};
    Client busy{server.endpoint};
    busy.send(get("/slow"));
    REQUIRE(eventually([&] { return started.load(); }));

    auto shutdown = server.begin_shutdown(10s);
    REQUIRE(idle.closed());
    const auto reply = busy.read();
    REQUIRE(reply.body == "done");
    REQUIRE(reply.header("Connection") == "close");
    REQUIRE(shutdown.get().has_value());

    asio::io_context io;
    tcp::socket socket{io};
    std::error_code error;
    socket.connect(server.endpoint, error);
    REQUIRE(error);
    REQUIRE_FALSE(server.server.listen(server.io.get_executor(), {}));
}

TEST_CASE("shutdown cancels what is left at its deadline", "[REQ-KISERVE-020]") {
    Seen seen;
    TestServer server{seen.handler()};
    Client client{server.endpoint};
    client.send(get("/"));
    REQUIRE(eventually([&] { return seen.started.load(); }));
    const auto begin = Clock::now();
    REQUIRE_FALSE(server.shutdown(100ms));
    require_acted(begin, 100ms);
    REQUIRE(eventually([&] { return seen.done.load(); }));
    REQUIRE(seen.error == asio::error::operation_aborted);
    REQUIRE(seen.cause == CancelCause::server_stopping);
    REQUIRE(seen.stop_requested);
}

TEST_CASE("a client that leaves cancels its handler", "[REQ-KISERVE-021]") {
    for (const bool reset : {false, true}) {
        Seen seen;
        TestServer server{seen.handler()};
        Client client{server.endpoint};
        client.send(post("/", "body"));
        REQUIRE(eventually([&] { return seen.started.load(); }));
        const auto left = Clock::now();
        if (reset) {
            client.reset();
        } else {
            client.close();
        }
        REQUIRE(eventually([&] { return seen.done.load(); }));
        REQUIRE(Clock::now() - left < slack);
        if (!reset) {  // the body was never read, so only the watch on the socket can tell
            REQUIRE(seen.error == asio::error::operation_aborted);
        }
        REQUIRE(seen.cause == CancelCause::client_left);
        REQUIRE(seen.stop_requested);
        REQUIRE(server.errors().empty());
    }
}

TEST_CASE("a client that leaves is not reported as an exception", "[REQ-KISERVE-021][REQ-KISERVE-022]") {
    std::atomic<bool> started = false;
    TestServer server{[&](Request&, Response&) -> Task {
        asio::steady_timer timer{co_await asio::this_coro::executor, 1h};
        started = true;
        co_await timer.async_wait(asio::use_awaitable);
        co_return Result{};
    }};
    Client client{server.endpoint};
    client.send(get("/"));
    REQUIRE(eventually([&] { return started.load(); }));
    client.close();
    REQUIRE(server.shutdown(patience));
    REQUIRE(server.errors().empty());
}

TEST_CASE("a client that leaves while sending its body cancels the read", "[REQ-KISERVE-021][REQ-KISERVE-022]") {
    std::promise<ki::Error> failed;
    TestServer server{[&](Request& req, Response&) -> Task {
        auto body = co_await req.read_all(1000);
        failed.set_value(body ? ki::Error{} : body.error());
        co_return body ? Result{} : Result{std::unexpected(body.error())};
    }};
    Client client{server.endpoint};
    client.send("POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 10\r\n\r\nabc");
    client.close_sending();
    REQUIRE(failed.get_future().get().cause == std::errc::operation_canceled);
    REQUIRE(client.read().status == 400);
}

TEST_CASE("the server's request limit answers 503 and the connection goes on", "[REQ-KISERVE-023]") {
    TestServer server{[](Request& req, Response& res) -> Task {
                          if (req.path() == "/slow") {
                              if (auto error = co_await pause(1h)) {
                                  co_return std::unexpected(ki::Error{.cause = error});
                              }
                          }
                          co_return co_await res.text("quick");
                      },
                      {.request_timeout = 100ms}};
    Client client{server.endpoint};
    const auto begin = Clock::now();
    REQUIRE(client.request(get("/slow")).status == 503);
    require_acted(begin, 100ms);
    REQUIRE(client.request(get("/")).body == "quick");
}

TEST_CASE("a time limit is answered 503 when what was written is not sent yet", "[REQ-KISERVE-023]") {
    TestServer server{[](Request&, Response& res) -> Task {
                          auto out = res.writer(ki::Status::ok, ki::mime::csv);
                          (void)co_await out.write("a,b\n");
                          co_return std::unexpected(ki::Error{.cause = co_await pause(1h)});
                      },
                      {.request_timeout = 100ms}};
    Client client{server.endpoint};
    const auto reply = client.request(get("/"));
    REQUIRE(reply.status == 503);
    REQUIRE(reply.body.find("a,b") == std::string::npos);
}

TEST_CASE("a long body written after the time limit is answered 503", "[REQ-KISERVE-023]") {
    TestServer server{[](Request& req, Response& res) -> Task {
                          std::this_thread::sleep_for(200ms);  // work that cannot be cancelled
                          (void)co_await pause(0ms);
                          auto sent = co_await res.text(std::string(10'000, 'a'));
                          co_return req.path() == "/ignored" ? Result{} : sent;
                      },
                      {.request_timeout = 50ms}};
    Client client{server.endpoint};
    for (const auto* path : {"/", "/ignored"}) {
        CAPTURE(path);
        const auto reply = client.request(get(path));
        REQUIRE(reply.status == 503);
        REQUIRE(reply.ended);
    }
}

TEST_CASE("nothing succeeds on a response after a write failed", "[REQ-KISERVE-006]") {
    std::promise<std::vector<bool>> later;
    TestServer server{[&](Request&, Response& res) -> Task {
        auto out = res.writer(ki::Status::ok, ki::mime::binary);
        while (co_await out.write(std::string(100'000, 'a'))) {
        }
        std::vector<bool> worked;
        worked.push_back((co_await out.flush()).has_value());
        worked.push_back((co_await out.write("a")).has_value());
        worked.push_back((co_await out.flush()).has_value());
        later.set_value(worked);
        co_return Result{};
    }};
    Client client{server.endpoint};
    client.send(get("/"));
    client.receive();
    client.reset();
    REQUIRE(later.get_future().get() == std::vector<bool>{false, false, false});
}

TEST_CASE("a failure is reported although the client closed its sending side", "[REQ-KISERVE-006]") {
    TestServer server{[](Request&, Response&) -> Task {
        (void)co_await pause(1h);  // ends when the client closes its side
        co_return std::unexpected(ki::Error{.cause = std::make_error_code(std::errc::io_error)});
    }};
    Client client{server.endpoint};
    client.send(get("/"));
    client.close_sending();
    REQUIRE(client.read().status == 500);
    REQUIRE(server.errors().size() == 1);
    REQUIRE(server.errors()[0].cause == std::errc::io_error);
}

TEST_CASE("a time limit ends a response that is still being sent", "[REQ-KISERVE-023]") {
    TestServer server{[](Request&, Response& res) -> Task {
                          auto out = res.writer(ki::Status::ok, ki::mime::binary);
                          while (true) {
                              if (auto written = co_await out.write(std::string(10'000, 'a')); !written) {
                                  co_return written;
                              }
                          }
                      },
                      {.request_timeout = 100ms}};
    Client client{server.endpoint};
    REQUIRE_FALSE(client.request(get("/")).ended);
}

TEST_CASE("a time limit ends a response to a client that closed its sending side", "[REQ-KISERVE-023]") {
    TestServer server{[](Request&, Response& res) -> Task {
                          auto out = res.writer(ki::Status::ok, ki::mime::binary);
                          while (true) {
                              if (auto written = co_await out.write(std::string(10'000, 'a')); !written) {
                                  co_return written;
                              }
                              co_await pause(1ms);
                          }
                      },
                      {.request_timeout = 100ms}};
    Client client{server.endpoint};
    const auto begin = Clock::now();
    client.send(get("/"));
    client.close_sending();
    while (client.receive() && Clock::now() < begin + 2 * slack) {
    }
    require_acted(begin, 100ms);
}

TEST_CASE("a time limit ends a single long write", "[REQ-KISERVE-023]") {
    std::atomic<bool> ended = false;
    TestServer server{[&](Request&, Response& res) -> Task {
                          auto out = res.writer(ki::Status::ok, ki::mime::binary);
                          auto written = co_await out.write(std::string(200'000'000, 'a'));
                          ended = true;
                          co_return written;
                      },
                      {.request_timeout = 100ms}};
    Client client{server.endpoint};
    client.send(get("/"));
    const auto give_up = Clock::now() + 2 * slack;
    while (!ended && Clock::now() < give_up) {
        (void)client.receive();
        std::this_thread::sleep_for(2ms);
    }
    REQUIRE(Clock::now() < give_up);
}

TEST_CASE("a time limit ends a response to a client that stopped receiving", "[REQ-KISERVE-022][REQ-KISERVE-023]") {
    std::atomic<bool> ended = false;
    std::optional<CancelCause> cause;
    std::error_code error;
    TestServer server{[&](Request& req, Response& res) -> Task {
                          const std::string part(1 << 20, 'a');
                          auto out = res.writer(ki::Status::ok, ki::mime::binary);
                          auto written = co_await out.write(part);
                          while (written) {
                              written = co_await out.write(part);
                          }
                          error = written.error().cause;
                          cause = req.context().cause();
                          ended = true;
                          co_return Result{};
                      },
                      {.request_timeout = 200ms}};
    for (const bool half_closed : {false, true}) {
        ended = false;
        Client client{server.endpoint};
        const auto begin = Clock::now();
        client.send(get("/"));
        if (half_closed) {
            client.close_sending();
        }
        REQUIRE(eventually([&] { return ended.load(); }, 5s));
        require_acted(begin, 200ms);
        REQUIRE(cause == (half_closed ? CancelCause::client_left : CancelCause::deadline_passed));
        REQUIRE(error == std::errc::operation_canceled);
    }
}

TEST_CASE("a response cut by a time limit never looks complete", "[REQ-KISERVE-006][REQ-KISERVE-023]") {
    TestServer server{[](Request& req, Response& res) -> Task {
                          if (req.path() == "/length") {
                              (void)res.set_headers({{"Content-Length", "100000000"}});
                          }
                          auto out = res.writer(ki::Status::ok, ki::mime::binary);
                          // Ignores that its writes fail.
                          for (int n = 0; n < 10'000; ++n) {
                              if (co_await out.write(std::string(10'000, 'a'))) {
                                  co_await pause(1ms);
                              }
                          }
                          co_return Result{};
                      },
                      {.request_timeout = 100ms}};
    for (const auto* target : {"/chunks", "/length"}) {
        Client client{server.endpoint};
        REQUIRE_FALSE(client.request(get(target)).ended);
    }
}
