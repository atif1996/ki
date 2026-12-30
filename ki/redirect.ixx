export module ki:redirect;

import std;
import ki.asio;
import :error;
import :request;
import :response;
import :status;

export namespace ki {

// redirect replies with a redirect to url, like Go's http.Redirect. A relative url is resolved against the request
// path. It fails if url has control characters.
//
// Check a url that comes from the request, because it can lead to another site.
asio::awaitable<Result> redirect(Request& req, Response& res, std::string_view url, Status status);

}  // namespace ki
