#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <string_view>

namespace ki::testing {

// TemporaryFolder is an empty folder, removed at the end.
class TemporaryFolder {
public:
    TemporaryFolder() {
        static std::atomic<int> count = 0;
        path = std::filesystem::canonical(std::filesystem::temp_directory_path()) /
               std::format("ki-test-{}-{}", std::chrono::steady_clock::now().time_since_epoch().count(), ++count);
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
