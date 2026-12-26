#pragma once

#include <string_view>

namespace ki {

// ContentType is the text of a Content-Type header. It is a type of its own so that a body cannot be passed in its
// place. It does not own the text, which must outlive it.
class ContentType {
public:
    explicit constexpr ContentType(std::string_view text) noexcept : text_{text} {}
    // NOLINTNEXTLINE(google-explicit-constructor,hicpp-explicit-conversions)
    constexpr operator std::string_view() const noexcept { return text_; }

private:
    std::string_view text_;
};

}  // namespace ki

// Common content types. For any other, write ki::ContentType{"..."}.
namespace ki::mime {

inline constexpr ContentType binary{"application/octet-stream"};
inline constexpr ContentType css{"text/css; charset=utf-8"};
inline constexpr ContentType csv{"text/csv; charset=utf-8"};
inline constexpr ContentType dicom{"application/dicom"};
inline constexpr ContentType dicom_json{"application/dicom+json"};
inline constexpr ContentType form{"application/x-www-form-urlencoded"};
inline constexpr ContentType html{"text/html; charset=utf-8"};
inline constexpr ContentType javascript{"text/javascript; charset=utf-8"};
inline constexpr ContentType jpeg{"image/jpeg"};
inline constexpr ContentType json{"application/json"};
inline constexpr ContentType pdf{"application/pdf"};
inline constexpr ContentType png{"image/png"};
inline constexpr ContentType svg{"image/svg+xml"};
inline constexpr ContentType text{"text/plain; charset=utf-8"};

}  // namespace ki::mime
