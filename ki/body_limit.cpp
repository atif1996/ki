#include <ki/body_limit.hpp>

#include <utility>

namespace ki {

Middleware body_limit(std::uint64_t bytes) {
    return [bytes](Handler next) -> Handler {
        return [bytes, next = std::move(next)](Request& req, Response& res) -> asio::awaitable<Result> {
            req.limit_body(bytes);
            co_return co_await next(req, res);
        };
    };
}

}  // namespace ki
