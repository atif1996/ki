// What a server refuses (plan T1.24, T5.6, T5.17 and T6.1). The parser's own tests hold the full set of cases.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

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

Task size(Request& req, Response& res) {
    auto body = co_await req.read_all(std::size_t{1} << 30U);
    if (!body) {
        co_return std::unexpected(body.error());
    }
    co_return co_await res.text(std::to_string(body->size()));
}

ki::Router routes() {
    ki::Router router;
    router.post("/", size);
    router.get("/", size);
    router.with({ki::body_limit(100'000)}).post("/large", size);
    router.with({ki::body_limit(10)}).post("/small", size);
    return router;
}

constexpr std::size_t body_limit = 1000;
ki::ServerOptions limits() {
    return {.max_header_bytes = 1000, .max_header_count = 10, .max_target = 100, .max_body = body_limit};
}

}  // namespace

TEST_CASE("a refused request is answered and its connection closed",
          "[REQ-KISERVE-008][REQ-KISERVE-009][REQ-KISERVE-010][REQ-KISERVE-011][REQ-KISERVE-031]") {
    const auto [status, bytes] = GENERATE(table<int, std::string>({
        {400, "POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 5\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n"},
        {400, "POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 5\r\nContent-Length: 6\r\n\r\nhello!"},
        {400, "GET / HTTP/1.1\r\nHost: a\r\nX: a\r\n b\r\n\r\n"},
        {400, "GET / HTTP/1.1\r\n\r\n"},
        {400, "GET / HTTP/1.1\r\nHost: a\r\nHost: b\r\n\r\n"},
        {400, "GET /%zz HTTP/1.1\r\nHost: a\r\n\r\n"},
        {400, "nonsense\r\n\r\n"},
        {400, "BREW / HTTP/1.1\r\nHost: a\r\n\r\n"},
        {414, "GET /" + std::string(200, 'a') + " HTTP/1.1\r\nHost: a\r\n\r\n"},
        {431, "GET / HTTP/1.1\r\nHost: a\r\nX: " + std::string(2000, 'a') + "\r\n\r\n"},
    }));
    CAPTURE(bytes);
    TestServer server{routes(), limits()};
    Client client{server.endpoint};
    // The request after it is what a smuggled one would look like.
    client.send(bytes + get("/"));
    const auto reply = client.read();
    REQUIRE(reply.status == status);
    REQUIRE(reply.header("Connection") == "close");
    REQUIRE(client.closed());
}

TEST_CASE("a body over the limit is answered 413", "[REQ-KISERVE-012]") {
    TestServer server{routes(), limits()};
    {
        Client client{server.endpoint};
        REQUIRE(client.request(post("/", std::string(body_limit, 'a'))).body == "1000");
        const auto reply = client.request(post("/", std::string(body_limit + 1, 'a')));
        REQUIRE(reply.status == 413);
    }
    Client chunked{server.endpoint};
    chunked.send("POST / HTTP/1.1\r\nHost: a\r\nTransfer-Encoding: chunked\r\n\r\n");
    while (chunked.try_send("64\r\n" + std::string(100, 'a') + "\r\n") && chunked.socket().available() == 0) {
    }
    const auto reply = chunked.read();
    REQUIRE(reply.status == 413);
    REQUIRE(reply.header("Connection") == "close");
}

TEST_CASE("a client is told of a body too large before sending it", "[REQ-KISERVE-005][REQ-KISERVE-012]") {
    TestServer server{routes(), limits()};
    Client client{server.endpoint};
    client.send("POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 2000\r\nExpect: 100-continue\r\n\r\n");
    REQUIRE(client.read().status == 413);
    REQUIRE(client.closed());
}

TEST_CASE("a route may allow more or less than the server", "[REQ-KISERVE-012]") {
    TestServer server{routes(), limits()};
    Client client{server.endpoint};
    REQUIRE(client.request(post("/large", std::string(100'000, 'a'))).body == "100000");
    REQUIRE(client.request(post("/large", std::string(100'001, 'a'))).status == 413);
    Client small{server.endpoint};
    REQUIRE(small.request(post("/small", "0123456789")).body == "10");
    REQUIRE(small.request(post("/small", "0123456789a")).status == 413);
}

TEST_CASE("a malformed chunk ends the request and the connection", "[REQ-KISERVE-008]") {
    TestServer server{routes(), limits()};
    Client client{server.endpoint};
    client.send("POST / HTTP/1.1\r\nHost: a\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhelloXX\r\n" + get("/"));
    REQUIRE(client.read().status == 400);
    REQUIRE(client.closed());
}

TEST_CASE("a malformed chunk is refused without waiting for more", "[REQ-KISERVE-008]") {
    // Each ends with the byte that makes it malformed.
    const auto* const body = GENERATE("FFFFFFFFFFFFFFFFF", "5;\x01", "5\r\nhelloX");
    const bool with_head = GENERATE(true, false);
    CAPTURE(body, with_head);
    TestServer server{routes(), {.stall_timeout = 1min}};
    Client client{server.endpoint};
    const std::string head = "POST / HTTP/1.1\r\nHost: a\r\nTransfer-Encoding: chunked\r\n\r\n";
    if (with_head) {
        client.send(head + body);
    } else {
        client.send(head);
        client.send(body);
    }
    const auto reply = client.read();
    REQUIRE(reply.status == 400);
    REQUIRE(reply.header("Connection") == "close");
}
