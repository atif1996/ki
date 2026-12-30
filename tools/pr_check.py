"""Check a pull request against how this repository works.

  python tools/pr_check.py --base origin/main

- Every test tag [REQ-AREA-NNN] whose area is defined here names a requirement
  defined (or reserved) in docs/requirements/.
- Every requirement has a verification method, and requirement files have
  ASCII names.
- The pull request description (read from GITHUB_EVENT_PATH in CI) names a
  requirement ID, or ticks "No behavior change" or "No requirement added,
  changed or implemented", whichever the repo's template has.
- If the pull request changes or deletes an existing requirement, its
  description has an "Impact:" line saying what that affects (outside the
  template's comments).
- A requirement is released once a full release's tag (vX.Y.Z, not a candidate)
  contains it. Until then it can be edited or deleted. After that it is
  withdrawn, and its ID and title stay; its text may go. Deleting it always
  fails. Changing its title or text in another way, or making it no longer
  withdrawn, is a warning. In CI the check fails unless the description has
  the line "Released requirement exception: <IDs>, <reason>", and an owner of
  the file it is in (in the base branch's CODEOWNERS) opened the PR or approves
  it at its latest commit. The process workflow reruns the check on each review
  and each edit of the description.
- The pull request title follows Conventional Commits ("feat: ...",
  "fix(parser): ...", "feat!: ..."). PRs are squash-merged, so the title becomes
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

import requirements  # next to this file: reads the TOML or the Markdown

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


def altered(old, new):
    """Whether an entry differs from old in what a release fixes: its title
    and text, and that it is withdrawn. Withdrawing it may remove the text."""
    return ("withdrawn" in old and "withdrawn" not in new) or (
        not requirements.same(old, new, ["title"])) or (
        not requirements.same(old, new, ["requirement"])
        and not ("withdrawn" in new and "requirement" not in new))


def read(text, name, messages):
    """Each requirement in a file's text, as (ID, entry), or None and a
    message."""
    try:
        return requirements.every(text or "", name)
    except ValueError as error:
        messages.append(f"{name} cannot be read: {error}")
        return None


def exceptions(body):
    """The released requirements that a PR description says it changes,
    on lines that also give a reason. The <reason> placeholder is not one, and
    a line in a comment, such as the PR template's, states nothing."""
    found = set()
    body = re.sub(r"(?s)<!--.*?-->", "", body)
    for line in re.findall(r"(?im)^[ \t]*Released requirement exception:(.*)$",
                           body):
        if re.search(r"[^\W\d_]{2}", re.sub(rf"{REQ}|<[^>]*>", "", line)):
            found |= set(re.findall(REQ, line))
    return found


def requirement_files(ref):
    """The requirement files at a commit, tag or branch."""
    listed = git("ls-tree", "--name-only", f"{ref}:docs/requirements")
    return {f"docs/requirements/{name}" for name
            in requirements.sources((listed or "").splitlines())}


