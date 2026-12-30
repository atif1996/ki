module;

#include <catch2/catch_test_macros.hpp>

module ki;

import std;
import :detail.http_date;

using namespace std::chrono_literals;
using ki::detail::http_date;
using ki::detail::parse_http_date;

TEST_CASE("HTTP dates are written and read", "[REQ-KISERVE-026]") {
    constexpr std::chrono::sys_seconds example{784111777s};
    REQUIRE(http_date(example) == "Sun, 06 Nov 1994 08:49:37 GMT");
    REQUIRE(parse_http_date("Sun, 06 Nov 1994 08:49:37 GMT") == example);
    REQUIRE(http_date(std::chrono::sys_seconds{0s}) == "Thu, 01 Jan 1970 00:00:00 GMT");
    REQUIRE(parse_http_date("Thu, 29 Feb 2024 23:59:59 GMT"));
    REQUIRE(parse_http_date("Sat, 31 Dec 2016 23:59:60 GMT") == parse_http_date("Sun, 01 Jan 2017 00:00:00 GMT"));
}

TEST_CASE("other dates are not read", "[REQ-KISERVE-026]") {
    for (const auto* text :
         {"", "Sunday, 06-Nov-94 08:49:37 GMT", "Sun Nov  6 08:49:37 1994", "Mon, 06 Nov 1994 08:49:37 GMT",
          "Sun, 31 Feb 1994 08:49:37 GMT", "Sun, 06 Nov 1994 25:49:37 GMT", "Sun, 06 Nov 1994 08:49:37 PST",
          "Sun, -6 Nov 1994 08:49:37 GMT", "Sun, 06 Nov 1994 08-49-37 GMT", "Sun, 06 Nov 1994 08:49-60 GMT",
          "Mon, 06 Nov 1994 08:49:60 GMT"}) {
        CAPTURE(text);
        REQUIRE_FALSE(parse_http_date(text));
    }
}
