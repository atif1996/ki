<!-- Title: a Conventional Commit, "<type>(<scope>): <summary>", for example
     "feat(router): match routes by host". Types: feat, fix, perf, refactor,
     docs, test, build, ci, chore, revert; "feat!:" if it breaks the interface.
     The PR is squash-merged: the title and this description are the commit on main, and the
     title and the "Release notes" section are the release notes. -->

## What and why

<!-- One or two sentences. -->

<!-- Below: features added and bugs fixed, for users, one per bullet, and the issues closed.
     Leave the bullets out if users see no change. -->

## Release notes

- 
- Closes #

## Requirements

<!-- The IDs this PR adds, changes or implements, and how each is verified.
     New behavior needs a requirement: write it in this PR if it does not exist. -->

| Requirement | Added, changed or implemented | Verified by |
|---|---|---|
| REQ-XXX-NNN | | tests tagged / manual procedure / for inspection / analysis |

- [ ] No behavior change (refactor, build, docs or tooling only)

<!-- If this PR changes or deletes an existing requirement, say what that affects:
Impact: the tests, issues, other requirements and products it touches. -->

<!-- A requirement in a full release is withdrawn, not changed or deleted. For a one-off
exception that an owner approves, such as a typo, name each requirement and the reason:
Released requirement exception: REQ-XXX-NNN, the reason. -->

## Definition of done

- [ ] Every behavior change has a requirement, in this PR or already merged
- [ ] Review by a person or agent
- [ ] Requirements and hazards are changed in the TOML, and `make genreq` has been run
- [ ] Every requirement has a `verification` method, and tests are tagged with the IDs they verify
- [ ] A manual test procedure is written or updated in `docs/verification/`, if one is needed
- [ ] Hazards or the risk register are updated if this could cause or change a hazard
- [ ] An ADR is written or updated if this makes or changes a decision
- [ ] User documentation is updated
- [ ] Tests and examples hold no credentials or private data