def released(messages):
    """Requirement ID -> the first full release that contains it, and its entry
    in the last one that does; and what the last release holds, as (file, ID,
    entry). Read from the tags in this clone: CI fetches them all, a developer
    runs git fetch --tags."""
    found, last = {}, []
    tags = [t for t in (git("tag", "--list", "v*") or "").splitlines()
            if re.fullmatch(r"v\d+\.\d+\.\d+", t)]
    for tag in sorted(tags, key=lambda t: [int(n) for n in t[1:].split(".")]):
        last = [(name, ident, entry) for name in sorted(requirement_files(tag))
                for ident, entry in read(git("show", f"{tag}:{name}"),
                                         f"{tag}:{name}", messages) or ()]
        for _, ident, entry in last:
            found[ident] = (found.get(ident, (tag,))[0], entry)
    return found, last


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
    files = requirements.sources(sorted(Path("docs/requirements").glob("*")))
    reqs, reserved = {}, set()
    for path in files:
        if not path.name.isascii():
            errors.append(f"{path}: name requirement files in ASCII, without "
                          f"accents")
        text = Path(path).read_text(encoding="utf-8", errors="replace")
        found = read(text, path.as_posix(), errors)
        if found is None:
            continue
        errors += [f"{ident} is defined twice in {path.as_posix()}"
                   for ident in requirements.repeated(text, path)]
        errors += [f"{ident} is defined in both {reqs[ident][0].as_posix()} and "
                   f"{path.as_posix()}" for ident in dict(found)
                   if ident in reqs]
        reqs.update({i: (path, entry) for i, entry in found})
        reserved |= requirements.reservations(text, path).keys()
    areas = {i.rsplit("-", 1)[0] for i in reqs}

    for ident, (path, entry) in sorted(reqs.items()):
        if "withdrawn" in entry:
            continue
        method = re.match(r"[a-z]*", entry.get("verification", "").lower())[0]
        if method not in METHODS:
            errors.append(f"{ident} ({path}) needs a verification method: "
                          f"test, benchmark, manual, inspection, analysis or "
                          f"allocated")
        elif method == "allocated" and not re.search(
                REQ, entry.get("allocated_to", "")):
            errors.append(f"{ident} ({path}) is verified as allocated but is "
                          f"allocated to no requirement")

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
                r"(?i)\[x\]\s*no (behaviou?r change|requirement added)",
                body):
            errors.append("the PR description names no requirement ID and "
                          "does not tick its 'No ...' box")

    warnings = []
    if args.base:
        changed, deleted = {}, {}  # IDs, in order
        held = {}  # file -> released IDs that the PR changes in it
        stated = {}  # released ID -> the warning about it
        dropped = {}  # deleted, and never released
        fixed, last = released(warnings)
        base, unread = [], []  # each (file, ID, entry): an ID may be repeated
        # Where the branch started: what the base gained since is not its change.
        start = (git("merge-base", args.base, "HEAD") or args.base).strip()
        for name in sorted(requirement_files(start)):
            found = read(git("show", f"{start}:{name}"),
                         f"{args.base}:{name}", warnings)
            if found is None:
                unread.append(name)
            base += [(name, ident, entry) for ident, entry in found or ()]
        if unread:  # this PR may repair it: compare with the last release
            known = {ident for _, ident, _ in base}
            base += [entry for entry in last if entry[1] not in known]
            warnings.append(f"the PR is compared with the last release in place "
                            f"of {', '.join(unread)}: a person must check that it "
                            f"keeps what was withdrawn or added there since")
        for name, ident, before in base:
            now = reqs.get(ident)
            if now is None and ident not in fixed:
                dropped[ident] = True
            elif now is None:
                deleted[ident] = True
            elif not requirements.same(before, now[1]):
                changed[ident] = True
                # Restoring the released text is not a change to it.
                if ident in fixed and altered(before, now[1]) and (
                        altered(fixed[ident][1], now[1])
                        or "withdrawn" in before
                        and "withdrawn" not in now[1]):
                    held.setdefault(name, set()).add(ident)
                    stated[ident] = (
                        f"the PR changes {ident}, released in "
                        f"{fixed[ident][0]}: withdraw it and add a new "
                        f"requirement with a new ID")
        warnings += stated.values()
        touched = [*changed, *dropped, *deleted]
        if touched and event and not re.search(r"(?im)^\s*Impact:\s*\S", body):
            errors.append(f"the PR changes or deletes "
                          f"{', '.join(touched)}: add an "
                          f"'Impact:' line saying what that affects")
        for ident in changed:
            print(f"changed requirement: {ident}")
        for ident in dropped:
            print(f"deleted requirement, never released: {ident}")
        if deleted:  # no exception: its ID could then be used again
            names = ", ".join(sorted(deleted))
            errors.append(f"the PR deletes {names}, already released: a "
                          f"released requirement is only withdrawn. Restore "
                          f"each entry and add the reason, as withdrawn = "
                          f"\"...\" in the TOML, or a **Withdrawn:** line "
                          f"if the repo has only Markdown")
        unstated = {i for ids in held.values() for i in ids} - exceptions(body)
        if unstated and pr:
            errors.append(f"changing a released requirement needs "
                          f"a line in the PR description: 'Released "
                          f"requirement exception: "
                          f"{', '.join(sorted(unstated))}, <reason>'")
        # Each file a released requirement was changed in needs one of its own
        # owners, as GitHub's code-owner review would.
        for name, ids in sorted(held.items()) if pr else ():
            allowed = owners(args.base, name)
            approved = owner_approved(pr, allowed) if allowed else False
            what = f"changing {', '.join(sorted(ids))}"
            if not allowed:
                errors.append(f"{what} needs an owner's approval, and "
                              f"CODEOWNERS on the base branch names no "
                              f"owner for {name}")
            elif approved is None:
                errors.append(f"the PR's reviews could not be read (gh), "
                              f"so an approval of {what} in {name} cannot be "
                              f"checked: rerun the check")
            elif not approved:
                errors.append(f"{what} needs an approving review from an "
                              f"owner of {name} "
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
