"""Requirements and hazards: check the TOML files, and generate the Markdown.

  python tools/requirements.py            check, then write the Markdown (make genreq)
  python tools/requirements.py --check    check only, write nothing (make checkreq)
  python tools/requirements.py --convert  make the TOML from existing Markdown, once
  python tools/requirements.py --install-hook  run .githooks/pre-commit at each
                                          commit in this clone (make hooks)

docs/requirements/<area>.toml is what people edit. <area>.md next to it is
generated for people to read, and is committed with it. The other tools read the
requirements through read(), below: from the TOML if there is one, or else from
Markdown, as in older releases. A
folder whose Markdown was not generated, and that has no TOML files, has not been
converted, and there is nothing to check.

  title = "Serving requirements (AREA)"
  intro = "What this area covers."          # optional

  [sections]                                # optional text under a heading
  "Connections" = "What these have in common."

  [REQ-AREA-NNN]                            # in the order they are shown
  title = "Short title"
  section = "Connections"                   # optional heading above it
  derived_from = ["UN-AREA-NNN"]            # optional
  requirement = '''
  The software shall ...
  '''
  verification = "test"                     # a method, and what demonstrates it
  allocated_to = ["REQ-AREA-NNN"]           # optional
  notes = "One paragraph."                  # optional
  withdrawn = "replaced by REQ-AREA-NNN"    # then the text is deleted

A library's docs/process/hazards.toml works the same way:

  title = "Hazards"
  intro = "..."                             # optional, above the table
  notes = "..."                             # optional, below the table

  [HAZ-AREA-NNN]
  hazard = "What can go wrong"
  cause = "Why"
  controls = ["REQ-AREA-NNN"]               # each ID, never a range
  labeling = "What the documentation says"  # optional
  note = "Anything else about the controls" # optional

Exits 1 if a file is wrong or, with --check, if a Markdown file is out of date.
Needs Python 3.11 or later.
"""

import argparse
import json
import re
import subprocess
import sys
import tomllib
from pathlib import Path, PurePath

REQ = r"REQ-[A-Z]+-\d{3}"
HAZ = r"HAZ-[A-Z]+-\d{3}"
IDS = {"derived_from": r"UN-[A-Z]+-\d{3}", "allocated_to": REQ}
TEXTS = ("title", "section", "requirement", "verification", "notes",
         "withdrawn")
METHODS = {"test", "tests", "benchmark", "benchmarks", "manual", "inspection",
           "analysis", "allocated"}
LABELS = {"Derived from": "derived_from", "Verification": "verification",
          "Allocated to": "allocated_to", "Notes": "notes",
          "Withdrawn": "withdrawn"}
HEAD = ("title", "intro", "sections")  # the rest are requirements
FIELD = re.compile(rf"\*\*({'|'.join(LABELS)}):\*\*[ \t]*(.*)")
GENERATED = "<!-- Generated from "
ANOTHER = "has a heading with an ID, which looks like another requirement"
# What make hooks installs. The hook itself stays in the repo, so an update
# reaches every clone, and a branch without it is not checked.
RUN_HOOK = "[ ! -f .githooks/pre-commit ] || sh .githooks/pre-commit || exit 1"
LAUNCHER = f"#!/bin/sh\n# Installed by: make hooks\n{RUN_HOOK}\n"


def sources(paths):
    """The files among paths that hold requirements. Where a TOML file exists,
    the Markdown with the same name is generated from it, and is not read.
    README.md holds the format's example; ._* are macOS metadata."""
    paths = [p for p in map(PurePath, paths) if p.suffix in (".toml", ".md")
             and p.name != "README.md" and not p.name.startswith("._")]
    return [p for p in paths if p.suffix == ".toml"
            or p.with_suffix(".toml") not in paths]


def read(text, name, pattern=REQ):
    """ID -> the fields of each requirement in a file's text, by their TOML
    names and as text, whichever format name says it is in; and "markdown",
    how it is shown. Raises ValueError if it is not TOML."""
    return dict(every(text, name, pattern))


