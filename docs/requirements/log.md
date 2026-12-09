# Logging requirements (KILOG)

Structured logging: loggers, levels, bound attributes, and the sinks that write records.

### REQ-KILOG-001 — Level filtering

A record below the logger's minimum level shall be neither formatted nor written. A disabled sink shall
drop records of every level.

**Verification:** test.

### REQ-KILOG-002 — Text format

The text format shall write one line per record, with each attribute as `key=value` and values quoted
where needed.

**Verification:** test.

### REQ-KILOG-003 — JSON format

The JSON format shall write each record as one JSON object on its own line, which parses back to the
record's fields. Non-finite numbers shall be written as strings.

**Verification:** test.

### REQ-KILOG-004 — Escaping

Both formats shall escape control characters and quotes, so that a record never spans more than one
line.

**Verification:** test.

### REQ-KILOG-005 — Bound attributes

Attributes bound to a logger shall appear on every record it writes and on none of its parent's. The
logger shall own the storage of its bound attributes.

**Verification:** test.

### REQ-KILOG-006 — Sink failure

A sink that cannot write shall report an error. Logging shall never throw.

**Verification:** test.

### REQ-KILOG-007 — Asynchronous sink never blocks

An asynchronous sink shall never block the caller. When its queue is full, it shall drop records and
count them.

**Verification:** test.

### REQ-KILOG-008 — Borrowed strings

An asynchronous sink shall copy borrowed strings before the logging call returns.

**Verification:** test.

### REQ-KILOG-009 — Flush on destruction

Destroying an asynchronous sink shall write every record queued before it.

**Verification:** test.

### REQ-KILOG-010 — Concurrent logging

Records logged concurrently shall be written whole, never interleaved.

**Verification:** test.
