// Files through a server: large, resumed, and changing while they are sent.

#include "server_support.hpp"
#include "temporary_folder.hpp"

#include <asio/thread_pool.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>

using namespace ki::testing;

namespace {

// byte_at gives a file whose every part differs from every other.
char byte_at(std::uint64_t n) { return static_cast<char>((n * 2654435761U) >> 13U); }

void write_large(const std::filesystem::path& path, std::uint64_t size) {
    std::ofstream out{path, std::ios::binary};
    std::string part;
    for (std::uint64_t n = 0; n < size;) {
        part.clear();
        for (; n < size && part.size() < 1 << 20; ++n) {
            part.push_back(byte_at(n));
        }
        out << part;
    }
}

bool is_part_of_large(std::string_view text, std::uint64_t from) {
    for (std::size_t n = 0; n < text.size(); ++n) {
        if (text[n] != byte_at(from + n)) {
            return false;
        }
    }
    return true;
}

struct Site {
    TemporaryFolder folder;
    asio::thread_pool pool{2};
    TestServer server{ki::serve_files(folder.path, pool.get_executor())};
};

}  // namespace

TEST_CASE("a file of over 100 MB arrives unchanged", "[REQ-KISERVE-024]") {
    constexpr std::uint64_t size = (std::uint64_t{128} << 20U) + 7;
    Site site;
    write_large(site.folder.path / "large.bin", size);
    Client client{site.server.endpoint};
    const auto reply = client.request(get("/large.bin"));
    REQUIRE(reply.ended);
    REQUIRE(reply.body.size() == size);
    REQUIRE(is_part_of_large(reply.body, 0));
    REQUIRE(client.request(get("/large.bin", "Range: bytes=-3\r\n")).body.size() == 3);
}

TEST_CASE("a name that is not UTF-8 is not found, and not reported as a failure", "[REQ-KISERVE-025]") {
    Site site;
    Client client{site.server.endpoint};
    REQUIRE(client.request(get("/%FF")).status == 404);
    REQUIRE(client.request(get("/docs/%80.html")).status == 404);
    REQUIRE(site.server.errors().empty());
}

TEST_CASE("an interrupted download resumes", "[REQ-KISERVE-027]") {
    constexpr std::uint64_t size = 5'000'000;
    Site site;
    write_large(site.folder.path / "large.bin", size);
    std::string etag;
    {
        Client client{site.server.endpoint};
        client.send(get("/large.bin"));
        for (auto field = client.line(); field && !field->empty(); field = client.line()) {
            if (field->starts_with("ETag: ")) {
                etag = field->substr(6);
            }
        }
    }
    Client client{site.server.endpoint};
    const auto rest = client.request(get("/large.bin", "Range: bytes=1234567-\r\nIf-Range: " + etag + "\r\n"));
    REQUIRE(rest.status == 206);
    REQUIRE(rest.body.size() == size - 1234567);
    REQUIRE(is_part_of_large(rest.body, 1234567));
}

TEST_CASE("a file that changes while it is sent never looks complete", "[REQ-KISERVE-028]") {
    constexpr std::uint64_t size = std::uint64_t{64} << 20U;
    for (const bool shrink : {true, false}) {
        CAPTURE(shrink);
        Site site;
        const auto path = site.folder.path / "large.bin";
        write_large(path, size);
        Client client{site.server.endpoint};
        client.send(get("/large.bin"));
        // The head is here, and the file is far larger than what fits in the sockets' buffers.
        while (client.line().value().size() > 0) {
        }
        if (shrink) {
            std::error_code error;
            std::filesystem::resize_file(path, 1000, error);
            if (error) {
                SKIP("this system does not let an open file be changed");
            }
        } else {
            std::ofstream{path, std::ios::binary | std::ios::in | std::ios::out} << "changed";
        }
        std::uint64_t got = 0;
        while (client.receive()) {
        }
        got = client.unread().size();
        REQUIRE(got < size);
        REQUIRE(eventually([&] { return site.server.errors().size() == 1; }));
    }
}
