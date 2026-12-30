#include <ki/files.hpp>
#include <ki/router.hpp>
#include <ki/strip_prefix.hpp>
#include <ki/test/recorder.hpp>

#include "../tests/support/temporary_folder.hpp"

#include <asio/system_executor.hpp>
#include <asio/thread_pool.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <stop_token>
#include <string>
#include <thread>

namespace {

namespace fs = std::filesystem;
using ki::Status;
using ki::testing::TemporaryFolder;

// Site is a served folder, with a secret next to it.
struct Site {
    TemporaryFolder folder;
    asio::thread_pool pool{1};
    ki::Router router;

    Site() {
        folder.write("secret.txt", "secret");
        folder.write("site-private/secret.txt", "secret");
        folder.write("site/index.html", "<h1>home</h1>");
        folder.write("site/notes.TXT", "0123456789");
        folder.write("site/data.unknown", "data");
        folder.write("site/with space.txt", "spaced");
        folder.write("site/docs/index.html", "docs");
        folder.write("site/empty/keep.txt", "");
        router.subtree("/files/", ki::serve_files(folder.path / "site", pool.get_executor()));
    }

    ki::test::Recorded get(std::string target, ki::Headers headers = {}, std::string method = "GET") {
        auto request = ki::test::make_request(std::move(method), std::move(target), std::move(headers));
        return ki::test::Recorder::run(router, request);
    }
    Status status(std::string target) {
        const auto out = get(std::move(target));
        return out.result ? out.status : out.result.error().status;
    }
};

ki::Headers headers(std::string_view name, std::string_view value) {
    ki::Headers out;
    REQUIRE(out.add(name, value));
    return out;
}

std::string value(const ki::test::Recorded& out, std::string_view name) {
    return std::string{out.headers.get(name).value_or("")};
}

}  // namespace

TEST_CASE("a folder's files are sent with their type and length", "[REQ-KISERVE-024][REQ-KISERVE-025]") {
    Site site;
    const auto out = site.get("/files/notes.TXT");
    REQUIRE(out.status == Status::ok);
    REQUIRE(out.body == "0123456789");
    REQUIRE(value(out, "Content-Length") == "10");
    REQUIRE(value(out, "Content-Type") == "text/plain; charset=utf-8");
    REQUIRE(value(out, "X-Content-Type-Options") == "nosniff");
    REQUIRE(value(site.get("/files/data.unknown"), "Content-Type") == "application/octet-stream");
    REQUIRE(site.get("/files/with%20space.txt").body == "spaced");
    REQUIRE(site.get("/files/docs/%69ndex.html").body == "docs");
    const auto head = site.get("/files/notes.TXT", {}, "HEAD");
    REQUIRE(value(head, "Content-Length") == "10");
    REQUIRE(head.body.empty());
    REQUIRE(site.get("/files/empty/keep.txt").body.empty());
}

TEST_CASE("a folder answers with its index and never a listing", "[REQ-KISERVE-025]") {
    Site site;
    REQUIRE(site.get("/files/").body == "<h1>home</h1>");
    REQUIRE(site.get("/files/docs/").body == "docs");
    const auto out = site.get("/files/docs?a=b");
    REQUIRE(out.status == Status::temporary_redirect);
    REQUIRE(value(out, "Location") == "/files/docs/?a=b");
    REQUIRE(site.status("/files/empty/") == Status::not_found);
    REQUIRE(site.status("/files/empty") == Status::not_found);
    REQUIRE(site.status("/files/notes.TXT/") == Status::not_found);
}

TEST_CASE("nothing outside the folder is sent", "[REQ-KISERVE-025]") {
    Site site;
    for (const auto* target : {"/files/../secret.txt",
                               "/files/%2e%2e/secret.txt",
                               "/files/..%2fsecret.txt",
                               "/files/%2e%2e%2fsecret.txt",
                               "/files/..\\secret.txt",
                               "/files/..%5csecret.txt",
                               "/files/docs/../../secret.txt",
                               "/files/docs/..%2f..%2fsecret.txt",
                               "/files/../site-private/secret.txt",
                               "/files//etc/passwd",
                               "/files/%2fetc/passwd",
                               "/files/%2fetc%2fpasswd",
                               "/files/./notes.TXT",
                               "/files/notes.TXT%00.html",
                               "/files/%252e%252e/secret.txt",
                               "/files/C:/secret.txt",
                               "/files/C:%5csecret.txt",
                               "/files/...//secret.txt",
                               "/files/missing.txt",
                               "/files/docs//index.html"}) {
        CAPTURE(target);
        const auto out = site.get(target);
        REQUIRE_FALSE(out.result);
        REQUIRE(out.result.error().status == Status::not_found);
        REQUIRE(out.body.empty());
    }
}

