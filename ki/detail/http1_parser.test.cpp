#include "../../tests/support/parser_support.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace {

using ki::Status;
using ki::testing::read_all;

std::string request(std::string_view headers, std::string_view body = {}, std::string_view line = "POST / HTTP/1.1") {
    return std::string{line} + "\r\n" + std::string{headers} + "\r\n" + std::string{body};
}

Status refused(std::string_view input) {
    const auto whole = read_all(input);
    REQUIRE(whole.error.has_value());
    // The answer does not depend on how the bytes were split.
    REQUIRE(read_all(input, 1) == whole);
    return *whole.error;
}

}  // namespace

TEST_CASE("the parser reads requests however their bytes are split", "[REQ-KISERVE-002][REQ-KISERVE-003]") {
    const std::string input =
        "GET /a?b=c HTTP/1.1\r\nHost: x\r\nX-Empty:\r\nX-Two: a b\r\n\r\n"
        "POST /form HTTP/1.1\r\nHost: x\r\nContent-Length: 5\r\n\r\nhello"
        "PUT /up HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n"
        "4\r\nWiki\r\n6;ext=1\r\npedia \r\n0\r\nX-Trailer: t\r\n\r\n"
        "GET /last HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n";
    const auto whole = read_all(input);
    REQUIRE_FALSE(whole.error);
    REQUIRE(whole.messages.size() == 4);
    REQUIRE(whole.messages[0].method == "GET");
    REQUIRE(whole.messages[0].target == "/a?b=c");
    REQUIRE(whole.messages[0].headers == std::vector<std::string>{"Host=x", "X-Empty=", "X-Two=a b"});
    REQUIRE(whole.messages[1].body == "hello");
    REQUIRE(whole.messages[2].body == "Wikipedia ");
    // Trailers are dropped, so none can pass for a header.
    REQUIRE(whole.messages[2].headers == std::vector<std::string>{"Host=x", "Transfer-Encoding=chunked"});
    REQUIRE_FALSE(whole.messages[3].keep_alive);
    for (std::size_t step = 1; step < input.size(); ++step) {
        REQUIRE(read_all(input, step) == whole);
    }
}

TEST_CASE("a request that is not finished is waited for", "[REQ-KISERVE-002]") {
    const auto input = request("Host: x\r\nContent-Length: 3\r\n", "abc");
    for (std::size_t n = 1; n < input.size(); ++n) {
        const auto out = read_all(std::string_view{input}.substr(0, n));
        REQUIRE_FALSE(out.error);
        REQUIRE(out.messages.empty());
        REQUIRE(out.waiting);
    }
}

TEST_CASE("only HTTP/1.1 is served", "[REQ-KISERVE-032]") {
    const auto* const version = GENERATE("1.0", "2.0");
    const auto line = "POST / HTTP/" + std::string{version};
    CAPTURE(line);
    for (const auto* const headers :
         {"", "Host: x\r\n", "Connection: keep-alive\r\n", "Host: x\r\nTransfer-Encoding: chunked\r\n"}) {
        CAPTURE(headers);
        REQUIRE(refused(request(headers, "", line)) == Status::http_version_not_supported);
    }
}

TEST_CASE("a client that starts with HTTP/2 is answered 505", "[REQ-KISERVE-032]") {
    REQUIRE(refused("PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n") == Status::http_version_not_supported);
}

TEST_CASE("a request with an ambiguous length is refused", "[REQ-KISERVE-008]") {
    const auto* const headers = GENERATE(
        "Content-Length: 5\r\nTransfer-Encoding: chunked\r\n", "Transfer-Encoding: chunked\r\nContent-Length: 5\r\n",
        "Content-Length: 5\r\nContent-Length: 6\r\n", "Content-Length: 5, 6\r\n", "Content-Length: +5\r\n",
        "Content-Length: -5\r\n", "Content-Length: 0x5\r\n", "Content-Length: 99999999999999999999999\r\n",
        "Content-Length:\r\n", "Transfer-Encoding: chunked\r\nTransfer-Encoding: chunked\r\n",
        "Transfer-Encoding: chunked, identity\r\n", "Transfer-Encoding: xchunked\r\n", "Transfer-Encoding:\r\n",
        "Transfer-Encoding : chunked\r\n",
        "Transfer-Encoding: \x0b"
        "chunked\r\n",
        "X: a\r\n folded\r\n", "Content-Length: 5\r\n 6\r\n", " Content-Length: 5\r\n", "X: a\rContent-Length: 5\r\n",
        "X: a\nContent-Length: 5\r\n", "X\r\n");
    CAPTURE(headers);
    const auto status = refused(request("Host: x\r\n" + std::string{headers}, "hello"));
    REQUIRE((status == Status::bad_request || status == Status::not_implemented));
}

