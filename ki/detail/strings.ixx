export module ki.detail.strings;

import std;

export namespace ki::detail {

// sub is std::string_view::substr without exceptions: a position or count past the end is clamped.
[[nodiscard]] constexpr std::string_view sub(std::string_view text, std::size_t pos,
                                             std::size_t count = std::string_view::npos) noexcept {
    // Not std::views::drop and take, which are not noexcept: https://github.com/llvm/llvm-project/issues/237594.
    text.remove_prefix(std::min(pos, text.size()));
    text.remove_suffix(text.size() - std::min(count, text.size()));
    return text;
}

// ascii_lower also takes the wide characters of a Windows path.
template <typename Char>
[[nodiscard]] constexpr Char ascii_lower(Char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<Char>(c - 'A' + 'a') : c;
}

[[nodiscard]] constexpr bool equals_ignore_case(std::string_view a, std::string_view b) noexcept {
    return std::ranges::equal(a, b, [](char x, char y) { return ascii_lower(x) == ascii_lower(y); });
}

}  // namespace ki::detail
