// The connected client's address, and the access log, over loopback.

#include <catch2/catch_test_macros.hpp>

import std;
import ki;
import ki.access_log;
import ki.log;
import ki.testing.server;

using namespace ki::testing;
using namespace std::chrono_literals;

using ki::Request;
using ki::Response;
using ki::Result;
using Task = asio::awaitable<Result>;

namespace {

// Log keeps the lines that a logger writes as text, from any thread.
class Log {
public:
    ki::log::Logger logger{std::make_shared<ki::log::TextSink>([this](std::string_view line) {
        const std::scoped_lock lock{mutex_};
        lines_.emplace_back(line);
        return std::error_code{};
    })};

    // next waits for a line and takes it.
    std::string next() {
        std::string line;
        REQUIRE(eventually([&] {
            const std::scoped_lock lock{mutex_};
            if (lines_.empty()) {
                return false;
            }
            line = std::move(lines_.front());
            lines_.pop_front();
            return true;
        }));
        return line;
    }
    bool empty() {
        const std::scoped_lock lock{mutex_};
        return lines_.empty();
    }

private:
    std::mutex mutex_{};
    std::deque<std::string> lines_{};
};

Task wait(Request&, Response&) {
    const auto error = co_await pause(1h);
    co_return std::unexpected(ki::Error{.cause = error});
}

}  // namespace

TEST_CASE("a handler sees the address and port of the connected client", "[REQ-KISERVE-039]") {
    TestServer server{[](Request& req, Response& res) -> Task {
        co_return co_await res.text(std::format("{} {} {}", req.peer().address().to_string(), req.peer().port(),
                                                req.headers().get("X-Forwarded-For").value_or("none")));
    }};
    Client client{server.endpoint};
    const auto expected = std::format("127.0.0.1 {}", client.socket().local_endpoint().port());
    REQUIRE(client.request(get("/", "X-Forwarded-For: 1.2.3.4, 192.0.2.1\r\n")).body ==
            expected + " 1.2.3.4, 192.0.2.1");
    REQUIRE(client.request(get("/")).body == expected + " none");
}

TEST_CASE("the access log has the status and size that were sent", "[REQ-KISERVE-041]") {
    Log log;
    ki::Router router;
    router.use({ki::access_log(log.logger)});
    router.get("/short", [](Request&, Response& res) -> Task { co_return co_await res.text("hello"); });
    router.head("/short", [](Request&, Response& res) -> Task { co_return co_await res.text("hello"); });
    router.get("/chunked", [](Request&, Response& res) -> Task {
        auto out = res.writer(ki::Status::created, ki::mime::text);
        for (int n = 0; n < 3; ++n) {
            if (auto sent = co_await out.write(std::string(10000, 'x')); !sent) {
                co_return sent;
            }
        }
        co_return Result{};
    });
    // Nothing of this response is sent, so the error replaces it.
    router.get("/replaced", [](Request&, Response& res) -> Task {
        (void)co_await res.text("not sent");
        co_return std::unexpected(ki::Error{.status = ki::Status::conflict, .message = "taken"});
    });
    router.get("/cut", [](Request&, Response& res) -> Task {
        auto out = res.writer(ki::Status::ok, ki::mime::text);
        (void)co_await out.write("part");
        (void)co_await out.flush();
        co_return std::unexpected(ki::Error{.status = ki::Status::conflict});
    });
    router.get("/thrown", [](Request&, Response&) -> Task {
        throw std::runtime_error("oops");
        co_return Result{};
    });
    TestServer server{router};
    const auto logged = [&](std::string_view request) {
        (void)Client{server.endpoint}.request(request);
        return log.next();
    };
    REQUIRE(logged(get("/short")).contains("status=200 bytes=5 "));
    REQUIRE(logged("HEAD /short HTTP/1.1\r\nHost: a\r\n\r\n").contains("status=200 bytes=0 "));
    REQUIRE(logged(get("/chunked")).contains("status=201 bytes=30000 "));
    REQUIRE(logged(get("/replaced")).contains("status=409 bytes=6 "));
    REQUIRE(logged(get("/cut")).contains("status=200 bytes=4 "));
    REQUIRE(logged(get("/thrown")).contains("status=500 "));
    REQUIRE(logged(get("/missing")).contains("status=404 "));
    REQUIRE(log.empty());
}

TEST_CASE("the access log covers requests that time out", "[REQ-KISERVE-041]") {
    Log log;
    TestServer server{ki::access_log(log.logger)(wait), {.request_timeout = 50ms}};
    REQUIRE(Client{server.endpoint}.request(get("/")).status == 503);
    const auto outside = log.next();
    REQUIRE(outside.contains("status=503 "));
    REQUIRE(outside.contains("cancelled=deadline_passed"));

    TestServer inner{ki::access_log(log.logger)(ki::timeout(50ms)(wait))};
    REQUIRE(Client{inner.endpoint}.request(get("/")).status == 503);
    const auto inside = log.next();
    REQUIRE(inside.contains("status=503 "));
    REQUIRE(inside.contains("cancelled=deadline_passed"));

    TestServer in_time{ki::access_log(log.logger)(
                           ki::timeout(1h)([](Request&, Response& res) -> Task { co_return co_await res.text("hi"); })),
                       {.request_timeout = 1h}};
    REQUIRE(Client{in_time.endpoint}.request(get("/")).status == 200);
    REQUIRE_FALSE(log.next().contains("cancelled"));
}

