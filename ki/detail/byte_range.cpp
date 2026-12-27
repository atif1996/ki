#include <ki/detail/byte_range.hpp>

#include <ki/detail/strings.hpp>

#include <algorithm>
#include <charconv>
#include <limits>
#include <memory>
#include <optional>

namespace ki::detail {
namespace {

bool is_digit(char c) noexcept { return c >= '0' && c <= '9'; }

// number reads a position; one too large to represent is past the end of any file.
std::optional<std::uint64_t> number(std::string_view text) noexcept {
    if (text.empty() || !std::ranges::all_of(text, is_digit)) {
        return std::nullopt;
    }
    std::uint64_t value = 0;
    const auto [end, error] = std::from_chars(std::to_address(text.begin()), std::to_address(text.end()), value);
    return error == std::errc{} ? value : std::numeric_limits<std::uint64_t>::max();
}

}  // namespace

ByteRange parse_range(std::string_view header, std::uint64_t size) noexcept {
    using Kind = ByteRange::Kind;
    constexpr std::string_view unit = "bytes=";
    const auto dash = header.find('-');
    if (!header.starts_with(unit) || dash == std::string_view::npos) {
        return {};
    }
    const auto from = sub(header, unit.size(), dash - unit.size());
    const auto to = sub(header, dash + 1);
    const auto last = number(to);
    if (from.empty()) {  // the last so many bytes
        if (!last) {
            return {};
        }
        const auto length = std::min(*last, size);
        return length == 0 ? ByteRange{.kind = Kind::unsatisfiable}
                           : ByteRange{.kind = Kind::part, .first = size - length, .length = length};
    }
    const auto first = number(from);
    if (!first || (!last && !to.empty()) || (last && *last < *first)) {
        return {};
    }
    if (*first >= size) {
        return {.kind = Kind::unsatisfiable};
    }
    const auto end = last ? std::min(*last, size - 1) : size - 1;
    return {.kind = Kind::part, .first = *first, .length = end - *first + 1};
}

}  // namespace ki::detail
