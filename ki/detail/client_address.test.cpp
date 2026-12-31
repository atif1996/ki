// chi's tests of its client IP middleware, client_ip_test.go, ported: each case names its chi test. Those of
// ClientIPFromHeader are left out, because ki reads only X-Forwarded-For.

#include <catch2/catch_test_macros.hpp>

import std;
import ki.asio;
import ki.detail.client_address;
import ki.http;

using ki::Headers;
using ki::detail::AddressRange;
using ki::detail::ProxyTrust;
using Values = std::vector<std::string>;

namespace {

Headers forwarded(const Values& values) {
    Headers headers;
    for (const auto& value : values) {
        REQUIRE(headers.add("X-Forwarded-For", value));
    }
    return headers;
}

std::string found(const ProxyTrust& trust, std::string_view peer, const Values& values) {
    const auto client = trust.client(asio::ip::make_address(peer), forwarded(values));
    return client.address ? client.address->to_string() : "";
}

std::string by_ranges(const Values& ranges, std::string_view peer, const Values& values) {
    const auto trust = ProxyTrust::ranges(ranges);
    REQUIRE(trust);
    return found(*trust, peer, values);
}

std::string by_count(std::size_t proxies, const Values& values) {
    const auto trust = ProxyTrust::sender(proxies);
    REQUIRE(trust);
    return found(*trust, "192.0.2.1", values);
}

}  // namespace

// TestClientIPFromXFF_TrustedPrefixes
TEST_CASE("the user is the last address that is not a trusted proxy", "[REQ-KISERVE-042]") {
    const std::string near = "203.0.113.1";
    REQUIRE(by_ranges({"203.0.113.0/24"}, near, {"100.100.100.100, 203.0.113.50"}) == "100.100.100.100");
    REQUIRE(by_ranges({"203.0.113.0/24", "198.51.100.0/24"}, near, {"1.1.1.1, 203.0.113.10, 198.51.100.5"}) ==
            "1.1.1.1");
    REQUIRE(by_ranges({"203.0.113.0/24"}, near, {"203.0.113.10, 203.0.113.20"}).empty());
    REQUIRE(by_ranges({"2606:4700::/32"}, "2606:4700::1", {"2001:db8::1, 2606:4700::1"}) == "2001:db8::1");
    REQUIRE(by_ranges({"2606:4700::/32", "203.0.113.0/24"}, near, {"8.8.8.8, 2606:4700::1, 203.0.113.5"}) == "8.8.8.8");
    REQUIRE(by_ranges({"10.244.0.0/24"}, "10.244.0.1", {"10.244.1.50, 10.244.0.10"}) == "10.244.1.50");
    REQUIRE(by_ranges({"203.0.113.0/24"}, near, {"100.100.100.100, 203.0.113.0"}) == "100.100.100.100");
    REQUIRE(by_ranges({"203.0.113.0/24"}, near, {"100.100.100.100, 203.0.113.255"}) == "100.100.100.100");
    REQUIRE(by_ranges({"203.0.113.0/24"}, near, {"203.0.114.1, 203.0.113.1"}) == "203.0.114.1");
    REQUIRE(by_ranges({"203.0.113.0/24"}, near, {}).empty());
}

TEST_CASE("a list of proxies fits requests that come by different routes", "[REQ-KISERVE-042]") {
    const Values proxies{"10.0.1.0/24", "198.51.100.0/24"};
    REQUIRE(by_ranges(proxies, "10.0.1.23", {"203.0.113.7, 198.51.100.9"}) == "203.0.113.7");
    REQUIRE(by_ranges(proxies, "10.0.1.23", {"203.0.113.7"}) == "203.0.113.7");
    REQUIRE(by_ranges(proxies, "10.0.1.23", {"1.2.3.4, 203.0.113.7"}) == "203.0.113.7");
    // Why a number does not fit.
    REQUIRE(by_count(1, {"203.0.113.7, 198.51.100.9"}) == "198.51.100.9");
    REQUIRE(by_count(2, {"203.0.113.7"}).empty());
    REQUIRE(by_count(2, {"1.2.3.4, 203.0.113.7"}) == "1.2.3.4");
}

TEST_CASE("a load balancer that adds its own address counts twice", "[REQ-KISERVE-042]") {
    // Google Cloud: the user's address, then the load balancer's public one.
    REQUIRE(by_count(2, {"1.2.3.4, 203.0.113.7, 192.0.2.80"}) == "203.0.113.7");
    REQUIRE(by_count(1, {"203.0.113.7, 192.0.2.80"}) == "192.0.2.80");
    REQUIRE(by_ranges({"35.191.0.0/16", "192.0.2.80"}, "35.191.0.20", {"1.2.3.4, 203.0.113.7, 192.0.2.80"}) ==
            "203.0.113.7");
}

