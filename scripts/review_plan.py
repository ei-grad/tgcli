# /// script
# requires-python = ">=3.11"
# dependencies = ["tiktoken==0.14.0"]
# ///
"""Expand the review assignments for the tracked working tree."""

import argparse
import re
import subprocess
import tomllib
from fnmatch import fnmatchcase
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def assign(files, scopes):
    candidates = {"paths": {name: name for name in files}, "stems": {}, "tests": {}}
    for name in files:
        if name.startswith(("src/", "tests/")):
            base = (
                name.removeprefix("tests/")
                if name.startswith(("tests/support/", "tests/golden/"))
                else Path(name).name
            )
            stem = re.sub(r"(_test)?\.(cpp|hpp|inc)$", "", base)
            candidates["stems"][name] = stem
            if name.startswith("tests/"):
                candidates["tests"][name] = stem

    groups = {}
    owners = {name: [] for name in files}
    errors = []
    for key, rule in scopes.items():
        unused = rule.keys() - {"name", *candidates}
        if unused or not rule.get("name"):
            errors.append(f"{key}: missing name or unknown fields {sorted(unused)}")
        selected = set()
        for field, names in candidates.items():
            for pattern in rule.get(field, "").split():
                matches = {
                    name for name, value in names.items() if fnmatchcase(value, pattern)
                }
                if not matches:
                    errors.append(f"{key}: unused {field} pattern {pattern}")
                selected.update(matches)
        if not selected:
            errors.append(f"{key}: empty scope")
        groups[key] = sorted(selected)
        for name in selected:
            owners[name].append(key)
    for name, keys in owners.items():
        if len(keys) != 1:
            errors.append(f"{name}: expected one owner, got {keys}")
    if errors:
        raise ValueError("\n".join(errors))
    return groups


def section_ranges(design, sections):
    starts = {}
    lines = design.splitlines()
    for i, line in enumerate(lines):
        if not re.match(r"^## |^### \d", line):
            continue
        anchor = re.fullmatch(
            r'<a id="([\w-]+)"></a>', next((s for s in lines[i + 1 :] if s.strip()), "")
        )
        if not anchor or anchor[1] in starts:
            raise ValueError(
                f"DESIGN.md:{i + 1}: missing or duplicate section ID for {line}"
            )
        starts[anchor[1]] = i + 1 if starts else 1
    if not starts or starts.keys() != sections.keys():
        raise ValueError(
            f"Unmatched DESIGN.md sections: {sorted(starts.keys() ^ sections.keys())}"
        )
    return [
        (key, start, end - 1)
        for (key, start), end in zip(
            starts.items(), [*list(starts.values())[1:], len(lines) + 1], strict=True
        )
    ]


def check_refs(docs, files, scopes, sections):
    cycle = docs["REVIEW_CYCLE.md"]
    if any(len(pair) != 2 for pair in sections.values()):
        raise ValueError("Each section requires one design and one conformance reader")
    for column, prefix in enumerate(("D", "S")):
        readers = set(re.findall(rf"^\| ({prefix}\d+) \|", cycle, re.MULTILINE))
        assigned = {pair[column] for pair in sections.values()}
        if readers != assigned:
            raise ValueError(f"Unmatched readers: {sorted(readers ^ assigned)}")
    briefs = set(re.findall(r"^\| (\d+) \|", cycle, re.MULTILINE))
    if briefs != scopes.keys() - {"Lead", "Design"}:
        raise ValueError("Code briefs and scopes disagree")
    for source, text in docs.items():
        for link in re.findall(r"\]\(([^)]+)\)", text):
            if "://" in link:
                continue
            target, _, anchor = link.partition("#")
            target = target or source
            if target not in files:
                raise ValueError(f"{source}: unknown file {target}")
            if anchor and f'<a id="{anchor}"></a>' not in (ROOT / target).read_text():
                raise ValueError(f"{source}: unknown anchor {link}")


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT).decode()


def main():
    import tiktoken

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--check", action="store_true", help="validate without printing the plan"
    )
    args = parser.parse_args()
    config = tomllib.loads((ROOT / "review/scopes.toml").read_text())
    files = git("ls-files", "-z").split("\0")[:-1]
    scopes = config["scope"]
    sections = config["sections"]
    groups = assign(files, scopes)
    ranges = section_ranges((ROOT / "DESIGN.md").read_text(), sections)
    docs = {name: (ROOT / name).read_text() for name in config["budgets"]}
    check_refs(docs, files, scopes, sections)
    enc = tiktoken.get_encoding("o200k_base")
    for name, text in docs.items():
        count = len(enc.encode_ordinary(text))
        limit = config["budgets"][name]
        warning = "::warning::" if count > limit else ""
        print(f"{warning}{name} {count}/{limit} tokens")
    print(f"{len(files)} tracked files, {len(ranges)} design ranges")
    if args.check:
        return
    dirty = " + local changes" if git("status", "--porcelain", "-uno") else ""
    print(f"Revision {git('rev-parse', 'HEAD').strip()}{dirty} (o200k_base)")
    for key, start, end in ranges:
        print(*sections[key], f"DESIGN.md:{start}-{end}", key)
    for key, names in groups.items():
        total = assets = 0
        for name in names:
            count = len(enc.encode_ordinary((ROOT / name).read_text()))
            total += count
            if ".generated." in name or (
                name.startswith(("docs/raw/", "docs/schemas/"))
                and name.endswith(".json")
            ):
                assets += count
        print(
            f"\n{key} {scopes[key]['name']} | {total - assets} tokens + {assets} asset tokens"
        )
        print(*names, sep="\n")


if __name__ == "__main__":
    try:
        main()
    except ValueError as error:
        raise SystemExit(str(error)) from error
