import std;
import ki;
import ki.access_log;
import ki.log;
import ki.test;

int main() {
    if (ki::version() != ki::version_string) {
        std::println(std::cerr, "module version {} does not match library version {}", ki::version_string,
                     ki::version());
        return 1;
    }
    // A regex route exercises the router library and its private RE2 dependency through the package.
    ki::Router router;
    router.get("/items/{id:[0-9]+}",
               [](ki::Request&, ki::Response&) -> asio::awaitable<ki::Result> { co_return ki::Result{}; });
    if (!router.errors().empty() || !router.match("GET", "/items/42") || router.match("GET", "/items/x")) {
        std::println(std::cerr, "the router did not match as expected");
        return 1;
    }
    // Listening exercises the server and its private llhttp dependency.
    asio::io_context io;
    ki::Server server{router};
    if (!server.listen(io.get_executor(), {asio::ip::address_v4::loopback(), 0})) {
        std::println(std::cerr, "the server could not listen");
        return 1;
    }
    // The access log, log and test libraries are separate, so each needs a call of its own.
    std::string line;
    const ki::log::Logger logger{std::make_shared<ki::log::TextSink>([&line](std::string_view text) {
        line = text;
        return std::error_code{};
    })};
    logger.info("hello");
    if (!line.contains("msg=hello")) {
        std::println(std::cerr, "the logger did not write the record");
        return 1;
    }
    ki::Request request = ki::test::make_request("GET", "/none");
    if (ki::test::Recorder::run(ki::access_log(logger)(router), request).status != ki::Status::not_found) {
        std::println(std::cerr, "the recorder did not record the response");
        return 1;
    }
    if (!line.contains("status=404")) {
        std::println(std::cerr, "the access log did not write the record");
        return 1;
    }
    std::println("ki {}", ki::version());
    return 0;
}
