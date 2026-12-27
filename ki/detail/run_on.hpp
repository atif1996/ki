#pragma once

#include <asio/any_io_executor.hpp>
#include <asio/awaitable.hpp>
#include <asio/co_spawn.hpp>
#include <asio/strand.hpp>
#include <asio/use_awaitable.hpp>

#include <type_traits>
#include <utility>

namespace ki::detail {

// run_on runs a blocking function on executor and waits for it, even when cancelled; what the function throws reaches
// the caller. The strand keeps a cancellation, which Asio delivers through the same executor, from running at the same
// time on another of its threads.
template <typename F, typename T = std::invoke_result_t<F>>
asio::awaitable<T> run_on(asio::any_io_executor executor, F function) {
    co_return co_await asio::co_spawn(
        asio::make_strand(executor), [function = std::move(function)]() -> asio::awaitable<T> { co_return function(); },
        asio::use_awaitable);
}

}  // namespace ki::detail
