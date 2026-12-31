module ki.detail.client_address;

import std;
import ki.detail.strings;

namespace ki::detail {
namespace {

std::string_view trimmed(std::string_view text) {
    const auto first = std::min(text.find_first_not_of(" \t"), text.size());
    return sub(text, first, text.find_last_not_of(" \t") + 1 - first);
}

// items returns the items of a comma-separated header. Several headers are one list, and empty items do not count.
std::vector<std::string_view> items(const Headers& headers, std::string_view name) {
    std::vector<std::string_view> all;
    for (const auto header : headers.get_all(name)) {
        for (const auto part : std::views::split(header, ',')) {
            if (const auto item = trimmed(std::string_view{part}); !item.empty()) {
                all.push_back(item);
            }
        }
    }
    return all;
}

// parse_address reads an address alone. Windows would also take one with a port, or in octal.
std::optional<asio::ip::address> parse_address(std::string_view text) {
    std::error_code error;
    asio::ip::address address;
    if (text.contains(':')) {
        text = sub(text, 0, text.find('%'));
        if (text.find_first_not_of("0123456789abcdefABCDEF:.") != std::string_view::npos) {
            return std::nullopt;
        }
        address = asio::ip::make_address_v6(text, error);
    } else {
        const auto is_number = [](auto part) {
            const std::string_view digits{part};
            return !digits.empty() && digits.find_first_not_of("0123456789") == std::string_view::npos &&
                   (digits.size() == 1 || !digits.starts_with('0'));
        };
        auto parts = std::views::split(text, '.');
        if (std::ranges::distance(parts) != 4 || !std::ranges::all_of(parts, is_number)) {
            return std::nullopt;
        }
        address = asio::ip::make_address_v4(text, error);
    }
    return error ? std::nullopt : std::optional{plain(address)};
}

template <std::size_t N>
bool same_start(const std::array<unsigned char, N>& a, const std::array<unsigned char, N>& b, unsigned bits) {
    const auto whole = bits / 8;
    const auto rest = bits % 8;
    if (!std::ranges::equal(a | std::views::take(whole), b | std::views::take(whole))) {
        return false;
    }
    if (rest == 0) {
        return true;
    }
    const auto differ = static_cast<unsigned>(a.at(whole) ^ b.at(whole));
    return differ >> (8U - rest) == 0;
}

}  // namespace

asio::ip::address plain(const asio::ip::address& address) {
    if (address.is_v4()) {
        return address;
    }
    const auto v6 = address.to_v6();
    const auto bytes = v6.to_bytes();
    if (v6.is_v4_mapped()) {
        return asio::ip::address_v4{{bytes[12], bytes[13], bytes[14], bytes[15]}};
    }
    return asio::ip::address_v6{bytes};
}

std::expected<AddressRange, Error> AddressRange::parse(std::string_view text) {
    const auto invalid = [text] {
        return std::unexpected(Error{.message = std::format("\"{}\" is not an address or a range of addresses", text)});
    };
    const auto slash = text.find('/');
    const auto base = parse_address(sub(text, 0, slash));
    // An IPv4-mapped base would make the length ambiguous.
    if (!base || (base->is_v4() && text.contains(':'))) {
        return invalid();
    }
    const auto longest = base->is_v4() ? 32U : 128U;
    auto bits = longest;
    if (slash != std::string_view::npos) {
        const auto length = sub(text, slash + 1);
        const auto* const end = std::to_address(length.end());
        const auto [stop, error] = std::from_chars(std::to_address(length.begin()), end, bits);
        if (error != std::errc{} || stop != end || bits > longest) {
            return invalid();
        }
    }
    return AddressRange{*base, bits};
}

bool AddressRange::contains(const asio::ip::address& address) const {
    if (address.is_v4() != base_.is_v4()) {
        return false;
    }
    return address.is_v4() ? same_start(address.to_v4().to_bytes(), base_.to_v4().to_bytes(), bits_)
                           : same_start(address.to_v6().to_bytes(), base_.to_v6().to_bytes(), bits_);
}

std::expected<ProxyTrust, Error> ProxyTrust::sender(std::size_t proxies) {
    if (proxies == 0) {
        return std::unexpected(Error{.message = "ki::TrustSender needs at least one proxy"});
    }
    ProxyTrust trust;
    trust.proxies_ = proxies;
    return trust;
}

std::expected<ProxyTrust, Error> ProxyTrust::ranges(std::span<const std::string> ranges) {
    if (ranges.empty()) {
        return std::unexpected(Error{.message = "ki::TrustedProxies needs at least one address"});
    }
    ProxyTrust trust;
    for (const auto& text : ranges) {
        auto range = AddressRange::parse(text);
        if (!range) {
            return std::unexpected(std::move(range.error()));
        }
        trust.ranges_.push_back(*range);
    }
    return trust;
}

bool ProxyTrust::in_ranges(const asio::ip::address& address) const {
    return std::ranges::any_of(ranges_, [&](const AddressRange& range) { return range.contains(address); });
}

bool ProxyTrust::trusts(const asio::ip::address& peer) const { return proxies_ > 0 || in_ranges(plain(peer)); }

Client ProxyTrust::client(const asio::ip::address& peer, const Headers& headers) const {
    if (!trusts(peer)) {
        return {.address = plain(peer)};
    }
    const auto schemes = items(headers, "X-Forwarded-Proto");
    Client found{.https = !schemes.empty() && std::ranges::all_of(schemes, [](std::string_view scheme) {
                     return equals_ignore_case(scheme, "https");
                 })};

    const auto addresses = items(headers, "X-Forwarded-For");
    if (proxies_ > 0) {
        if (addresses.size() >= proxies_) {
            found.address = parse_address(addresses.at(addresses.size() - proxies_));
        }
        return found;
    }
    for (const auto text : addresses | std::views::reverse) {
        const auto address = parse_address(text);
        // What is before an address that cannot be read may be forged.
        if (!address || !in_ranges(*address)) {
            found.address = address;
            break;
        }
    }
    return found;
}

}  // namespace ki::detail
