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
**Withdrawn:** replaced by REQ-KIROUTE-005. Its ID and title stay.
```

A requirement can be edited or deleted until a full release (`vX.Y.Z`) contains it. After that it is only withdrawn:
its ID and title stay, and its text is deleted. A field, such as the notes, ends at a blank line.

- `test` or `benchmark`: Catch2 tests tagged with the ID, for example `[REQ-KIROUTE-003]`.
- `manual`: a procedure in `docs/verification/`.
- `inspection` or `analysis`: the PR says what a person must check.
