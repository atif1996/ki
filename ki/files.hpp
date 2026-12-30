#pragma once

#include <ki/export.hpp>
#include <ki/handler.hpp>

#include <asio/any_io_executor.hpp>
#include <asio/awaitable.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace ki {

// FileOptions configures send_file and serve_files.
struct FileOptions {
    // content_type replaces the type that send_file takes from the file's extension. serve_files uses it only for
    // extensions ki does not know. The default for those is application/octet-stream.
    std::string content_type{};
    // cache_control is the Cache-Control header to send. If empty, none is sent.
    std::string cache_control{};
    // allow_hidden lists the names starting with a dot that serve_files may serve, such as ".well-known". Each is a
    // single name, not a path.
    std::vector<std::filesystem::path> allow_hidden{};
};

// send_file replies with the file at path, or returns a 404 error if there is none. Like Go's http.ServeFile, it
// handles conditional and range requests. If the file changes while it is sent, the connection is closed.
//
// executor runs the blocking reads. Use a thread pool's, not the server's.
//
// path must not come from the request. Use serve_files for that.
KI_EXPORT asio::awaitable<Result> send_file(Request& req, Response& res, std::filesystem::path path,
                                            asio::any_io_executor executor, FileOptions options = {});

// serve_files returns a handler that serves the files under folder:
//
//     router.subtree("/docs/", ki::serve_files("public/docs", pool.get_executor()));
//
// The route's wildcard names the file, or the whole path if the route has none. A folder is answered with its
// index.html. Files outside folder and names starting with a dot are answered with 404, even through a link.
//
// Every other file is public. Do not serve a folder in which someone you do not trust can create hard links: a hard
// link to a file outside is sent.
//
// For a Kubernetes ConfigMap or Secret, serve "<mount>/..data".
[[nodiscard]] KI_EXPORT Handler serve_files(std::filesystem::path folder, asio::any_io_executor executor,
                                            FileOptions options = {});

}  // namespace ki
