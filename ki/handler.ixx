export module ki:handler;

import std;
import ki.asio;
import ki.http;
import :request;
import :response;

export namespace ki {

// Handler answers a request. It must be copyable, so hold move-only state in a std::shared_ptr.
using Handler = std::function<asio::awaitable<Result>(Request&, Response&)>;

// Middleware wraps a handler in another handler.
using Middleware = std::function<Handler(Handler)>;

}  // namespace ki
