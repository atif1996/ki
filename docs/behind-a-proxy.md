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
| Others can reach ki too | `ki::TrustedProxies{{"10.0.1.0/24", "10.0.2.0/24"}}` | The ranges hold every proxy, and nobody else |
| AWS Network Load Balancer | `ki::DirectClients{}` | `preserve_client_ip.enabled` is on for the target group. For TCP, it is on by default for instance targets and off for IP targets |

**Count only your own proxies,** those that you run or pay for. You need not know what is on the user's side, such as a
company proxy or a VPN: the user's address is the one that connected to the first of your proxies.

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
| `client` is empty for every request | `proxies` is higher than the number of your own proxies, or the proxy does not add `X-Forwarded-For` or adds a port to it | Correct the number, or the proxy's settings |
| `client` is whatever a client sends in the header | Clients can reach ki without the proxy, or the proxy does not append | Close the other way in, and set the proxy to append |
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
std::vector<std::string> ranges = cloudfront_ranges();  // from your configuration
ranges.insert(ranges.end(), {"10.0.1.0/24", "10.0.2.0/24"});  // the load balancer's subnets
ki::Server server{router, {.client_address = ki::TrustedProxies{std::move(ranges)}}};
```

AWS publishes CloudFront's ranges in [ip-ranges.json](https://ip-ranges.amazonaws.com/ip-ranges.json), as the service
`CLOUDFRONT_ORIGIN_FACING`. They change, so fetch them when you deploy. If one is missing, its users have an address of
CloudFront as `client`, and ki does not warn.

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
- If some requests skip CloudFront by design, see [above](#when-requests-come-by-different-routes).

**nginx**

```nginx
proxy_http_version 1.1;
proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
```

Listen on `127.0.0.1` when the proxy is on the same machine.