def every(text, name, pattern=REQ):
    """As read(), but a list, which holds each entry of an ID that a Markdown
    file repeats."""
    if not str(name).endswith(".toml"):
        return list(read_markdown(text, pattern))
    found = []
    for ident, entry in tomllib.loads(text).items():
        if re.fullmatch(pattern, ident) and isinstance(entry, dict):
            values = {k: ", ".join(map(str, v)) if isinstance(v, list)
                      else str(v).strip() for k, v in entry.items()}
            fields = {k: v for k, v in values.items() if v}
            found.append((ident, {**fields, "markdown": block(ident, fields)}))
    return found


def read_markdown(text, pattern):
    for part in re.split(r"(?m)^(?=#{1,3} )", text):
        # One dash between the ID and the title; another is part of the title.
        match = re.match(rf"### ({pattern})\b[ \t]*(?:[—-](?=\s))?(.*)", part)
        if not match:
            continue
        entry, wanted, current = {"title": match[2].strip()}, [], None
        for line in part.splitlines()[1:]:
            field = FIELD.match(line)
            if field:
                current = LABELS[field[1]]
                if current in IDS:  # a list of IDs ends at its own line
                    entry[current] = ", ".join(filter(None, [
                        entry.get(current), field[2].strip().rstrip(".")]))
                    current = None
                else:
                    before = f"{entry[current]}\n" if current in entry else ""
                    entry[current] = before + field[2]
            elif not line.strip():
                current = None
                wanted.append("")
            elif current:  # the rest end at a blank line
                entry[current] += "\n" + line
            else:
                wanted.append(line)
        entry["requirement"] = "\n".join(wanted)
        for label, name in LABELS.items():  # one that does not start a line
            inside = re.search(rf"\*\*{label}:\*\*(.*)", part)
            if inside and name not in entry:
                entry[name] = inside[1]
        for name in IDS:
            entry[name] = entry.get(name, "").strip().rstrip(".")
        # These two are said on the label's own line: the first that has one.
        for label, name in (("(?i:Verification)", "verification"),
                            ("Withdrawn", "withdrawn")):
            said = re.search(rf"\*\*{label}:\*\*[ \t]*(\S.*)", part)
            value = entry.pop(name, "").strip()
            if said:
                entry[name] = value if value.startswith(said[1].strip()) \
                    else f"{said[1]}\n{value}"
            elif value:  # says nothing, but a change to it is still a change
                entry["notes"] = f"{entry.get('notes', '')}\n{value}"
        entry = {k: v.strip() for k, v in entry.items() if v.strip()}
        yield match[1], {**entry, "markdown": part.strip()}


def repeated(text, name, pattern=REQ):
    """The IDs that a Markdown file defines more than once. In TOML that is an
    error in itself."""
    found = [] if str(name).endswith(".toml") else re.findall(
        rf"(?m)^### ({pattern})\b", text)
    return sorted({i for i in found if found.count(i) > 1})


def same(a, b, names=("title", "requirement", "verification", "derived_from",
                      "allocated_to", "notes", "withdrawn")):
    """Whether two read() entries say the same, in whichever format."""
    return all((a or {}).get(n, "").split() == (b or {}).get(n, "").split()
               for n in names)


def prose(text, name):
    """The text of a requirements file that is outside the entries."""
    if not str(name).endswith(".toml"):
        return text
    data = tomllib.loads(text)
    return "\n".join(strings([data.get("intro"), data.get("sections")]))


def reservations(text, name):
    """ID -> its table row, for the IDs that a file reserves for another repo.
    In TOML the table goes in intro or in a text under [sections]."""
    return {m[1]: m[0].strip() for m in re.finditer(rf"(?m)^\|\s*({REQ})\s*\|.*",
                                            prose(text, name))}


