<!-- Title: a Conventional Commit, "<type>(<scope>): <summary>", for example
     "feat(router): match routes by host". Types: feat, fix, perf, refactor,
     docs, test, build, ci, chore, revert; "feat!:" if it breaks the interface.
     The PR is squash-merged, so the title is the commit on main and a release-notes line. -->

## What and why

<!-- One or two sentences. -->

## Requirements

<!-- The IDs this PR adds, changes or implements, and how each is verified.
     New behavior needs a requirement: write it in this PR if it does not exist. -->

| Requirement | Added, changed or implemented | Verified by |
|---|---|---|
| REQ-XXX-NNN | | tests tagged / manual procedure / for inspection / analysis |

- [ ] No behavior change (refactor, build, docs or tooling only)

<!-- If this PR changes an existing requirement, say what that affects:
Impact: the tests, issues, other requirements and products it touches. -->

Closes #

## Definition of done

- [ ] Every behavior change has a requirement, in this PR or already merged
- [ ] Every requirement has a `Verification:` method, and tests are tagged with the IDs they verify
- [ ] A manual test procedure is written or updated in `docs/verification/`, if one is needed
- [ ] Hazards or the risk register are updated if this could cause or change a hazard
- [ ] An ADR is written or updated if this makes or changes a decision
- [ ] User documentation is updated
- [ ] Tests and examples hold no credentials or private data
