# ADR 0004: How ki serves connections

- Date: 2026-12-25
- Plan: Phase 5, T3.5
- Requirements: REQ-KISERVE-001 to REQ-KISERVE-037

## Context

The server decides who owns threads, how time limits and cancellation reach a handler, and where work that blocks runs.
Applications also run their own Asio work, and some requests carry files of hundreds of megabytes over slow links.

## Decision

- **The application owns the `io_context`** and runs it on as many threads as it likes. `Server` takes an executor.
  Each connection has its own strand, so a handler needs no locks for its request.
- **A connection carries one request, unless the application turns on `keep_alive`.** A load balancer may send several
  users' requests over one connection to ki, where a mistake about where a request ends could give one user another's
  response. Closing rules that out, for one more connection per request.
- **One read of the socket at a time, independent of who waits for it.** While a handler works on a request that has
  fully arrived, the same read notices the client leaving or takes in the next request.
- **Limits on the connection are separate from the time a handler may take,** as in Go. One timer per connection
  covers headers, idle time and stalls. It is reset when bytes move, so no transfer is ended for being long.
- **`ki::Context` carries the deadline, the cause and a `std::stop_token`,** as Go's `context.Context`. Asio already
  passes cancellation down through `co_await`, so handlers need not hand the context on.
- **A client that leaves does not cancel a write in progress.** One that closed only its sending side looks the same, and
  still gets its response.
- **Blocking work uses `asio::thread_pool`,** with no class of ki's own. Long computation counts as blocking. A handler
  starts it with `co_spawn` on a strand of the pool and awaits the result. The pool's queue has no limit; an
  application that needs one counts its own work.
- **Files are read with standard C++ on an executor the application gives,** not the server's threads.
- **llhttp runs in strict mode,** and ki refuses more than it does: folded headers, repeated lengths and codings, and
  anything after a request to upgrade.

## Alternatives considered

| Option | Why not |
|---|---|
| One `io_context` per core, each with its own acceptor | Avoids moving connections between threads, but ki would own the threads, and macOS does not balance such acceptors. The Phase 7 benchmarks can show whether it is worth it. |
| HTTP/1.0, which closes by itself; ki answers it with 505 | It ends a response of unknown length by closing, so a lost connection looks like the end. |
| A time limit on each whole transfer | Cuts off large files on slow links. |
| `asio::stream_file` | Needs io_uring on Linux and does not exist on macOS. |
| `co_await asio::post(pool, asio::use_awaitable)` for blocking work | The coroutine resumes on its own executor, so what follows runs on the server's thread. |
| A pool class in ki with a queue limit | Repeats Asio for one feature that few applications need. |
| `sendfile` | Another path for each system, and useless once TLS is in process. |

## Consequences

- An application chooses its threads and can share them, and must keep blocking work off them itself. A handler
  gives up its thread only when it awaits something unfinished; until then, connections that need the thread wait.
- A client that sends one byte at a time, just within the stall limit, can hold a connection. A limit for each request, or
  the proxy, covers that.
- A request that has not fully arrived hides the client leaving until the handler reads on.
- Every connection keeps a 16 KiB buffer, idle ones included.
