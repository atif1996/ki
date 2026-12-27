# Slow clients and the stall limit

ki ends a response when no byte has moved for `stall_timeout`, 30 s by default (REQ-KISERVE-016), and must not end one
that keeps making progress (REQ-KISERVE-017). It takes a send that the system accepts as progress. The system accepts
more only once enough of its own buffers is free, so a client can receive data for a while without ki seeing it.

These are measurements of when that ends a download. [The cloud test plan](verification/slow-clients-cloud.md) covers
what they leave open.

## Summary

| ki on | Slow network, fast reader | Fast network, slow reader |
|---|---|---|
| Linux | No download ended | Ended, once the reader is slow enough |
| macOS | Some ended, for a reason not known | Ended, once the reader is slow enough |

A load balancer that holds little of a response reads from ki only as fast as its own client does. To ki that is the
slow reader. It has not been tested.

## Slow readers

The client reads up to 64 KB, pauses, and repeats, over loopback at first. The response is two writes of 8 MB and the stall limit
is 1 s. Each cell is the downloads that ki ended as stalled.

ki on Linux (Ubuntu 26.04 in a container on macOS, kernel 6.18, GCC 15):

| Pause | As it is | Client's receive buffer 64 KB | `TCP_NOTSENT_LOWAT` 128 KB on the server |
|---|---|---|---|
| 15 ms | 0 of 20 | 0 of 20 | 0 of 20 |
| 30 ms | 0 of 20 | 0 of 20 | 0 of 20 |
| 45 ms | 20 of 20 | 20 of 20 | 0 of 20 |
| 90 ms | 20 of 20 | 20 of 20 | 0 of 20 |

ki on macOS 26.4 (Apple silicon):

| Pause | Stall limit | As it is | Client's receive buffer 64 KB | At most 64 KB for each send, as on Windows |
|---|---|---|---|---|
| 15 ms | 1 s | 0 of 10 | 0 of 10 | |
| 90 ms | 1 s | 10 of 40 | 0 of 10 | 7 of 20 |
| 45 ms | 400 ms | 18 of 30 | 0 of 10 | 17 of 20 |
| 45 ms | 4 s | 0 of 10 | | |
| 90 ms | 4 s | 0 of 10 | | |