def strings(value):
    """Every text in TOML content, IDs included and comments left out."""
    if isinstance(value, dict):
        for key, inner in value.items():
            yield key
            yield from strings(inner)
    elif isinstance(value, list):
        for inner in value:
            yield from strings(inner)
    elif isinstance(value, str):
        yield value


def names_another(text):
    """Whether text has a heading with an ID: people would take what follows
    for another requirement, but the tools would not."""
    return bool(re.search(r"(?m)^ {0,3}#{1,6}[ \t].*\b(?:REQ|UN|HAZ)-[A-Z]+-\d{3}",
                          text.strip()))


def check_entry(ident, entry):
    """What is wrong with one requirement."""
    if not isinstance(entry, dict):
        return [f"'{ident}' is not title, intro, sections or a [REQ-AREA-NNN] table"]
    if not re.fullmatch(REQ, ident):
        return [f"[{ident}] is not a requirement ID, REQ-AREA-NNN"]
    found = [f"{ident}: unknown field '{name}'" for name in entry
             if name not in TEXTS and name not in IDS]
    for name in TEXTS:
        if name in entry and not (isinstance(entry[name], str)
                                  and entry[name].strip()):
            found.append(f"{ident}: {name} must be text, and not empty")
    for name, pattern in IDS.items():
        value = entry.get(name, [""])
        if name in entry and not (isinstance(value, list) and value and all(
                isinstance(i, str) and re.fullmatch(pattern, i)
                for i in value)):
            found.append(f"{ident}: {name} must be a list of IDs such as "
                         f"{'UN' if name == 'derived_from' else 'REQ'}-AREA-NNN")
    if found:
        return found
    needed = ["title"] + ["requirement", "verification"] * (
        "withdrawn" not in entry)
    found += [f"{ident} has no {name}" for name in needed if name not in entry]
    method = re.match(r"[a-z]*", entry.get("verification", "test").lower())[0]
    if method not in METHODS:
        found.append(f"{ident}: verification must start with test, benchmark, "
                     f"manual, inspection, analysis or allocated")
    if method == "allocated" and "allocated_to" not in entry:
        found.append(f"{ident} is verified as allocated but has no "
                     f"allocated_to")
    for name in ("title", "section"):
        if "\n" in entry.get(name, "").strip():
            found.append(f"{ident}: {name} must be one line")
    for name in ("verification", "notes", "withdrawn"):
        if re.search(r"\n[ \t]*\n", entry.get(name, "").strip()):
            found.append(f"{ident}: {name} must be one paragraph")
    return found + [f"{ident}: {name} {ANOTHER}" for name in TEXTS
                    if names_another(entry.get(name, ""))]


def parse(path):
    """A file's content, and why it cannot be read."""
    try:
        return tomllib.loads(path.read_text(encoding="utf-8")), []
    except (tomllib.TOMLDecodeError, UnicodeDecodeError) as error:
        return {}, [f"{path}: {error}"]


def load(path):
    """A requirements file's content, and what is wrong with it."""
    data, unread = parse(path)
    if unread:
        return data, unread
    errors = [f"{name} must be text" for name in ("title", "intro")
              if not isinstance(data.get(name, "" if name == "intro" else None),
                                str)]
    sections = data.get("sections", {})
    if not isinstance(sections, dict) or not all(
            isinstance(text, str) for text in sections.values()):
        errors.append("sections must hold a text for each heading")
        sections = {}
    else:
        errors += [f"section '{name}' {ANOTHER}" for name, text
                   in sections.items() if names_another(text)]
    errors += [f"{name} {ANOTHER}" for name in ("title", "intro")
               if names_another(str(data.get(name, "")))]
    entries = {i: e for i, e in data.items() if i not in HEAD}
    for ident, entry in entries.items():
        errors += check_entry(ident, entry)
    areas = {i.rsplit("-", 1)[0] for i in entries}
    if len(areas) > 1:
        errors.append(f"one area per file, not {', '.join(sorted(areas))}")
    if not errors:
        order = [e.get("section") for e in entries.values()]
        errors += [f"sections has '{s}', which no requirement is in"
                   for s in sections if s not in order]
        starts = [s for n, s in enumerate(order) if n == 0 or s != order[n - 1]]
        errors += [f"section '{s}' is in more than one place"
                   for s in sorted({s for s in starts if starts.count(s) > 1
                                    and s})]
        if None in starts[1:]:
            errors.append("a requirement without a section follows one that "
                          "has a section")
    return data, [f"{path}: {error}" for error in errors]


