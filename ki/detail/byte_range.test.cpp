module;

#include <catch2/catch_test_macros.hpp>

module ki;

import std;
import :detail.byte_range;

using ki::detail::ByteRange;
using ki::detail::parse_range;
using Kind = ByteRange::Kind;

namespace {

bool is_part(ByteRange range, std::uint64_t first, std::uint64_t length) {
    return range.kind == Kind::part && range.first == first && range.length == length;
}

}  // namespace

TEST_CASE("a single range is read", "[REQ-KISERVE-027]") {
    REQUIRE(is_part(parse_range("bytes=0-0", 10), 0, 1));
    REQUIRE(is_part(parse_range("bytes=2-5", 10), 2, 4));
    REQUIRE(is_part(parse_range("bytes=2-", 10), 2, 8));
    REQUIRE(is_part(parse_range("bytes=2-99", 10), 2, 8));
    REQUIRE(is_part(parse_range("bytes=2-99999999999999999999999", 10), 2, 8));
    REQUIRE(is_part(parse_range("bytes=-3", 10), 7, 3));
    REQUIRE(is_part(parse_range("bytes=-99", 10), 0, 10));
}

TEST_CASE("a range with nothing in it cannot be satisfied", "[REQ-KISERVE-027]") {
    for (const auto* header : {"bytes=10-", "bytes=10-20", "bytes=99999999999999999999999-", "bytes=-0"}) {
        CAPTURE(header);
        REQUIRE(parse_range(header, 10).kind == Kind::unsatisfiable);
    }
    REQUIRE(parse_range("bytes=0-", 0).kind == Kind::unsatisfiable);
    REQUIRE(parse_range("bytes=-1", 0).kind == Kind::unsatisfiable);
}

TEST_CASE("a range that is malformed or not single asks for everything", "[REQ-KISERVE-027]") {
    for (const auto* header : {"", "bytes", "bytes=", "bytes=-", "bytes=a-b", "bytes=5-2", "bytes=1-2,4-5",
                               "bytes=1-2x", "bytes= 1-2", "bytes=+1-2", "bytes=--1", "lines=1-2", "-"}) {
        CAPTURE(header);
        REQUIRE(parse_range(header, 10).kind == Kind::whole);
    }
}
