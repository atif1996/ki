#pragma once

#include <ki/error.hpp>
#include <ki/request.hpp>
#include <ki/response.hpp>

#include <asio/awaitable.hpp>

#include <functional>

namespace ki {

// Handler answers a request. It must be copyable, so hold move-only state in a std::shared_ptr.
using Handler = std::function<asio::awaitable<Result>(Request&, Response&)>;

// Middleware wraps a handler in another handler.
using Middleware = std::function<Handler(Handler)>;

}  // namespace ki