def markdown(name, data):
    """The Markdown for one file's content."""
    blocks = [generated(name), f"# {data['title'].strip()}"]
    if data.get("intro", "").strip():
        blocks.append(data["intro"].strip())
    section = None
    for ident, entry in data.items():
        if ident in HEAD:
            continue
        if entry.get("section") != section:
            section = entry.get("section")
            blocks.append(f"## {section.strip()}")
            text = data.get("sections", {}).get(section, "").strip()
            blocks += [text] if text else []
        blocks.append(block(ident, entry))
    return "\n\n".join(blocks) + "\n"


def block(ident, entry):
    """The Markdown for one requirement."""
    field = lambda label: (f"**{label}:** " + (
        ", ".join(value) if isinstance(value, list) else value.strip())
        for value in [entry.get(LABELS[label])] if value)
    blocks = [f"### {ident} — {entry.get('title', '').strip()}",
              *field("Derived from")]
    if "requirement" in entry:
        blocks.append(entry["requirement"].strip())
    fields = [line for label in LABELS if label != "Derived from"
              for line in field(label)]
    return "\n\n".join(blocks + (["\n".join(fields)] if fields else []))


def load_hazards(path, reqs, withdrawn):
    """The hazard file's content, and what is wrong with it. reqs: the IDs of
    this repo's requirements; withdrawn: those of them that are withdrawn."""
    data, unread = parse(path)
    if unread:
        return data, unread
    errors = [f"{name} must be text" for name in ("title", "intro", "notes")
              if not isinstance(data.get(name, None if name == "title" else ""),
                                str)]
    errors += [f"{name} must not hold a table: each hazard is a [HAZ-AREA-NNN] "
               f"table in the TOML" for name in ("intro", "notes")
               if re.search(r"(?m)^[ \t]*\|", str(data.get(name, "")))]
    areas = {i.rsplit("-", 1)[0] for i in reqs}
    for ident, entry in data.items():
        if ident in ("title", "intro", "notes"):
            continue
        if not re.fullmatch(HAZ, ident) or not isinstance(entry, dict):
            errors.append(f"'{ident}' is not title, intro, notes or a "
                          f"[HAZ-AREA-NNN] table")
            continue
        errors += [f"{ident}: unknown field '{name}'" for name in entry
                   if name not in ("hazard", "cause", "controls", "labeling",
                                   "note")]
        for name in ("hazard", "cause", "labeling", "note"):
            value = entry.get(name, "-")
            if not isinstance(value, str) or not value.strip():
                errors.append(f"{ident}: {name} must be text, and not empty")
            elif "|" in value:
                errors.append(f"{ident}: {name} must not hold '|', which ends "
                              f"a table cell")
        errors += [f"{ident} has no {name}" for name in ("hazard", "cause")
                   if name not in entry]
        controls = entry.get("controls", [])
        if not isinstance(controls, list) or not all(
                isinstance(i, str) and re.fullmatch(REQ, i) for i in controls):
            errors.append(f"{ident}: controls must be a list of IDs such as "
                          f"REQ-AREA-NNN; other text goes in labeling or note")
            continue
        errors += [f"{ident} lists {i}, which is not a requirement here"
                   for i in controls
                   if i.rsplit("-", 1)[0] in areas and i not in reqs]
        errors += [f"{ident} lists {i} as a control, but it is withdrawn: name "
                   f"what controls the hazard now, or remove it"
                   for i in controls if i in withdrawn]
        if not controls and not {"labeling", "note"} & entry.keys():
            errors.append(f"{ident} has no controls, labeling or note")
    return data, [f"{path}: {error}" for error in errors]


