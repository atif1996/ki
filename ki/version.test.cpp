#include <ki/version.hpp>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("the linked library version matches the headers", "[REQ-KIBLD-006]") {
    REQUIRE(ki::version() == KI_VERSION_STRING);
}
