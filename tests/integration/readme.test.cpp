// The examples from README.md and docs/behind-a-proxy.md, compiled and run so the documentation stays accurate.

#include <catch2/catch_test_macros.hpp>
#include <csignal>

import std;
import ki;
import ki.access_log;
import ki.log;
import ki.test;
import ki.testing.server;

namespace {

// --- README example begins ---
struct User {
    int id;
    std::string name;
};

inline constexpr ki::ContextKey<User> user_key{"myapp.user"};

ki::Handler authenticate(ki::Handler next) {
    return [next = std::move(next)](ki::Request& req, ki::Response& res) -> asio::awaitable<ki::Result> {
        req.set(user_key, User{.id = 42, .name = "ada"});
        co_return co_await next(req, res);
    };
}

asio::awaitable<ki::Result> greet(ki::Request& req, ki::Response& res) {
    if (auto user = req.get(user_key)) {
        co_return co_await res.text("hello " + user->get().name);
    }
    co_return std::unexpected(ki::Error{ki::Status::unauthorized, "sign in first"});
}
// --- README example ends ---

struct Study {
    std::string name;
};

// Stands for a JSON library: it knows only {"name":"..."}.
std::optional<Study> parse_study(std::string_view json) {
    constexpr std::string_view begin = R"({"name":")";
    constexpr std::string_view end = R"("})";
    if (json.size() < begin.size() + end.size() || !json.starts_with(begin) || !json.ends_with(end)) {
        return std::nullopt;
    }
    json.remove_prefix(begin.size());
    json.remove_suffix(end.size());
    return Study{std::string{json}};
}

std::string to_json(const Study& study) { return R"({"id":1,"name":")" + study.name + R"("})"; }

std::vector<std::string> saved;

std::vector<std::string> rows() { return {"id,name\n", "1,chest\n"}; }

void save(std::string_view name) { saved.emplace_back(name); }

// --- README request examples begin ---
asio::awaitable<ki::Result> create_study(ki::Request& req, ki::Response& res) {
    if (!req.has_content_type(ki::mime::json)) {
        co_return std::unexpected(ki::Error{ki::Status::unsupported_media_type, "send application/json"});
    }
    const auto body = co_await req.read_all(std::size_t{1} << 20U);
    if (!body) {
        co_return std::unexpected(body.error());  // 413 if it is too large
    }
    const auto study = parse_study(*body);  // your JSON library
    if (!study) {
        co_return std::unexpected(ki::Error{ki::Status::bad_request, "invalid JSON"});
    }
    co_return co_await res.writer(ki::Status::created, ki::mime::json).write(to_json(*study));
}

asio::awaitable<ki::Result> sign_up(ki::Request& req, ki::Response& res) {
    if (!req.has_content_type(ki::mime::form)) {
        co_return std::unexpected(ki::Error{ki::Status::unsupported_media_type, "send a URL-encoded form"});
    }
    const auto sent = co_await req.read_form();
    if (sent.error) {
        co_return std::unexpected(*sent.error);
    }
    const auto name = sent.post_form.get("name");
    if (!name || name->empty()) {
        co_return std::unexpected(ki::Error{ki::Status::unprocessable_content, "name is required"});
    }
    save(*name);
    co_return co_await ki::redirect(req, res, "/welcome", ki::Status::see_other);
}

asio::awaitable<ki::Result> export_rows(ki::Request&, ki::Response& res) {
    auto headers = res.headers();  // keeps what middleware set, such as a trace ID
    (void)headers.set("Cache-Control", "no-store");
    if (auto set = res.set_headers(std::move(headers)); !set) {
        co_return set;
    }
    auto out = res.writer(ki::Status::ok, ki::mime::csv);
    for (const auto& row : rows()) {
        if (auto sent = co_await out.write(row); !sent) {
            co_return sent;  // the client left, or the time ran out
        }
    }
    co_return ki::Result{};
}
// --- README request examples end ---

ki::test::Recorded post(const ki::Handler& handler, std::string_view content_type, std::string body) {
    ki::Headers headers;
    REQUIRE(headers.set("Content-Type", content_type));
    auto request = ki::test::make_request("POST", "/", std::move(headers), std::move(body));
    return ki::test::Recorder::run(handler, request);
}

ki::Status refusal(const ki::test::Recorded& out) {
    REQUIRE_FALSE(out.result);
    REQUIRE(out.head_writes == 1);
    return out.result.error().status;
}

std::string slow_query() { return "report"; }

