#include <ki/files.hpp>

#include <ki/detail/byte_range.hpp>
#include <ki/detail/http_date.hpp>
#include <ki/detail/strings.hpp>
#include <ki/detail/tree.hpp>
#include <ki/redirect.hpp>
#include <ki/request.hpp>
#include <ki/response.hpp>
#include <ki/url.hpp>

#include <asio/as_tuple.hpp>
#include <asio/co_spawn.hpp>
#include <asio/strand.hpp>
#include <asio/use_awaitable.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <system_error>
#include <utility>
#include <vector>

namespace ki {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t part_size = std::size_t{256} << 10U;

using Type = std::pair<std::string_view, std::string_view>;
constexpr std::array types{
    Type{".css", "text/css; charset=utf-8"},
    Type{".csv", "text/csv; charset=utf-8"},
    Type{".gif", "image/gif"},
    Type{".htm", "text/html; charset=utf-8"},
    Type{".html", "text/html; charset=utf-8"},
    Type{".ico", "image/x-icon"},
    Type{".jpeg", "image/jpeg"},
    Type{".jpg", "image/jpeg"},
    Type{".js", "text/javascript; charset=utf-8"},
    Type{".json", "application/json"},
    Type{".map", "application/json"},
    Type{".md", "text/markdown; charset=utf-8"},
    Type{".mjs", "text/javascript; charset=utf-8"},
    Type{".pdf", "application/pdf"},
    Type{".png", "image/png"},
    Type{".svg", "image/svg+xml"},
    Type{".txt", "text/plain; charset=utf-8"},
    Type{".wasm", "application/wasm"},
    Type{".webp", "image/webp"},
    Type{".woff2", "font/woff2"},
    Type{".xml", "text/xml; charset=utf-8"},
    Type{".zip", "application/zip"},
};

std::optional<std::string_view> type_of(const fs::path& path) {
    auto extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(),
                           [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    const auto found = std::ranges::find(types, extension, &Type::first);
    return found == types.end() ? std::nullopt : std::optional{found->second};
}

Error not_found() { return {.status = Status::not_found, .message = "404 page not found"}; }

// Version is what tells one state of a file from another.
struct Version {
    std::uint64_t size = 0;
    fs::file_time_type modified{};
    bool operator==(const Version&) const = default;
};

std::optional<Version> version_of(const fs::path& path) {
    std::error_code error;
    if (!fs::is_regular_file(path, error)) {
        return std::nullopt;
    }
    Version version{.size = fs::file_size(path, error)};
    if (!error) {
        version.modified = fs::last_write_time(path, error);
    }
    return error ? std::nullopt : std::optional{version};
}

std::chrono::sys_seconds to_time(fs::file_time_type time) {
#if defined(_MSC_VER)
    return std::chrono::floor<std::chrono::seconds>(std::chrono::clock_cast<std::chrono::system_clock>(time));
#else
    return std::chrono::floor<std::chrono::seconds>(fs::file_time_type::clock::to_sys(time));
#endif
}

struct OpenFile {
    fs::path path{};
    Version version{};
    std::ifstream stream{};
    std::vector<char> part{};
};
using File = std::shared_ptr<OpenFile>;

File open(const fs::path& path) {
    // The version is read first: a file replaced in between is then found to have changed at the end.
    const auto version = version_of(path);
    if (!version) {
        return {};
    }
    auto file = std::make_shared<OpenFile>(OpenFile{.path = path, .version = *version});
    file->stream.open(path, std::ios::binary);
    return file->stream ? file : File{};
}

// read_part fills file.part with its next size bytes, and is false if they are not there or, for the last part, if
// the file is no longer the one that was opened.
bool read_part(OpenFile& file, std::size_t size, bool last) {
    file.part.resize(size);
    file.stream.read(file.part.data(), static_cast<std::streamsize>(size));
    return file.stream.gcount() == static_cast<std::streamsize>(size) &&
           (!last || version_of(file.path) == file.version);
}

// on runs a blocking function on executor and waits for it. The strand keeps a cancellation, which Asio delivers
// through the same executor, from running at the same time on another of its threads.
template <typename F, typename T = std::invoke_result_t<F>>
asio::awaitable<std::expected<T, Error>> on(asio::any_io_executor executor, F function) {
    auto [exception, value] = co_await asio::co_spawn(
        asio::make_strand(std::move(executor)),
        [function = std::move(function)]() -> asio::awaitable<T> { co_return function(); },
        asio::as_tuple(asio::use_awaitable));
    if (exception) {
        co_return std::unexpected(Error{.message = {}, .cause = std::make_error_code(std::errc::operation_canceled)});
    }
    co_return std::move(value);
}

// matches_etag is whether an If-None-Match value names etag, comparing weakly as RFC 9110 has it.
bool matches_etag(std::string_view list, std::string_view etag) {
    if (list == "*") {
        return true;
    }
    for (auto at = list.find(etag); at != std::string_view::npos; at = list.find(etag, at + 1)) {
        const auto rest = detail::sub(list, at + etag.size());
        if (rest.empty() || rest.front() == ',' || rest.front() == ' ') {
            return true;
        }
    }
    return false;
}

bool is_current(const Request& req, std::string_view etag, std::chrono::sys_seconds modified) {
    if (const auto tags = req.headers().get("If-None-Match")) {
        return matches_etag(*tags, etag);
    }
    const auto since = req.headers().get("If-Modified-Since").and_then(detail::parse_http_date);
    return since && modified <= *since;
}

// range_of is the part of the file to send. If-Range asks for all of it when the client's part is of another version.
detail::ByteRange range_of(const Request& req, std::uint64_t size, std::string_view etag, std::string_view modified) {
    const auto range = req.headers().get("Range");
    const auto condition = req.headers().get("If-Range");
    if (!range || (condition && *condition != etag && *condition != modified)) {
        return {};
    }
    return detail::parse_range(*range, size);
}

asio::awaitable<Result> send(Request& req, Response& res, File file, asio::any_io_executor executor,
                             const FileOptions& options, std::string_view type) {
    const auto& version = file->version;
    const auto time = to_time(version.modified);
    const auto modified = detail::http_date(time);
    const auto etag = std::format("\"{:x}-{:x}\"", version.modified.time_since_epoch().count(), version.size);

    Result set{};
    const auto header = [&](std::string_view name, std::string_view value) {
        if (set) {
            set = res.set_header(name, value);
        }
    };
    header("ETag", etag);
    header("Last-Modified", modified);
    if (!options.cache_control.empty()) {
        header("Cache-Control", options.cache_control);
    }
    const bool reading = req.method() == "GET" || req.method() == "HEAD";
    if (reading && is_current(req, etag, time)) {
        if (set) {
            set = res.write_header(Status::not_modified);
        }
        co_return set;
    }

    const auto range = req.method() == "GET" ? range_of(req, version.size, etag, modified) : detail::ByteRange{};
    if (range.kind == detail::ByteRange::Kind::unsatisfiable) {
        header("Content-Range", std::format("bytes */{}", version.size));
        header("Content-Length", "0");
        if (set) {
            set = res.write_header(Status::range_not_satisfiable);
        }
        co_return set;
    }
    const bool partial = range.kind == detail::ByteRange::Kind::part;
    auto left = partial ? range.length : version.size;
    header("Content-Type", type);
    header("X-Content-Type-Options", "nosniff");
    header("Accept-Ranges", "bytes");
    header("Content-Length", std::to_string(left));
    if (partial) {
        header("Content-Range", std::format("bytes {}-{}/{}", range.first, range.first + left - 1, version.size));
        file->stream.seekg(static_cast<std::streamoff>(range.first));
        if (set) {
            set = res.write_header(Status::partial_content);
        }
    }
    if (!set || req.method() == "HEAD") {
        co_return set;
    }
    while (left > 0) {
        const auto size = static_cast<std::size_t>(std::min<std::uint64_t>(left, part_size));
        left -= size;
        const auto read =
            co_await on(executor, [file, size, last = left == 0] { return read_part(*file, size, last); });
        if (!read) {
            co_return std::unexpected(read.error());
        }
        if (!*read) {
            co_return std::unexpected(Error{.message = "a file changed or could not be read while it was sent",
                                            .cause = std::make_error_code(std::errc::io_error)});
        }
        if (auto written = co_await res.write(std::as_bytes(std::span{file->part})); !written) {
            co_return written;
        }
    }
    co_return Result{};
}

// relative_path turns what a route matched into a path below the folder, or nothing for a name that is not a plain
// one: "..", a separator hidden in an escape, or on Windows a drive or a stream.
std::optional<fs::path> relative_path(std::string_view routed) {
    fs::path path;
    while (!routed.empty()) {
        const auto slash = std::min(routed.find('/'), routed.size());
        const auto name = url::unescape(detail::sub(routed, 0, slash), url::Component::path);
        routed = detail::sub(routed, slash + 1);
        if (!name || name->empty() || *name == "." || *name == ".." ||
            name->find_first_of(std::string_view{"/\\\0", 3}) != std::string::npos) {
            return std::nullopt;
        }
#if defined(_WIN32)
        if (name->find(':') != std::string::npos) {
            return std::nullopt;
        }
#endif
        std::u8string utf8(name->size(), u8'\0');
        std::ranges::transform(*name, utf8.begin(), [](char c) { return static_cast<char8_t>(c); });
        path /= fs::path{utf8};
    }
    return path;
}

bool is_within(const fs::path& path, const fs::path& folder) {
    return std::ranges::mismatch(folder, path).in1 == folder.end();
}

struct Found {
    File file{};
    bool is_folder = false;
};

// find opens the file at relative below folder, following links only as far as they stay inside.
Found find(const fs::path& folder, const fs::path& relative, bool names_folder) {
    std::error_code error;
    const auto root = fs::canonical(folder, error);
    if (error) {
        return {};
    }
    const auto resolve = [&](const fs::path& path) -> std::optional<fs::path> {
        auto real = fs::canonical(path, error);
        return error || !is_within(real, root) ? std::nullopt : std::optional{std::move(real)};
    };
    auto path = resolve(root / relative);
    if (!path) {
        return {};
    }
    if (fs::is_directory(*path, error)) {
        const auto index = resolve(*path / "index.html");
        if (!index) {
            return {};
        }
        return names_folder ? Found{.file = open(*index)} : Found{.is_folder = true};
    }
    return names_folder ? Found{} : Found{.file = open(*path)};
}

}  // namespace

asio::awaitable<Result> send_file(Request& req, Response& res, std::filesystem::path path,
                                  asio::any_io_executor executor, FileOptions options) {
    auto file = co_await on(executor, [&path] { return open(path); });
    if (!file) {
        co_return std::unexpected(std::move(file.error()));
    }
    if (!*file) {
        co_return std::unexpected(not_found());
    }
    const auto type = options.content_type.empty() ? type_of(path).value_or("application/octet-stream")
                                                   : std::string_view{options.content_type};
    co_return co_await send(req, res, std::move(*file), std::move(executor), options, type);
}

Handler serve_files(std::filesystem::path folder, asio::any_io_executor executor, FileOptions options) {
    if (options.content_type.empty()) {
        options.content_type = "application/octet-stream";
    }
    return [folder = std::move(folder), executor = std::move(executor), options = std::move(options)](
               Request& req, Response& res) -> asio::awaitable<Result> {
        if (req.method() != "GET" && req.method() != "HEAD") {
            (void)res.set_header("Allow", "GET, HEAD");
            co_return std::unexpected(Error{.status = Status::method_not_allowed});
        }
        const auto& route = req.route();
        std::string routed = route.rest_path;
        if (!route.active) {
            routed = route.route_path.empty() ? detail::routing_path(req.raw_path()) : route.route_path;
            routed.erase(0, 1);
        }
        const bool names_folder = routed.empty() || routed.ends_with('/');
        if (names_folder && !routed.empty()) {
            routed.pop_back();
        }
        const auto relative = relative_path(routed);
        if (!relative) {
            co_return std::unexpected(not_found());
        }
        auto found = co_await on(executor, [&] { return find(folder, *relative, names_folder); });
        if (!found) {
            co_return std::unexpected(std::move(found.error()));
        }
        if (found->is_folder) {
            const auto path = req.raw_path();
            const auto name = detail::sub(path, path.rfind('/') + 1);
            // "./" keeps a name with a colon from passing for a scheme.
            std::string location = "./" + std::string{name} + "/";
            if (!req.raw_query().empty()) {
                location += "?" + std::string{req.raw_query()};
            }
            co_return co_await redirect(req, res, location, Status::temporary_redirect);
        }
        if (!found->file) {
            co_return std::unexpected(not_found());
        }
        const auto type = type_of(found->file->path).value_or(options.content_type);
        co_return co_await send(req, res, std::move(found->file), executor, options, type);
    };
}

}  // namespace ki
