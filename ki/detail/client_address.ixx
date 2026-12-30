export module ki.detail.client_address;

import std;
import ki.asio;
import ki.http;

export namespace ki::detail {

// plain returns address without an IPv6 zone, and as IPv4 if it is IPv4-mapped, so that one client has one address.
[[nodiscard]] asio::ip::address plain(const asio::ip::address& address);

// AddressRange is a range of addresses, such as 10.0.1.0/24.
class AddressRange {
public:
    // parse reads a range or a single address.
    [[nodiscard]] static std::expected<AddressRange, Error> parse(std::string_view text);
    // contains takes a plain address.
    [[nodiscard]] bool contains(const asio::ip::address& address) const;

private:
    AddressRange(asio::ip::address base, unsigned bits) : base_{std::move(base)}, bits_{bits} {}

    asio::ip::address base_;
    unsigned bits_;
};

// Client is what is known of the user behind a request.
struct Client {
    // address has no value if a trusted proxy did not give one that can be read.
    std::optional<asio::ip::address> address{};
    bool https = false;
};

// ProxyTrust finds the user from the connected client and the headers that proxies add.
class ProxyTrust {
public:
    // The default trusts nobody.
    ProxyTrust() = default;
    [[nodiscard]] static std::expected<ProxyTrust, Error> sender(std::size_t proxies);
    [[nodiscard]] static std::expected<ProxyTrust, Error> ranges(std::span<const std::string> ranges);

    [[nodiscard]] bool trusts(const asio::ip::address& peer) const;
    [[nodiscard]] Client client(const asio::ip::address& peer, const Headers& headers) const;

private:
    [[nodiscard]] bool in_ranges(const asio::ip::address& address) const;

    std::size_t proxies_ = 0;  // how many to count, if not 0
    std::vector<AddressRange> ranges_{};
};

}  // namespace ki::detail