TEST_CASE("a name that is not UTF-8 is not found", "[REQ-KISERVE-025]") {
    Site site;
    for (const auto* target : {"/files/%FF", "/files/%C3", "/files/docs/%80.html", "/files/%ED%A0%80"}) {
        CAPTURE(target);
        const auto out = site.get(target);
        REQUIRE_FALSE(out.exception);
        REQUIRE_FALSE(out.result);
        REQUIRE(out.result.error().status == Status::not_found);
    }
}

TEST_CASE("a file with any name and extension is sent", "[REQ-KISERVE-024][REQ-KISERVE-025]") {
    Site site;
    const fs::path name{u8"r\u00e9sum\u00e9.\u65e5\u672c"};
    site.folder.write("site" / name, "text");
    const auto served = site.get("/files/r%C3%A9sum%C3%A9.%E6%97%A5%E6%9C%AC");
    REQUIRE(served.body == "text");
    REQUIRE(value(served, "Content-Type") == "application/octet-stream");

    auto request = ki::test::make_request("GET", "/");
    const auto sent = ki::test::Recorder::run(
        [&](ki::Request& req, ki::Response& res) {
            return ki::send_file(req, res, site.folder.path / "site" / name, site.pool.get_executor());
        },
        request);
    REQUIRE(sent.body == "text");
}

TEST_CASE("links are followed only inside the folder", "[REQ-KISERVE-025]") {
    Site site;
    const auto root = site.folder.path / "site";
    std::error_code error;
    fs::create_symlink(site.folder.path / "secret.txt", root / "out.txt", error);
    if (error) {
        SKIP("this system does not let the test create links");
    }
    fs::create_directory_symlink(site.folder.path, root / "up");
    fs::create_directory_symlink(site.folder.path / "site-private", root / "near");
    fs::create_symlink("notes.TXT", root / "in.txt");
    fs::create_symlink("loop", root / "loop");
    for (const auto* target :
         {"/files/out.txt", "/files/up/secret.txt", "/files/up/", "/files/near/secret.txt", "/files/loop"}) {
        CAPTURE(target);
        REQUIRE(site.status(target) == Status::not_found);
    }
    REQUIRE(site.get("/files/in.txt").body == "0123456789");
    REQUIRE(site.get("/files/up/site/notes.TXT").body == "0123456789");

    // The served folder may itself be a link.
    fs::create_directory_symlink(root, site.folder.path / "alias");
    const auto handler = ki::serve_files(site.folder.path / "alias", site.pool.get_executor());
    auto request = ki::test::make_request("GET", "/notes.TXT");
    REQUIRE(ki::test::Recorder::run(handler, request).body == "0123456789");
}

TEST_CASE("a link that appears during a request does not lead outside the folder", "[REQ-KISERVE-025]") {
    Site site;
    const auto root = site.folder.path / "site";
    std::error_code error;
    fs::create_symlink(site.folder.path / "secret.txt", root / "probe", error);
    if (error) {
        SKIP("this system does not let the test create links");
    }
    const std::jthread attacker{[&](const std::stop_token& stop) {
        std::error_code ignored;
        while (!stop.stop_requested()) {
            site.folder.write("site/file", "public");
            fs::rename(root / "file", root / "name.txt", ignored);
            fs::create_symlink(site.folder.path / "secret.txt", root / "link", ignored);
            fs::rename(root / "link", root / "name.txt", ignored);
        }
    }};
    int served = 0;
    int leaks = 0;
    for (int i = 0; i < 5000; ++i) {
        const auto body = site.get("/files/name.txt").body;
        served += body == "public" ? 1 : 0;
        leaks += body == "secret" ? 1 : 0;
    }
    REQUIRE(leaks == 0);
    REQUIRE(served > 0);
}

