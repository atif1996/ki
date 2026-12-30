#include <ki/detail/regular_file.hpp>

#include "../../tests/support/temporary_folder.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

namespace {

namespace fs = std::filesystem;
using ki::detail::RegularFile;
using ki::testing::TemporaryFolder;

std::string text(const std::optional<RegularFile>& file) {
    if (!file) {
        return "none";
    }
    std::string out(static_cast<std::size_t>(file->version().value().size), '\0');
    REQUIRE(file->read(0, out));
    return out;
}

}  // namespace

TEST_CASE("a file below a folder is opened only without links", "[REQ-KISERVE-025]") {
    const TemporaryFolder folder;
    folder.write("secret.txt", "secret");
    folder.write("site/a/b/file.txt", "public");
    const auto site = folder.path / "site";
    REQUIRE(text(RegularFile::open_below(site, fs::path{"a"} / "b" / "file.txt")) == "public");
    REQUIRE_FALSE(RegularFile::open_below(site, "missing.txt"));
    REQUIRE_FALSE(RegularFile::open_below(site, "a"));
    REQUIRE_FALSE(RegularFile::open_below(folder.path / "missing", "file.txt"));

    std::error_code error;
    fs::create_symlink(folder.path / "secret.txt", site / "out.txt", error);
    if (error) {
        SKIP("this system does not let the test create links");
    }
    fs::create_directory_symlink(folder.path, site / "up");
    fs::create_directory_symlink("b", site / "a" / "c");
    REQUIRE_FALSE(RegularFile::open_below(site, "out.txt"));
    REQUIRE_FALSE(RegularFile::open_below(site, fs::path{"up"} / "secret.txt"));
    REQUIRE_FALSE(RegularFile::open_below(site, fs::path{"a"} / "c" / "file.txt"));
    REQUIRE(text(RegularFile::open(site / "out.txt")) == "secret");
}

TEST_CASE("an open file stays the same when its name is given to another", "[REQ-KISERVE-028]") {
    const TemporaryFolder folder;
    folder.write("file.txt", "old");
    folder.write("new.txt", "newer");
    const auto file = RegularFile::open(folder.path / "file.txt");
    REQUIRE(file);
    const auto version = file->version();
    std::error_code error;
    fs::rename(folder.path / "new.txt", folder.path / "file.txt", error);
    if (error) {
        SKIP("this system does not let an open file be replaced");
    }
    REQUIRE(file->version() == version);
    REQUIRE(text(file) == "old");
    REQUIRE(text(RegularFile::open(folder.path / "file.txt")) == "newer");
}

TEST_CASE("a read past the end of a file fails", "[REQ-KISERVE-028]") {
    const TemporaryFolder folder;
    folder.write("file.txt", "0123456789");
    const auto file = RegularFile::open(folder.path / "file.txt");
    REQUIRE(file);
    std::string part(4, '\0');
    REQUIRE(file->read(6, part));
    REQUIRE(part == "6789");
    REQUIRE_FALSE(file->read(7, part));
    REQUIRE_FALSE(RegularFile::open(folder.path));
}

#if !defined(_WIN32)
TEST_CASE("a folder that may be searched but not read is passed through", "[REQ-KISERVE-025]") {
    const TemporaryFolder folder;
    folder.write("site/a/file.txt", "public");
    fs::permissions(folder.path / "site", fs::perms::owner_exec);
    fs::permissions(folder.path / "site" / "a", fs::perms::owner_exec);
    const auto found = text(RegularFile::open_below(folder.path / "site", fs::path{"a"} / "file.txt"));
    fs::permissions(folder.path / "site", fs::perms::owner_all);
    fs::permissions(folder.path / "site" / "a", fs::perms::owner_all);
    REQUIRE(found == "public");
}
#endif
