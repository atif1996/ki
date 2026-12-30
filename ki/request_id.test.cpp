#include <catch2/catch_test_macros.hpp>

import std;
import ki;
import ki.test;

namespace {

using Task = asio::awaitable<ki::Result>;

Task show_id(ki::Request& req, ki::Response& res) { co_return co_await res.text(req.id()); }

std::string id_for(const ki::Handler& handler, ki::Headers headers = {}) {
    auto request = ki::test::make_request("GET", "/", std::move(headers));
    return ki::test::Recorder::run(handler, request).body;
}

}  // namespace

TEST_CASE("a request without the middleware has no ID", "[REQ-KISERVE-040]") { REQUIRE(id_for(show_id).empty()); }

TEST_CASE("a usable X-Request-Id is the request's ID", "[REQ-KISERVE-040]") {
    const auto handler = ki::request_id()(show_id);
    for (const auto& id : {std::string{"a"}, std::string{"Root=1-67891233:ab_c.d/e+f@g"}, std::string(128, 'x')}) {
        REQUIRE(id_for(handler, {{"x-request-id", id}}) == id);
    }
}

TEST_CASE("an X-Request-Id that is not usable is replaced", "[REQ-KISERVE-040]") {
    const auto handler = ki::request_id()(show_id);
    for (const auto& id : {std::string{}, std::string{"a b"}, std::string{"a\"b"}, std::string{"a\tb"},
                           std::string{"caf\xc3\xa9"}, std::string(129, 'x')}) {
        const auto made = id_for(handler, {{"X-Request-Id", id}});
        REQUIRE_FALSE(made.empty());
        REQUIRE(made != id);
    }
    const auto made = id_for(handler, {{"X-Request-Id", "one"}, {"X-Request-Id", "two"}});
    REQUIRE_FALSE(made.empty());
    REQUIRE(made != "one");
    REQUIRE(made != "two");
}

TEST_CASE("IDs that ki makes are unique", "[REQ-KISERVE-040]") {
    const auto one = ki::request_id()(show_id);
    const auto other = ki::request_id()(show_id);
    std::set<std::string> ids;
    for (int n = 0; n < 1000; ++n) {
        ids.insert(id_for(one));
        ids.insert(id_for(other));
    }
    REQUIRE(ids.size() == 2000);
}

TEST_CASE("a request keeps the ID it already has", "[REQ-KISERVE-040]") {
    const auto handler = ki::request_id()(show_id);
    auto request = ki::test::make_request("GET", "/", {{"X-Request-Id", "sent"}});
    request.set_id("mine");
    REQUIRE(ki::test::Recorder::run(handler, request).body == "mine");
}
