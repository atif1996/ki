# HTTP requirements (KIHTTP)

Requests, responses, headers, the per-request context, request targets, query strings, forms, and the
test recorder that runs handlers without a network connection.

### REQ-KIHTTP-001 — Implicit 200

When a handler has chosen no status, the first body write, or finishing the response with nothing
written, shall send status 200.

**Verification:** test.

### REQ-KIHTTP-002 — Headers locked once sent

Response headers shall not change once they are sent.

**Verification:** test.

### REQ-KIHTTP-003 — Late status and writes

A second status, or a write after the response finished, shall be reported as an error, never thrown,
and shall change nothing.

**Verification:** test.

### REQ-KIHTTP-004 — Header names and values

Header names shall match case-insensitively. Adding a value shall keep the existing values; setting a
value shall replace them.

**Verification:** test.

### REQ-KIHTTP-005 — Header validation

A header name that is not an HTTP token, or a header value containing CR, LF, NUL or any other control
character except horizontal tab, shall be rejected with an error, leaving the headers unchanged.

**Verification:** test.

### REQ-KIHTTP-006 — Per-request context

Values in a request's context shall be typed: reading a missing key, or a key stored with a different
type, shall give no value. Values shall never leak from one request to another. A key declared in a
header shall be the same key in every shared library that includes it.

**Verification:** test.

### REQ-KIHTTP-007 — Handler errors

An error returned by a handler shall reach the outermost middleware unchanged.

**Verification:** test.

### REQ-KIHTTP-008 — Test recorder

The test recorder shall run a handler without a network connection, supplying a request body and
capturing the response status, headers and body.

**Verification:** test.

### REQ-KIHTTP-009 — Request body limit

Reading a whole request body shall fail with an error when the body exceeds a limit the caller sets.

**Verification:** test.

### REQ-KIHTTP-010 — Cancellation

Cancelling a running handler shall reach the handler as a cancellation error.

**Verification:** test.

### REQ-KIHTTP-011 — Throwing handlers

A handler that throws shall leave the response valid and inspectable.

**Verification:** test.

### REQ-KIHTTP-012 — Request targets

A request target shall be accepted in origin form, in absolute form, in authority form for CONNECT
requests only, and as `*` for OPTIONS requests only. A target containing a control character, or an
absolute-form target with userinfo, shall be rejected with an error. The request shall give both the
decoded and the raw path and query.

**Verification:** test.

### REQ-KIHTTP-013 — Query strings

A query string shall be split into pairs on `&`. `+` and `%20` shall decode to a space. Repeated keys
shall keep their values in order, and a key without `=` shall have an empty value. A pair containing
`;` or an invalid escape shall be reported as an error while the valid pairs stay readable. The number
of pairs shall be limited by a configurable maximum.

**Verification:** test.

### REQ-KIHTTP-014 — Typed query access

Reading a query value as a type shall report a missing, malformed or out-of-range value as an error.
Query values shall stay readable after their collection is copied or moved.

**Verification:** test.

### REQ-KIHTTP-015 — Escaping

Escaping and then unescaping a query or path component shall give back every byte unchanged. Encoding
a query shall sort the keys and keep each key's values in order.

**Verification:** test.

### REQ-KIHTTP-016 — Form bodies

A URL-encoded body of a POST, PUT or PATCH request shall be parsed into the request's form, with body
values before query values, and into a body-only form. Other requests and content types shall parse
the query only, without an error. The body shall be limited by a configurable maximum size. A parse
error shall leave both forms empty and usable.

**Verification:** test.
