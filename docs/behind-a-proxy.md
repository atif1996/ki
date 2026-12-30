# Finding the user's address behind a proxy

Behind a load balancer or another proxy, the client that connects to ki is the proxy. This guide shows how to get the
user's address for each setup, and how to recognize a wrong one.

ki has no setting for trusted proxies yet ([#36](https://github.com/atif1996/ki/issues/36)). Until then, the function
below, which you copy into your application, reads the header.

## Which setup do you have?

| Setup | The user's address | Condition |
|---|---|---|
| Users connect to ki directly | `req.peer()` | Ignore `X-Forwarded-For`: the user wrote it |
| AWS Application Load Balancer | `caller(req, 1)` | Only the load balancer can reach ki |
| CloudFront, then an Application Load Balancer | `caller(req, 2)` | Also, only your distribution can reach the load balancer |
| nginx or Caddy | `caller(req, 1)` | Only the proxy can reach ki |
| AWS Network Load Balancer | `req.peer()`, if `preserve_client_ip.enabled` is on for the target group | It does not add `X-Forwarded-For`. For TCP, the setting is on by default for instance targets and off for IP targets |

The number is how many proxies each request passes through. **If the condition does not hold, anyone can forge their
address,** so do not use it for limits, allow lists or audit logs.

```cpp
// caller returns the user's address when every request comes through this many proxies, each adding the address it saw.
// Use it only if nothing can reach ki, or a proxy after the first, in another way.
std::string caller(const ki::Request& req, std::size_t proxies) {
    const auto trimmed = [](auto part) {
        return part | std::views::drop_while([](char c) { return c == ' '; }) | std::ranges::to<std::string>();
    };
    const auto headers = req.headers().get_all("X-Forwarded-For");  // several are one list
    const auto addresses = headers | std::views::join_with(',') | std::views::split(',') |
                           std::views::transform(trimmed) | std::ranges::to<std::vector>();
    if (proxies == 0 || addresses.size() < proxies) {
        return req.peer().address().to_string();  // it did not come through all of them
    }
    return addresses[addresses.size() - proxies];
}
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

One proxy, so take the last address: `caller(req, 1)` is `203.0.113.7`. `req.peer()` is `10.0.1.23`, the load balancer,
because that is who connected to ki.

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

Two proxies, so take the second address from the end: `caller(req, 2)` is `203.0.113.7`.

### When the user forges the header

The user sends `X-Forwarded-For: 1.2.3.4` to the load balancer, to look like someone else. The load balancer keeps it
and adds the address it saw after it:

```
X-Forwarded-For: 1.2.3.4, 203.0.113.7
                 │        └─ added by the load balancer: the user
                 └─ sent by the user: forged
```

`caller(req, 1)` is still `203.0.113.7`. This is why it counts from the end: your proxies wrote the last addresses, and
anyone could have written the ones before them. **Never take the first address.**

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
- If some requests skip CloudFront by design, one number does not fit all of them.

**nginx**

```nginx
proxy_http_version 1.1;
proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
```

Listen on `127.0.0.1` when the proxy is on the same machine.

## Signs of a wrong setup

ki does not report a wrong setup, so check the address after each change to the proxies.

| What you see | Cause | Fix |
|---|---|---|
| Every line of the access log has the same private `peer`, such as `10.0.1.23` | Expected behind a proxy: `peer` is the proxy | Use `caller` for the user |
| `caller` returns the load balancer's address | There are fewer addresses in the header than the number given: the number is too high, the request skipped a proxy, or the proxy does not add the header | Correct the number, or make the proxy append |
| `caller` returns an address of CloudFront | The number is too low | Count CloudFront too |
| `caller` returns whatever a client sends in the header | Clients can reach ki without the proxy, or the proxy does not append | Close the other way in, and set the proxy to append |
| A limit by address blocks everyone at once | It uses `req.peer()`, which all users share | Use `caller` |

To check, add a route that answers with what `caller` returns, here for one proxy:

```cpp
router.get("/caller", [](ki::Request& req, ki::Response& res) -> asio::awaitable<ki::Result> {
    co_return co_await res.text(caller(req, 1));
});
```

Then send a forged header through the proxy. The answer must be your own address, not `1.2.3.4`:

```sh
curl -H 'X-Forwarded-For: 1.2.3.4' https://app.example.com/caller
```