// TestClientIPFromXFF_PanicsOnBadPrefix, _PanicsOnNoPrefixes, TestClientIPFromXFFTrustedProxies_PanicsOnZero
TEST_CASE("a setting that cannot work is an error", "[REQ-KISERVE-042]") {
    for (const std::string text :
         {"", "not-a-range", "10.0.0.0/33", "10.0.0.0/", "10.0.0.0/-1", "10.0.0.0/8x", "10.0.0/8", "010.0.0.1",
          "10.0.0.1:80", "2001:db8::/129", "::ffff:10.0.0.0/104", " 10.0.0.1"}) {
        INFO(text);
        const auto trust = ProxyTrust::ranges(Values{"192.0.2.1", text});
        REQUIRE_FALSE(trust);
        REQUIRE(trust.error().message.contains('"' + text + '"'));
    }
    REQUIRE_FALSE(ProxyTrust::ranges({}));
    REQUIRE_FALSE(ProxyTrust::sender(0));
}

TEST_CASE("a range holds the addresses with its first bits", "[REQ-KISERVE-042]") {
    const auto holds = [](std::string_view range, std::string_view address) {
        return AddressRange::parse(range).value().contains(asio::ip::make_address(address));
    };
    REQUIRE(holds("10.0.1.7", "10.0.1.7"));
    REQUIRE_FALSE(holds("10.0.1.7", "10.0.1.6"));
    REQUIRE(holds("10.0.1.7/24", "10.0.1.200"));
    REQUIRE(holds("10.0.0.0/9", "10.127.255.255"));
    REQUIRE_FALSE(holds("10.0.0.0/9", "10.128.0.0"));
    REQUIRE(holds("0.0.0.0/0", "255.1.2.3"));
    REQUIRE_FALSE(holds("0.0.0.0/0", "::1"));
    REQUIRE_FALSE(holds("::/0", "1.2.3.4"));
    REQUIRE(holds("2001:db8::/33", "2001:db8:7fff::1"));
    REQUIRE_FALSE(holds("2001:db8::/33", "2001:db8:8000::1"));
}

// TestClientIP_TrustedPeer
TEST_CASE("the header is read only from a trusted proxy", "[REQ-KISERVE-042]") {
    const auto from = [](std::string_view peer) {
        return by_ranges({"10.0.0.0/8", "fe80::/10"}, peer, {"203.0.113.7, 10.0.0.1"});
    };
    REQUIRE(from("10.0.0.5") == "203.0.113.7");
    REQUIRE(from("198.51.100.9") == "198.51.100.9");
    REQUIRE(from("::ffff:10.0.0.5") == "203.0.113.7");
    REQUIRE(from("::ffff:198.51.100.9") == "198.51.100.9");
    REQUIRE(from("fe80::1%1") == "203.0.113.7");
    REQUIRE(from("2001:db8::9") == "2001:db8::9");
}

// TestClientIPFromXFFTrustedProxies
TEST_CASE("the user is counted from the end when the sender is trusted", "[REQ-KISERVE-042]") {
    REQUIRE(by_count(1, {"1.1.1.1, 2.2.2.2"}) == "2.2.2.2");
    REQUIRE(by_count(2, {"1.1.1.1, 2.2.2.2, 3.3.3.3"}) == "2.2.2.2");
    REQUIRE(by_count(3, {"1.1.1.1, 2.2.2.2, 3.3.3.3, 4.4.4.4"}) == "2.2.2.2");
    REQUIRE(by_count(2, {"1.1.1.1, 2.2.2.2"}) == "1.1.1.1");
    REQUIRE(by_count(3, {"1.1.1.1, 2.2.2.2"}).empty());
    REQUIRE(by_count(2, {"2.2.2.2"}).empty());
    REQUIRE(by_count(1, {}).empty());
    REQUIRE(by_count(2, {"6.6.6.6, 1.1.1.1, 2.2.2.2, 3.3.3.3"}) == "2.2.2.2");
    REQUIRE(by_count(2, {"garbage, 2.2.2.2"}).empty());
    REQUIRE(by_count(2, {"1.1.1.1", "2.2.2.2", "3.3.3.3"}) == "2.2.2.2");
    REQUIRE(by_count(2, {",,, 3.3.3.3, 1.1.1.1, 2.2.2.2"}) == "1.1.1.1");
    REQUIRE(by_count(1, {"::ffff:1.2.3.4"}) == "1.2.3.4");
    REQUIRE(by_count(1, {"2001:db8::1%eth0"}) == "2001:db8::1");
    REQUIRE(by_count(1, {"2345:0425:2CA1:0000:0000:0567:5673:23B5"}) == "2345:425:2ca1::567:5673:23b5");
    REQUIRE(by_count(1, {"100.100.100.100:80"}).empty());
}

