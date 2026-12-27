# Requirements

One file per area, for example `router.md` for `REQ-KIROUTE`. Areas: `KIBLD` build and packaging,
`KIHTTP` requests and responses, `KIROUTE` routing, `KILOG` logging, `KISERVE` serving connections. IDs are never reused or renumbered.

Each requirement is a `###` heading with its ID; `tools/pr_check.py` reads no other heading level.

```markdown
### REQ-KIROUTE-003 — Short title

ki shall ... (testable).

**Verification:** test | benchmark | manual | inspection | analysis — what demonstrates it.
**Notes:** rationale, open decisions.

### REQ-KIROUTE-004 — A withdrawn requirement
**Withdrawn:** replaced by REQ-KIROUTE-005. The entry and its ID stay.
```

- `test` or `benchmark`: Catch2 tests tagged with the ID, for example `[REQ-KIROUTE-003]`.
- `manual`: a procedure in `docs/verification/`.
- `inspection` or `analysis`: the PR says what a person must check.
