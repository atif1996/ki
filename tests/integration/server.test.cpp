// Serving over loopback: connections, framing and handler failures (plan T5.1 to T5.5 and T5.13).

#include <catch2/catch_test_macros.hpp>

import std;
import ki;
import ki.testing.server;

using namespace ki::testing;
using namespace std::chrono_literals;
using ki::Request;
using ki::Response;
using ki::Result;
using Task = asio::awaitable<Result>;

namespace {

Task hello(Request&, Response& res) { co_return co_await res.text("hello"); }

Task echo(Request& req, Response& res) {
    auto body = co_await req.read_all(std::size_t{1} << 30U);
    if (!body) {
        co_return std::unexpected(body.error());
    }
    co_return co_await res.text(*body);
}

ki::Router routes() {
    ki::Router router;
    router.get("/hello", hello);
    router.head("/hello", hello);
    router.post("/echo", echo);
    router.post("/ignore", hello);
    router.get("/number/{n}",
               [](Request& req, Response& res) -> Task { co_return co_await res.text(req.path_value("n")); });
    return router;
}

}  // namespace

TEST_CASE("a router's routes are served", "[REQ-KISERVE-001]") {
    TestServer server{routes()};
    Client client{server.endpoint};
    const auto reply = client.request(get("/hello"));
    REQUIRE(reply.status == 200);
    REQUIRE(reply.body == "hello");
    REQUIRE(reply.header("Content-Length") == "5");
    REQUIRE(reply.header("Content-Type") == "text/plain; charset=utf-8");
    REQUIRE(reply.header("Date").ends_with(" GMT"));
    REQUIRE(client.request(get("/missing")).status == 404);
}

TEST_CASE("a body reaches the client with the content type it was given", "[REQ-KISERVE-033]") {
    ki::Router router;
    router.get("/csv", [](Request&, Response& res) -> Task {
        co_return co_await res.writer(ki::Status::created, ki::mime::csv).write("a,b\n");
    });
    router.get("/failed", [](Request&, Response& res) -> Task {
        (void)co_await res.writer(ki::Status::ok, ki::mime::csv).write("not sent yet");
        co_return std::unexpected(ki::Error{.status = ki::Status::conflict, .message = "taken"});
    });
    TestServer server{router};
    const auto csv = Client{server.endpoint}.request(get("/csv"));
    REQUIRE(csv.status == 201);
    REQUIRE(csv.body == "a,b\n");
    REQUIRE(csv.header("Content-Type") == "text/csv; charset=utf-8");
    const auto failed = Client{server.endpoint}.request(get("/failed"));
    REQUIRE(failed.status == 409);
    REQUIRE(failed.header("Content-Type") == "text/plain; charset=utf-8");
}

TEST_CASE("listen reports why it cannot serve", "[REQ-KISERVE-001]") {
    TestServer server{hello};
    asio::io_context io;
    REQUIRE_FALSE(ki::Server{ki::Handler{hello}}.listen(io.get_executor(), server.endpoint));
    REQUIRE_FALSE(ki::Server{ki::Handler{}}.listen(io.get_executor(), {}));
    REQUIRE_FALSE(ki::Server{ki::Handler{}, {.request_timeout = 1s}}.listen(io.get_executor(), {}));
    ki::Router broken;
    broken.get("no-slash", hello);
    REQUIRE_FALSE(ki::Server{broken}.listen(io.get_executor(), {asio::ip::address_v4::loopback(), 0}));
    ki::HostRouter hosts;
    hosts.route("", hello);
    REQUIRE(ki::Server{hosts}.listen(io.get_executor(), {asio::ip::address_v4::loopback(), 0}).has_value() ==
            hosts.errors().empty());
    ki::HostRouter outer;
    outer.route("a.test", broken);
    REQUIRE_FALSE(ki::Server{outer}.listen(io.get_executor(), {asio::ip::address_v4::loopback(), 0}));
}

TEST_CASE("serving freezes the router", "[REQ-KISERVE-001]") {
    auto router = routes();
    asio::io_context io;
    const asio::ip::tcp::endpoint any{asio::ip::address_v4::loopback(), 0};
    ki::Server server{router};
    REQUIRE(server.listen(io.get_executor(), any));
    router.get("/late", hello);
    REQUIRE(router.errors().size() == 1);
    REQUIRE_FALSE(server.listen(io.get_executor(), any));

    ki::HostRouter hosts;
    hosts.route("a.test", routes());
    ki::Server hosting{hosts};
    REQUIRE(hosting.listen(io.get_executor(), any));
    hosts.route("b.test", hello);
    REQUIRE_FALSE(hosting.listen(io.get_executor(), any));
}