TEST_CASE("the access log covers requests whose client leaves or stalls", "[REQ-KISERVE-041]") {
    Log log;
    std::atomic<bool> started = false;
    TestServer server{ki::access_log(log.logger)([&](Request& req, Response& res) -> Task {
                          started = true;
                          if (req.path() == "/wait") {
                              co_return co_await wait(req, res);
                          }
                          auto body = co_await req.read_all(1000);
                          co_return body ? Result{} : Result{std::unexpected(body.error())};
                      }),
                      {.stall_timeout = 100ms}};
    Client leaves{server.endpoint};
    leaves.send(get("/wait"));
    REQUIRE(eventually([&] { return started.load(); }));
    leaves.close();
    REQUIRE(log.next().contains(" cancelled=client_left "));

    Client stalls{server.endpoint};
    stalls.send("POST /read HTTP/1.1\r\nHost: a\r\nContent-Length: 10\r\n\r\nabc");
    const auto line = log.next();
    REQUIRE(line.contains(" cancelled=client_stalled "));
    REQUIRE(line.contains(" status=0 bytes=0 "));
}

TEST_CASE("the access log says why the request was cancelled, not an earlier part of it", "[REQ-KISERVE-041]") {
    Log log;
    std::atomic<bool> fell_back = false;
    TestServer server{ki::access_log(log.logger)([&](Request& req, Response& res) -> Task {
        (void)co_await ki::timeout(10ms)(wait)(req, res);
        fell_back = true;
        co_return co_await wait(req, res);
    })};
    Client client{server.endpoint};
    client.send(get("/"));
    REQUIRE(eventually([&] { return fell_back.load(); }));
    client.close();
    REQUIRE(log.next().contains(" cancelled=client_left "));
}

TEST_CASE("the access log covers clients that stall after the handler has returned", "[REQ-KISERVE-041]") {
    Log log;
    // More than the system accepts from a client that does not read.
    const std::string big(std::size_t{64} << 20U, 'x');
    ki::Router router;
    router.use({ki::access_log(log.logger)});
    router.get("/head", [&](Request&, Response& res) -> Task {
        auto headers = res.headers();
        (void)headers.set("X-Big", big);
        (void)res.set_headers(std::move(headers));
        co_return co_await res.text("hi");
    });
    router.get("/error", [&](Request&, Response&) -> Task {
        co_return std::unexpected(ki::Error{.status = ki::Status::conflict, .message = big});
    });
    TestServer server{router, {.stall_timeout = 100ms}};
    for (const auto* path : {"/head", "/error"}) {
        CAPTURE(path);
        Client client{server.endpoint};
        client.send(get(path));
        REQUIRE(log.next().contains(" cancelled=client_stalled "));
    }
}

TEST_CASE("a client that leaves once it has its response did not cancel the request", "[REQ-KISERVE-041]") {
    Log log;
    TestServer server{
        ki::access_log(log.logger)([](Request&, Response& res) -> Task { co_return co_await res.text("hi"); })};
    for (int i = 0; i < 500; ++i) {
        REQUIRE(Client{server.endpoint}.request(get("/")).status == 200);
        REQUIRE_FALSE(log.next().contains("cancelled"));
    }
}

TEST_CASE("the access log covers requests that end with the executor", "[REQ-KISERVE-041]") {
    Log log;
    bool started = false;
    // More than the system accepts from a client that does not read.
    const std::string big(std::size_t{64} << 20U, 'x');
    ki::Router router;
    router.use({ki::access_log(log.logger)});
    router.get("/wait", [&](Request& req, Response& res) -> Task {
        started = true;
        co_return co_await wait(req, res);
    });
    router.get("/big", [&](Request&, Response& res) -> Task {
        started = true;
        co_return co_await res.text(std::string_view{big});
    });
    const auto logged = [&](std::string_view path) {
        ki::Server server{router};
        std::optional<Client> client;
        {
            asio::io_context io;
            const auto bound = server.listen(io.get_executor(), {asio::ip::address_v4::loopback(), 0});
            client.emplace(*bound);
            client->send(get(path));
            started = false;
            REQUIRE(eventually([&] {
                io.run_for(10ms);
                return started;
            }));
            io.run_for(100ms);
            REQUIRE(log.empty());
        }
        return log.next();
    };
    REQUIRE(logged("/wait").contains(" status=0 bytes=0 "));
    const auto part = logged("/big");
    REQUIRE(part.contains(" status=200 "));
    REQUIRE_FALSE(part.contains(" bytes=0 "));
}

TEST_CASE("the access log covers requests that a shutdown cancels", "[REQ-KISERVE-041]") {
    Log log;
    std::atomic<bool> started = false;
    TestServer server{ki::access_log(log.logger)([&](Request& req, Response& res) -> Task {
        started = true;
        co_return co_await wait(req, res);
    })};
    Client client{server.endpoint};
    client.send(get("/"));
    REQUIRE(eventually([&] { return started.load(); }));
    REQUIRE_FALSE(server.shutdown(10ms));
    const auto line = log.next();
    REQUIRE(line.contains(" cancelled=server_stopping "));
    REQUIRE(line.contains(" status=0 bytes=0 "));
}
