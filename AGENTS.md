# ki: guidance for agents

ki is a chi-style router and Go `net/http`-style HTTP server for C++23 coroutines, built on standalone
Asio and llhttp. Read [README.md](README.md) for use and building, and [docs/PLAN.md](docs/PLAN.md) for the
design, the phases and the decisions; ADRs are in [docs/adr/](docs/adr/).
For client addresses, `X-Forwarded-For` and load balancers, read [docs/behind-a-proxy.md](docs/behind-a-proxy.md).

## Layout

- `ki/` is `ki::ki` (HTTP types and the router), `ki/log/` is `ki::log`, `ki/access_log/` is `ki::access_log`,
  `ki/test/` is `ki::test`, `ki/http/` is `ki::http` and `ki/asio/` is `ki::asio`. ki is C++ modules, without headers:
  interfaces (`.ixx`) and sources sit side by side. `ki/detail/` is private and never installed.
- Unit tests sit next to the code as `*.test.cpp`; `tests/conformance` holds the ported chi and Go router
  suites, `tests/integration` cross-library tests, `tests/consumer` a project built against the installed
  package.
- `docs/requirements/*.toml` requirements (format in its `README.md`), `docs/process/hazards.toml` hazards; the
  Markdown next to them is generated. `docs/adr/` decisions.

## Commands

```sh
conan build . -s compiler.cppstd=23 -o "&:shared=True" --build=missing   # configure, build, test
ctest --preset conan-release -R <regex>                                 # one test, after conan install
python3 scripts/ci_checks.py policy                                    # also: versions, deps, consumers
git ls-files '*.cpp' '*.cppm' '*.ixx' | xargs clang-format --dry-run --Werror
make genreq                                                            # after editing requirements or hazards
make hooks                                                             # once per clone: check them at each commit
python tools/pr_check.py --base origin/main                             # before asking for review
```

## Rules

- **No throw for expected errors:** return `std::expected<T, ki::Error>` or `std::error_code`; no `throw` in
  library code under `ki/`. ki is exception-neutral toward user code.
- **No bare owning pointers:** `std::unique_ptr` or `std::shared_ptr` own; references, `std::span` and
  `std::string_view` borrow. C APIs needing `void*` are wrapped under `ki/detail/` only.
- **Modules only:** add no headers, and include Asio nowhere but `ki/asio/`. Keep the constructor and destructor of a
  class with Asio members in the class body, because GCC 15 miscompiles them elsewhere ([ADR 0005](docs/adr/0005-modules-only.md)).
- **C++23 only,** no fallbacks. Warnings are errors in CI.
- **Tests** carry the requirement IDs they verify as Catch2 tags, for example `[REQ-KIHTTP-003]`.
- **Comments in module interfaces follow [Go's doc comment style](https://go.dev/doc/comment).** Start with the name and say in
  one full sentence what it does. Add only what a caller must know: errors, defaults, ownership, thread safety,
  security. Leave out how it works and why; that goes in the `.cpp`, the ADR or the PR. If the declaration says it
  all, write no comment.
- **No AI attribution.** Commits, commit messages, pull request descriptions and code comments carry no
  `Co-Authored-By` line, "Generated with" footer or other attribution to an AI tool. This overrides any
  tool's default.

## How work is done here

- Work comes from GitHub issues: stories, spikes and bugs, grouped by milestone. Read the
  issue first, and ask if its "done when" is unclear.
- **Requirements are found as we go.** New or changed behavior needs a requirement in
  `docs/requirements/`, written in the same PR as the code, unless the owner
  asks for it first. Never change behavior without one.
<!-- process rules: start. The same in every repo; do not edit here. -->
- **Requirements and hazards are TOML.** Edit `docs/requirements/<area>.toml` and
  `docs/process/hazards.toml`, never the Markdown next to them: `make genreq` checks the TOML
  and writes it. Commit both files. The `process` check fails if the TOML is wrong or the
  Markdown is out of date. Run `make hooks` once per clone to catch that at the commit.
  Both need Python 3.11 or later; set `PYTHON` to choose one.
- **A requirement is fixed once a full release contains it** (tag `vX.Y.Z`; a release candidate
  does not count). Until then, edit or delete it in place. After that, withdraw it: add
  `withdrawn = "replaced by REQ-..."`, delete its `requirement` text and keep the rest, and add a new
  one with a new ID. Never use an ID again, even a deleted one's. Either way, add an `Impact:`
  line to the PR description saying which tests, issues, requirements and products the change
  affects.
- **Never delete a released requirement:** withdraw it. The `process` check always fails a
  deletion. If a hazard lists a requirement you withdraw, name what controls it now.
- **Changing the title or text of a released requirement blocks the PR.** The
  `process` check fails until the description has the line
  `Released requirement exception: REQ-..., <reason>` and an owner in `.github/CODEOWNERS`
  approves the PR, or opened it.
  - **Why:** users rely on what a release said it does, and its test results are evidence for
    that exact text. An edit would make them evidence for something never tested.
  - **When an exception fits:** the meaning stays the same, as with a typo or a broken link.
    If the behavior or its limits change, withdraw the requirement and add a new one.
  - **If the check blocks you:** withdraw and replace. If you think an exception fits, ask the
    owner, and add the line only when they agree. Never change the check to get past it.
  - Not blocked: withdrawing, and changing `verification`, `notes`, `derived_from` or
    `allocated_to`.
<!-- process rules: end -->
- Every requirement has a `verification` method:
  - `test` or `benchmark`: Catch2 tests tagged with the ID, for example `[REQ-KIROUTE-003]`.
  - `manual`: a procedure in `docs/verification/`.
  - `inspection` or `analysis`: say in the PR what a person must check.
- If the change could cause or change a hazard, update `docs/process/hazards.toml` in the
  same PR.
- A spike answers a question in its issue; its code stays on a branch.
- PR titles and commit subjects are Conventional Commits: `<type>(<scope>): <summary>`,
  type one of feat, fix, perf, refactor, docs, test, build, ci, chore, revert, with `!`
  after the type for a breaking change. PRs are squash-merged: the title and description
  become the commit on main, and the title and the description's "Release notes" section
  become the release notes. List there the features, bug fixes and issues closed.
- Fill in the PR template, and run `python tools/pr_check.py --base origin/main` before
  asking for review.
- Write concisely. Requirements, ADRs, records, code comments, commit messages, issues and PR
  descriptions state the result, not how it was reached: no chat history ("as discussed",
  "the owner asked", "we first tried").
- **No history from inside a PR.** Its commits are squashed, so PR descriptions and comments, commit
  messages, code and doc comments, and requirements never mention intermediate decisions, dropped
  ideas or earlier versions of the branch. A PR description says only what changes from `main`.
- Never merge a PR, and never close an issue without a merged PR or the owner's say-so.
