#include <ki/detail/regular_file.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string>
#include <utility>

#if defined(_WIN32)
#if !defined(NOMINMAX)
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#endif

namespace ki::detail {

namespace fs = std::filesystem;

#if defined(_WIN32)

namespace {

// closed marks a RegularFile that was moved from. CreateFileW returns INVALID_HANDLE_VALUE, never null, when it fails.
constexpr void* closed = nullptr;

void close_native(void* native) { ::CloseHandle(native); }

void* open_native(const fs::path& path, DWORD access, DWORD flags) {
    // All sharing is allowed, so that a file can be renamed or deleted while it is served.
    void* const native = ::CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                       nullptr, OPEN_EXISTING, flags, nullptr);
    return native == INVALID_HANDLE_VALUE ? closed : native;
}

// final_path is where an open file really is, with every link resolved, or empty.
std::wstring final_path(void* native) {
    // A volume without a drive letter or folder has only the second kind of name.
    for (const DWORD kind : {DWORD{VOLUME_NAME_DOS}, DWORD{VOLUME_NAME_NT}}) {
        std::wstring name(MAX_PATH, L'\0');
        auto size = ::GetFinalPathNameByHandleW(native, name.data(), static_cast<DWORD>(name.size()), kind);
        if (size >= name.size()) {
            name.resize(size);
            size = ::GetFinalPathNameByHandleW(native, name.data(), static_cast<DWORD>(name.size()), kind);
        }
        if (size > 0 && size < name.size()) {
            name.resize(size);
            return name;
        }
    }
    return {};
}

}  // namespace

std::optional<RegularFile> RegularFile::open(const fs::path& path) {
    return regular(RegularFile{open_native(path, GENERIC_READ, FILE_ATTRIBUTE_NORMAL)});
}

std::optional<RegularFile> RegularFile::open_below(const fs::path& folder, const fs::path& relative) {
    // Windows has no call that opens a path without following links, so check where the open file is.
    const RegularFile root{open_native(folder, 0, FILE_FLAG_BACKUP_SEMANTICS)};
    if (root.native_ == closed) {
        return std::nullopt;
    }
    const auto root_path = final_path(root.native_);
    auto file = open(folder / relative);
    if (!file || root_path.empty() || final_path(file->native_) != (fs::path{root_path} / relative).native()) {
        return std::nullopt;
    }
    return file;
}

std::optional<FileVersion> RegularFile::version() const {
    BY_HANDLE_FILE_INFORMATION info{};
    if (::GetFileType(native_) != FILE_TYPE_DISK || ::GetFileInformationByHandle(native_, &info) == 0 ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return std::nullopt;
    }
    const auto join = [](DWORD high, DWORD low) { return (std::uint64_t{high} << 32U) | low; };
    // A FILETIME counts 100 ns steps from 1601.
    constexpr std::uint64_t steps = 10'000'000;
    constexpr std::chrono::seconds from_1601_to_1970{11'644'473'600};
    const auto time = join(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime);
    return FileVersion{
        .size = join(info.nFileSizeHigh, info.nFileSizeLow),
        .modified = std::chrono::sys_seconds{std::chrono::seconds{time / steps} - from_1601_to_1970},
        .nanoseconds = static_cast<std::uint32_t>(time % steps * 100),
    };
}

bool RegularFile::read(std::uint64_t offset, std::span<char> buffer) const {
    while (!buffer.empty()) {
        OVERLAPPED at{};
        at.Offset = static_cast<DWORD>(offset);
        at.OffsetHigh = static_cast<DWORD>(offset >> 32U);
        const auto size = static_cast<DWORD>(std::min(buffer.size(), std::size_t{1} << 30U));
        DWORD got = 0;
        if (::ReadFile(native_, buffer.data(), size, &got, &at) == 0 || got == 0) {
            return false;
        }
        offset += got;
        buffer = buffer.subspan(got);
    }
    return true;
}

#else

namespace {

constexpr int closed = -1;

// O_NONBLOCK keeps a pipe from blocking the open; it does nothing to a regular file.
constexpr int file_flags = O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY;

// Passing through a folder needs only permission to search it, not to read it.
#if defined(O_PATH)
constexpr int folder_flags = O_PATH | O_DIRECTORY | O_CLOEXEC;
#elif defined(O_SEARCH)
constexpr int folder_flags = O_SEARCH | O_DIRECTORY | O_CLOEXEC;
#else
constexpr int folder_flags = O_RDONLY | O_DIRECTORY | O_CLOEXEC;
#endif

void close_native(int native) { ::close(native); }

}  // namespace

std::optional<RegularFile> RegularFile::open(const fs::path& path) {
    return regular(RegularFile{::open(path.c_str(), file_flags)});
}

std::optional<RegularFile> RegularFile::open_below(const fs::path& folder, const fs::path& relative) {
    // One name at a time, because O_NOFOLLOW refuses a link only in the last one.
    RegularFile at{::open(folder.c_str(), folder_flags)};
    for (auto name = relative.begin(); at.native_ != closed && name != relative.end(); ++name) {
        const auto flags = std::next(name) == relative.end() ? file_flags : folder_flags;
        at = RegularFile{::openat(at.native_, name->c_str(), flags | O_NOFOLLOW)};
    }
    return regular(std::move(at));
}

std::optional<FileVersion> RegularFile::version() const {
    struct stat info{};
    if (::fstat(native_, &info) != 0 || !S_ISREG(info.st_mode)) {
        return std::nullopt;
    }
#if defined(__APPLE__)
    const auto time = info.st_mtimespec;
#else
    const auto time = info.st_mtim;
#endif
    return FileVersion{
        .size = static_cast<std::uint64_t>(info.st_size),
        .modified = std::chrono::sys_seconds{std::chrono::seconds{time.tv_sec}},
        .nanoseconds = static_cast<std::uint32_t>(time.tv_nsec),
    };
}

bool RegularFile::read(std::uint64_t offset, std::span<char> buffer) const {
    while (!buffer.empty()) {
        const auto got = ::pread(native_, buffer.data(), buffer.size(), static_cast<off_t>(offset));
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got <= 0) {
            return false;
        }
        offset += static_cast<std::uint64_t>(got);
        buffer = buffer.subspan(static_cast<std::size_t>(got));
    }
    return true;
}

#endif

RegularFile::RegularFile(RegularFile&& other) noexcept : native_{std::exchange(other.native_, closed)} {}

RegularFile& RegularFile::operator=(RegularFile&& other) noexcept {
    std::swap(native_, other.native_);
    return *this;
}

RegularFile::~RegularFile() {
    if (native_ != closed) {
        close_native(native_);
    }
}

std::optional<RegularFile> RegularFile::regular(RegularFile file) {
    return file.native_ != closed && file.version() ? std::optional{std::move(file)} : std::nullopt;
}

}  // namespace ki::detail
