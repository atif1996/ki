#pragma once

#include <ki/export.hpp>
#include <ki/handler.hpp>

#include <asio/any_io_executor.hpp>
#include <asio/awaitable.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace ki {

struct FileOptions {
    // content_type is sent for a file whose extension ki does not know, or for every file sent with send_file.
    // Empty means to go by the extension, and then application/octet-stream. For a constant, write
    // std::string{ki::mime::pdf.view()}.
    std::string content_type{};
    // cache_control is sent as Cache-Control when not empty. Without it a browser decides for itself how long to use
    // its copy before asking again.
    std::string cache_control{};
    // allow_hidden names the files and folders starting with a dot that serve_files may send, for example
    // {".well-known"}. Each is one name, without a slash. An allowed folder's own hidden files must be named too.
    // send_file ignores it.
    std::vector<std::filesystem::path> allow_hidden{};
};

// send_file replies with a file, as Go's http.ServeFile does. A client that has the current version gets a 304, and
// one that asks for a single range of bytes gets that part. A file that cannot be read to its end, or that changes
// while it is sent, ends the connection, so that the client never takes what it got for the whole.
//
// Reading blocks, so it runs on executor: that of an asio::thread_pool, not the server's own.
//
// path is used as it is, so it must not come from the request; serve_files is for that.
KI_EXPORT asio::awaitable<Result> send_file(Request& req, Response& res, std::filesystem::path path,
                                            asio::any_io_executor executor, FileOptions options = {});

// serve_files returns a handler for the files under folder, for Router::subtree:
//
//     router.subtree("/docs/", ki::serve_files("public/docs", pool.get_executor()));
//
// The file is named by what the route's wildcard matched, or by the whole path for a route without one, so
// "/favicon.ico" sends that file. A folder answers with its index.html, and never with a list of its files. Nothing
// outside folder is sent, whether named with "..", escapes or a symbolic link. A name below folder that starts with a
// dot, such as ".env" or ".git", is not found unless FileOptions::allow_hidden has it, and nor is a link to one. Every
// other file is sent, so keep secrets elsewhere. These checks and opening the file are separate steps, so do not serve
// a folder in which someone you do not trust can create links.
//
// Kubernetes mounts a ConfigMap or Secret as links through a hidden folder, "..data". Serve that folder,
// "<mount>/..data", because no file is found through the mount itself.
[[nodiscard]] KI_EXPORT Handler serve_files(std::filesystem::path folder, asio::any_io_executor executor,
                                            FileOptions options = {});

}  // namespace ki
