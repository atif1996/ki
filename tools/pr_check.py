"""Check a pull request against how this repository works.

  python tools/pr_check.py --base origin/main

- Every test tag [REQ-AREA-NNN] whose area is defined here names a requirement
  defined (or reserved) in docs/requirements/.
- Every requirement has a **Verification:** method.
- The pull request description (read from GITHUB_EVENT_PATH in CI) names a
  requirement ID, or ticks "No behaviour change".
- If the pull request changes an existing requirement, its description has an
  "Impact:" line saying what that affects (outside the template's comments).
- A requirement that is no longer wanted gets a **Withdrawn:** line, and its ID
  stays. Deleting one is a warning, and in CI the check fails until an owner
  of each file it was deleted from (in the base branch's CODEOWNERS) approves
  the PR at its latest commit, or unless that owner opened the PR. The process
  workflow reruns the check on each review.
- The pull request title follows Conventional Commits ("feat: ...",
  "fix(geometry): ...", "feat!: ..."). PRs are squash-merged, so the title becomes
  the commit on main, and the release notes are generated from those commits.

Exits 1 if any check fails. Needs Python 3.11 or later, and git; in CI, gh.
"""

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

REQ = r"REQ-[A-Z]+-\d{3}"
SOURCES = {".cpp", ".cppm", ".ixx", ".h", ".hpp", ".py", ".ts", ".tsx"}
# Build output and third-party code, not scanned for test tags.
SKIP_DIRS = {".git", "build", "node_modules", ".venv"}
# allocated: a product requirement verified through the requirements it is
# allocated to (its Allocated to: line) alone.
METHODS = {"test", "tests", "benchmark", "benchmarks", "manual", "inspection",
           "analysis", "allocated"}
TYPES = ("feat", "fix", "perf", "refactor", "docs", "test", "build", "ci",
         "chore", "revert")
TITLE = re.compile(rf"^({'|'.join(TYPES)})(\([a-z0-9._/-]+\))?!?: \S")


def git(*args):
    result = subprocess.run(["git", *args], capture_output=True, text=True,
                            encoding="utf-8", errors="replace")
    return result.stdout if result.returncode == 0 else None


def entries(text):
    """Requirement ID -> its entry."""
    found = {}
    for block in re.split(r"(?m)^(?=#{1,3} )", text):
        match = re.match(rf"### ({REQ})\b", block)
        if match:
            found[match[1]] = block.strip()
    return found


def requirement_file(name):
    """README.md holds the format's example entry; ._* are macOS metadata."""
    return name.endswith(".md") and not name.startswith("._") \
        and name != "README.md"


def covers(pattern, path):
    """Whether a CODEOWNERS pattern covers path, as GitHub reads it."""
    regex = "".join("(?:.*/)?" if part == "**/" else ".*" if part == "**"
                    else "[^/]*" if part == "*" else "[^/]" if part == "?"
                    else re.escape(part) for part in
                    re.split(r"(\*\*/|\*\*|\*|\?)", pattern.strip("/")))
    folder = pattern.endswith("/")
    parts = path.split("/")
    if "/" not in pattern.rstrip("/"):  # a bare name matches at any depth
        names = parts[:-1] if folder else parts
        return any(re.fullmatch(regex, name) for name in names)
    prefixes = ["/".join(parts[:n]) for n in range(1, len(parts) + 1)]
    if re.fullmatch(regex, prefixes[-1]) and not folder:
        return True
    # A folder pattern, or one naming a folder outright, covers what is in it.
    last = pattern.rstrip("/").rsplit("/", 1)[-1]
    return any(re.fullmatch(regex, p) for p in prefixes[:-1]) and (
        folder or "*" not in last)


def owners(base, path):
    """Logins that own path in CODEOWNERS on the base branch (the last
    matching line, as GitHub reads it): a PR cannot name its own approvers.
    GitHub uses the first of .github/, the root and docs/ that has the file.
    Teams are left out: their members cannot be read here."""
    text = next((t for t in (git("show", f"{base}:{place}CODEOWNERS")
                             for place in (".github/", "", "docs/")) if t), "")
    found = set()
    for line in text.splitlines():
        words = line.split("#", 1)[0].split()
        if words and covers(words[0], path):
            found = {w[1:].lower() for w in words[1:]
                     if w.startswith("@") and "/" not in w}
    return found


def reviews(repo, number):
    """The PR's reviews, through gh; None if they cannot be read."""
    result = subprocess.run(
        ["gh", "api", "--paginate", "--slurp",
         f"repos/{repo}/pulls/{number}/reviews"],
        capture_output=True, text=True, encoding="utf-8")
    if result.returncode:
        return None
    return [review for page in json.loads(result.stdout) for review in page]


