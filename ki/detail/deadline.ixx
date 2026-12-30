export module ki.detail.deadline;

import std;

export namespace ki::detail {

// deadline_after is limit from now, or the last possible time when limit reaches past it.
[[nodiscard]] inline std::chrono::steady_clock::time_point deadline_after(
    std::chrono::steady_clock::duration limit) noexcept {
    constexpr auto last = std::chrono::steady_clock::time_point::max();
    const auto now = std::chrono::steady_clock::now();
    return limit > last - now ? last : now + limit;
}

}  // namespace ki::detail