// --- README server example begins ---
ki::Router make_router(asio::thread_pool& pool) {
    ki::Router router;
    router.subtree("/", ki::serve_files("web", pool.get_executor()));
    router.get("/hello/{name}", [](ki::Request& req, ki::Response& res) -> asio::awaitable<ki::Result> {
        co_return co_await res.text("hello " + std::string{req.path_value("name")});
    });
    router.with({ki::timeout(std::chrono::seconds{5})})
        .get("/report", [&pool](ki::Request&, ki::Response& res) -> asio::awaitable<ki::Result> {
            const auto text = co_await asio::co_spawn(
                asio::make_strand(pool), []() -> asio::awaitable<std::string> { co_return slow_query(); },
                asio::use_awaitable);
            co_return co_await res.text(text);
        });
    return router;
}

asio::awaitable<void> stop_on_signal(ki::Server server) {
    asio::signal_set signals{co_await asio::this_coro::executor, SIGINT, SIGTERM};
    co_await signals.async_wait(asio::use_awaitable);
    (void)co_await server.shutdown(std::chrono::seconds{10});
}

int serve(asio::ip::port_type port) {
    asio::thread_pool pool{4};  // for files and other blocking work
    asio::io_context io;
    ki::Server server{make_router(pool), {.on_error = [](const ki::Error& error) {
                          std::println(stderr, "{} {}", error.message, error.cause.message());
                      }}};
    const auto address = server.listen(io.get_executor(), {asio::ip::address_v4::loopback(), port});
    if (!address) {
        std::println(stderr, "cannot listen: {}", address.error().cause.message());
        return 1;
    }
    asio::co_spawn(io, stop_on_signal(server), asio::detached);
    io.run();  // on as many threads as you like
    return 0;
}
// --- README server example ends ---

}  // namespace

TEST_CASE("README: middleware stores a value and the handler reads it") {
    auto request = ki::test::make_request("GET", "/hello");
    auto out = ki::test::Recorder::run(authenticate(greet), request);
    REQUIRE(out.status == ki::Status::ok);
    REQUIRE(out.body == "hello ada");
}

TEST_CASE("README: without the middleware the value is absent") {
    auto request = ki::test::make_request("GET", "/hello");
    auto out = ki::test::Recorder::run(greet, request);
    REQUIRE_FALSE(out.result);
    REQUIRE(out.result.error().status == ki::Status::unauthorized);
}

TEST_CASE("README: value_or and with") {
    auto request = ki::test::make_request("GET", "/hello");
    REQUIRE(request.value_or(user_key, User{.id = 0, .name = "guest"}).name == "guest");
    request.set(user_key, User{.id = 7, .name = "lin"});
    std::string seen;
    REQUIRE(request.with(user_key, [&](const User& u) { seen = u.name; }));
    REQUIRE(seen == "lin");
}

TEST_CASE("README: a handler takes JSON and answers with JSON", "[REQ-KISERVE-033][REQ-KISERVE-035]") {
    const auto out = post(create_study, "application/json; charset=utf-8", R"({"name":"chest"})");
    REQUIRE(out.result);
    REQUIRE(out.status == ki::Status::created);
    REQUIRE(out.headers.get("Content-Type") == "application/json");
    REQUIRE(out.body == R"({"id":1,"name":"chest"})");

    REQUIRE(refusal(post(create_study, "application/json", "{oops")) == ki::Status::bad_request);
    REQUIRE(refusal(post(create_study, "text/plain", R"({"name":"chest"})")) == ki::Status::unsupported_media_type);
    REQUIRE(refusal(post(create_study, "application/json", std::string((std::size_t{1} << 20U) + 1, ' '))) ==
            ki::Status::content_too_large);
}

TEST_CASE("README: a handler takes a form and redirects", "[REQ-KISERVE-035]") {
    constexpr std::string_view form = "application/x-www-form-urlencoded";
    saved.clear();
    const auto out = post(sign_up, form, "name=Ada+Lovelace");
    REQUIRE(out.result);
    REQUIRE(out.status == ki::Status::see_other);
    REQUIRE(out.headers.get("Location") == "/welcome");
    REQUIRE(saved == std::vector<std::string>{"Ada Lovelace"});

    REQUIRE(refusal(post(sign_up, form, "x=1")) == ki::Status::unprocessable_content);
    REQUIRE(refusal(post(sign_up, form, "name=%zz")) == ki::Status::bad_request);
    REQUIRE(refusal(post(sign_up, "multipart/form-data; boundary=b", "--b--")) == ki::Status::unsupported_media_type);
    REQUIRE(saved.size() == 1);
}

TEST_CASE("README: a handler sends a body in parts", "[REQ-KISERVE-033]") {
    auto request = ki::test::make_request("GET", "/");
    const ki::Middleware trace = [](ki::Handler next) -> ki::Handler {
        return [next = std::move(next)](ki::Request& req, ki::Response& res) -> asio::awaitable<ki::Result> {
            REQUIRE(res.set_headers({{"X-Trace-Id", "7"}}));
            co_return co_await next(req, res);
        };
    };
    const auto out = ki::test::Recorder::run(trace(export_rows), request);
    REQUIRE(out.result);
    REQUIRE(out.headers.get("Content-Type") == "text/csv; charset=utf-8");
    REQUIRE(out.headers.get("Cache-Control") == "no-store");
    REQUIRE(out.headers.get("X-Trace-Id") == "7");
    REQUIRE(out.body == "id,name\n1,chest\n");
}

