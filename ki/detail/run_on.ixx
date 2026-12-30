export module ki.detail.run_on;

import std;
import ki.asio;

export namespace ki::detail {

// run_on runs a blocking function on executor and waits for it, even when cancelled. What the function throws reaches
// the caller.
template <typename F, typename T = std::invoke_result_t<F>>
asio::awaitable<T> run_on(asio::any_io_executor executor, F function) {
    // On a strand, so that a cancellation does not run at the same time on another of the executor's threads.
    co_return co_await asio::co_spawn(
        asio::make_strand(executor), [function = std::move(function)]() -> asio::awaitable<T> { co_return function(); },
        asio::use_awaitable);
}

}  // namespace ki::detail
