# Finding the user's address behind a proxy

Behind a load balancer or another proxy, the client that connects to ki is the proxy. Set
`ki::ServerOptions::client_address` to tell ki how to find the user. Then `req.client()` and `client` in the access log
are the user's address, and `ki::require_https` works.

## Which setting do you need?

| Setup | `client_address` | Condition |
|---|---|---|
| Users connect to ki directly | `ki::DirectClients{}` | |
| AWS Application Load Balancer, nginx or Caddy | `ki::TrustSender{}` | Only the proxy can reach ki |
| CloudFront, then an Application Load Balancer | `ki::TrustSender{.proxies = 2}` | Also, only your distribution can reach the load balancer |
| Some requests through CloudFront, others straight to the load balancer | `ki::TrustedProxies{ranges}`, with the load balancer's subnets and CloudFront's ranges; see [below](#when-requests-come-by-different-routes) | Only the load balancer can reach ki |
| Another CDN, or the load balancer of Google Cloud or Azure | See [other CDNs and clouds](#other-cdns-and-clouds): some do not add exactly one address | |
| Others can reach ki too | `ki::TrustedProxies{{"10.0.1.0/24", "10.0.2.0/24"}}` | The ranges hold every proxy, and nobody else |
| AWS Network Load Balancer | `ki::DirectClients{}` | `preserve_client_ip.enabled` is on for the target group. For TCP, it is on by default for instance targets and off for IP targets |

**Count only your own proxies,** those that you run or pay for, and most add one address each; see [other CDNs and
clouds](#other-cdns-and-clouds) for those that do not. You need not know what is on the user's side, such as a company
proxy or a VPN: the user's address is the one that connected to the first of your proxies.

```
company proxy  ──►  CloudFront  ──►  load balancer  ──►  ki
└─ not yours        └─ yours: 1      └─ yours: 2
```

For example, behind an Application Load Balancer:

```cpp
ki::Server server{router, {.client_address = ki::TrustSender{}}};
```

**If the condition does not hold, anyone can forge their address.** `TrustSender` believes whoever connects, so it needs
no addresses, and suits load balancers whose addresses change. `TrustedProxies` believes only the addresses it lists.

`req.client()` is empty when a trusted proxy did not give an address that can be read, as with a load balancer's own
health checks. Treat that as unknown, not as trusted. `req.peer()` is always the client that connected, and
`X-Forwarded-For` stays in `req.headers()` as it was received.

## Warnings to watch for

ki reports each problem once, through `ServerOptions::on_error`, so set that and write it to your log.

| Message | Cause | Fix |
|---|---|---|
| `X-Forwarded-For from 10.0.1.23 is not used, because ServerOptions::client_address is not set. If it is from your proxy, set ki::TrustSender or ki::TrustedProxies. See docs/behind-a-proxy.md` | You are behind a proxy and did not say so. Every user has the proxy's address | Set `client_address` as in the table above. If there is no proxy, a client sent the header: set `ki::DirectClients{}` |
| `X-Forwarded-For from 10.0.1.23 is not used, because that address is not in ki::TrustedProxies. If it is your proxy, add it. See docs/behind-a-proxy.md` | The proxy's address is missing from the list, or someone reached ki without the proxy | If the address is your proxy's, add its range. If not, close that way in |

An invalid setting, such as `"10.0.1.0/240"`, is an error from `listen`.

Some mistakes give no warning:

| What you see | Cause | Fix |
|---|---|---|
| `client` is an address of CloudFront | `proxies` is lower than the number of your own proxies | Count CloudFront too |
| `client` is the public address of a Google Cloud load balancer | It adds two addresses | Set `.proxies = 2` |
| `client` is empty, and is `1.2.3.4` in the check below | `proxies` is too high. **Anyone can forge their address** | Lower it to what your own proxies add |
| `client` is empty for every request, also in the check below | The proxy does not add `X-Forwarded-For`, or adds a port to it | Correct the proxy's settings |
| `client` is whatever a client sends in the header | Clients can reach ki without the proxy, or the proxy does not append | Close the other way in, and set the proxy to append |
| `require_https` lets a request without HTTPS through | The proxy passes on the client's `X-Forwarded-Proto` | Set the proxy to replace it |
| `require_https` answers 403 to everyone | `client_address` is not set, or the proxy does not send `X-Forwarded-Proto` | Set them |

To check, send a forged header through the proxy, and look at `client` in the access log. It must be your own address,
not `1.2.3.4`:

```sh
curl -H 'X-Forwarded-For: 1.2.3.4' https://app.example.com/
```

## What ki receives

A proxy opens its own connection to the next server, so the next server no longer sees who connected to the proxy. To
pass that on, the proxy writes the address **it** saw at the end of `X-Forwarded-For`.

The examples use these addresses:

| Who | Address |
|---|---|
| The user | `203.0.113.7` |
| CloudFront | `198.51.100.9` |
| The load balancer | `10.0.1.23` |

### Through a load balancer

```
user  ──►  load balancer  ──►  ki
```

1. The user connects to the load balancer, without the header.
2. The load balancer saw the user, so it adds the user's address.

```
X-Forwarded-For: 203.0.113.7
                 └─ added by the load balancer: the user
```

One proxy, so ki takes the last address: with `TrustSender{}`, `req.client()` is `203.0.113.7`. `req.peer()` is
`10.0.1.23`, the load balancer, because that is who connected to ki.

### Through CloudFront and a load balancer

```
user  ──►  CloudFront  ──►  load balancer  ──►  ki
```

1. CloudFront saw the user, so it adds the user's address.
2. The load balancer saw CloudFront, so it adds CloudFront's address after it.

```
X-Forwarded-For: 203.0.113.7, 198.51.100.9
                 │            └─ added by the load balancer: CloudFront
                 └─ added by CloudFront: the user
```

Two proxies, so ki takes the second address from the end: with `TrustSender{.proxies = 2}`, `req.client()` is
`203.0.113.7`. With `TrustedProxies`, ki goes back from the end past every address in the list, so the list must have
CloudFront's ranges too.

### When requests come by different routes

If some requests come through CloudFront and others straight to the load balancer, no number of proxies is right for
both, and a wrong one is not safe:

| Request | `X-Forwarded-For` at ki | `.proxies = 1` | `.proxies = 2` |
|---|---|---|---|
| Through CloudFront | `203.0.113.7, 198.51.100.9` | CloudFront: wrong | The user |
| Straight to the load balancer | `203.0.113.7` | The user | Empty |
| Straight to the load balancer, with a forged header | `1.2.3.4, 203.0.113.7` | The user | **`1.2.3.4`: forged** |

If you do not need the direct route, close it, and use `.proxies = 2`. If you do, list your proxies. ki goes back from
the end and stops at the first address that is not one of them, which is right for each of these requests:

```cpp
// CloudFront's ranges and the load balancer's subnets, from your configuration.
ki::Server server{router, {.client_address = ki::TrustedProxies{ranges_from_env()}}};
```

[Passing the ranges to ki](#passing-the-ranges-to-ki) has `ranges_from_env`, and a script that sets what it reads.

The AWS CLI, any AWS SDK and Terraform can get both lists:

| Ranges | AWS CLI | SDK calls |
|---|---|---|
| CloudFront's | `aws ec2 get-managed-prefix-list-entries --prefix-list-id pl-...` | `DescribeManagedPrefixLists` finds the ID of `com.amazonaws.global.cloudfront.origin-facing`, and of `com.amazonaws.global.ipv6.cloudfront.origin-facing` if you use IPv6. `GetManagedPrefixListEntries` returns the ranges, at most 100 a page |
| The load balancer's subnets | `aws ec2 describe-subnets --subnet-ids subnet-...` | `DescribeLoadBalancers` lists the subnets. `DescribeSubnets` returns their ranges |

- ki reads the list when the server is made. CloudFront's ranges change, so deploy or restart from time to time. If one
  is missing, its users have an address of CloudFront as `client`, and ki does not warn.
- Without AWS credentials, use [ip-ranges.json](https://ip-ranges.amazonaws.com/ip-ranges.json), service
  `CLOUDFRONT_ORIGIN_FACING`.

To see which route a request took, for example to find out whether CloudFront causes a problem, look for `X-Amz-Cf-Id`
in `req.headers()`: CloudFront adds it. A client can send it too, so use it to investigate, not to decide what to allow.

### When the user forges the header

The user sends `X-Forwarded-For: 1.2.3.4` to the load balancer, to look like someone else. The load balancer keeps it
and adds the address it saw after it:

```
X-Forwarded-For: 1.2.3.4, 203.0.113.7
                 │        └─ added by the load balancer: the user
                 └─ sent by the user: forged
```

`req.client()` is still `203.0.113.7`. This is why ki counts from the end: your proxies wrote the last addresses, and
anyone could have written the ones before them. **If you read the header yourself, never take the first address.**

### An extra address is not proof of forgery

An address before those that your proxies added is unverified, not necessarily forged. A company's web proxy can add its
employee's internal address, and the header then looks the same:

```
X-Forwarded-For: 10.20.30.40, 203.0.113.7
                 │            └─ added by the load balancer: the company's public address
                 └─ added by the company's web proxy, or forged: ki cannot tell
```

- Do not block a user for sending the header. `req.client()` is right in both cases.
- NAT does not write this header. It changes the address of the connection, so your proxy sees the public address, and
  the internal one never reaches ki.
- Everyone behind the same NAT or company proxy has the same `req.client()`. Allow for that in limits by address, or
  limit by account.

## Passing the ranges to ki

Get the ranges when you deploy, and give them to the application as configuration, here in `TRUSTED_PROXIES`. ki does
not call a cloud's API, so the application needs no permissions for it, and starts even if that API does not answer.

- **Your load balancer's subnets** are in your own configuration, such as Terraform. They rarely change, so write them
  down.
- **The CDN's ranges** change, so fetch them each time.

```sh
#!/usr/bin/env bash
set -euo pipefail

subnets="10.0.1.0/24,10.0.2.0/24"  # the load balancer's

# CloudFront. For IPv6, do the same with com.amazonaws.global.ipv6.cloudfront.origin-facing.
list=$(aws ec2 describe-managed-prefix-lists --query 'PrefixLists[0].PrefixListId' --output text \
  --filters Name=prefix-list-name,Values=com.amazonaws.global.cloudfront.origin-facing)
cdn=$(aws ec2 get-managed-prefix-list-entries --prefix-list-id "$list" --output json |
  jq -er '[.Entries[].Cidr] | select(length > 0) | join(",")')

# Or Cloudflare:
# cdn=$(curl -fsS https://api.cloudflare.com/client/v4/ips |
#   jq -er '[.result.ipv4_cidrs[], .result.ipv6_cidrs[]] | select(length > 0) | join(",")')

echo "TRUSTED_PROXIES=$subnets,$cdn"  # give this to the application, for example in its env file
```

The script fails if it gets no ranges, so that a deployment does not go out without them. The application reads the
variable:

```cpp
std::vector<std::string> ranges_from_env() {
    const char* const text = std::getenv("TRUSTED_PROXIES");
    if (text == nullptr) {
        return {};
    }
    return std::string_view{text} | std::views::split(',') |
           std::views::transform([](auto part) { return std::string{std::string_view{part}}; }) |
           std::ranges::to<std::vector>();
}
```

If the variable is missing or empty, or has something that is not a range, `listen` returns an error, so the application
does not run with a wrong setting. MSVC warns of `std::getenv` (C4996); if warnings are errors in your build, turn that
one off for the file, with `/wd4996`.

## Other CDNs and clouds

The choice is the same as for CloudFront: a number if there is one route, and a list if there are several. What differs
is what each provider adds to `X-Forwarded-For`:

| Provider | Addresses it adds | Its own addresses, for `TrustedProxies` | Header that shows the route |
|---|---|---|---|
| CloudFront | 1 | `CLOUDFRONT_ORIGIN_FACING` in [ip-ranges.json](https://ip-ranges.amazonaws.com/ip-ranges.json) | `X-Amz-Cf-Id` |
| Cloudflare | 1 | [cloudflare.com/ips](https://www.cloudflare.com/ips/) | [`CF-Ray`](https://developers.cloudflare.com/fundamentals/reference/http-headers/) |
| Fastly | [1, or 2 with shielding](https://www.fastly.com/documentation/reference/http/http-headers/X-Forwarded-For/), and none for a connection without TLS | [public-ip-list](https://api.fastly.com/public-ip-list) | |
| Azure Front Door | [1](https://learn.microsoft.com/en-us/azure/frontdoor/front-door-http-headers-protocol) | The service tag `AzureFrontDoor.Backend` | `X-Azure-Ref` |
| Azure Application Gateway | [1, with a port](https://learn.microsoft.com/en-us/azure/application-gateway/how-application-gateway-works) | Its subnet | |
| Google Cloud external Application Load Balancer, with or without Cloud CDN | [**2**: the user's, then its own](https://docs.cloud.google.com/load-balancing/docs/https#x-forwarded-for_header) | Its public address, and [the ranges it connects from](https://docs.cloud.google.com/load-balancing/docs/firewall-rules) | |
| Akamai | Check yours: its documentation does not say exactly | The list from Site Shield | |

Each of these can be fetched [when you deploy](#passing-the-ranges-to-ki):

| Provider | Where to get its addresses | Login |
|---|---|---|
| Cloudflare | `GET https://api.cloudflare.com/client/v4/ips`: `ipv4_cidrs` and `ipv6_cidrs` in `result` | No |
| Fastly | `GET https://api.fastly.com/public-ip-list`: `addresses` and `ipv6_addresses` | No |
| Azure Front Door | The [Service Tag Discovery API](https://learn.microsoft.com/en-us/azure/virtual-network/service-tags-overview), or `az network list-service-tags`: the tag `AzureFrontDoor.Backend`. The same page has a JSON file to download without a login | Yes |
| Google Cloud | `IPAddress` of the load balancer's [forwarding rule](https://docs.cloud.google.com/compute/docs/reference/rest/v1/globalForwardingRules/get). The ranges it connects from are [in its documentation](https://docs.cloud.google.com/load-balancing/docs/firewall-rules); for a regional load balancer, they are your proxy-only subnet | Yes |
| Akamai, with Site Shield | [Get a map](https://techdocs.akamai.com/site-shield/reference/get-map) in the Site Shield API: `currentCidrs`, and `proposedCidrs` for a coming change | Yes |

`.proxies` is the sum of what your proxies add, which is usually their number. For Cloudflare and an AWS load balancer
it is 2.

- **Google Cloud:** one load balancer needs `.proxies = 2`. With 1, every user has the load balancer's own address.
- **Azure Application Gateway:** ki does not read an address with a port, so `req.client()` is empty. Add a
  [rewrite rule](https://learn.microsoft.com/en-us/azure/application-gateway/rewrite-http-headers-url) that sets
  `X-Forwarded-For` to `{var_add_x_forwarded_for_proxy}`.
- **Fastly:** accept only TLS from users, and use TLS to your origin. Without it, Fastly leaves its address out, and the
  user can forge theirs. With shielding, use a list, because the number depends on the route.
- **A CDN's addresses are shared by all its customers.** Someone else's account can reach your load balancer from them,
  and may send any header. If the address decides what a user may do, also check that requests come from your own
  account: with
  [Authenticated Origin Pulls](https://developers.cloudflare.com/ssl/origin-configuration/authenticated-origin-pull/) for
  Cloudflare, [`X-Azure-FDID`](https://learn.microsoft.com/en-us/azure/frontdoor/origin-security) for Azure Front Door,
  or a secret header that the CDN adds.

ki reads only `X-Forwarded-For`, not a CDN's own header such as `CF-Connecting-IP` or `True-Client-IP`. Requests that do
not come through the CDN can forge those.

## Setting up the proxy

**AWS Application Load Balancer**

- Let ki's security group accept its port only from the load balancer's security group. The load balancer's addresses
  change, and AWS keeps track of them for this rule.
- Leave `routing.http.xff_header_processing.mode` at `append`, the default. With `preserve`, the whole header is what
  the client sent.
- Leave `routing.http.xff_client_port.enabled` off, the default, so that addresses come without a port.

**CloudFront in front of it**

- Make sure that the load balancer can be reached only through your distribution, for example with a
  [VPC origin](https://docs.aws.amazon.com/AmazonCloudFront/latest/DeveloperGuide/private-content-vpc-origins.html).
  Otherwise, a request sent straight to the load balancer can forge the user's address.
- For `require_https`, set the viewer protocol policy to redirect HTTP to HTTPS or to allow only HTTPS, and let
  CloudFront connect to the load balancer over HTTPS. The load balancer reports how CloudFront connected, not how the
  user did: a user on HTTP would pass if CloudFront used HTTPS, and one on HTTPS would get 403 if it used HTTP.
- If some requests skip CloudFront by design, see [above](#when-requests-come-by-different-routes).

**nginx**

```nginx
proxy_http_version 1.1;
proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
proxy_set_header X-Forwarded-Proto $scheme;
```

- **The proxy that ends TLS must replace the client's `X-Forwarded-Proto`.** nginx passes it on unless you set it, and
  then anyone can get past `require_https` without HTTPS.
- If a proxy in front of nginx ends TLS, `$scheme` is `http`. Leave that line out, and let only that proxy reach nginx.
- Listen on `127.0.0.1` when the proxy is on the same machine.