TEST_CASE("README: the server answers until it is told to stop") {
    using namespace ki::testing;
    asio::ip::tcp::endpoint address;
    {
        asio::io_context io;
        const asio::ip::tcp::acceptor free{io, {asio::ip::address_v4::loopback(), 0}};
        address = free.local_endpoint();
    }
    int code = -1;
    std::thread thread{[&] { code = serve(address.port()); }};
    std::string hello;
    std::string report;
    const bool answered = eventually([&] {
        try {
            hello = Client{address}.request(get("/hello/ada")).body;
            report = Client{address}.request(get("/report")).body;
            return true;
        } catch (const std::exception&) {  // not listening yet
            return false;
        }
    });
    (void)std::raise(SIGTERM);
    thread.join();
    REQUIRE(answered);
    REQUIRE(hello == "hello ada");
    REQUIRE(report == "report");
    REQUIRE(code == 0);
}

namespace {

// --- README access log example begins ---
ki::Router logged_router(const ki::log::Logger& logger) {
    ki::Router router;
    router.use({ki::request_id(), ki::access_log(logger)});  // first, so that they cover everything after them
    router.get("/whoami", [](ki::Request& req, ki::Response& res) -> asio::awaitable<ki::Result> {
        co_return co_await res.text(std::format("{} {}", req.id(), req.peer().address().to_string()));
    });
    return router;
}
// --- README access log example ends ---

// --- docs/behind-a-proxy.md example begins ---
// caller returns the user's address when every request comes through this many proxies, each adding the address it saw.
// Use it only if nothing can reach ki, or a proxy after the first, in another way.
std::string caller(const ki::Request& req, std::size_t proxies) {
    const auto trimmed = [](auto part) {
        return part | std::views::drop_while([](char c) { return c == ' '; }) | std::ranges::to<std::string>();
    };
    const auto headers = req.headers().get_all("X-Forwarded-For");  // several are one list
    const auto addresses = headers | std::views::join_with(',') | std::views::split(',') |
                           std::views::transform(trimmed) | std::ranges::to<std::vector>();
    if (proxies == 0 || addresses.size() < proxies) {
        return req.peer().address().to_string();  // it did not come through all of them
    }
    return addresses[addresses.size() - proxies];
}
// --- docs/behind-a-proxy.md example ends ---

}  // namespace

TEST_CASE("the README access log example logs a request", "[REQ-KISERVE-041]") {
    std::string log;
    const ki::log::Logger logger{std::make_shared<ki::log::JsonSink>([&log](std::string_view line) {
        log += line;
        return std::error_code{};
    })};
    auto request = ki::test::make_request("GET", "/whoami", {{"X-Request-Id", "abc"}}, {},
                                          {asio::ip::make_address("10.0.0.5"), 4000});
    REQUIRE(ki::test::Recorder::run(logged_router(logger), request).body == "abc 10.0.0.5");
    REQUIRE(log.contains(R"("method":"GET","path":"/whoami","route":"/whoami","status":200,"bytes":12,)"));
    REQUIRE(log.contains(R"("request_id":"abc","peer":"10.0.0.5"})"));
}

TEST_CASE("the proxy guide's example finds the user's address", "[REQ-KISERVE-039]") {
    const auto caller_of = [](ki::Headers headers, std::size_t proxies) {
        const auto request =
            ki::test::make_request("GET", "/", std::move(headers), {}, {asio::ip::make_address("10.0.0.5"), 4000});
        return caller(request, proxies);
    };
    REQUIRE(caller_of({}, 1) == "10.0.0.5");
    REQUIRE(caller_of({{"X-Forwarded-For", "192.0.2.1"}}, 1) == "192.0.2.1");
    REQUIRE(caller_of({{"X-Forwarded-For", "1.2.3.4, 192.0.2.1"}}, 1) == "192.0.2.1");
    REQUIRE(caller_of({{"X-Forwarded-For", "1.2.3.4"}, {"X-Forwarded-For", "5.6.7.8,192.0.2.1"}}, 1) == "192.0.2.1");
    REQUIRE(caller_of({{"X-Forwarded-For", "192.0.2.1, 198.51.100.9"}}, 2) == "192.0.2.1");
    REQUIRE(caller_of({{"X-Forwarded-For", "1.2.3.4, 192.0.2.1, 198.51.100.9"}}, 2) == "192.0.2.1");
    REQUIRE(caller_of({{"X-Forwarded-For", "192.0.2.1"}}, 2) == "10.0.0.5");
}
