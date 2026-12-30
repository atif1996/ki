#include <catch2/catch_test_macros.hpp>

import std;
import ki;

TEST_CASE("the linked library version matches the headers") { REQUIRE(ki::version() == ki::version_string); }
