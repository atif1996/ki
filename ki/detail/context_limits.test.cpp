module;

#include <catch2/catch_test_macros.hpp>

module ki;

import std;
import :detail.context_limits;

TEST_CASE("a request's context keeps its deadline and cancellation when moved", "[REQ-KISERVE-022]") {
    ki::Context context;
    const auto token = context.stop_token();
    const auto deadline = std::chrono::steady_clock::now();
    (void)ki::detail::ContextLimits::begin(context, deadline);
    ki::Context moved{std::move(context)};
    REQUIRE(moved.deadline() == deadline);
    moved.cancel(ki::CancelCause::client_left);
    REQUIRE(token.stop_requested());
}
