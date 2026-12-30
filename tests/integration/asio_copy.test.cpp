// A program must hold one copy of Asio: with two, an error ki reports would not equal the same error in the
// application.

#include <catch2/catch_test_macros.hpp>

import std;
import ki;
import ki.testing.server;

using namespace ki::testing;

// Clang 21 rejects std::future, seen through both std and ki.asio, unless another was used first.
static_assert(sizeof(std::future<int>) > 0);

TEST_CASE("an Asio error from ki equals the application's, with the same category", "[REQ-KIBLD-021]") {
    std::promise<std::error_code> seen;
    TestServer server{[&](ki::Request& req, ki::Response&) -> asio::awaitable<ki::Result> {
        const auto body = co_await req.read_all(100);
        seen.set_value(body ? std::error_code{} : body.error().cause);
        co_return ki::Result{};
    }};
    Client client{server.endpoint};
    client.send("POST / HTTP/1.1\r\nHost: test\r\nContent-Length: 10\r\n\r\nabc");
    client.close_sending();
    auto future = seen.get_future();
    REQUIRE(future.wait_for(patience) == std::future_status::ready);
    const auto error = future.get();
    REQUIRE(error == asio::error::operation_aborted);
    REQUIRE(&error.category() == &asio::error::make_error_code(asio::error::operation_aborted).category());
}
