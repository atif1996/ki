# Requirements

One TOML file per area, for example `router.toml` for `REQ-KIROUTE`. Areas: `KIBLD` build and packaging,
`KIHTTP` requests and responses, `KIROUTE` routing, `KILOG` logging, `KISERVE` serving connections. IDs are never reused or renumbered.

Edit the TOML, then run `make genreq` (or `python tools/requirements.py`): it checks the file and writes the Markdown
next to it, for reading. Commit both. CI fails if the TOML is wrong or the Markdown is out of date. `make hooks`, once
per clone, checks this at each commit. Hazards work the same way, in `docs/process/hazards.toml`.

```toml
title = "Routing requirements (KIROUTE)"
intro = "What this area covers."

[REQ-KIROUTE-003]
title = "Short title"
section = "Optional heading above it"
requirement = '''
ki shall ... (testable).
'''
verification = "test"    # or benchmark, manual, inspection, analysis; then what demonstrates it
notes = "Rationale, open decisions. One paragraph."

[REQ-KIROUTE-004]
title = "A withdrawn requirement"
withdrawn = "replaced by REQ-KIROUTE-005"
```

A requirement can be edited or deleted until a full release (`vX.Y.Z`) contains it. After that it is only withdrawn:
add `withdrawn`, delete only the `requirement` text, and keep the rest.

- `test` or `benchmark`: Catch2 tests tagged with the ID, for example `[REQ-KIROUTE-003]`.
- `manual`: a procedure in `docs/verification/`.
- `inspection` or `analysis`: the PR says what a person must check.