def owner_approved(pr, allowed):
    """An owner opened the PR (GitHub does not let authors approve their own),
    or an owner's latest review approves the PR's latest commit. None if the
    reviews cannot be read."""
    if ((pr.get("user") or {}).get("login") or "").lower() in allowed:
        return True
    found = reviews(os.environ.get("GITHUB_REPOSITORY", ""), pr.get("number"))
    if found is None:
        return None
    head = (pr.get("head") or {}).get("sha")
    latest = {}
    for review in found:
        login = ((review.get("user") or {}).get("login") or "").lower()
        if review.get("state") in ("APPROVED", "CHANGES_REQUESTED",
                                   "DISMISSED"):
            latest[login] = review
    return any(login in allowed and r["state"] == "APPROVED"
               and r.get("commit_id") == head for login, r in latest.items())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", help="the branch the PR merges into")
    args = parser.parse_args()
    errors = []
    files = [p for p in sorted(Path("docs/requirements").glob("*.md"))
             if requirement_file(p.name)]
    reqs, reserved = {}, set()
    for path in files:
        text = path.read_text(encoding="utf-8", errors="replace")
        reqs.update({i: (path, b) for i, b in entries(text).items()})
        reserved |= set(re.findall(rf"(?m)^\|\s*({REQ})\s*\|", text))
    areas = {i.rsplit("-", 1)[0] for i in reqs}

    for ident, (path, block) in sorted(reqs.items()):
        # A field's value is on its own line, as the process tools read it.
        if re.search(r"\*\*Withdrawn:\*\*[ \t]*\S", block):
            continue
        found = re.search(r"(?i)\*\*Verification:\*\*[ \t]*([a-z]+)", block)
        if not found or found[1].lower() not in METHODS:
            errors.append(f"{ident} ({path}) needs a **Verification:** method: "
                          f"test, benchmark, manual, inspection, analysis or "
                          f"allocated")
        elif found[1].lower() == "allocated" and not re.search(
                rf"\*\*Allocated to:\*\*[^\n]*{REQ}", block):
            errors.append(f"{ident} ({path}) is verified as allocated but has "
                          f"no **Allocated to:** requirements")

    for source in Path(".").rglob("*"):
        if source.suffix not in SOURCES or source.name.startswith("._") \
                or not source.is_file() or any(p in SKIP_DIRS or p.startswith("cmake-build")
                       for p in source.parts):
            continue
        text = source.read_text(encoding="utf-8", errors="replace")
        for ident in re.findall(rf"\[({REQ})\]", text):
            if ident.rsplit("-", 1)[0] in areas \
                    and ident not in reqs and ident not in reserved:
                errors.append(f"{source}: tag [{ident}] names no requirement")

    event = os.environ.get("GITHUB_EVENT_PATH")
    body, pr = "", {}
    if event and Path(event).is_file():
        pr = json.loads(Path(event).read_text(encoding="utf-8")).get(
            "pull_request") or {}
        # The template's comments explain the lines; they do not fill them.
        body = re.sub(r"(?s)<!--.*?-->", "", pr.get("body") or "")
        title = pr.get("title") or ""
        if not TITLE.match(title):
            errors.append(f"the PR title '{title}' is not a Conventional Commit: "
                          f"'<type>(<scope>): <summary>', type one of "
                          f"{', '.join(TYPES)}; '!' after the type if it breaks "
                          f"the interface")
            undo = re.fullmatch(r'Revert "(.+)"', title)
            if undo:  # GitHub's Revert button
                errors.append(f"rename it 'revert: {undo[1]}'")
        if not re.search(REQ, body) and not re.search(
                r"(?i)\[x\]\s*no behaviou?r change", body):
            errors.append("the PR description names no requirement ID and "
                          "does not tick 'No behaviour change'")

    warnings = []
    if args.base:
        changed, deleted, deleted_from = [], [], {}  # file -> its IDs
        listed = git("ls-tree", "--name-only", f"{args.base}:docs/requirements")
        base_files = {f"docs/requirements/{name}"
                      for name in (listed or "").splitlines()
                      if requirement_file(name)}
        for name in sorted(base_files | {p.as_posix() for p in files}):
            old = git("show", f"{args.base}:{name}")
            for ident, block in entries(old or "").items():
                now = reqs.get(ident)
                if now is None:
                    deleted.append(ident)
                    deleted_from.setdefault(name, []).append(ident)
                elif now[1].split() != block.split():
                    changed.append(ident)
        if changed and event and not re.search(r"(?im)^\s*Impact:\s*\S", body):
            errors.append(f"the PR changes {', '.join(changed)}: add an "
                          f"'Impact:' line saying what that affects")
        for ident in changed:
            print(f"changed requirement: {ident}")
        if deleted:
            names = ", ".join(sorted(deleted))
            warnings.append(f"the PR deletes {names}: keep each entry and add "
                            f"a **Withdrawn:** line with the reason")
            # Each file a requirement was deleted from needs one of its own
            # owners, as GitHub's code-owner review would.
            for name, ids in sorted(deleted_from.items()) if pr else ():
                allowed = owners(args.base, name)
                approved = owner_approved(pr, allowed) if allowed else False
                these = ", ".join(sorted(ids))
                if not allowed:
                    errors.append(f"{these} are deleted from {name}, and "
                                  f"CODEOWNERS on the base branch names no "
                                  f"owner for it to approve that")
                elif approved is None:
                    errors.append(f"the PR's reviews could not be read (gh), "
                                  f"so an approval of deleting {these} from "
                                  f"{name} cannot be checked: rerun the check")
                elif not approved:
                    errors.append(f"deleting {these} needs an approving "
                                  f"review from an owner of {name} "
                                  f"({', '.join(sorted(allowed))}) on the "
                                  f"latest commit")

    for warning in warnings:
        print(f"::warning::{warning}" if event else f"warning: {warning}")
    for error in errors:
        print(f"error: {error}")
    print(f"{len(reqs)} requirements, {len(errors)} problems, "
          f"{len(warnings)} warnings")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
