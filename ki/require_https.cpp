module ki;

import std;

namespace ki {

Middleware require_https() {
    return [](Handler next) -> Handler {
        return [next = std::move(next)](Request& req, Response& res) -> asio::awaitable<Result> {
            if (!req.is_https()) {
                co_return std::unexpected(Error{.status = Status::forbidden, .message = "HTTPS is required"});
            }
            co_return co_await next(req, res);
        };
    };
}

}  // namespace ki