- On macOS a sender waited up to 0.7 s between sends to a client that paused 60 ms, and one send took up to 1.6 MB.
- On macOS the client never went more than about 0.2 s between reads in the downloads that were ended and looked at.
- Linux reports a socket as writable only once about a third of a full send buffer is free
  ([Cloudflare](https://blog.cloudflare.com/the-curious-case-of-slow-downloads/)). Others measured similar steps on macOS:
  [chargewire](https://github.com/gizmodata/chargewire/pull/35),
  [cerebryte](https://github.com/diamondgate/cerebryte/pull/192).

### Over normal packets, and with the default limit

Loopback carries packets of up to 64 KB, and Linux sizes a send buffer by them, so it could differ from a network. Here
the client is in another container, over packets of at most 1280 bytes, or on the same machine as ki. A client that is
"fast first" reads 32 MB as fast as it can before it slows. Each cell is the downloads out of 3 that ki ended as stalled.

The default limit of 30 s, for 150 s, with a client that reads 16 KB at a time:

| Client | Linux, loopback | Linux to Linux | macOS, loopback | macOS to Linux |
|---|---|---|---|---|
| 50 KB/s | 0 | 0 | 0 | 0 |
| 50 KB/s, fast first | 1 | 3 | 0 | 0 |
| 12 KB/s | 3 | 3 | 3 | 0 |
| 12 KB/s, fast first | 3 | 3 | 0 | 3 |

A limit of 1 s, for 25 s, with a client that reads up to 64 KB at a time:

| Client | Linux, loopback | Linux to Linux | macOS, loopback | macOS to Linux |
|---|---|---|---|---|
| 45 ms pause | 3 | 2 | 0 | 0 |
| 45 ms pause, fast first | 3 | 3 | 0 | 0 |
| 90 ms pause | 3 | 3 | 1 | 0 |
| 90 ms pause, fast first | 3 | 3 | 3 | 1 |
| 200 ms pause | 3 | 3 | 3 | 0 |
| 200 ms pause, fast first | 3 | 3 | 3 | 3 |

- No client waited more than 1.35 s for data at the default limit, or 0.22 s at 1 s.
- Between Linux machines ki ended as many downloads as over loopback, or more, in every row but one.
- From macOS, normal packets ended fewer, except for a client that was fast first and then read 12 KB/s.

## Slow networks

The client reads as fast as it can through a link slowed by dummynet, for 240 s, with the default limit of 30 s. Every
link delays 50 ms each way. It queues 50 packets, or up to 1 MB for a long queue. ki ran in the Linux container with the
client on the Mac, and the other way round, all at once.

```
 ki on                             link     measured   time  longest silence  result
 Linux   1000 Kbit/s            0% loss     940 Kb/s  240 s            0.3 s  still going
 Linux    400 Kbit/s            0% loss     380 Kb/s  240 s            0.3 s  still going
 Linux    400 Kbit/s            1% loss     380 Kb/s  240 s            0.4 s  still going
 Linux    100 Kbit/s            0% loss      96 Kb/s  240 s            0.5 s  still going
 Linux    400 Kbit/s         long queue     379 Kb/s  240 s            0.3 s  still going
 Linux    200 Kbit/s         long queue     192 Kb/s  240 s            0.4 s  still going
 macOS   1000 Kbit/s            0% loss     658 Kb/s  141 s           31.8 s  CUT OFF  [server: ended after 4.9 s: client gone or other | ended after 89.9 s: client_stalled]
 macOS    400 Kbit/s            0% loss     265 Kb/s  240 s           46.7 s  still going
 macOS    400 Kbit/s            1% loss     389 Kb/s  240 s           12.0 s  still going
 macOS    100 Kbit/s            0% loss      93 Kb/s  240 s            2.3 s  still going
 macOS    400 Kbit/s         long queue     397 Kb/s  139 s           42.6 s  CUT OFF  [server: ended after 112.1 s: client_stalled]
 macOS    200 Kbit/s         long queue     136 Kb/s  240 s           76.1 s  still going
```

The first server's `4.9 s` is a check of the link before the test.

macOS again, for 180 s. A silence is `start+length`, in seconds:

```
== large blocks ON (as before): 4790 packets sent again, 109 retransmit timeouts (whole Mac)
                      link     measured   time  result       silences over 5 s, as start+length
  1000 Kbit/s      0% loss     798 Kb/s  117 s  CUT OFF      60+18 79+18
   400 Kbit/s      0% loss     334 Kb/s  180 s  still going  151+29
   400 Kbit/s      1% loss     390 Kb/s  180 s  still going  17+6
   100 Kbit/s      0% loss      94 Kb/s  180 s  still going  none
   400 Kbit/s   long queue     397 Kb/s  139 s  CUT OFF      82+43
   200 Kbit/s   long queue     182 Kb/s  180 s  still going  164+16
```

- ki ended the 1000 Kbit/s download at 90.3 s, although the client had received data at about 78 s. It ended the
  400 Kbit/s one with a long queue at 112.1 s, after 30 s in which the client received nothing.
- "Large blocks" are TCP segmentation offload (`net.inet.tcp.tso`). In a second round without it, ki ended the
  400 Kbit/s download with a long queue at 71.0 s, although the client had received data from about 62 s. The Mac slept from
  77 s into that round, so the rest of it shows nothing.

## Not known

- Why data stops arriving for so long from macOS. The simulated link drops packets inside the Mac that sends them, which a
  real network does not do.
- The slowest reader that the default limit of 30 s never ends. On Linux it is above 50 KB/s for one that was fast first.
- Whether a cloud load balancer reads from ki as slowly as its client does, or takes in the response ahead of it.
- What `TCP_NOTSENT_LOWAT` costs a fast download.
- How ki behaves over a real network, and behind a load balancer.
- Why the test "a slow client may take longer than the stall limit for one write" ends with "nothing arrived in time" on
  Linux, and not with a response cut short, when its client pauses for 45 ms or more.

## How the link was slowed

macOS has dummynet, set up with `dnctl` and `pfctl`. This slows what a container at `192.168.64.62` sends from port 18081:

```sh
sudo dnctl pipe 4201 config bw 400Kbit/s delay 50 queue 50 plr 0.01
echo 'dummynet in quick proto tcp from 192.168.64.62 port 18081 to any pipe 4201' | sudo pfctl -a com.apple/ki -f -
sudo pfctl -E
```

- The rules have no effect on loopback where pf skips `lo0`, as `pfctl -v -s Interfaces` shows.
- `caffeinate -i` keeps the Mac awake during a test.
- The kernel of Apple's containers has no `netem`, Linux's own tool for this.