TEST_CASE("a transfer coding ki cannot decode is answered 501", "[REQ-KISERVE-008]") {
    REQUIRE(refused(request("Host: x\r\nTransfer-Encoding: gzip, chunked\r\n", "0\r\n\r\n")) ==
            Status::not_implemented);
}

TEST_CASE("malformed chunks are refused", "[REQ-KISERVE-008]") {
    const auto* const body = GENERATE("x\r\n", "-1\r\nh\r\n", "0x5\r\nhello\r\n", "5\r\nhelloX\r\n", "5 \r\nhello\r\n",
                                      "5\nhello\r\n", "5\r\nhello\n0\r\n\r\n", "ffffffffffffffffff\r\n", "\r\n");
    CAPTURE(body);
    REQUIRE(refused(request("Host: x\r\nTransfer-Encoding: chunked\r\n", body)) == Status::bad_request);
}

TEST_CASE("HTTP/1.1 needs one valid Host", "[REQ-KISERVE-009]") {
    const auto* const headers = GENERATE("", "Host: a\r\nHost: a\r\n", "Host: a b\r\n", "Host: a/b\r\n",
                                         "Host: user@a\r\n", "Host: a:port\r\n", "Host: [::1\r\n", "Host: a?b\r\n");
    CAPTURE(headers);
    REQUIRE(refused(request(headers, {}, "GET / HTTP/1.1")) == Status::bad_request);
}

TEST_CASE("usual Host values are accepted", "[REQ-KISERVE-009]") {
    const auto* const host = GENERATE("example.com", "example.com:8080", "127.0.0.1:1", "[::1]:8080", "");
    CAPTURE(host);
    REQUIRE(read_all(request("Host: " + std::string{host} + "\r\n", {}, "GET / HTTP/1.1")).messages.size() == 1);
}

TEST_CASE("CONNECT is accepted in authority form", "[REQ-KISERVE-009]") {
    const auto out = read_all(request("Host: x:443\r\n", {}, "CONNECT x:443 HTTP/1.1"));
    REQUIRE(out.messages.size() == 1);
    REQUIRE(out.messages[0].target == "x:443");
    REQUIRE_FALSE(out.messages[0].keep_alive);
}

TEST_CASE("nothing after a request to upgrade is read as HTTP", "[REQ-KISERVE-008]") {
    const auto out =
        read_all(request("Host: x\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n", {}, "GET / HTTP/1.1") +
                 request("Host: x\r\n", {}, "GET /admin HTTP/1.1"));
    REQUIRE(out.messages.size() == 1);
    REQUIRE_FALSE(out.messages[0].keep_alive);
}

TEST_CASE("headers over the size or count limit are answered 431", "[REQ-KISERVE-010]") {
    REQUIRE(refused(request("Host: x\r\nA: " + std::string(1100, 'a') + "\r\n")) ==
            Status::request_header_fields_too_large);
    REQUIRE(refused(request("Host: x\r\n" + std::string(1100, 'a') + ": b\r\n")) ==
            Status::request_header_fields_too_large);
    std::string many = "Host: x\r\n";
    for (int n = 0; n < 20; ++n) {
        many += "A: b\r\n";
    }
    REQUIRE(refused(request(many)) == Status::request_header_fields_too_large);
}

TEST_CASE("trailers and chunk extensions count toward the header limit", "[REQ-KISERVE-010]") {
    const auto* const headers = "Host: x\r\nTransfer-Encoding: chunked\r\n";
    REQUIRE(refused(request(headers, "0\r\nA: " + std::string(1100, 'a') + "\r\n\r\n")) ==
            Status::request_header_fields_too_large);
    std::string body;
    for (int n = 0; n < 100; ++n) {
        body += "1;" + std::string(20, 'e') + "\r\na\r\n";
    }
    REQUIRE(refused(request(headers, body)) == Status::request_header_fields_too_large);
}

TEST_CASE("a target over the limit is answered 414", "[REQ-KISERVE-011]") {
    REQUIRE(refused(request("Host: x\r\n", {}, "GET /" + std::string(300, 'a') + " HTTP/1.1")) == Status::uri_too_long);
}

TEST_CASE("bytes that are not HTTP/1 are refused", "[REQ-KISERVE-013]") {
    REQUIRE(refused("\x16\x03\x01\x02") == Status::bad_request);
    REQUIRE(refused("hello\r\n\r\n") == Status::bad_request);
    REQUIRE(refused("GET / HTTP/9.9\r\nHost: x\r\n\r\n") == Status::bad_request);
}
