# Test plan: slow clients in the cloud

Verifies REQ-KISERVE-016 and REQ-KISERVE-017 behind a load balancer and over a real network, which
[the local measurements](../slow-clients.md) do not cover. It has not been run.

## Questions

1. Does ki on Linux end a download that its client is still receiving, when a load balancer stands between them?
2. Does it over a real network, without a load balancer?
3. If so, does `TCP_NOTSENT_LOWAT` prevent it, and what does it cost a fast download?

## Setup

- **Server:** one Linux virtual machine with Ubuntu 26.04, as in CI, with root access.
- **ki:** two builds of one program that serves 256 MB of generated data: ki as it is, and ki with `TCP_NOTSENT_LOWAT` at
  128 KB. Both use the default limits, and log when a response ends, and its cause.
- **Load balancer:** nginx, in the two ways that differ most: `proxy_buffering on`, its default, which takes in much of a
  response ahead of the client, and `proxy_buffering off`, which holds little. Both need `proxy_http_version 1.1`. Then the one that production will use.
- **Client:** a program that reads as fast as it can, and records the time and size of each read. Another that pauses between
  reads.
- **Access:** the cloud firewall lets in only the tester's address, because ki has neither TLS nor login. The data is
  generated, never real.

ki listens on `127.0.0.1` for the load balancer. Only for the tests without one does it listen on a public port.

## Tests

Each runs for 10 minutes, five times, with both builds of ki. Simulated links can run at once, each with its own port.

| # | Path | Client's network | Answers |
|---|---|---|---|
| 1 | nginx, `proxy_buffering off` | Simulated: 100, 200, 400 and 1000 Kbit/s | 1 |
| 2 | nginx, `proxy_buffering on` | Simulated, the same | 1 |
| 3 | Straight to ki | Simulated: the same, and 400 Kbit/s with 1% loss, with 300 ms delay, and with a 1 MB queue | 2 |
| 4 | Straight to ki, and nginx with `proxy_buffering off` | Real: Wi-Fi, and a phone's hotspot with a weak signal | 1, 2 |
| 5 | Straight to ki | Fast, from the same region and from a distant one | 3 |
| 6 | Straight to ki | A client that stops reading | The limit still works |

- **Simulated links** use `tc netem` between network namespaces on the server: the client's, a router's and the server's.
  The delay, loss and rate are set in the router's namespace, so that packets are not dropped inside the sender.
- **Tests 1 to 3 can run first on one machine,** with any Linux kernel that has `netem`.
- **Check the link before each test:** a download must run within 20% of the rate that was set.

## What to record

- From the client: bytes, how it ended, and every silence over 5 s, with its start and length.
- From ki: when each response ended and its cause.
- From the server, each second: `ss -tino` for ki's connections, which shows how much waits to be sent.
- The versions of ki, the kernel and the load balancer, its configuration, and the commands used.

## Results that decide

ki **ended a download wrongly** if its cause was `client_stalled` and the client, or in front of it the load balancer, had
taken data from ki in the 30 s before.

| Result | Then |
|---|---|
| Neither build ends a download wrongly | ki stays as it is. The findings are recorded, with the slowest rate tested |
| Only ki as it is does | `TCP_NOTSENT_LOWAT` goes into ki, with a requirement and a test, if test 5 is no more than 5% slower with it and test 6 passes |
| Both do | ki needs another measure of progress, such as how much still waits in the send queue (`SIOCOUTQ`) |

Test 6 passes if ki ends the response 30 to 35 s after the last byte that the system accepted.

## To decide before the test

- The cloud provider and region.
- The load balancer that production will use. An AWS Application Load Balancer can only be tested in AWS.
