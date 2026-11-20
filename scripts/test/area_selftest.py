#!/usr/bin/env python3
"""fx-area-selftest host tool: the area self-test manifest and reports.

  area_selftest.py check-manifest [--manifest M] [--inventory I]
      every inventory row of docs/design/os-feature-inventory.md appears in
      exactly one `row` line of config/area-selftest.lst, every check names
      known rows, every row without a check carries gap=; exit 1 otherwise.
  area_selftest.py summary REPORT [--selftest SELFTEST.LOG] [--json]
      parses AREAREPORT.TXT (or the driver's AREATEST.LOG) fetched by scp,
      optionally resolves KERNEL checks from a T-boot SELFTEST.LOG, prints
      the counts per area and every FAIL; exit 1 when a check or row failed,
      2 when the report is incomplete or unreadable.
  area_selftest.py sync [--manifest M] [--inventory I]
      appends a `row <ID> area=<section default> gap=no_runtime_check_yet`
      line for every inventory row the manifest lacks (lanes then add checks).

The report grammar is the one apps/areatest/model.c writes (docs/design/
area-selftest.md, section "Report"). SPDX-License-Identifier: MIT"""
from __future__ import annotations

import argparse
import json
import re
import shlex
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MANIFEST = ROOT / "config/area-selftest.lst"
INVENTORY = ROOT / "docs/design/os-feature-inventory.md"
KINDS = ("program", "menu", "frames", "scroll", "gl", "win32", "dos", "installer", "standby", "keys", "kernel", "input", "files")
STATUSES = ("PENDING", "PASS", "FAIL", "SKIP", "UNCHECKED", "KERNEL")
ROW_ID = re.compile(r"^[A-Z][A-Z0-9]*-[0-9]+[a-z]?$")
CHECK_ID = re.compile(r"^[a-z0-9._-]{1,31}$")
SECTION_AREA = {"BT": 0, "SD": 8, "SS": 0, "WM": 1, "KB": 1, "DT": 1, "SM": 1, "TB": 1, "FM": 1, "DD": 1, "CB": 1,
                "CD": 1, "FT": 2, "PR": 2, "IN": 8, "AC": 2, "DS": 2, "MM": 3, "PW": 8, "TM": 2, "ST": 3, "NW": 4,
                "DOS": 6, "W32": 5, "CP": 2, "AX": 3, "SY": 3, "HP": 1, "ER": 3, "XF": 0}


class ManifestError(ValueError):
    pass


@dataclass
class Check:
    id: str
    kind: str
    area: int
    bound: int = 10000
    program: str = ""
    arg: str = ""
    kernel: str = ""
    expect: list = field(default_factory=list)
    reject: list = field(default_factory=list)
    rows: list = field(default_factory=list)
    status: str = "PENDING"
    reason: str = ""
    figures: str = ""
    ms: int = 0


@dataclass
class Row:
    id: str
    area: int
    gap: str = ""
    status: str = "UNCHECKED"


@dataclass
class Manifest:
    areas: dict
    checks: dict
    rows: dict


