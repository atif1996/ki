module ki;

import std;
import :detail.cancellable;

namespace ki::detail {
namespace {

asio::awaitable<Result> call(const Handler& handler, Request& request, Response& response) {
    // Asio's default makes every co_await after a cancellation throw; ki reports cancellation as error codes.
    co_await asio::this_coro::throw_if_cancelled(false);
    co_return co_await handler(request, response);
}

// is_cancellation is whether exception is what an await without as_tuple throws when it is cancelled.
bool is_cancellation(const std::exception_ptr& exception) {
    try {
        std::rethrow_exception(exception);
    } catch (const std::system_error& e) {
        // Not asio::error::operation_aborted: on Windows its category differs between ki's DLL and the application.
        return e.code() == std::errc::operation_canceled;
    } catch (...) {
        return false;
    }
}

}  // namespace

asio::awaitable<Ended> run_cancellable(const Handler& handler, Request& request, Response& response,
                                       asio::cancellation_signal& signal) {
    auto [exception, result] =
        co_await asio::co_spawn(co_await asio::this_coro::executor, call(handler, request, response),
                                asio::bind_cancellation_slot(signal.slot(), asio::as_tuple(asio::use_awaitable)));
    if (exception && is_cancellation(exception)) {
        co_return Ended{.result = std::unexpected(Error{.cause = asio::error::operation_aborted})};
    }
    co_return Ended{.exception = exception, .result = std::move(result)};
}

}  // namespace ki::detail