// TestAdvisory_GHSA_3fxj_6jh8_hvhx, _9g5q_2w5x_hmxf, _rjr7_jggh_pgcp, _j6qf_3m9c_vwj3
TEST_CASE("chi's security advisories do not apply", "[REQ-KISERVE-042]") {
    REQUIRE(found({}, "99.99.99.99", {"1.2.3.4, 5.6.7.8"}) == "99.99.99.99");
    REQUIRE(by_ranges({"10.0.0.0/8"}, "10.0.0.1", {"1.2.3.4, 99.99.99.99"}) == "99.99.99.99");
    REQUIRE(by_ranges({"203.0.113.99/32"}, "203.0.113.99", {"192.0.2.2, 192.0.2.1"}) == "192.0.2.1");
    REQUIRE(by_ranges({"10.0.0.0/8"}, "10.0.0.1", {"127.0.0.1, 99.99.99.99"}) == "99.99.99.99");
    REQUIRE(by_ranges({"198.51.100.0/24"}, "127.0.0.1", {"10.0.0.7, 198.51.100.42"}) == "127.0.0.1");
    REQUIRE(by_ranges({"198.51.100.0/24"}, "127.0.0.1", {"10.0.0.7"}) == "127.0.0.1");
}

// TestXFF_MultipleHeadersMerged, TestXFF_V4MappedIPv6BypassesTrustedV4Prefix, TestXFF_IPv6ZoneIDBypassesTrustedV6Prefix
TEST_CASE("another way to write an address does not get past the trusted ranges", "[REQ-KISERVE-042]") {
    REQUIRE(by_ranges({"198.51.100.0/24"}, "198.51.100.1", {"127.0.0.1", "8.8.8.8, 198.51.100.1"}) == "8.8.8.8");
    REQUIRE(by_ranges({"10.0.0.0/8"}, "10.0.0.1", {"::ffff:10.0.0.5, 10.0.0.1"}).empty());
    REQUIRE(by_ranges({"127.0.0.0/8", "10.0.0.0/8"}, "10.0.0.1", {"::ffff:127.0.0.1, 10.0.0.1"}).empty());
    REQUIRE(by_ranges({"2606:4700::/32"}, "2606:4700::1", {"2606:4700::1%attacker, 2606:4700::5"}).empty());
}

// TestXFF_FailClosedOnUnparseable
TEST_CASE("an address that cannot be read hides those before it", "[REQ-KISERVE-042]") {
    const auto from = [](const Values& values) { return by_ranges({"10.0.0.0/8"}, "10.0.0.1", values); };
    REQUIRE(from({"1.1.1.1, garbage"}).empty());
    REQUIRE(from({"203.0.113.7, garbage, 10.0.0.1"}).empty());
    REQUIRE(from({"203.0.113.7, garbage, 10.0.0.1, 10.0.0.2"}).empty());
    REQUIRE(from({"garbage", "203.0.113.7, 10.0.0.1"}) == "203.0.113.7");
}

TEST_CASE("the scheme is believed only from a trusted proxy", "[REQ-KISERVE-043]") {
    const auto https = [](const ProxyTrust& trust, const Values& schemes) {
        Headers headers;
        for (const auto& scheme : schemes) {
            REQUIRE(headers.add("X-Forwarded-Proto", scheme));
        }
        return trust.client(asio::ip::make_address("10.0.0.1"), headers).https;
    };
    const auto sender = ProxyTrust::sender(1).value();
    REQUIRE(https(sender, {"https"}));
    REQUIRE(https(sender, {"HTTPS"}));
    REQUIRE_FALSE(https(sender, {"http"}));
    REQUIRE_FALSE(https(sender, {}));
    REQUIRE_FALSE(https(sender, {"https, http"}));
    REQUIRE_FALSE(https(sender, {"https", "http"}));
    REQUIRE(https(ProxyTrust::ranges(Values{"10.0.0.0/8"}).value(), {"https"}));
    REQUIRE_FALSE(https(ProxyTrust::ranges(Values{"10.9.0.0/16"}).value(), {"https"}));
    REQUIRE_FALSE(https({}, {"https"}));
}