def parse_manifest(text: str) -> Manifest:
    """Mirror of at_manifest_parse (apps/areatest/model.c)."""
    areas, checks, rows = {}, {}, {}
    seen_format = False
    for number, raw in enumerate(text.splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        try:
            words = shlex.split(line, comments=False, posix=True)
        except ValueError as error:
            raise ManifestError(f"line {number}: {error}")
        # as the C parser: a word that starts with '#' ends the line
        words = words[:next((i for i, w in enumerate(words) if w.startswith("#")), len(words))]
        if not words:
            continue
        head = words[0]
        if head == "format":
            if words[1:] != ["1"]:
                raise ManifestError(f"line {number}: unsupported format")
            seen_format = True
            continue
        if not seen_format:
            raise ManifestError(f"line {number}: format line must come first")
        if head == "area":
            if len(words) != 4 or not words[1].isdigit() or int(words[1]) > 8 or int(words[1]) in areas:
                raise ManifestError(f"line {number}: bad area line")
            areas[int(words[1])] = (words[2], words[3])
        elif head == "check":
            if len(words) < 2 or not CHECK_ID.match(words[1]) or words[1] in checks:
                raise ManifestError(f"line {number}: bad or duplicate check id")
            c = Check(words[1], "", -1)
            for word in words[2:]:
                if "=" not in word:
                    raise ManifestError(f"line {number}: expected key=value: {word}")
                key, value = word.split("=", 1)
                if key == "kind":
                    if value not in KINDS:
                        raise ManifestError(f"line {number}: unknown kind {value}")
                    c.kind = value
                elif key == "area":
                    c.area = int(value)
                elif key == "bound":
                    c.bound = int(value)
                    if not 100 <= c.bound <= 900000:
                        raise ManifestError(f"line {number}: bad bound")
                elif key in ("program", "arg", "kernel"):
                    setattr(c, key, value)
                elif key in ("expect", "reject"):
                    getattr(c, key).append(value)
                    if len(getattr(c, key)) > 3:
                        raise ManifestError(f"line {number}: more than three {key} predicates")
                elif key == "rows":
                    c.rows = [r for r in value.split(",") if r]
                    if len(c.rows) > 12 or len(set(c.rows)) != len(c.rows) or not all(ROW_ID.match(r) for r in c.rows):
                        raise ManifestError(f"line {number}: bad rows")
                else:
                    raise ManifestError(f"line {number}: unknown key {key}")
            if not c.kind or not 0 <= c.area <= 8:
                raise ManifestError(f"line {number}: check without kind or area")
            if c.kind in ("program", "gl", "dos") and not c.program:
                raise ManifestError(f"line {number}: {c.id} needs program=")
            if c.kind == "win32" and not c.program.startswith("/"):
                raise ManifestError(f"line {number}: {c.id} needs an absolute program=")
            if c.kind == "kernel" and not c.kernel:
                raise ManifestError(f"line {number}: {c.id} needs kernel=")
            if c.kind == "input" and (not c.arg or not c.program):
                raise ManifestError(f"line {number}: {c.id} needs arg=<chords> and program=")
            if c.kind == "files":
                parent, _, child = c.arg.rpartition("/")
                if not c.arg.startswith("/") or not parent or not re.fullmatch(r"[A-Za-z0-9]+", child) or c.program != "files":
                    raise ManifestError(f"line {number}: {c.id} needs program=files and arg=/<parent>/<child>")
            if len(c.arg) >= 160 or len(c.program) >= 96:
                raise ManifestError(f"line {number}: {c.id} program or arg too long")
            checks[c.id] = c
        elif head == "row":
            if len(words) < 3 or not ROW_ID.match(words[1]) or words[1] in rows:
                raise ManifestError(f"line {number}: bad or duplicate row")
            r = Row(words[1], -1)
            for word in words[2:]:
                if word.startswith("area="):
                    r.area = int(word[5:])
                elif word.startswith("gap=") and len(word) > 4:
                    r.gap = word[4:]
                else:
                    raise ManifestError(f"line {number}: unknown row key {word}")
            if not 0 <= r.area <= 8:
                raise ManifestError(f"line {number}: row without area")
            rows[r.id] = r
        else:
            raise ManifestError(f"line {number}: unknown directive {head}")
    if not seen_format:
        raise ManifestError("empty manifest")
    for c in checks.values():
        if c.area not in areas:
            raise ManifestError(f"check {c.id} names an undeclared area")
        for r in c.rows:
            if r not in rows:
                raise ManifestError(f"check {c.id} names an unknown row {r}")
    for r in rows.values():
        if r.area not in areas:
            raise ManifestError(f"row {r.id} names an undeclared area")
    return Manifest(areas, checks, rows)


def inventory_rows(text: str) -> list:
    """Feature rows of sections 1-29 and the external-format gaps, in order, first occurrence."""
    rows, section = [], None
    for line in text.splitlines():
        if line.startswith("## "):
            section = line
            continue
        if not section or not re.match(r"## ([0-9]+\.|External-format)", section):
            continue
        m = re.match(r"^\| ([A-Z][A-Z0-9]*-[0-9]+[a-z]?) \|", line)
        if m and m.group(1) not in rows:
            rows.append(m.group(1))
    return rows


def check_manifest(manifest: Manifest, inventory: list) -> list:
    problems = []
    listed = set(manifest.rows)
    for rid in inventory:
        if rid not in listed:
            problems.append(f"inventory row {rid} missing from the manifest")
    for rid in manifest.rows:
        if rid not in inventory:
            problems.append(f"manifest row {rid} is not in the inventory")
    covered = {r for c in manifest.checks.values() for r in c.rows}
    for row in manifest.rows.values():
        if row.id not in covered and not row.gap:
            problems.append(f"row {row.id} has no check and no gap=")
        if row.id in covered and row.gap:
            problems.append(f"row {row.id} has a check and a stale gap={row.gap}")
    for c in manifest.checks.values():
        for p in c.expect + c.reject:
            if len(p) >= 96:
                problems.append(f"check {c.id}: predicate longer than 95 bytes")
    return problems


def aggregate(manifest: Manifest) -> None:
    """Mirror of at_rows_aggregate."""
    for row in manifest.rows.values():
        states = [c.status for c in manifest.checks.values() if row.id in c.rows]
        if not states:
            row.status = "UNCHECKED"
        elif "FAIL" in states:
            row.status = "FAIL"
        elif "PENDING" in states or "UNCHECKED" in states:
            row.status = "UNCHECKED"
        elif "KERNEL" in states:
            row.status = "KERNEL"
        elif "PASS" in states:
            row.status = "PASS"
        else:
            row.status = "SKIP"


@dataclass
class Report:
    header: dict
    complete: bool
    checks: dict
    rows: dict
    summary: dict


def tokens(text: str) -> dict:
    out = {}
    for word in text.split():
        if "=" in word:
            k, v = word.split("=", 1)
            out.setdefault(k, v)
    return out


def parse_report(text: str) -> Report:
    header, checks, rows, summary = None, {}, {}, {}
    for line in text.splitlines():
        if line.startswith("CiukiOS area self-test "):
            header = tokens(line)
            if header.get("format") != "1":
                raise ValueError("unsupported report format")
        elif header is None:
            continue
        elif line.startswith("CHECK "):
            parts = line.split(" ", 3)
            if len(parts) < 3 or parts[1] not in STATUSES:
                continue
            checks[parts[2]] = {"status": parts[1], **tokens(parts[3] if len(parts) > 3 else "")}
        elif line.startswith("ROW "):
            parts = line.split(" ", 3)
            if len(parts) >= 3 and parts[1] in STATUSES:
                rows[parts[2]] = {"status": parts[1], **tokens(parts[3] if len(parts) > 3 else "")}
        elif line.startswith("SUMMARY "):
            summary = tokens(line)
    if header is None:
        raise ValueError("not an area self-test report")
    return Report(header, bool(summary), checks, rows, summary)


def kernel_results(text: str) -> dict:
    """SELFTEST.LOG result lines (docs/design/self-test.md section 4)."""
    out = {}
    for line in text.splitlines():
        if line.startswith("Details:"):
            break
        m = re.match(r"^(PASS|FAIL|SKIP) ([a-z0-9._]+)( .*)?$", line)
        if m:
            out[m.group(2)] = {"status": m.group(1), **tokens(m.group(3) or "")}
    return out


def merge(manifest: Manifest, report: Report, kernel: dict | None) -> None:
    for cid, data in report.checks.items():
        if cid in manifest.checks:
            c = manifest.checks[cid]
            c.status, c.reason = data["status"], data.get("reason", "")
            c.ms = int(data.get("ms", "0") or 0)
    if kernel is not None:
        for c in manifest.checks.values():
            if c.kind == "kernel":
                result = kernel.get(c.kernel)
                if result:
                    c.status = result["status"]
                    c.reason = result.get("reason", "") if c.status != "PASS" else ""
    aggregate(manifest)


def summary_lines(manifest: Manifest, report: Report) -> tuple[list, int]:
    lines = [f"area self-test run={report.header.get('run', '-')} build={report.header.get('build', '-')}"
             f" complete={'yes' if report.complete else 'no'}"]
    worst = 0 if report.complete else 2
    for area, (key, name) in sorted(manifest.areas.items()):
        cs = [c for c in manifest.checks.values() if c.area == area]
        rs = [r for r in manifest.rows.values() if r.area == area]
        count = lambda items, s: sum(1 for i in items if i.status == s)
        lines.append(f"area {area} {key}: checks pass={count(cs, 'PASS')} fail={count(cs, 'FAIL')} skip={count(cs, 'SKIP')}"
                     f" kernel={count(cs, 'KERNEL')} pending={count(cs, 'PENDING') + count(cs, 'UNCHECKED')}"
                     f" | rows pass={count(rs, 'PASS')} fail={count(rs, 'FAIL')} skip={count(rs, 'SKIP')}"
                     f" kernel={count(rs, 'KERNEL')} unchecked={count(rs, 'UNCHECKED')}")
    for c in manifest.checks.values():
        if c.status == "FAIL":
            lines.append(f"FAIL check {c.id} area={c.area} reason={c.reason or '-'} rows={','.join(c.rows) or '-'}")
            worst = max(worst, 1)
    for r in manifest.rows.values():
        if r.status == "FAIL":
            worst = max(worst, 1)
    return lines, worst


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    sub = parser.add_subparsers(dest="command", required=True)
    for name in ("check-manifest", "sync"):
        p = sub.add_parser(name)
        p.add_argument("--manifest", type=Path, default=MANIFEST)
        p.add_argument("--inventory", type=Path, default=INVENTORY)
    p = sub.add_parser("summary")
    p.add_argument("report", type=Path)
    p.add_argument("--manifest", type=Path, default=MANIFEST)
    p.add_argument("--selftest", type=Path)
    p.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)
    try:
        manifest = parse_manifest(args.manifest.read_text())
    except (OSError, ManifestError) as error:
        print(f"area_selftest: manifest: {error}", file=sys.stderr)
        return 2
    if args.command == "check-manifest":
        problems = check_manifest(manifest, inventory_rows(args.inventory.read_text()))
        for p in problems:
            print(p)
        covered = {r for c in manifest.checks.values() for r in c.rows}
        print(f"manifest: {len(manifest.rows)} rows, {len(manifest.checks)} checks, {len(covered)} rows with a check,"
              f" {len(problems)} problems")
        return 1 if problems else 0
    if args.command == "sync":
        missing = [r for r in inventory_rows(args.inventory.read_text()) if r not in manifest.rows]
        if missing:
            with args.manifest.open("a") as out:
                for rid in missing:
                    out.write(f"row {rid} area={SECTION_AREA.get(rid.split('-')[0], 0)} gap=no_runtime_check_yet\n")
        print(f"added {len(missing)} rows")
        return 0
    try:
        report = parse_report(args.report.read_text(errors="replace"))
    except (OSError, ValueError) as error:
        print(f"area_selftest: {error}", file=sys.stderr)
        return 2
    kernel = kernel_results(args.selftest.read_text(errors="replace")) if args.selftest else None
    merge(manifest, report, kernel)
    lines, worst = summary_lines(manifest, report)
    if args.json:
        print(json.dumps({"run": report.header.get("run"), "complete": report.complete,
                          "checks": {c.id: {"status": c.status, "reason": c.reason, "area": c.area} for c in manifest.checks.values()},
                          "rows": {r.id: {"status": r.status, "area": r.area} for r in manifest.rows.values()}}, indent=1))
    else:
        print("\n".join(lines))
    return worst


if __name__ == "__main__":
    sys.exit(main())