TEST_CASE("hidden files are not sent unless allowed", "[REQ-KISERVE-038]") {
    Site site;
    for (const auto* name : {".env", ".git/config", ".git/index.html", "docs/.draft.html", "docs/.old/page.html",
                             ".well-known/security.txt", ".well-known/.env", "..data", "a.b/c.d"}) {
        site.folder.write(fs::path{"site"} / name, name);
    }
    for (const auto* target : {"/files/.env", "/files/%2eenv", "/files/.git/config", "/files/.git/", "/files/.git",
                               "/files/docs/.draft.html", "/files/docs/.old/page.html", "/files/..data",
                               "/files/.well-known/security.txt", "/files/.missing"}) {
        CAPTURE(target);
        const auto out = site.get(target);
        REQUIRE_FALSE(out.result);
        REQUIRE(out.result.error().status == Status::not_found);
        REQUIRE(out.body.empty());
    }
    REQUIRE(site.get("/files/a.b/c.d").body == "a.b/c.d");

    site.router.subtree("/some/", ki::serve_files(site.folder.path / "site", site.pool.get_executor(),
                                                  {.allow_hidden = {".well-known", ".draft.html"}}));
    REQUIRE(site.get("/some/.well-known/security.txt").body == ".well-known/security.txt");
    REQUIRE(site.get("/some/docs/.draft.html").body == "docs/.draft.html");
    REQUIRE(site.status("/some/.well-known/.env") == Status::not_found);
    REQUIRE(site.status("/some/.env") == Status::not_found);
    REQUIRE(site.status("/some/.git/config") == Status::not_found);

    // Only names below the served folder count.
    const auto handler = ki::serve_files(site.folder.path / "site/.git", site.pool.get_executor());
    auto request = ki::test::make_request("GET", "/config");
    REQUIRE(ki::test::Recorder::run(handler, request).body == ".git/config");
}

TEST_CASE("a link does not send a hidden file", "[REQ-KISERVE-038]") {
    Site site;
    const auto root = site.folder.path / "site";
    site.folder.write("site/.env", "secret");
    site.folder.write("site/.git/config", "secret");
    std::error_code error;
    fs::create_symlink(".env", root / "env.txt", error);
    if (error) {
        SKIP("this system does not let the test create links");
    }
    fs::create_directory_symlink(".git", root / "git");
    fs::create_symlink("notes.TXT", root / ".notes");
    REQUIRE(site.status("/files/env.txt") == Status::not_found);
    REQUIRE(site.status("/files/git/config") == Status::not_found);
    REQUIRE(site.status("/files/.notes") == Status::not_found);
    site.router.subtree("/some/",
                        ki::serve_files(root, site.pool.get_executor(), {.allow_hidden = {".env", ".notes"}}));
    REQUIRE(site.get("/some/env.txt").body == "secret");
    REQUIRE(site.get("/some/.notes").body == "0123456789");
}

TEST_CASE("a Kubernetes volume is served from its ..data folder", "[REQ-KISERVE-038]") {
    Site site;
    const auto mount = site.folder.path / "mount";
    site.folder.write("mount/..2026_01/app.js", "old");
    site.folder.write("mount/..2026_02/app.js", "new");
    std::error_code error;
    fs::create_directory_symlink("..2026_01", mount / "..data", error);
    if (error) {
        SKIP("this system does not let the test create links");
    }
    fs::create_symlink("..data/app.js", mount / "app.js");
    site.router.subtree("/mount/", ki::serve_files(mount, site.pool.get_executor()));
    site.router.subtree("/data/", ki::serve_files(mount / "..data", site.pool.get_executor()));
    REQUIRE(site.status("/mount/app.js") == Status::not_found);
    REQUIRE(site.get("/data/app.js").body == "old");
    // An update points ..data at a new folder.
    fs::remove(mount / "..data");
    fs::create_directory_symlink("..2026_02", mount / "..data");
    REQUIRE(site.get("/data/app.js").body == "new");
}

TEST_CASE("only GET and HEAD reach files", "[REQ-KISERVE-025]") {
    Site site;
    const auto out = site.get("/files/notes.TXT", {}, "DELETE");
    REQUIRE_FALSE(out.result);
    REQUIRE(out.result.error().status == Status::method_not_allowed);
    REQUIRE(fs::exists(site.folder.path / "site/notes.TXT"));
}

