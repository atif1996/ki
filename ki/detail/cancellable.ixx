module ki:detail.cancellable;

import std;
import ki.asio;
import :handler;

namespace ki::detail {

// Ended is how a handler ended: with its result, or with an exception.
struct Ended {
    std::exception_ptr exception{};
    Result result{};
};

// run_cancellable runs handler so that emitting on signal cancels what it awaits, without cancelling the caller.
asio::awaitable<Ended> run_cancellable(const Handler& handler, Request& request, Response& response,
                                       asio::cancellation_signal& signal);

}  // namespace ki::detail