TEST_CASE("one connection serves many requests", "[REQ-KISERVE-002]") {
    TestServer server{routes()};
    Client client{server.endpoint};
    for (int n = 0; n < 1000; ++n) {
        REQUIRE(client.request(get("/number/" + std::to_string(n))).body == std::to_string(n));
    }
}

TEST_CASE("pipelined requests are answered in order", "[REQ-KISERVE-002]") {
    TestServer server{routes()};
    Client client{server.endpoint};
    std::string all;
    for (int n = 0; n < 100; ++n) {
        all += n % 3 == 0 ? post("/echo", std::to_string(n)) : get("/number/" + std::to_string(n));
    }
    client.send(all);
    for (int n = 0; n < 100; ++n) {
        REQUIRE(client.read().body == std::to_string(n));
    }
}

TEST_CASE("the connection closes when the client asks", "[REQ-KISERVE-002]") {
    TestServer server{routes()};
    Client client{server.endpoint};
    const auto reply = client.request(get("/hello", "Connection: close\r\n") + get("/hello"));
    REQUIRE(reply.header("Connection") == "close");
    REQUIRE(client.closed());
}

TEST_CASE("a body arrives by length or in chunks, in any pieces", "[REQ-KISERVE-003]") {
    TestServer server{routes()};
    Client client{server.endpoint};
    REQUIRE(client.request(post("/echo", "a body")).body == "a body");
    client.send("POST /echo HTTP/1.1\r\nHost: test\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nWi");
    std::this_thread::sleep_for(10ms);
    client.send("ki\r\n5\r\npedia\r\n0");
    std::this_thread::sleep_for(10ms);
    client.send("\r\nTrailer: x\r\n\r\n");
    REQUIRE(client.read().body == "Wikipedia");
    REQUIRE(client.request(get("/hello")).body == "hello");
}

TEST_CASE("a handler reads a body before all of it has arrived", "[REQ-KISERVE-003]") {
    std::atomic<std::size_t> seen = 0;
    TestServer server{[&](Request& req, Response& res) -> Task {
        std::array<std::byte, 4096> part{};
        while (true) {
            const auto n = co_await req.read(part);
            if (!n) {
                co_return std::unexpected(n.error());
            }
            if (*n == 0) {
                co_return co_await res.text(std::to_string(seen));
            }
            seen += *n;
        }
    }};
    Client client{server.endpoint};
    client.send("POST / HTTP/1.1\r\nHost: test\r\nContent-Length: 6\r\n\r\nabc");
    REQUIRE(eventually([&] { return seen == 3; }));
    client.send("def");
    REQUIRE(client.read().body == "6");
}

TEST_CASE("a body the handler left unread never becomes a request", "[REQ-KISERVE-002][REQ-KISERVE-003]") {
    TestServer server{routes()};
    Client client{server.endpoint};
    // All of it arrived with the request, so the connection can go on.
    const auto reply = client.request(post("/ignore", get("/number/1")) + get("/number/2"));
    REQUIRE(reply.body == "hello");
    REQUIRE(client.read().body == "2");
    // The rest never arrives, so it cannot.
    const auto unfinished =
        client.request("POST /ignore HTTP/1.1\r\nHost: test\r\nContent-Length: 1000\r\n\r\n" + get("/number/1"));
    REQUIRE(unfinished.body == "hello");
    REQUIRE(unfinished.header("Connection") == "close");
    REQUIRE(client.closed());
}

