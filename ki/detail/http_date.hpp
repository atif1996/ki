#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

namespace ki::detail {

// http_date formats time as HTTP headers do, such as "Sun, 06 Nov 1994 08:49:37 GMT".
[[nodiscard]] std::string http_date(std::chrono::sys_seconds time);

// parse_http_date reads that form only; the two obsolete ones, which no current client sends, yield nothing.
[[nodiscard]] std::optional<std::chrono::sys_seconds> parse_http_date(std::string_view text);

}  // namespace ki::detail
