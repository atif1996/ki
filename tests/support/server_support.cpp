module ki.testing.server;

import std;
import ki;

namespace ki::testing {

asio::awaitable<std::error_code> pause(std::chrono::steady_clock::duration time) {
    asio::steady_timer timer{co_await asio::this_coro::executor, time};
    const auto [error] = co_await timer.async_wait(asio::as_tuple(asio::use_awaitable));
    co_return error;
}

}  // namespace ki::testing
