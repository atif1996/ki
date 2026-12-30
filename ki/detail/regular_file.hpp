#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>

namespace ki::detail {

// FileVersion tells one state of a file from another.
struct FileVersion {
    std::uint64_t size = 0;
    std::chrono::sys_seconds modified{};
    std::uint32_t nanoseconds = 0;  // of modified
    bool operator==(const FileVersion&) const = default;
};

// RegularFile is a file open for reading. What it reads stays that file, whatever happens to its name.
class RegularFile {
public:
    // open opens the file at path, or returns nothing if it is not a regular file that can be read.
    static std::optional<RegularFile> open(const std::filesystem::path& path);

    // open_below opens the file at relative below folder, and returns nothing if any part of relative is a link. folder
    // must be canonical, and relative must have only plain names, spelled as the system does.
    static std::optional<RegularFile> open_below(const std::filesystem::path& folder,
                                                 const std::filesystem::path& relative);

    RegularFile(const RegularFile&) = delete;
    RegularFile& operator=(const RegularFile&) = delete;
    RegularFile(RegularFile&& other) noexcept;
    RegularFile& operator=(RegularFile&& other) noexcept;
    ~RegularFile();

    // version returns the file's version now, or nothing if it is not a regular file.
    [[nodiscard]] std::optional<FileVersion> version() const;

    // read fills all of buffer from offset on, and is false if it cannot.
    [[nodiscard]] bool read(std::uint64_t offset, std::span<char> buffer) const;

private:
#if defined(_WIN32)
    using Native = void*;
#else
    using Native = int;
#endif
    explicit RegularFile(Native native) noexcept : native_{native} {}
    static std::optional<RegularFile> regular(RegularFile file);

    Native native_;
};

}  // namespace ki::detail
