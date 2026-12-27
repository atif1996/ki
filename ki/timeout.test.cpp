// Plan T3.5.

#include <ki/router.hpp>
#include <ki/test/recorder.hpp>
#include <ki/timeout.hpp>

#include <asio/as_tuple.hpp>
#include <asio/error.hpp>
#include <asio/steady_timer.hpp>
#include <asio/this_coro.hpp>
#include <asio/use_awaitable.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <stdexcept>
#include <system_error>

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Task = asio::awaitable<ki::Result>;

asio::awaitable<std::error_code> pause(Clock::duration time) {
    asio::steady_timer timer{co_await asio::this_coro::executor, time};
    const auto [error] = co_await timer.async_wait(asio::as_tuple(asio::use_awaitable));
    co_return error;
}

ki::test::Recorded run(const ki::Handler& handler) {
    auto request = ki::test::make_request("GET", "/");
    return ki::test::Recorder::run(handler, request);
}

}  // namespace

TEST_CASE("a handler over its time is cancelled and answered 503", "[REQ-KISERVE-023]") {
    std::error_code seen;
    std::optional<ki::CancelCause> cause;
    bool stopped = false;
    const auto begin = Clock::now();
    const auto out = run(ki::timeout(50ms)([&](ki::Request& req, ki::Response&) -> Task {
        const auto token = req.context().stop_token();
        seen = co_await pause(1h);
        cause = req.context().cause();
        stopped = token.stop_requested();
        co_return std::unexpected(ki::Error{.cause = seen});
    }));
    REQUIRE(Clock::now() - begin < 10s);
    REQUIRE(seen == asio::error::operation_aborted);
    REQUIRE(cause == ki::CancelCause::deadline_passed);
    REQUIRE(stopped);
    REQUIRE_FALSE(out.result);
    REQUIRE(out.result.error().status == ki::Status::service_unavailable);
}

TEST_CASE("a handler that lets its cancellation escape as an exception is answered 503",
          "[REQ-KISERVE-022][REQ-KISERVE-023]") {
    const auto out = run(ki::timeout(10ms)([](ki::Request&, ki::Response&) -> Task {
        asio::steady_timer timer{co_await asio::this_coro::executor, 1h};
        co_await timer.async_wait(asio::use_awaitable);
        co_return ki::Result{};
    }));
    REQUIRE_FALSE(out.exception);
    REQUIRE_FALSE(out.result);
    REQUIRE(out.result.error().status == ki::Status::service_unavailable);
}

TEST_CASE("a handler under its time is unaffected", "[REQ-KISERVE-023]") {
    const auto out = run(ki::timeout(1h)([](ki::Request& req, ki::Response& res) -> Task {
        REQUIRE(req.context().deadline() > Clock::now() + 59min);
        co_await pause(1ms);
        REQUIRE_FALSE(req.context().cause());
        co_return co_await res.text("done");
    }));
    REQUIRE(out.result);
    REQUIRE(out.body == "done");
}

TEST_CASE("a result reached in spite of the timeout stands", "[REQ-KISERVE-023]") {
    const auto out = run(ki::timeout(10ms)([](ki::Request&, ki::Response& res) -> Task {
        co_await pause(1h);
        co_return co_await res.text("partial");
    }));
    REQUIRE(out.result);
    REQUIRE(out.body == "partial");
}

TEST_CASE("a handler that times out before it writes is answered 503", "[REQ-KISERVE-023]") {
    const auto out = run(ki::timeout(10ms)([](ki::Request&, ki::Response& res) -> Task {
        auto writer = res.writer(ki::Status::ok, ki::mime::csv);
        co_await pause(1h);
        co_return ki::Result{};
    }));
    REQUIRE_FALSE(out.result);
    REQUIRE(out.result.error().status == ki::Status::service_unavailable);
}

TEST_CASE("a handler that hides its timeout and sends nothing is answered 503", "[REQ-KISERVE-023]") {
    const auto out = run(ki::timeout(10ms)([](ki::Request&, ki::Response&) -> Task {
        co_await pause(1h);
        co_return ki::Result{};
    }));
    REQUIRE_FALSE(out.result);
    REQUIRE(out.result.error().status == ki::Status::service_unavailable);
}

TEST_CASE("the longest possible timeout never passes", "[REQ-KISERVE-023]") {
    const auto out = run(ki::timeout(Clock::duration::max())([](ki::Request& req, ki::Response& res) -> Task {
        co_await pause(20ms);
        REQUIRE_FALSE(req.context().cause());
        co_return co_await res.text("done");
    }));
    REQUIRE(out.result);
    REQUIRE(out.body == "done");
}