def generated(name):
    return (f"{GENERATED}{name}. Do not edit: change that file, then "
            f"run\n     python tools/requirements.py (make genreq). -->")


def hazard_markdown(name, data):
    rows = ["| ID | Hazard | Cause | Controls |",
            "|----|--------|-------|----------|"]
    for ident, entry in data.items():
        if isinstance(entry, dict):
            controls = [", ".join(entry.get("controls", [])),
                        entry.get("note", ""),
                        "Labeling: " * ("labeling" in entry)
                        + entry.get("labeling", "")]
            cells = [ident, entry["hazard"], entry["cause"],
                     ". ".join(c.strip().rstrip(".") for c in controls if c)]
            rows.append("| " + " | ".join(" ".join(c.split()) for c in cells)
                        + " |")
    blocks = [generated(name), f"# {data['title'].strip()}",
              data.get("intro", "").strip(), "\n".join(rows),
              data.get("notes", "").strip()]
    return "\n\n".join(b for b in blocks if b) + "\n"


def quoted(text):
    """A TOML string that reads as text."""
    text = text.strip()
    if "\n" not in text and len(text) < 90:
        return json.dumps(text, ensure_ascii=False)
    if "'''" in text or text.endswith("'"):
        return json.dumps(text, ensure_ascii=False)
    return f"'''\n{text}\n'''"


def converted(text):
    """TOML for a hand-written Markdown file, which must read back the same.
    Raises ValueError if it cannot."""
    result = convert(text)
    old, new = read(text, "a.md"), read(result, "a.toml")
    wrong = sorted(i for i in old.keys() | new.keys()
                   if i not in old or i not in new or not same(old[i], new[i]))
    if wrong:
        raise ValueError(f"converting it would change {', '.join(wrong)}")
    if reservations(text, "a.md") != reservations(result, "a.toml"):
        raise ValueError("a table that reserves IDs is below a requirement, "
                         "and would become part of it: move it to the top")
    return result


def convert(text):
    """TOML for a hand-written Markdown file. Raises ValueError on content that
    has no place in the TOML."""
    out, section, sections = [], None, []
    for block in re.split(r"(?m)^(?=#{1,3} )", text):
        heading, _, body = block.strip().partition("\n")
        if not heading:
            continue
        body = body.strip()
        if heading.startswith("# "):
            out.append(f"title = {quoted(heading[2:])}")
            if body:
                out.append(f"intro = {quoted(body)}")
            continue
        if heading.startswith("## "):
            section = heading[3:].strip()
            if body:
                sections.append(f"{json.dumps(section, ensure_ascii=False)} = "
                                f"{quoted(body)}")
            continue
        match = re.fullmatch(rf"### ({REQ}) — (\S.*)", heading)
        if not match:
            raise ValueError(f"'{heading}' is not a section or a requirement, "
                             f"'### REQ-AREA-NNN — Title'")
        ident, title = match.groups()
        fields, lines, current = {}, [], None
        for line in body.splitlines():
            field = FIELD.match(line)
            if field:
                current = LABELS[field[1]]
                if current in fields:
                    raise ValueError(f"{ident} has two {field[1]} fields")
                fields[current] = field[2]
            elif not line.strip():
                current = None
                lines.append("")
            elif current and current not in IDS:
                fields[current] += "\n" + line
            else:
                lines.append(line)
        for name, pattern in IDS.items():
            if name in fields:
                ids = re.findall(pattern, fields[name])
                if ", ".join(ids) != fields[name].strip().rstrip("."):
                    raise ValueError(f"{ident}: {name} holds more than IDs")
                fields[name] = ids
        fields["title"] = title
        if section:
            fields["section"] = section
        wanted = re.sub(r"\n{3,}", "\n\n", "\n".join(lines)).strip()
        if wanted:
            fields["requirement"] = wanted
        out.append("\n".join([f"[{ident}]"] + [
            f"{name} = " + (json.dumps(fields[name]) if name in IDS
                            else quoted(fields[name]))
            for name in ("title", "section", "derived_from", "requirement",
                         "verification", "allocated_to", "notes", "withdrawn")
            if name in fields]))
    if sections:
        at = next((n for n, block in enumerate(out) if block.startswith("[")),
                  len(out))
        out.insert(at, "\n".join(["[sections]", *sections]))
    return "\n\n".join(out) + "\n"


