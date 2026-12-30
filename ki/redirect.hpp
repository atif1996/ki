#pragma once

#include <ki/error.hpp>
#include <ki/export.hpp>
#include <ki/request.hpp>
#include <ki/response.hpp>
#include <ki/status.hpp>

#include <asio/awaitable.hpp>

#include <string_view>

namespace ki {

// redirect replies with a redirect to url, like Go's http.Redirect. A relative url is resolved against the request
// path. It fails if url has control characters.
//
// Check a url that comes from the request, because it can lead to another site.
KI_EXPORT asio::awaitable<Result> redirect(Request& req, Response& res, std::string_view url, Status status);

}  // namespace ki
