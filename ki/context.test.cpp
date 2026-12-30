// T1.5

#include <catch2/catch_test_macros.hpp>

import std;
import ki;
import ki.test;

namespace {

struct User {
    int id = 0;
    std::string name;
};

inline constexpr ki::ContextKey<User> user_key{"test.user"};
inline constexpr ki::ContextKey<std::string> request_id_key{"test.request_id"};

}  // namespace

TEST_CASE("a stored value is read back with its type") {
    auto request = ki::test::make_request("GET", "/");
    request.set(user_key, User{.id = 42, .name = "ada"});

    auto user = request.get(user_key);
    REQUIRE(user.has_value());
    REQUIRE(user->get().id == 42);
    REQUIRE(user->get().name == "ada");
}

TEST_CASE("a missing key yields no value") {
    auto request = ki::test::make_request("GET", "/");
    REQUIRE_FALSE(request.get(user_key).has_value());
    REQUIRE(request.value_or(request_id_key, "none") == "none");

    bool called = false;
    REQUIRE_FALSE(request.with(user_key, [&](const User&) { called = true; }));
    REQUIRE_FALSE(called);
}

TEST_CASE("value_or and with read a present value") {
    auto request = ki::test::make_request("GET", "/");
    request.set(request_id_key, "abc");
    REQUIRE(request.value_or(request_id_key, "none") == "abc");

    std::string seen;
    REQUIRE(request.with(request_id_key, [&](const std::string& id) { seen = id; }));
    REQUIRE(seen == "abc");
}

TEST_CASE("setting a key again replaces its value") {
    ki::Context context;
    context.set(request_id_key, "first");
    context.set(request_id_key, "second");
    REQUIRE(context.size() == 1);
    REQUIRE(context.value_or(request_id_key, "") == "second");
    REQUIRE(context.erase(request_id_key));
    REQUIRE(context.size() == 0);
}

TEST_CASE("values do not leak between requests") {
    auto first = ki::test::make_request("GET", "/");
    auto second = ki::test::make_request("GET", "/");
    first.set(request_id_key, "only-first");
    REQUIRE_FALSE(second.get(request_id_key).has_value());
}

TEST_CASE("the same name with a different type reads as absent, never reinterpreted") {
    constexpr ki::ContextKey<std::vector<int>> as_vector{"test.request_id"};
    auto request = ki::test::make_request("GET", "/");
    request.set(request_id_key, "abc");
    REQUIRE_FALSE(request.get(as_vector).has_value());
    REQUIRE(request.get(request_id_key).has_value());
}

TEST_CASE("a context has no deadline and is not cancelled at first", "[REQ-KISERVE-022]") {
    const ki::Context context;
    REQUIRE_FALSE(context.deadline());
    REQUIRE_FALSE(context.cause());
    REQUIRE_FALSE(context.stop_token().stop_requested());
}

TEST_CASE("cancelling stops tokens taken before and after, for the first cause given", "[REQ-KISERVE-022]") {
    ki::Context context;
    const auto before = context.stop_token();
    context.cancel(ki::CancelCause::client_left);
    context.cancel(ki::CancelCause::server_stopping);
    REQUIRE(before.stop_requested());
    REQUIRE(context.stop_token().stop_requested());
    REQUIRE(context.cause() == ki::CancelCause::client_left);

    ki::Context other;
    other.cancel(ki::CancelCause::deadline_passed);
    REQUIRE(other.stop_token().stop_requested());
}

TEST_CASE("a request's context keeps its deadline and cancellation when moved", "[REQ-KISERVE-022]") {
    auto request = ki::test::make_request("GET", "/");
    const auto token = request.context().stop_token();
    bool ran = false;
    const ki::Handler handler =
        ki::timeout(std::chrono::hours{1})([&](ki::Request& req, ki::Response&) -> asio::awaitable<ki::Result> {
            const auto deadline = req.context().deadline();
            REQUIRE(deadline.has_value());
            ki::Context moved{std::move(req.context())};
            REQUIRE(moved.deadline() == deadline);
            moved.cancel(ki::CancelCause::client_left);
            REQUIRE(token.stop_requested());
            req.context() = std::move(moved);
            ran = true;
            co_return ki::Result{};
        });
    (void)ki::test::Recorder::run(handler, request);
    REQUIRE(ran);
}
