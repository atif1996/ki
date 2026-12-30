# ki

[![Build&Test](https://github.com/atif1996/ki/actions/workflows/build-test.yaml/badge.svg?branch=main)](https://github.com/atif1996/ki/actions/workflows/build-test.yaml?query=branch%3Amain)
[![Coverage](https://img.shields.io/endpoint?url=https://raw.githubusercontent.com/atif1996/ki/badges/badge.json)](https://github.com/atif1996/ki/actions/workflows/build-test.yaml?query=branch%3Amain)

A chi-style router and Go `net/http`-style HTTP server for C++23 coroutines, built on standalone Asio
and llhttp.

ki has a chi-compatible router, an HTTP/1.1 server with time and size limits, file serving, and structured
logging. Of the middleware, only time and body limits, request IDs and the access log exist yet. See [docs/PLAN.md](docs/PLAN.md) for the design, the phases and the tests that
define when each phase is done, and [docs/go-comparison.md](docs/go-comparison.md) for where ki differs from Go and chi.

**ki supports only HTTP/1.1, without TLS, and expects a load balancer in front of it to handle TLS,** such as an AWS
Application Load Balancer, nginx, Caddy or Envoy. The load balancer can also offer HTTP/2 to clients, and limits how
many connections and requests a client may make. Do not expose ki to the internet directly.
[ADR 0003](docs/adr/0003-tls-at-proxy.md) gives the reasons.

## Serving

This program serves the files in `web`, a page, and a report that takes a while to make, until it is told to stop:

```cpp
#include <csignal>  // SIGINT and SIGTERM, which are macros: modules cannot export those
#include <cstdio>   // stderr, likewise

import std;
import ki;

ki::Router make_router(asio::thread_pool& pool) {
    ki::Router router;
    router.subtree("/", ki::serve_files("web", pool.get_executor()));
    router.get("/hello/{name}", [](ki::Request& req, ki::Response& res) -> asio::awaitable<ki::Result> {
        co_return co_await res.text("hello " + std::string{req.path_value("name")});
    });
    router.with({ki::timeout(std::chrono::seconds{5})}).get("/report", [&pool](ki::Request&, ki::Response& res) -> asio::awaitable<ki::Result> {
        const auto text = co_await asio::co_spawn(
            asio::make_strand(pool), []() -> asio::awaitable<std::string> { co_return slow_query(); }, asio::use_awaitable);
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
```

- **Threads are yours.** `Server` runs on the `io_context` you give it. To use more cores, run it on more threads; to
  go beyond one machine, add instances behind the load balancer.
- **Blocking work is yours to move.** A handler that blocks, or computes for long, holds up other requests; unlike Go,
  ki has no scheduler that works around it. Such work goes to an `asio::thread_pool`, as `/report` does. The strand is
  needed: without it, Asio can cancel the work from another of the pool's threads while it runs. Do not use
  `co_await asio::post(pool, asio::use_awaitable)` instead: the handler then continues on the server's thread, not the
  pool's. The pool's queue has no limit. See [ADR 0004](docs/adr/0004-serving-connections.md).
- **Databases are yours to choose.** ki has no database client, by [design](docs/PLAN.md#goals-and-non-goals). Link
  the one you want. Calls that block, such as libpq's `PQexec`, go to the pool. A client built on standalone Asio, as
  ki is, can be awaited from the handler, except with GCC 15. It must use the same version of Asio. One built on
  Boost.Asio, such as Boost.MySQL, cannot, because its types differ; use its blocking calls on the pool. Handlers run
  at the same time on different threads, so do not let two use one database connection at once: give each its own, for
  example from a connection pool that is safe to use from several threads.
- **Limits are on by default:** 64 KB and 100 fields of headers, 16 MB of body, 10 s for headers and 30 s
  without a byte moving. `ki::ServerOptions` changes them, and `ki::body_limit(bytes)` changes the body's for a route.
- **Hidden files are not served.** `serve_files` answers 404 for names that start with a dot, such as `.env` and
  `.git`. `ki::FileOptions{.allow_hidden = {".well-known"}}` allows the names it lists.
- **One request per connection.** ki closes each connection after its response, so requests that a proxy sends for
  different users can never be mixed up. `keep_alive` in `ki::ServerOptions` keeps connections open, which is faster;
  behind a proxy, make `idle_timeout` longer than the proxy's.
- **HTTP/1.1 only.** HTTP/1.0 and HTTP/2 are refused. An HTTP/1.0 client could take a response that was cut short for a
  complete one. The load balancer must therefore speak HTTP/1.1 to ki; for nginx,
  set `proxy_http_version 1.1`.
- **Reachable only through the load balancer.** Traffic to ki is not encrypted. Listen on `127.0.0.1` when the proxy is
  on the same machine, and otherwise on a private network that lets only the load balancer in.

### Responses and errors

`res.writer(status, type)` starts a response with a body, and `res.text(body)` answers 200 with plain text. Returning a
`ki::Error` answers with its status and its message as plain text.

A handler that takes JSON and answers with JSON. ki has no JSON parser yet, so `parse_study` and `to_json` stand for
your JSON library:

```cpp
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
```

A handler for a form that a browser posts. The redirect keeps a page refresh from submitting the form again:

```cpp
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
```

`read_form` reads URL-encoded forms. It does not read `multipart/form-data`, which browsers use to upload files.

`ki::mime` names common content types; for any other, write `ki::ContentType{"application/zip"}`. To check what a client
sent, use `req.has_content_type(ki::mime::json)`, which ignores case and parameters such as `charset`. It is only what
the client claims, so check the body too.

To set headers, start from the ones the response already has, change them, and set them before `res.writer`:

```cpp
auto headers = res.headers();                    // a copy, with what middleware set
(void)headers.set("Cache-Control", "no-store");  // replaces the values of the name
(void)headers.add("Set-Cookie", "theme=dark");   // keeps them, for a header with several values
if (auto set = res.set_headers(std::move(headers)); !set) {
    co_return set;
}
```

`res.set_headers` replaces every header. Given a new list, as in `res.set_headers({{"Cache-Control", "no-store"}})`, it
drops the trace IDs, cookies and security headers that middleware set, without an error. Do that only to start afresh.

For a body in parts, keep the writer:

```cpp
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
```

A body always has a content type, because a writer cannot be had without one. Go would guess a missing type, and could
turn what a user uploaded into a page that runs. For a response without a body, call `res.write_header(status)`.
`res.set_content_type(type)` states a type when there is no body to send, as for `HEAD`.

A response can be cut short, for example when a handler fails after it started. A client must check that it ended as its
length or chunks say, and the application that the data is whole.

### Time limits and cancellation

`req.context()` works as Go's `context.Context`. Work is cancelled when the client leaves or stalls, a time limit
passes or the server stops: what the handler awaits then fails with an error equal to
`std::errc::operation_canceled`. A handler that changes data must leave it consistent when it is cancelled.

| Go | ki |
|---|---|
| `context.WithTimeout` for a route | `router.with({ki::timeout(5s)}).get(...)`, which answers 503 |
| `context.WithTimeout` for one call | `co_await timer.async_wait(asio::cancel_after(2s, asio::use_awaitable))` |
| `ctx.Deadline()` | `req.context().deadline()` |
| `ctx.Done()`, in work on another thread | `req.context().stop_token()`, copied into the work |
| `context.Cause(ctx)` | `req.context().cause()` |

### Request IDs and the access log

`ki::request_id` gives each request an ID, and `ki::access_log`, from the library and module of its own name,
writes a record of each request:

```cpp
ki::Router logged_router(const ki::log::Logger& logger) {
    ki::Router router;
    router.use({ki::request_id(), ki::access_log(logger)});  // first, so that they cover everything after them
    router.get("/whoami", [](ki::Request& req, ki::Response& res) -> asio::awaitable<ki::Result> {
        co_return co_await res.text(std::format("{} {}", req.id(), req.peer().address().to_string()));
    });
    return router;
}
```

With a `ki::log::JsonSink`, a record is:

```json
{"time":"2026-12-30T10:00:00.000Z","level":"INFO","msg":"request","method":"GET","path":"/whoami","route":"/whoami","status":200,"bytes":32,"duration_ms":0.21,"request_id":"5f0c6a1be2d94477-000001","peer":"10.0.0.5"}
```

- **`peer` is the connected client.** Behind a proxy, `req.peer()` and the record give the proxy's address, not the
  user's. Do not limit or allow users by it there; see [below](#the-users-address-behind-a-load-balancer).
- **IDs come from `X-Request-Id`** if the request has a usable one. Unless the proxy sets that header, a client can
  choose its ID.
- **`status` is 0** if no response was sent, for example because the client stalled. A cancelled request also has
  `cancelled`, which says why.
- Use a `ki::log::AsyncSink`, so that a slow log does not hold up requests.
- Requests that ki refuses before any handler runs, such as malformed ones, are not in the log.

### The user's address behind a load balancer

ki passes `X-Forwarded-For` and `X-Forwarded-Proto` to handlers as they were received, as Go does, and does not use them
itself: a client can send them too. Each proxy adds the address it saw at the end of `X-Forwarded-For`, so count from
the end. Anything before what your own proxies added may be forged:

```cpp
// caller returns the user's address when every request comes through this many proxies, each adding the address it saw.
// Use it only if nothing can reach ki, or a proxy after the first, in another way.
std::string caller(const ki::Request& req, std::size_t proxies) {
    std::vector<std::string> addresses;
    for (const auto header : req.headers().get_all("X-Forwarded-For")) {
        for (const auto part : std::views::split(header, ',')) {
            std::string address{part.begin(), part.end()};
            address.erase(0, address.find_first_not_of(' '));
            addresses.push_back(std::move(address));
        }
    }
    if (proxies == 0 || addresses.size() < proxies) {
        return req.peer().address().to_string();  // it did not come through all of them
    }
    return addresses[addresses.size() - proxies];
}
```

| Setup on AWS | `X-Forwarded-For` at ki | Call |
|---|---|---|
| Application Load Balancer | `user` | `caller(req, 1)` |
| CloudFront, then the load balancer | `user, CloudFront` | `caller(req, 2)` |

- Let ki's security group accept its port only from the load balancer's security group. The load balancer's addresses
  change, and AWS keeps track of them for this rule.
- With CloudFront, also make sure that the load balancer can be reached only through your distribution, for example
  with a [VPC origin](https://docs.aws.amazon.com/AmazonCloudFront/latest/DeveloperGuide/private-content-vpc-origins.html).
  Otherwise, a request sent straight to the load balancer can forge the user's address.
- Leave the load balancer's `routing.http.xff_header_processing.mode` at `append`, the default, and
  `routing.http.xff_client_port.enabled` off, so that addresses come without a port.

## Passing values through a request

Middleware often needs to hand a value to the code after it: an authenticated user, a request ID, a
resolved client address. ki attaches typed values to the request, the way Go code uses
`context.WithValue`, except that the compiler checks the type.

Declare a key once, usually in a module. The key's type is the value's type, and its name identifies it,
so prefix the name with your project to keep it apart from other libraries' keys:

```cpp
struct User {
    int id;
    std::string name;
};

inline constexpr ki::ContextKey<User> user_key{"myapp.user"};
```

Middleware stores the value, and later handlers read it back:

```cpp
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
```

Ways to read a value:

| Call | Returns |
|---|---|
| `req.get(key)` | `std::optional<std::reference_wrapper<const T>>`: empty when absent, otherwise `->get()` gives the value |
| `req.value_or(key, fallback)` | a copy of the value, or `fallback` when absent |
| `req.with(key, [](const T& v) { ... })` | runs the function only when the value is present, and reports whether it ran |

- `req.set(user_key, 42)` does not compile: the value must be a `User`.
- A value that was never set reads as absent, as with a missing middleware in Go.
- Values live as long as the request and are never shared between requests.
- If two libraries use the same name with different types, reading with the wrong type returns empty;
  the value is never misread.

Handlers run without a socket in tests through `ki::test::Recorder`, ki's equivalent of Go's
`httptest.ResponseRecorder`:

```cpp
auto request = ki::test::make_request("GET", "/hello");
auto out = ki::test::Recorder::run(authenticate(greet), request);
// out.status == ki::Status::ok, out.body == "hello ada"
```

These examples are compiled and run as part of the test suite (`tests/integration/readme.test.cpp`).

## Requirements

- A C++23 compiler that builds modules and `import std;`: Clang 21+ on Linux, Homebrew's LLVM on macOS, or MSVC 19.52
  (Visual Studio 2026) on Windows. Apple Clang cannot, so an app built with Xcode cannot use ki.
- GCC 15 is experimental. ki's tests pass with it, but its handling of modules has faults that can affect your code:
  - **It can leave sockets open, without a warning.** A class with an Asio member, such as a socket or timer, must have
    its destructor in the class body. In another file, GCC 15.2 does not destroy the member.
  - It can crash on a constructor that sets Asio members in another file.
  - Never combine `co_await` with `&&` or `||` in a loop's condition, as in `while (more && co_await next())`: GCC runs
    the `co_await` even when `more` is false. An `if` is safe.
  - It cannot compile a file that includes Asio's headers and imports ki.
  - It cannot inline Asio with Ubuntu's overflow checks on, so ki compiles Asio apart, which costs a small request about
    3% more instructions. `-DKI_GCC_INLINE_ASIO=ON` inlines it and turns those checks off for Asio's own code.
- CMake 4.4 and Ninja
- Conan 2 (primary) or vcpkg (manifest mode)

## Build and test with Conan

```sh
conan profile detect                      # once per machine
conan build . -s compiler.cppstd=23 -o "&:shared=True" --build=missing
```

`conan build` configures, builds and runs the test suite. Development builds are shared to prove the
library's exports and transitive linking; consumers get a static library by default. Windows supports only static, so
leave out `shared` there. Add `-c user.project:werror=True` to treat warnings as errors, as CI does.

On macOS, install Homebrew's LLVM and run this instead of the first line, because neither Conan nor CMake finds it:

```sh
llvm="$(brew --prefix llvm)"
export CC="$llvm/bin/clang" CXX="$llvm/bin/clang++" LDFLAGS="-L$llvm/lib/c++ -Wl,-rpath,$llvm/lib/c++"
conan profile detect
cat >> "$(conan profile path default)" <<EOF
[conf]
tools.build:compiler_executables={"c": "$CC", "cpp": "$CXX"}
tools.cmake.cmaketoolchain:extra_variables={"CMAKE_CXX_STDLIB_MODULES_JSON": "$(find "$llvm/" -name libc++.modules.json | head -1)"}
EOF
```

To work with CMake directly after `conan install`, use the presets Conan generates:

```sh
conan install . -s compiler.cppstd=23 -o "&:shared=True" --build=missing
cmake --preset conan-release
cmake --build --preset conan-release
ctest --preset conan-release
```

## Build and test with vcpkg

```sh
export VCPKG_ROOT=/path/to/vcpkg
cmake --preset vcpkg-release
cmake --build --preset vcpkg-release
ctest --preset vcpkg-release
```

On Windows, add `-DBUILD_SHARED_LIBS=OFF` to the first `cmake` command.

On macOS, set `CC`, `CXX` and `LDFLAGS` as above, and add `-DCMAKE_CXX_STDLIB_MODULES_JSON=` with the path of LLVM's
`libc++.modules.json`.

## Use ki from another project

```cmake
find_package(ki CONFIG REQUIRED)
target_link_libraries(app PRIVATE ki::ki ki::access_log ki::log)  # the router and server, the access log, structured logging
target_link_libraries(app_tests PRIVATE ki::test)     # the Recorder, for tests only
```

```cpp
import std;
import ki;        // the HTTP types, router and server, and the Asio names that handlers use
import ki.log;    // structured logging
import ki.access_log;
import ki.test;   // the Recorder
```

Every module in a program must be compiled alike, `std` included, so your project needs these settings:

```cmake
cmake_minimum_required(VERSION 4.4)
set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "f35a9ac6-8463-4d38-8eec-5d6008153e7d")  # for CMake 4.4; before project()
project(app LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_MODULE_STD ON)
```

- ki has no headers. For Asio, import `ki`, or `ki.asio` alone, which exports the parts of Asio that ki and its examples
  use. If you need another, open an issue. A library that includes Asio's headers can be used in the same file, except
  with GCC 15. Include it before the imports.
- With Homebrew's LLVM, CMake needs `CMAKE_CXX_STDLIB_MODULES_JSON` in your project too, set as above.
- With Clang 21, a file that uses `std::future` can fail with "cannot befriend target of using declaration". Add
  `static_assert(sizeof(std::future<int>) > 0);` above the first use.
- `ki::version_string` is the version of the module you compiled with, and `ki::version()` that of the linked library.

## Layout

Module interfaces (`.ixx`) and their sources (`.cpp`) sit together in a directory named after the package.

| Directory | Library | Module |
|---|---|---|
| `ki/` | `ki::ki`: the router and the server | `ki`, which also exports the next two |
| `ki/http/` | `ki::http`: status, errors, headers and URLs | `ki.http` |
| `ki/asio/` | `ki::asio`: Asio | `ki.asio` |
| `ki/log/` | `ki::log`: structured logging | `ki.log` |
| `ki/access_log/` | `ki::access_log`: the access log middleware | `ki.access_log` |
| `ki/test/` | `ki::test`: the Recorder for testing handlers | `ki.test` |

- Unit tests sit next to the code they test, as `*.test.cpp`.
- `tests/conformance` holds the ported chi and Go router suites, and `tests/integration` the tests that use
  several libraries together.
- `tests/fuzz` holds the fuzzers of what clients send, built with `-DKI_BUILD_FUZZERS=ON` and Clang.
- `tests/consumer` is a separate project built against the installed package; `conan create` runs it.
- `ki/detail/` holds private modules, which are not installed. Those that end in `.cppm` are partitions of `ki`.
- `docs/requirements/` and `docs/process/hazards.toml` hold the requirements and hazards. Edit the TOML and run
  `make genreq`, which checks it and generates the Markdown next to it.

For release builds, `-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=ON` lets the linker inline across source files
and across ki's static libraries.

## Linux builds on a Mac

`scripts/linux_check.py` runs the CI Linux steps (GCC 15 and Clang 21 on Ubuntu 26.04) in a local
container. It uses Apple's [container](https://github.com/apple/container) (`brew install container`, then
`container system start`) when its service is running, and otherwise any Docker engine, such as Colima:

```sh
python3 scripts/linux_check.py                  # both compilers
python3 scripts/linux_check.py --compiler gcc-15
python3 scripts/linux_check.py --engine docker  # skip Apple's container
python3 scripts/linux_check.py --sanitizers     # the sanitizers and the fuzzers instead
```

The two engines keep separate images and Conan cache volumes, so the first run on each builds the
dependencies.

## Repository checks

```sh
git ls-files '*.cpp' '*.cppm' '*.ixx' | xargs clang-format --dry-run --Werror   # CI pins clang-format 22.1.8
python3 scripts/ci_checks.py policy       # what library code may not use, such as throw
python3 scripts/ci_checks.py versions     # CMakeLists.txt, vcpkg.json and the Conan recipe agree
python3 scripts/ci_checks.py deps         # no forbidden dependencies
python3 scripts/ci_checks.py consumers --deps build/Release/generators --shared
```

CI measures how much of ki the tests run, and comments on each pull request with the share before and after it.
`scripts/coverage.py` reads the measurement and writes the comment.

Each run on `main` keeps the test results of every platform for 90 days, as Catch2 XML in its `results-*` artifacts.

## License

ki is licensed under the [Mozilla Public License 2.0](LICENSE): changes to ki's own files must be
published under the same license, while programs that use ki may carry any license. Parts of ki port code
and tests from chi, go-radix and Go; their notices are in [LICENSE-THIRD-PARTY.md](LICENSE-THIRD-PARTY.md).
