// The user's address and scheme behind a proxy, over loopback. The test client is the proxy, at 127.0.0.1.

#include <catch2/catch_test_macros.hpp>

import std;
import ki;
import ki.test;
import ki.testing.server;

using namespace ki::testing;
using ki::Request;
using ki::Response;
using ki::ServerOptions;
using Task = asio::awaitable<ki::Result>;

namespace {

ki::Router routes() {
    ki::Router router;
    router.get("/", [](Request& req, Response& res) -> Task {
        co_return co_await res.text(req.client() ? req.client()->to_string() : "unknown");
    });
    router.with({ki::require_https()}).get("/secure", [](Request&, Response& res) -> Task {
        co_return co_await res.text("secure");
    });
    return router;
}

constexpr std::string_view forwarded = "X-Forwarded-For: 1.2.3.4, 203.0.113.7\r\nX-Forwarded-Proto: https\r\n";

// guide returns docs/behind-a-proxy.md on one line, or nothing where the tests are built without docs.
std::string guide() {
    std::ifstream file{std::filesystem::path{KI_SOURCE_DIR} / "docs" / "behind-a-proxy.md"};
    return {std::istreambuf_iterator<char>{file}, {}};
}

// The guide's example, as it is there.
std::vector<std::string> ranges_from_env() {
    const char* const text = std::getenv("TRUSTED_PROXIES");
    if (text == nullptr) {
        return {};
    }
    return std::string_view{text} | std::views::split(',') |
           std::views::transform([](auto part) { return std::string{std::string_view{part}}; }) |
           std::ranges::to<std::vector>();
}

}  // namespace

TEST_CASE("a trusted proxy gives the user's address and scheme", "[REQ-KISERVE-042][REQ-KISERVE-043]") {
    for (const ki::ClientAddress& choice :
         {ki::ClientAddress{ki::TrustSender{}}, ki::ClientAddress{ki::TrustedProxies{{"127.0.0.0/8"}}}}) {
        TestServer server{routes(), {.client_address = choice}};
        Client client{server.endpoint};
        REQUIRE(client.request(get("/", forwarded)).body == "203.0.113.7");
        REQUIRE(client.request(get("/")).body == "unknown");
        REQUIRE(client.request(get("/secure", forwarded)).status == 200);
        REQUIRE(client.request(get("/secure", "X-Forwarded-Proto: http\r\n")).status == 403);
        REQUIRE(client.request(get("/secure")).status == 403);
        REQUIRE(server.errors().empty());
    }
    TestServer server{routes(), {.client_address = ki::TrustSender{.proxies = 2}}};
    REQUIRE(Client{server.endpoint}.request(get("/", "X-Forwarded-For: 203.0.113.7, 198.51.100.9\r\n")).body ==
            "203.0.113.7");
}

TEST_CASE("an address that middleware sets is in the same form", "[REQ-KISERVE-042]") {
    auto request = ki::test::make_request("GET", "/");
    request.set_client(asio::ip::make_address("::ffff:203.0.113.7"));
    REQUIRE(request.client() == asio::ip::make_address("203.0.113.7"));
    request.set_client(asio::ip::make_address("fe80::1%1"));
    REQUIRE(request.client() == asio::ip::make_address("fe80::1"));
    request.set_client(std::nullopt);
    REQUIRE_FALSE(request.client());
}

TEST_CASE("without a trusted proxy the user is the connected client", "[REQ-KISERVE-042][REQ-KISERVE-043]") {
    for (const ki::ClientAddress& choice : {ki::ClientAddress{}, ki::ClientAddress{ki::DirectClients{}},
                                            ki::ClientAddress{ki::TrustedProxies{{"10.0.1.0/24"}}}}) {
        TestServer server{routes(), {.client_address = choice}};
        Client client{server.endpoint};
        REQUIRE(client.request(get("/", forwarded)).body == "127.0.0.1");
        REQUIRE(client.request(get("/secure", forwarded)).status == 403);
    }
}

TEST_CASE("ki warns once of a header it does not use", "[REQ-KISERVE-044]") {
    const auto warnings = [](ki::ClientAddress choice) {
        TestServer server{routes(), {.client_address = std::move(choice)}};
        Client client{server.endpoint};
        (void)client.request(get("/"));
        REQUIRE(server.errors().empty());
        (void)client.request(get("/", forwarded));
        (void)client.request(get("/", forwarded));
        std::vector<std::string> messages;
        for (const auto& error : server.errors()) {
            messages.push_back(error.message);
        }
        return messages;
    };
    const auto unset = warnings({});
    REQUIRE(unset.size() == 1);
    REQUIRE(unset.front() ==
            "X-Forwarded-For from 127.0.0.1 is not used, because ServerOptions::client_address is not set. If it is "
            "from your proxy, set ki::TrustSender or ki::TrustedProxies. See docs/behind-a-proxy.md");
    const auto unlisted = warnings(ki::TrustedProxies{{"10.0.1.0/24"}});
    REQUIRE(unlisted.size() == 1);
    REQUIRE(unlisted.front() ==
            "X-Forwarded-For from 127.0.0.1 is not used, because that address is not in ki::TrustedProxies. If it is "
            "your proxy, add it. See docs/behind-a-proxy.md");
    REQUIRE(warnings(ki::DirectClients{}).empty());

    if (const auto text = guide(); !text.empty()) {
        for (auto message : {unset.front(), unlisted.front()}) {
            message.replace(message.find("127.0.0.1"), std::string_view{"127.0.0.1"}.size(), "10.0.1.23");
            INFO(message);
            REQUIRE(text.contains(message));
        }
    }
}

TEST_CASE("listen reports an invalid client address setting", "[REQ-KISERVE-042]") {
    asio::io_context io;
    const auto listen = [&io](ki::ClientAddress choice) {
        ki::Server server{routes(), {.client_address = std::move(choice)}};
        return server.listen(io.get_executor(), {asio::ip::address_v4::loopback(), 0});
    };
    REQUIRE(listen(ki::TrustSender{}));
    REQUIRE_FALSE(listen(ki::TrustSender{.proxies = 0}));
    REQUIRE_FALSE(listen(ki::TrustedProxies{}));
    const auto bad = listen(ki::TrustedProxies{{"10.0.1.0/24", "10.0.2.0/240"}});
    REQUIRE_FALSE(bad);
    REQUIRE(bad.error().message.contains("10.0.2.0/240"));
}

TEST_CASE("the guide's example reads the ranges from the environment", "[REQ-KISERVE-042]") {
    const auto ranges = ranges_from_env();
    if (ranges.empty()) {
        SKIP("TRUSTED_PROXIES is not set; CTest sets it");
    }
    REQUIRE(ranges == std::vector<std::string>{"10.0.1.0/24", "127.0.0.0/8"});
    TestServer server{routes(), {.client_address = ki::TrustedProxies{ranges}}};
    REQUIRE(Client{server.endpoint}.request(get("/", forwarded)).body == "203.0.113.7");
}
