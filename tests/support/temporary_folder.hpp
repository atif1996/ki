#pragma once

#include <filesystem>
#include <format>
#include <fstream>
#include <random>
#include <string_view>

namespace ki::testing {

// TemporaryFolder is an empty folder, removed at the end.
class TemporaryFolder {
public:
    TemporaryFolder() {
        // Random, because tests that ctest starts together can read the same time.
        std::random_device random;
        path = std::filesystem::canonical(std::filesystem::temp_directory_path()) /
               std::format("ki-test-{:08x}{:08x}", random(), random());
        std::filesystem::create_directories(path);
    }
    TemporaryFolder(const TemporaryFolder&) = delete;
    TemporaryFolder& operator=(const TemporaryFolder&) = delete;
    TemporaryFolder(TemporaryFolder&&) = delete;
    TemporaryFolder& operator=(TemporaryFolder&&) = delete;
    ~TemporaryFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }

    void write(const std::filesystem::path& name, std::string_view text) const {
        std::filesystem::create_directories((path / name).parent_path());
        std::ofstream{path / name, std::ios::binary} << text;
    }

    std::filesystem::path path{};
};

}  // namespace ki::testing
