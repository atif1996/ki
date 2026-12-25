#pragma once

#include <cstdint>
#include <string_view>

namespace ki::detail {

// ByteRange is what a Range header asks for of a body of known size.
struct ByteRange {
    enum class Kind : std::uint8_t {
        whole,          // no range, or one ki does not serve, such as several at once
        part,           // length bytes from first
        unsatisfiable,  // a valid range with nothing in it
    };
    Kind kind = Kind::whole;
    std::uint64_t first = 0;
    std::uint64_t length = 0;
};

[[nodiscard]] ByteRange parse_range(std::string_view header, std::uint64_t size) noexcept;

}  // namespace ki::detail
