export module ki:client_address;

import std;
import :handler;

export namespace ki {

// DirectClients says that users connect to ki without a proxy. The connected client is the user.
struct DirectClients {};

// TrustSender says that whoever connects to ki is a proxy, whatever its address. Use it only if nothing but your proxy
// can reach ki, for example because of an AWS security group. Otherwise anyone can forge their address.
struct TrustSender {
    // proxies is how many addresses your own proxies add to X-Forwarded-For. Most add one each, so it is 2 for
    // CloudFront and an AWS load balancer, but Google Cloud's load balancer adds two. If it is too high, anyone can
    // forge their address.
    std::size_t proxies = 1;
};

// TrustedProxies names the proxies whose X-Forwarded-For and X-Forwarded-Proto ki believes. The user is the last
// address in X-Forwarded-For that is not one of them.
struct TrustedProxies {
    // ranges holds addresses and ranges, such as "10.0.1.7" and "10.0.1.0/24".
    std::vector<std::string> ranges{};
};

// ClientAddress is how ki finds the user's address and scheme; docs/behind-a-proxy.md shows which to use. Without a
// choice, the connected client is the user, and ki warns if a request has X-Forwarded-For.
using ClientAddress = std::variant<std::monostate, DirectClients, TrustSender, TrustedProxies>;

// require_https answers 403 unless a proxy that ServerOptions::client_address trusts says that the user came over
// HTTPS.
[[nodiscard]] Middleware require_https();

}  // namespace ki