TEST_CASE("files can be served behind a prefix, a mount or nothing", "[REQ-KISERVE-025]") {
    const Site site;
    const auto files = ki::serve_files(site.folder.path / "site", asio::any_io_executor{asio::system_executor{}});
    const auto fetch = [](const ki::Handler& handler, std::string target) {
        auto request = ki::test::make_request("GET", std::move(target));
        return ki::test::Recorder::run(handler, request).body;
    };
    REQUIRE(fetch(files, "/docs/index.html") == "docs");
    REQUIRE(fetch(files, "/") == "<h1>home</h1>");
    REQUIRE(fetch(ki::strip_prefix("/a/b", files), "/a/b/docs/index.html") == "docs");
    REQUIRE(fetch(ki::strip_prefix("/a/b", files), "/a/b") == "<h1>home</h1>");
    REQUIRE(fetch(ki::strip_prefix("/a/b/", files), "/a/b/docs/index.html") == "docs");
    REQUIRE(fetch(ki::strip_prefix("/a/b/", files), "/a/b/") == "<h1>home</h1>");
    ki::Router router;
    router.subtree("/a/", ki::strip_prefix("/a/b", files));
    router.mount("/mounted", files);
    REQUIRE(router.errors().empty());
    REQUIRE(fetch(router, "/a/b/docs/index.html") == "docs");
    REQUIRE(fetch(router, "/mounted/docs/index.html") == "docs");
    ki::Router outer;
    outer.mount("/outer", router);
    REQUIRE(fetch(outer, "/outer/mounted/docs/index.html") == "docs");
}

TEST_CASE("a file is named by the route's catch-all, or by the whole path", "[REQ-KISERVE-025]") {
    Site site;
    const auto files = ki::serve_files(site.folder.path / "site", site.pool.get_executor());
    site.router.get("/named/{path...}", files);
    site.router.get("/notes.TXT", files);
    site.router.get("/docs/{file}", files);
    site.router.get("/one/{file}", files);
    site.router.get("/pattern/{file:.*}", files);
    site.router.mount("/mounted", files);
    ki::Router sub;
    sub.get("/notes.TXT", files);
    site.router.mount("/sub", sub);
    site.router.not_found(files);
    REQUIRE(site.router.errors().empty());

    REQUIRE(site.get("/named/notes.TXT").body == "0123456789");
    REQUIRE(site.get("/named/docs/index.html").body == "docs");
    REQUIRE(site.get("/named/with%20space.txt").body == "spaced");
    REQUIRE(site.get("/named/").body == "<h1>home</h1>");
    REQUIRE(site.status("/named/none.txt") == Status::not_found);
    REQUIRE(site.status("/named/..%2Fsecret.txt") == Status::not_found);

    REQUIRE(site.get("/notes.TXT").body == "0123456789");
    REQUIRE(site.get("/docs/index.html").body == "docs");
    REQUIRE(site.status("/one/notes.TXT") == Status::not_found);
    REQUIRE(site.status("/pattern/notes.TXT") == Status::not_found);
    REQUIRE(site.get("/sub/notes.TXT").body == "0123456789");
    REQUIRE(site.get("/mounted").body == "<h1>home</h1>");

    REQUIRE(site.get("/data.unknown").body == "data");
    REQUIRE(site.status("/none.txt") == Status::not_found);
}

TEST_CASE("a client with the current version is not sent it again", "[REQ-KISERVE-026]") {
    Site site;
    const auto first = site.get("/files/notes.TXT");
    const auto etag = value(first, "ETag");
    const auto modified = value(first, "Last-Modified");
    REQUIRE(etag.starts_with('"'));
    REQUIRE(modified.ends_with("GMT"));
    for (const auto& request :
         {headers("If-None-Match", etag), headers("If-None-Match", "W/" + etag), headers("If-None-Match", "*"),
          headers("If-None-Match", "\"other\", " + etag + ", \"more\""), headers("If-Modified-Since", modified),
          headers("If-Modified-Since", "Fri, 01 Jan 2100 00:00:00 GMT")}) {
        const auto out = site.get("/files/notes.TXT", request);
        REQUIRE(out.status == Status::not_modified);
        REQUIRE(out.body.empty());
        REQUIRE(value(out, "ETag") == etag);
    }
    for (const auto& request :
         {headers("If-None-Match", "\"other\""), headers("If-Modified-Since", "Thu, 01 Jan 1970 00:00:00 GMT"),
          headers("If-Modified-Since", "yesterday")}) {
        REQUIRE(site.get("/files/notes.TXT", request).status == Status::ok);
    }
    // The tag decides when both are there.
    auto both = headers("If-None-Match", "\"other\"");
    REQUIRE(both.add("If-Modified-Since", modified));
    REQUIRE(site.get("/files/notes.TXT", both).status == Status::ok);

    site.folder.write("site/notes.TXT", "9876543210+");
    const auto changed = site.get("/files/notes.TXT", headers("If-None-Match", etag));
    REQUIRE(changed.status == Status::ok);
    REQUIRE(value(changed, "ETag") != etag);
}