def convert_hazards(text):
    """TOML for a hand-written hazard table."""
    match = re.fullmatch(r"(?s)# ([^\n]+)\n(.*?)((?:^\|[^\n]*\n?)+)(.*)",
                         text.strip(), re.M)
    if not match:
        raise ValueError("it is not a title, text, one table and text")
    title, intro, table, notes = (part.strip() for part in match.groups())
    if re.search(r"(?m)^[ \t]*\|", notes):
        raise ValueError("it has more than one table")
    out = [f"{name} = {quoted(value)}" for name, value in
           (("title", title), ("intro", intro), ("notes", notes)) if value]
    header, _, *rows = ([c.strip() for c in line.strip().strip("|").split("|")]
                        for line in table.splitlines())
    if [h.lower() for h in header] != ["id", "hazard", "cause", "controls"]:
        raise ValueError("the table's columns are not ID, Hazard, Cause and "
                         "Controls")
    for row in rows:
        if len(row) != 4 or not re.fullmatch(HAZ, row[0]):
            raise ValueError(f"row '{row[0]}' is not a hazard")
        ident, hazard, cause, cell = row
        ids = []
        for first, last in re.findall(
                rf"({REQ})(?: (?:to|through) ({REQ}))?", cell):
            area, start = first.rsplit("-", 1)
            if last and last.rsplit("-", 1)[0] != area:
                raise ValueError(f"{ident}: {first} to {last} is not a range")
            end = int(last.rsplit("-", 1)[1]) if last else int(start)
            ids += [f"{area}-{n:03}" for n in range(int(start), end + 1)]
        # A plain list of IDs, then other text; or text that names the IDs.
        plain = re.match(rf"{REQ}(?:(?:, | to | through ){REQ})*(?:\. |\.?$)",
                         cell)
        rest = cell[plain.end():] if plain else cell
        note, _, labeling = rest.partition("Labeling: ")
        lines = [f"[{ident}]", f"hazard = {quoted(hazard)}",
                 f"cause = {quoted(cause)}"]
        lines += [f"controls = {json.dumps(list(dict.fromkeys(ids)))}"] * bool(ids)
        lines += [f"{name} = {quoted(value)}" for name, value in
                  (("note", note), ("labeling", labeling)) if value.strip()]
        out.append("\n".join(lines))
    return "\n\n".join(out) + "\n"


def written(folder):
    """The Markdown files that hold requirements."""
    return sorted(p for p in folder.glob("*.md")
                  if p.name != "README.md" and not p.name.startswith("._"))


