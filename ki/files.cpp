#include <ki/files.hpp>

#include <ki/detail/byte_range.hpp>
#include <ki/detail/http_date.hpp>
#include <ki/detail/run_on.hpp>
#include <ki/detail/strings.hpp>
#include <ki/detail/tree.hpp>
#include <ki/redirect.hpp>
#include <ki/request.hpp>
#include <ki/response.hpp>
#include <ki/url.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace ki {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t part_size = std::size_t{256} << 10U;

using Type = std::pair<std::string_view, ContentType>;
constexpr std::array types{
    Type{".css", mime::css},
    Type{".csv", mime::csv},
    Type{".gif", ContentType{"image/gif"}},
    Type{".htm", mime::html},
    Type{".html", mime::html},
    Type{".ico", ContentType{"image/x-icon"}},
    Type{".jpeg", mime::jpeg},
    Type{".jpg", mime::jpeg},
    Type{".js", mime::javascript},
    Type{".json", mime::json},
    Type{".map", mime::json},
    Type{".md", ContentType{"text/markdown; charset=utf-8"}},
    Type{".mjs", mime::javascript},
    Type{".pdf", mime::pdf},
    Type{".png", mime::png},
    Type{".svg", mime::svg},
    Type{".txt", mime::text},
    Type{".wasm", ContentType{"application/wasm"}},
    Type{".webp", ContentType{"image/webp"}},
    Type{".woff2", ContentType{"font/woff2"}},
    Type{".xml", ContentType{"text/xml; charset=utf-8"}},
    Type{".zip", ContentType{"application/zip"}},
};

std::optional<ContentType> type_of(const fs::path& path) {
    // Compared as the system stores it: on Windows, path::string throws for what the code page lacks.
    const auto extension = path.extension();
    const auto same = [](fs::path::value_type a, char b) { return detail::ascii_lower(a) == b; };
    const auto found = std::ranges::find_if(
        types, [&](std::string_view known) { return std::ranges::equal(extension.native(), known, same); },
        &Type::first);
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
    // Not clock_cast: it needs the time zone database, which Windows before version 1903 does not have.
    constexpr std::chrono::seconds from_1601_to_1970{11'644'473'600};
    return std::chrono::floor<std::chrono::seconds>(
        std::chrono::sys_time<fs::file_time_type::duration>{time.time_since_epoch() - from_1601_to_1970});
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
                             const FileOptions& options, ContentType type) {
    const auto& version = file->version;
    const auto time = to_time(version.modified);
    const auto modified = detail::http_date(time);
    const auto etag = std::format("\"{:x}-{:x}\"", version.modified.time_since_epoch().count(), version.size);

    Result set{};
    auto headers = res.headers();
    const auto header = [&](std::string_view name, std::string_view value) {
        if (set) {
            set = headers.set(name, value);
        }
    };
    const auto start = [&](Status status) {
        if (set) {
            set = res.set_headers(std::move(headers));
        }
        return set ? res.write_header(status) : set;
    };
    header("ETag", etag);
    header("Last-Modified", modified);
    if (!options.cache_control.empty()) {
        header("Cache-Control", options.cache_control);
    }
    const bool reading = req.method() == "GET" || req.method() == "HEAD";
    if (reading && is_current(req, etag, time)) {
        co_return start(Status::not_modified);
    }

    const auto range = req.method() == "GET" ? range_of(req, version.size, etag, modified) : detail::ByteRange{};
    if (range.kind == detail::ByteRange::Kind::unsatisfiable) {
        header("Content-Range", std::format("bytes */{}", version.size));
        header("Content-Length", "0");
        co_return start(Status::range_not_satisfiable);
    }
    const bool partial = range.kind == detail::ByteRange::Kind::part;
    auto left = partial ? range.length : version.size;
    header("X-Content-Type-Options", "nosniff");
    header("Accept-Ranges", "bytes");
    header("Content-Length", std::to_string(left));
    if (partial) {
        header("Content-Range", std::format("bytes {}-{}/{}", range.first, range.first + left - 1, version.size));
        file->stream.seekg(static_cast<std::streamoff>(range.first));
    }
    const auto status = partial ? Status::partial_content : Status::ok;
    if (set) {
        set = res.set_headers(std::move(headers));
    }
    if (set && (req.method() == "HEAD" || left == 0)) {
        set = res.set_content_type(type);
        co_return set ? res.write_header(status) : set;
    }
    if (!set) {
        co_return set;
    }
    auto out = res.writer(status, type);
    while (left > 0) {
        const auto size = static_cast<std::size_t>(std::min<std::uint64_t>(left, part_size));
        left -= size;
        const auto read =
            co_await detail::run_on(executor, [file, size, last = left == 0] { return read_part(*file, size, last); });
        if (!read) {
            co_return std::unexpected(Error{.message = "a file changed or could not be read while it was sent",
                                            .cause = std::make_error_code(std::errc::io_error)});
        }
        if (auto written = co_await out.write(std::as_bytes(std::span{file->part})); !written) {
            co_return written;
        }
    }
    co_return Result{};
}

// relative_path turns what a route matched into a path below the folder, or nothing for a name that is not a plain
// one: "..", a separator hidden in an escape, or on Windows a drive, a stream or a name that is not UTF-8.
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
        // Not fs::path's own conversion, which throws. UTF-16 never has more units than UTF-8 has bytes.
        const auto size = static_cast<int>(name->size());
        std::wstring wide(name->size(), L'\0');
        const auto units = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name->data(), size, wide.data(), size);
        if (units <= 0) {
            return std::nullopt;
        }
        wide.resize(static_cast<std::size_t>(units));
        path /= wide;
