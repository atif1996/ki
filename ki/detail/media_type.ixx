export module ki.detail.media_type;

import std;
import ki.http;

export namespace ki::detail {

// media_type returns the lowercased type/subtype of a Content-Type value after checking its parameters, as
// Go's mime.ParseMediaType does; an empty parameter value is an error.
std::expected<std::string, Error> media_type(std::string_view value);

}  // namespace ki::detail
