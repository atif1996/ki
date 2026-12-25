#include <ki/detail/http_date.hpp>

#include <ki/detail/strings.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <memory>

namespace ki::detail {
namespace {

// std::format's %a and %b follow the locale; HTTP's names do not.
constexpr std::array<std::string_view, 7> days{"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
constexpr std::array<std::string_view, 12> months{"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                                  "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

std::optional<int> number(std::string_view digits) noexcept {
    int value = 0;
    const auto [end, error] = std::from_chars(std::to_address(digits.begin()), std::to_address(digits.end()), value);
    if (error != std::errc{} || end != std::to_address(digits.end()) || value < 0) {
        return std::nullopt;
    }
    return value;
}

}  // namespace

std::string http_date(std::chrono::sys_seconds time) {
    const auto day = std::chrono::floor<std::chrono::days>(time);
    const std::chrono::year_month_day date{day};
    const std::chrono::hh_mm_ss clock{time - day};
    return std::format("{}, {:02} {} {:04} {:02}:{:02}:{:02} GMT", days.at(std::chrono::weekday{day}.c_encoding()),
                       static_cast<unsigned>(date.day()), months.at(static_cast<unsigned>(date.month()) - 1),
                       static_cast<int>(date.year()), clock.hours().count(), clock.minutes().count(),
                       clock.seconds().count());
}

std::optional<std::chrono::sys_seconds> parse_http_date(std::string_view text) {
    if (text.size() != std::string_view{"Sun, 06 Nov 1994 08:49:37 GMT"}.size()) {
        return std::nullopt;
    }
    const auto day = number(sub(text, 5, 2));
    const auto month = std::ranges::find(months, sub(text, 8, 3));
    const auto year = number(sub(text, 12, 4));
    const auto hour = number(sub(text, 17, 2));
    const auto minute = number(sub(text, 20, 2));
    const auto second = number(sub(text, 23, 2));
    if (!day || month == months.end() || !year || !hour || !minute || !second || *hour > 23 || *minute > 59 ||
        *second > 60) {
        return std::nullopt;
    }
    const std::chrono::year_month_day date{std::chrono::year{*year},
                                           std::chrono::month{static_cast<unsigned>(month - months.begin()) + 1},
                                           std::chrono::day{static_cast<unsigned>(*day)}};
    if (!date.ok()) {
        return std::nullopt;
    }
    const auto time = std::chrono::sys_days{date} + std::chrono::hours{*hour} + std::chrono::minutes{*minute} +
                      std::chrono::seconds{*second};
    // Comparing with the only accepted spelling checks the weekday and the punctuation. http_date never writes a leap
    // second, so one is compared as the second before it.
    const bool leap = *second == 60;
    auto spelling = http_date(leap ? time - std::chrono::seconds{1} : time);
    if (leap) {
        spelling.replace(23, 2, "60");
    }
    return spelling == text ? std::optional{time} : std::nullopt;
}

}  // namespace ki::detail