def install_hook():
    """Makes git run .githooks/pre-commit in this clone, if it has no hook of
    its own. Anyone else adds the line themselves. git's setting for this,
    core.hooksPath, would also run any other hook that a branch adds there."""
    git = lambda *args: subprocess.run(["git", *args], capture_output=True,
                                       encoding="utf-8").stdout.strip()
    ours = Path(".githooks/pre-commit")
    if not ours.is_file():
        print(f"error: there is no {ours.as_posix()} here to run")
        return 1
    try:
        folder = git("rev-parse", "--git-path", "hooks")  # as git reads it
    except FileNotFoundError:
        print("error: git is not installed, or not on the PATH")
        return 1
    if not folder:
        print("error: this is not a git repository")
        return 1
    hook = Path(folder) / "pre-commit"
    if hook.exists() and (hook.samefile(ours) or RUN_HOOK in hook.read_text(
            encoding="utf-8", errors="replace").splitlines()):
        print(f"git already runs {ours}")
        return 0
    if hook.exists() or hook.is_symlink():
        print(f"error: {hook} is not this repo's, and is not changed. Add this "
              f"line to it:\n{RUN_HOOK}")
        return 1
    if git("config", "core.hooksPath"):
        print(f"error: git runs hooks from {folder}, which is not changed. To "
              f"check commits, make an executable {hook} with:\n{LAUNCHER}")
        return 1
    hook.parent.mkdir(parents=True, exist_ok=True)
    hook.write_text(LAUNCHER, encoding="utf-8", newline="\n")
    hook.chmod(0o755)
    print(f"installed {hook}")
    return 0


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    what = parser.add_mutually_exclusive_group()
    what.add_argument("--check", action="store_true",
                      help="write nothing; fail if a Markdown file is out of date")
    what.add_argument("--convert", action="store_true",
                      help="make the TOML from Markdown that has none yet")
    what.add_argument("--install-hook", action="store_true",
                      help="check at each commit in this clone")
    parser.add_argument("--docs", type=Path, default=Path("docs"),
                        help="the folder that holds requirements/ and "
                             "process/hazards.toml; default: docs")
    args = parser.parse_args()
    if args.install_hook:
        return install_hook()
    folder = args.docs / "requirements"
    hazards = args.docs / "process/hazards.toml"
    errors, seen, withdrawn, output = [], {}, set(), {}
    if args.convert:
        for path in written(folder):
            target = path.with_suffix(".toml")
            if not target.exists():
                try:
                    output[target] = converted(
                        path.read_text(encoding="utf-8"))
                except ValueError as error:
                    errors.append(f"{path}: {error}")
        source = hazards.with_suffix(".md")
        if source.exists() and not hazards.exists():
            try:
                output[hazards] = convert_hazards(
                    source.read_text(encoding="utf-8"))
            except ValueError as error:
                errors.append(f"{source}: {error}")
    else:
        files = sorted(p for p in folder.glob("*.toml")
                         if not p.name.startswith("._"))
        for path in files:
            data, wrong = load(path)
            errors += wrong
            for ident in (i for i in data if re.fullmatch(REQ, i)):
                if ident in seen:
                    errors.append(f"{ident} is in both {seen[ident]} and {path}")
                seen[ident] = path
                if isinstance(data[ident], dict) and "withdrawn" in data[ident]:
                    withdrawn.add(ident)
            if not wrong:
                output[path.with_suffix(".md")] = markdown(path.name, data)
        if hazards.exists():
            data, wrong = load_hazards(hazards, seen, withdrawn)
            errors += wrong
            if not wrong:
                output[hazards.with_suffix(".md")] = hazard_markdown(
                    hazards.name, data)
        # In a converted repo, or if it was generated, Markdown needs its TOML.
        errors += [f"{p} has no {p.stem}.toml: write it there, or run "
                   f"--convert if the Markdown was never generated"
                   for p in [*written(folder), hazards.with_suffix(".md")]
                   if p.exists() and not p.with_suffix(".toml").exists()
                   and (files or p.read_text(encoding="utf-8", errors="replace")
                        .startswith(GENERATED))]
    if not errors:
        for path, text in output.items():
            if path.exists() and path.read_text(encoding="utf-8") == text:
                continue
            if args.check:
                errors.append(f"{path} is out of date: run make genreq (python "
                              f"tools/requirements.py), and commit it with the "
                              f"TOML")
            else:
                path.write_text(text, encoding="utf-8", newline="\n")
                print(f"wrote {path}")
    for error in errors:
        print(f"error: {error}")
    print(f"{len(seen)} requirements, {len(errors)} problems")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
