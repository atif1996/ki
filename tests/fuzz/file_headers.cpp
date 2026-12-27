// Fuzzes the readers of the headers that files are served by: any input is read or refused, and a range read lies
// within the file (REQ-KISERVE-013).

#include <ki/detail/byte_range.hpp>
#include <ki/detail/http_date.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    std::uint64_t length = 0;
    if (size < sizeof length) {
        return 0;
    }
    std::memcpy(&length, data, sizeof length);
    const std::string text{data + sizeof length, data + size};

    using ki::detail::ByteRange;
    const auto range = ki::detail::parse_range(text, length);
    if (range.kind == ByteRange::Kind::part &&
        (range.length == 0 || range.first >= length || range.length > length - range.first)) {
        std::abort();
    }
    if (const auto time = ki::detail::parse_http_date(text);
        time && !text.contains(":60 GMT") && ki::detail::http_date(*time) != text) {
        std::abort();
    }
    return 0;
}