TEST_CASE("a nested timeout only brings the deadline forward", "[REQ-KISERVE-023]") {
    std::optional<Clock::time_point> outer;
    std::optional<Clock::time_point> inner;
    std::optional<Clock::time_point> after;
    const ki::Handler innermost = [&](ki::Request& req, ki::Response&) -> Task {
        inner = req.context().deadline();
        co_return ki::Result{};
    };
    const auto around = [&](const ki::Handler& next) -> ki::Handler {
        return [&, next](ki::Request& req, ki::Response& res) -> Task {
            outer = req.context().deadline();
            auto result = co_await next(req, res);
            after = req.context().deadline();
            co_return result;
        };
    };
    (void)run(ki::timeout(1h)(around(ki::timeout(2h)(innermost))));
    REQUIRE(inner == outer);
    (void)run(ki::timeout(2h)(around(ki::timeout(1h)(innermost))));
    REQUIRE(inner < outer);
    REQUIRE(after == outer);
}

TEST_CASE("a timeout cancels only what it is around", "[REQ-KISERVE-022][REQ-KISERVE-023]") {
    const auto limited = ki::timeout(10ms)([](ki::Request& req, ki::Response&) -> Task {
        const auto token = req.context().stop_token();
        const auto error = co_await pause(1h);
        REQUIRE(token.stop_requested());
        co_return std::unexpected(ki::Error{.cause = error});
    });
    const auto out = run([&](ki::Request& req, ki::Response& res) -> Task {
        auto& context = req.context();
        const auto token = context.stop_token();
        const auto first = co_await limited(req, res);
        REQUIRE(first.error().status == ki::Status::service_unavailable);
        REQUIRE_FALSE(context.cause());
        REQUIRE_FALSE(token.stop_requested());
        context.cancel(ki::CancelCause::client_left);
        REQUIRE(context.cause() == ki::CancelCause::client_left);
        REQUIRE(token.stop_requested());
        co_return co_await res.text("fallback");
    });
    REQUIRE(out.result);
    REQUIRE(out.body == "fallback");
}

TEST_CASE("a cancelled request cancels the timeouts in it", "[REQ-KISERVE-022][REQ-KISERVE-023]") {
    const auto out = run([](ki::Request& req, ki::Response& res) -> Task {
        std::stop_token outside = req.context().stop_token();
        const ki::Handler inner = ki::timeout(1h)(ki::timeout(1h)([&](ki::Request& request, ki::Response&) -> Task {
            const auto inside = request.context().stop_token();
            request.context().cancel(ki::CancelCause::server_stopping);
            REQUIRE(inside.stop_requested());
            REQUIRE(outside.stop_requested());
            REQUIRE(request.context().cause() == ki::CancelCause::server_stopping);
            co_return ki::Result{};
        }));
        (void)co_await inner(req, res);
        REQUIRE(req.context().cause() == ki::CancelCause::server_stopping);
        // One that starts afterwards is cancelled from the start.
        const ki::Handler late = ki::timeout(1h)([](ki::Request& request, ki::Response&) -> Task {
            REQUIRE(request.context().cause() == ki::CancelCause::server_stopping);
            REQUIRE(request.context().stop_token().stop_requested());
            co_return ki::Result{};
        });
        co_return co_await late(req, res);
    });
    REQUIRE(out.result);
    REQUIRE_FALSE(out.exception);
}

TEST_CASE("a cancellation from outside passes through a timeout", "[REQ-KISERVE-023]") {
    std::error_code seen;
    auto request = ki::test::make_request("GET", "/");
    (void)ki::test::Recorder::run(ki::timeout(1h)([&](ki::Request&, ki::Response&) -> Task {
                                      seen = co_await pause(1h);
                                      co_return ki::Result{};
                                  }),
                                  request, 20ms);
    REQUIRE(seen == asio::error::operation_aborted);
    REQUIRE_FALSE(request.context().cause());
}

TEST_CASE("a cancellation from before a timeout reaches its handler", "[REQ-KISERVE-023]") {
    std::error_code seen;
    const auto timed = ki::timeout(1h)([&](ki::Request&, ki::Response&) -> Task {
        seen = co_await pause(2s);
        co_return ki::Result{};
    });
    auto request = ki::test::make_request("GET", "/");
    (void)ki::test::Recorder::run(
        [&](ki::Request& req, ki::Response& res) -> Task {
            (void)co_await pause(1h);
            co_return co_await timed(req, res);
        },
        request, 20ms);
    REQUIRE(seen == asio::error::operation_aborted);
}

TEST_CASE("an exception passes through a timeout", "[REQ-KISERVE-023]") {
    const auto out = run(ki::timeout(1h)([](ki::Request&, ki::Response&) -> Task {
        throw std::runtime_error("oops");
        co_return ki::Result{};
    }));
    REQUIRE(out.exception);
}

TEST_CASE("a timeout applies to the routes it is used on", "[REQ-KISERVE-023]") {
    ki::Router router;
    const auto has_deadline = [](ki::Request& req, ki::Response& res) -> Task {
        co_return co_await res.text(req.context().deadline() ? "yes" : "no");
    };
    router.get("/free", has_deadline);
    router.with({ki::timeout(1h)}).get("/timed", has_deadline);
    auto timed = ki::test::make_request("GET", "/timed");
    auto free = ki::test::make_request("GET", "/free");
    REQUIRE(ki::test::Recorder::run(router, timed).body == "yes");
    REQUIRE(ki::test::Recorder::run(router, free).body == "no");
}