TEST_CASE("Last-Modified is the file's time", "[REQ-KISERVE-026]") {
    Site site;
    const std::chrono::sys_seconds time{std::chrono::seconds{784111777}};
#if defined(_MSC_VER)
    const auto file_time = std::chrono::clock_cast<fs::file_time_type::clock>(time);
#else
    const auto file_time = fs::file_time_type::clock::from_sys(time);
#endif
    fs::last_write_time(site.folder.path / "site/notes.TXT", file_time);
    REQUIRE(value(site.get("/files/notes.TXT"), "Last-Modified") == "Sun, 06 Nov 1994 08:49:37 GMT");
}

TEST_CASE("a range of a file is sent", "[REQ-KISERVE-027]") {
    Site site;
    const auto part = site.get("/files/notes.TXT", headers("Range", "bytes=2-5"));
    REQUIRE(part.status == Status::partial_content);
    REQUIRE(part.body == "2345");
    REQUIRE(value(part, "Content-Range") == "bytes 2-5/10");
    REQUIRE(value(part, "Content-Length") == "4");
    REQUIRE(site.get("/files/notes.TXT", headers("Range", "bytes=-3")).body == "789");

    const auto outside = site.get("/files/notes.TXT", headers("Range", "bytes=10-"));
    REQUIRE(outside.status == Status::range_not_satisfiable);
    REQUIRE(value(outside, "Content-Range") == "bytes */10");
    REQUIRE(outside.body.empty());

    const auto several = site.get("/files/notes.TXT", headers("Range", "bytes=0-1,4-5"));
    REQUIRE(several.status == Status::ok);
    REQUIRE(several.body == "0123456789");
}

TEST_CASE("If-Range sends the whole file when it has changed", "[REQ-KISERVE-027]") {
    Site site;
    const auto first = site.get("/files/notes.TXT");
    for (const auto& condition : {value(first, "ETag"), value(first, "Last-Modified")}) {
        auto same = headers("Range", "bytes=5-");
        REQUIRE(same.add("If-Range", condition));
        REQUIRE(site.get("/files/notes.TXT", same).body == "56789");
    }
    auto other = headers("Range", "bytes=5-");
    REQUIRE(other.add("If-Range", "\"other\""));
    const auto whole = site.get("/files/notes.TXT", other);
    REQUIRE(whole.status == Status::ok);
    REQUIRE(whole.body == "0123456789");
}

TEST_CASE("an option that is not a content type fails for every request", "[REQ-KISERVE-024][REQ-KISERVE-034]") {
    Site site;
    site.folder.write("site/empty.unknown", "");
    site.router.subtree("/bad/",
                        ki::serve_files(site.folder.path / "site", site.pool.get_executor(), {.content_type = "pdf"}));
    REQUIRE_FALSE(site.get("/bad/data.unknown").result);
    REQUIRE_FALSE(site.get("/bad/data.unknown", {}, "HEAD").result);
    REQUIRE_FALSE(site.get("/bad/empty.unknown").result);
    REQUIRE(site.get("/bad/notes.TXT", {}, "HEAD").result);
}

TEST_CASE("send_file sends the file it is given", "[REQ-KISERVE-024]") {
    Site site;
    const auto send = [&](const fs::path& path, ki::FileOptions options) {
        auto request = ki::test::make_request("POST", "/report");
        return ki::test::Recorder::run(
            [&](ki::Request& req, ki::Response& res) -> asio::awaitable<ki::Result> {
                co_return co_await ki::send_file(req, res, path, site.pool.get_executor(), options);
            },
            request);
    };
    const auto out =
        send(site.folder.path / "secret.txt", {.content_type = "text/x-secret", .cache_control = "no-store"});
    REQUIRE(out.body == "secret");
    REQUIRE(value(out, "Content-Type") == "text/x-secret");
    REQUIRE(value(out, "Cache-Control") == "no-store");
    site.folder.write(".hidden", "hidden");
    REQUIRE(send(site.folder.path / ".hidden", {}).body == "hidden");
    REQUIRE(send(site.folder.path / "none.txt", {}).result.error().status == Status::not_found);
    REQUIRE(send(site.folder.path, {}).result.error().status == Status::not_found);
}
