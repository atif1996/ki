#include <ki/timeout.hpp>

#include <ki/detail/cancellable.hpp>

#include <asio/steady_timer.hpp>

#include <algorithm>
#include <memory>
#include <system_error>
#include <utility>

namespace ki {
namespace {

// State outlives the middleware's coroutine, since a timer that already fired may be waiting to run.
struct State {
    asio::cancellation_signal signal{};
    bool running = true;
    bool expired = false;
};

}  // namespace

Middleware timeout(std::chrono::steady_clock::duration limit) {
    return [limit](Handler next) -> Handler {
        return [limit, next = std::move(next)](Request& req, Response& res) -> asio::awaitable<Result> {
            auto& context = req.context();
            const auto outer = context.deadline();
            const auto own = std::chrono::steady_clock::now() + limit;
            const auto deadline = outer ? std::min(*outer, own) : own;

            const auto state = std::make_shared<State>();
            asio::steady_timer timer{co_await asio::this_coro::executor, deadline};
            timer.async_wait([state, &context](std::error_code error) {
                if (!error && state->running) {
                    state->expired = true;
                    context.cancel(CancelCause::deadline_passed);
                    state->signal.emit(asio::cancellation_type::terminal);
                }
            });
            // The handler runs on its own signal, so a cancellation from outside is passed on.
            auto outside = (co_await asio::this_coro::cancellation_state).slot();
            if (outside.is_connected()) {
                outside.assign([state](asio::cancellation_type type) { state->signal.emit(type); });
            }

            context.set_deadline(deadline);
            auto ended = co_await detail::run_cancellable(next, req, res, state->signal);
            state->running = false;
            context.set_deadline(outer);
            if (outside.is_connected()) {
                outside.clear();
            }
            if (ended.exception) {
                std::rethrow_exception(ended.exception);
            }
            if (state->expired && !ended.result && !res.headers_sent()) {
                co_return std::unexpected(Error{.status = Status::service_unavailable,
                                                .message = "the request took too long",
                                                .cause = std::make_error_code(std::errc::timed_out)});
            }
            co_return std::move(ended.result);
        };
    };
}

}  // namespace ki