TEST_CASE("a long response of unknown length is chunked", "[REQ-KISERVE-004]") {
    TestServer server{[](Request&, Response& res) -> Task {
        auto out = res.writer(ki::Status::ok, ki::mime::binary);
        for (int n = 0; n < 100; ++n) {
            if (auto written = co_await out.write(std::string(1000, static_cast<char>('a' + n % 26))); !written) {
                co_return written;
            }
        }
        co_return Result{};
    }};
    Client client{server.endpoint};
    for (int n = 0; n < 2; ++n) {
        const auto reply = client.request(get("/"));
        REQUIRE(reply.header("Transfer-Encoding") == "chunked");
        REQUIRE(reply.ended);
        REQUIRE(reply.body.size() == 100'000);
        REQUIRE(reply.body.substr(99'000) == std::string(1000, static_cast<char>('a' + 99 % 26)));
    }
}

TEST_CASE("flush sends what was written so far", "[REQ-KISERVE-004]") {
    std::promise<void> go_on;
    TestServer server{[&](Request&, Response& res) -> Task {
        auto out = res.writer(ki::Status::ok, ki::mime::binary);
        (void)co_await out.write("first");
        (void)co_await out.flush();
        go_on.get_future().wait();
        co_return co_await out.write("second");
    }};
    Client client{server.endpoint};
    client.send(get("/"));
    while (client.line().value().size() > 0) {
    }
    REQUIRE(client.line() == "5");
    REQUIRE(client.line() == "first");
    go_on.set_value();
    REQUIRE(client.line() == "6");
    REQUIRE(client.line() == "second");
    REQUIRE(client.line() == "0");
}

TEST_CASE("responses that have no body send none", "[REQ-KISERVE-004]") {
    ki::Router router = routes();
    router.get("/none", [](Request&, Response& res) -> Task {
        (void)res.write_header(ki::Status::no_content);
        co_return Result{};
    });
    router.get("/empty", [](Request&, Response&) -> Task { co_return Result{}; });
    TestServer server{router};
    Client client{server.endpoint};
    const auto head = client.request("HEAD /hello HTTP/1.1\r\nHost: test\r\n\r\n");
    REQUIRE(head.status == 200);
    REQUIRE(head.header("Content-Length") == "5");
    const auto none = client.request(get("/none"));
    REQUIRE(none.status == 204);
    REQUIRE_FALSE(none.headers.contains("Content-Length"));
    REQUIRE_FALSE(none.headers.contains("Transfer-Encoding"));
    REQUIRE(client.request(get("/empty")).header("Content-Length") == "0");
    REQUIRE(client.request(get("/hello")).body == "hello");
}

TEST_CASE("a response that does not match its Content-Length is cut short", "[REQ-KISERVE-004]") {
    TestServer server{[](Request& req, Response& res) -> Task {
        (void)res.set_headers({{"Content-Length", "10"}});
        auto out = res.writer(ki::Status::ok, ki::mime::binary);
        (void)co_await out.write("12345");
        if (req.path() == "/more") {
            (void)co_await out.flush();
            co_return co_await out.write("6789012345");
        }
        if (req.path() == "/less") {
            (void)co_await out.flush();
        }
        co_return Result{};
    }};
    for (const auto* target : {"/more", "/less"}) {
        Client client{server.endpoint};
        const auto reply = client.request(get(target));
        REQUIRE_FALSE(reply.ended);
        REQUIRE(reply.body == "12345");
    }
    // Nothing was sent yet, so the mistake can still be answered as one.
    Client client{server.endpoint};
    REQUIRE(client.request(get("/unsent")).status == 500);
    REQUIRE(server.errors().size() == 3);
}

TEST_CASE("100 Continue is sent when the handler first reads the body", "[REQ-KISERVE-005]") {
    TestServer server{routes()};
    Client client{server.endpoint};
    client.send("POST /echo HTTP/1.1\r\nHost: test\r\nContent-Length: 4\r\nExpect: 100-continue\r\n\r\n");
    REQUIRE(client.read().status == 100);
    client.send("body");
    REQUIRE(client.read().body == "body");
    // A handler that does not want the body answers at once.
    client.send("POST /ignore HTTP/1.1\r\nHost: test\r\nContent-Length: 4\r\nExpect: 100-continue\r\n\r\n");
    const auto reply = client.read();
    REQUIRE(reply.status == 200);
    REQUIRE(reply.header("Connection") == "close");
    REQUIRE(client.closed());
}

TEST_CASE("a handler's error is answered with its status and message", "[REQ-KISERVE-006]") {
    TestServer server{[](Request& req, Response& res) -> Task {
        (void)res.set_headers({{"X-Kept", "yes"}, {"ETag", "\"1\""}});
        auto out = res.writer(ki::Status::ok, ki::mime::binary);
        (void)co_await out.write("part of the answer");
        if (req.path() == "/plain") {
            co_return std::unexpected(ki::Error{});
        }
        co_return std::unexpected(ki::Error{
            .status = ki::Status::conflict, .message = "taken", .cause = std::make_error_code(std::errc::file_exists)});
    }};
    Client client{server.endpoint};
    const auto reply = client.request(get("/"));
    REQUIRE(reply.status == 409);
    REQUIRE(reply.body == "taken\n");
    REQUIRE(reply.header("X-Kept") == "yes");
    REQUIRE_FALSE(reply.headers.contains("ETag"));
    REQUIRE(client.request(get("/plain")).body == "Internal Server Error\n");
    // The cause is reported to the application, never to the client.
    REQUIRE(server.errors().size() == 1);
    REQUIRE(server.errors()[0].cause == std::errc::file_exists);
}

TEST_CASE("a response cut short is reported even without a cause", "[REQ-KISERVE-006]") {
    TestServer server{[](Request&, Response& res) -> Task {
        (void)co_await res.writer(ki::Status::ok, ki::mime::csv).write(std::string(10'000, 'a'));
        co_return std::unexpected(ki::Error{.message = "row 512 is corrupt"});
    }};
    REQUIRE_FALSE(Client{server.endpoint}.request(get("/")).ended);
    REQUIRE(server.errors().size() == 1);
    REQUIRE(server.errors()[0].message == "row 512 is corrupt");
}

TEST_CASE("an error does not carry what described the response it replaces", "[REQ-KISERVE-006]") {
    const std::vector<std::string> described{"Accept-Ranges",
                                             "Cache-Control",
                                             "CDN-Cache-Control",
                                             "Content-Digest",
                                             "Content-Encoding",
                                             "Content-Language",
                                             "Content-Disposition",
                                             "Content-Location",
                                             "Content-Range",
                                             "Digest",
                                             "ETag",
                                             "Expires",
                                             "Last-Modified",
                                             "Repr-Digest"};
    TestServer server{[&](Request&, Response& res) -> Task {
        ki::Headers headers;
        for (const auto& name : described) {
            (void)headers.set(name, "x");
        }
        (void)headers.set("Set-Cookie", "a=b");
        (void)res.set_headers(std::move(headers));
        co_return std::unexpected(ki::Error{.status = ki::Status::not_found});
    }};
    const auto reply = Client{server.endpoint}.request(get("/"));
    REQUIRE(reply.status == 404);
    REQUIRE(reply.header("Set-Cookie") == "a=b");
    for (const auto& name : described) {
        CAPTURE(name);
        REQUIRE_FALSE(reply.headers.contains(name));
    }
}

TEST_CASE("an error may not be stored where the response might not", "[REQ-KISERVE-006]") {
    TestServer server{[](Request& req, Response& res) -> Task {
        (void)res.set_headers({{"Cache-Control", std::string{req.query().get("cache").value_or("")}}});
        co_return std::unexpected(ki::Error{.status = ki::Status::not_found});
    }};
    Client client{server.endpoint};
    REQUIRE(client.request(get("/?cache=no-store")).header("Cache-Control") == "no-store");
    REQUIRE(client.request(get("/?cache=private,+max-age=60")).header("Cache-Control") == "no-store");
    REQUIRE(client.request(get("/?cache=max-age=60,+Private=%22Set-Cookie,+X-User%22")).header("Cache-Control") ==
            "no-store");
    REQUIRE_FALSE(client.request(get("/?cache=max-age=60")).headers.contains("Cache-Control"));
}

TEST_CASE("a handler that throws ends only its own connection", "[REQ-KISERVE-006]") {
    ki::Router router = routes();
    router.get("/throw", [](Request&, Response&) -> Task {
        throw std::runtime_error("secret");
        co_return Result{};
    });
    router.get("/throw-late", [](Request&, Response& res) -> Task {
        auto out = res.writer(ki::Status::ok, ki::mime::binary);
        (void)co_await out.write("part");
        (void)co_await out.flush();
        throw 1;
        co_return Result{};
    });
    TestServer server{router};
    Client other{server.endpoint};
    REQUIRE(other.request(get("/hello")).status == 200);

    Client client{server.endpoint};
    const auto reply = client.request(get("/throw"));
    REQUIRE(reply.status == 500);
    REQUIRE(reply.body.find("secret") == std::string::npos);
    REQUIRE(reply.header("Connection") == "close");
    REQUIRE(client.closed());
    Client late{server.endpoint};
    const auto part = late.request(get("/throw-late"));
    REQUIRE(part.body == "part");
    REQUIRE_FALSE(part.ended);

    REQUIRE(other.request(get("/hello")).body == "hello");
    REQUIRE(server.errors().size() == 2);
    REQUIRE(server.errors()[0].message.find("secret") != std::string::npos);
}

TEST_CASE("an error callback that throws does not affect serving", "[REQ-KISERVE-006]") {
    ki::Router router = routes();
    router.get("/throw", [](Request&, Response&) -> Task {
        throw std::runtime_error("handler");
        co_return Result{};
    });
    TestServer server{router, {.on_error = [](const ki::Error&) { throw std::runtime_error("callback"); }}};
    Client client{server.endpoint};
    REQUIRE(client.request(get("/throw")).status == 500);
    REQUIRE(client.closed());
    REQUIRE(Client{server.endpoint}.request(get("/hello")).status == 200);
    REQUIRE(server.errors().size() == 1);
}

TEST_CASE("an HTTP/1.0 request is answered 505 and not served", "[REQ-KISERVE-032]") {
    std::atomic<int> served = 0;
    TestServer server{[&](Request&, Response& res) -> Task {
        ++served;
        co_return co_await res.text("hello");
    }};
    Client client{server.endpoint};
    const auto reply = client.request("GET / HTTP/1.0\r\nHost: test\r\nConnection: keep-alive\r\n\r\n");
    REQUIRE(reply.status == 505);
    REQUIRE(reply.ended);
    REQUIRE(client.closed());
    REQUIRE(served == 0);
}

TEST_CASE("a client that closes its sending side still gets its response", "[REQ-KISERVE-004]") {
    TestServer server{[](Request&, Response& res) -> Task {
        // Long enough that the server has seen the close while it is still sending.
        auto out = res.writer(ki::Status::ok, ki::mime::binary);
        for (int n = 0; n < 200; ++n) {
            if (auto written = co_await out.write(std::string(100'000, 'x')); !written) {
                co_return written;
            }
        }
        co_return Result{};
    }};
    Client client{server.endpoint};
    client.send(get("/"));
    client.close_sending();
    const auto reply = client.read();
    REQUIRE(reply.ended);
    REQUIRE(reply.body.size() == 20'000'000);
}

TEST_CASE("the executor may stop with requests in progress", "[REQ-KISERVE-019]") {
    ki::Server server{ki::Handler{[](Request&, Response&) -> Task {
        co_await pause(1h);
        co_return Result{};
    }}};
    std::optional<Client> client;
    {
        asio::io_context io;
        const auto bound = server.listen(io.get_executor(), {asio::ip::address_v4::loopback(), 0});
        client.emplace(*bound);
        client->send(get("/"));
        io.run_for(50ms);
    }
    asio::io_context other;
    auto stopped = asio::co_spawn(other, server.shutdown(1s), asio::use_future);
    other.run();
    // Destroying the executor ended the connections, so nothing is left to wait for.
    REQUIRE(stopped.get());
    REQUIRE(client->closed());
}

TEST_CASE("every response ends its connection by default", "[REQ-KISERVE-030]") {
    REQUIRE_FALSE(ki::ServerOptions{}.keep_alive);
    std::atomic<int> served = 0;
    TestServer server{[&](Request&, Response& res) -> Task {
                          ++served;
                          co_return co_await res.text("hello");
                      },
                      {},
                      2,
                      false};
    Client client{server.endpoint};
    client.send(get("/first") + get("/second"));
    const auto reply = client.read();
    REQUIRE(reply.status == 200);
    REQUIRE(reply.body == "hello");
    REQUIRE(reply.headers.get("Connection") == "close");
    REQUIRE(client.closed());
    REQUIRE(client.unread().empty());
    REQUIRE(served == 1);
    // One that asks to keep it open gets the same.
    Client asking{server.endpoint};
    REQUIRE(asking.request(get("/", "Connection: keep-alive\r\n")).headers.get("Connection") == "close");
    REQUIRE(asking.closed());
}
