#include <ki/detail/run_on.hpp>

#include <asio/bind_cancellation_slot.hpp>
#include <asio/cancellation_signal.hpp>
#include <asio/io_context.hpp>
#include <asio/this_coro.hpp>
#include <catch2/catch_test_macros.hpp>

#include <exception>
#include <functional>
#include <new>
#include <optional>

using ki::detail::run_on;

namespace {

// Ran is how a run_on ended.
struct Ran {
    std::exception_ptr exception{};
    std::optional<int> result{};
};

// run runs function on an executor of its own, cancelling the wait first if asked to.
Ran run(const std::function<int()>& function, bool cancel = false) {
    asio::io_context io;
    asio::io_context worker;
    asio::cancellation_signal signal;
    Ran ran;
    const auto wait = [&]() -> asio::awaitable<int> {
        co_await asio::this_coro::throw_if_cancelled(false);
        co_return co_await run_on(worker.get_executor(), function);
    };
    asio::co_spawn(io, wait, asio::bind_cancellation_slot(signal.slot(), [&](std::exception_ptr exception, int result) {
                       ran.exception = exception;
                       ran.result = result;
                   }));
    io.poll();
    if (cancel) {
        signal.emit(asio::cancellation_type::terminal);
        io.poll();
    }
    REQUIRE_FALSE(ran.result);
    worker.run();
    io.run();
    return ran;
}

}  // namespace

TEST_CASE("blocking work gives its result, even when cancelled", "[REQ-KISERVE-029]") {
    REQUIRE(run([] { return 7; }).result == 7);
    REQUIRE(run([] { return 7; }, true).result == 7);
}

TEST_CASE("what blocking work throws reaches its caller", "[REQ-KISERVE-006][REQ-KISERVE-029]") {
    const auto ran = run([]() -> int { throw std::bad_alloc{}; });
    REQUIRE(ran.exception);
    REQUIRE_THROWS_AS(std::rethrow_exception(ran.exception), std::bad_alloc);
}