#else
        path /= *name;
#endif
    }
    return path;
}

bool is_within(const fs::path& path, const fs::path& folder) {
    return std::ranges::mismatch(folder, path).in1 == folder.end();
}

// has_hidden is whether a name from first on starts with a dot and is not one of allowed.
bool has_hidden(fs::path::const_iterator first, fs::path::const_iterator last, std::span<const fs::path> allowed) {
    return std::any_of(first, last, [&](const fs::path& name) {
        return name.native().starts_with(fs::path::value_type{'.'}) && !std::ranges::contains(allowed, name);
    });
}

struct Found {
    File file{};
    bool is_folder = false;
};

// find opens the file at relative below folder, following links only as far as they stay inside.
Found find(const fs::path& folder, const fs::path& relative, bool names_folder, std::span<const fs::path> allowed) {
    if (has_hidden(relative.begin(), relative.end(), allowed)) {
        return {};
    }
    std::error_code error;
    const auto root = fs::canonical(folder, error);
    if (error) {
        return {};
    }
    const auto resolve = [&](const fs::path& path) -> std::optional<fs::path> {
        auto real = fs::canonical(path, error);
        if (error || !is_within(real, root)) {
            return std::nullopt;
        }
        // The real name too: on Windows, "GIT~1" can be another name for ".git".
        const auto below = std::ranges::mismatch(root, real).in2;
        return has_hidden(below, real.end(), allowed) ? std::nullopt : std::optional{std::move(real)};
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
    auto file = co_await detail::run_on(executor, [&path] { return open(path); });
    if (!file) {
        co_return std::unexpected(not_found());
    }
    const auto type =
        options.content_type.empty() ? type_of(path).value_or(mime::binary) : ContentType{options.content_type};
    co_return co_await send(req, res, std::move(file), std::move(executor), options, type);
}

Handler serve_files(std::filesystem::path folder, asio::any_io_executor executor, FileOptions options) {
    if (options.content_type.empty()) {
        options.content_type = mime::binary.view();
    }
    return [folder = std::move(folder), executor = std::move(executor), options = std::move(options)](
               Request& req, Response& res) -> asio::awaitable<Result> {
        if (req.method() != "GET" && req.method() != "HEAD") {
            auto headers = res.headers();
            (void)headers.set("Allow", "GET, HEAD");
            (void)res.set_headers(std::move(headers));
            co_return std::unexpected(Error{.status = Status::method_not_allowed});
        }
        const auto& route = req.route();
        std::string routed;
        if (route.rest_path) {
            routed = *route.rest_path;
        } else {
            routed = route.route_path.empty() ? detail::routing_path(req.raw_path()) : route.route_path;
            // strip_prefix leaves no slash when its prefix ends in one.
            if (routed.starts_with('/')) {
                routed.erase(0, 1);
            }
        }
        const bool names_folder = routed.empty() || routed.ends_with('/');
        if (names_folder && !routed.empty()) {
            routed.pop_back();
        }
        const auto relative = relative_path(routed);
        if (!relative) {
            co_return std::unexpected(not_found());
        }
        auto found = co_await detail::run_on(
            executor, [&] { return find(folder, *relative, names_folder, options.allow_hidden); });
        if (found.is_folder) {
            const auto path = req.raw_path();
            const auto name = detail::sub(path, path.rfind('/') + 1);
            // "./" keeps a name with a colon from passing for a scheme.
            std::string location = "./" + std::string{name} + "/";
            if (!req.raw_query().empty()) {
                location += "?" + std::string{req.raw_query()};
            }
            co_return co_await redirect(req, res, location, Status::temporary_redirect);
        }
        if (!found.file) {
            co_return std::unexpected(not_found());
        }
        const auto type = type_of(found.file->path).value_or(ContentType{options.content_type});
        co_return co_await send(req, res, std::move(found.file), executor, options, type);
    };
}

}  // namespace ki
