#!/usr/bin/env python3
"""Record existing release evidence and report readiness; never execute a gate."""

from __future__ import annotations

import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import re
import sys
import uuid

ROOT = Path(__file__).resolve().parents[1]
INVENTORY = "config/release-gates.json"
RECORDS = "build/release-evidence"
RESULTS = ("PASS", "FAIL", "INCOMPLETE", "NOT RUN")
KINDS = ("host suite", "static image check", "QEMU suite", "virtual machine import", "physical machine")
HASHES = {"disk_sha256": 64, "iso_sha256": 64, "source_commit": 40}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def json_bytes(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":")).encode()


def fingerprint(value):
    return hashlib.sha256(json_bytes(value)).hexdigest()


def read_json(path):
    path = Path(path)
    require(path.stat().st_size <= 64 * 1024 * 1024, f"JSON exceeds 64 MiB: {path}")
    return json.loads(path.read_text(encoding="utf-8"))


def identity(disk_sha256, iso_sha256, source_commit):
    values = dict(disk_sha256=disk_sha256, iso_sha256=iso_sha256, source_commit=source_commit)
    for key, size in HASHES.items():
        require(isinstance(values[key], str) and re.fullmatch(f"[0-9a-f]{{{size}}}", values[key]),
                f"invalid {key}: full lowercase hash required")
    return values


def inventory(data):
    require(isinstance(data, dict) and data.get("schema_version") == 1, "unsupported gate inventory")
    gates = data.get("gates")
    require(isinstance(gates, list) and gates, "empty gate inventory")
    seen = set()
    for gate in gates:
        require(isinstance(gate, dict), "invalid gate")
        name = gate.get("id")
        require(isinstance(name, str) and re.fullmatch(r"[a-z0-9][a-z0-9-]*", name)
                and name not in seen, "invalid or duplicate gate id")
        seen.add(name)
        require(gate.get("kind") in KINDS and type(gate.get("required")) is bool,
                f"{name}: invalid kind/required")
        require(isinstance(gate.get("command"), str) and gate["command"].strip(), f"{name}: command required")
        expected = ["source_commit"] if gate["kind"] == "host suite" else ["disk_sha256", "iso_sha256"]
        require(gate.get("bindings") == expected, f"{name}: bindings must be {expected}")
        if gate["kind"] == "QEMU suite":
            require(isinstance(gate.get("suite"), str) and re.fullmatch(r"[a-z0-9-]+", gate["suite"]),
                    f"{name}: suite required")
    require(any(g["required"] for g in gates), "inventory has no required gates")
    return gates


def suite_definition(root, name, reader=None):
    """Resolve declared prerequisites and F1 aliases as run.py does, without running it.

    Include the live-browser summary row and DOS coverage pins used by acc-t23.
    Hash all input definitions so edits invalidate earlier records.
    """
    reader = reader or (lambda path: read_json(root / path))
    inputs, cases, seen = {}, [], set()
    active = set()

    def add(part):
        require(part not in active, "cyclic suite prerequisites")
        if part in seen:
            return
        require(isinstance(part, str) and re.fullmatch(r"[a-z0-9-]+", part), "invalid suite name")
        active.add(part)
        path = f"tests/suites/{part}.json"
        data = reader(path)
        require(data.get("schema_version") == 1 and isinstance(data.get("cases"), list), "invalid suite")
        inputs[path] = data
        for prerequisite in data.get("prerequisites", []):
            add(prerequisite)
        for case in data["cases"]:
            if case.get("probe") in ("all", "core"):
                require(case.get("probe_cases"), "missing expanded probe cases")
                cases.extend({**case, **c} for c in case["probe_cases"])
            else:
                cases.append(case)
        seen.add(part)
        active.remove(part)
        if part == name:
            for case in data.get("physical_cases", []):
                cases.append({**case, "_import": True})
            if data.get("browser_wan"):
                cases.append({"id": "acc-netsurf-live", "_wan": True})

    add(name)
    if name == "acc-t23":
        path = "tests/dos-titles/extenders.json"
        inputs[path] = reader(path)
    ids = [case_key(c) for c in cases]
    require(all(isinstance(i[0], str) and i[0] for i in ids) and len(ids) == len(set(ids)), "duplicate/missing case identity")
    return cases, inputs


def case_key(case):
    return (case.get("id", case.get("probe")), case.get("profile"),
            case.get("attempt", 1), case.get("boot_kind", "cold"))


def definition(root, gate, reader=None):
    return fingerprint({"gate": gate, "suite_inputs": suite_definition(root, gate["suite"], reader)[1]
                        if "suite" in gate else {}})


def runner_profile(evidence):
    """Ordinary boots name one profile; LAN parents retain each guest's boot."""
    profile = evidence.get("qemu", {}).get("profile", {}).get("name")
    if "guests" in evidence:
        guests = evidence["guests"]
        require(isinstance(guests, list) and guests, "missing LAN guest profiles")
        profiles = [g["evidence"].get("qemu", {}).get("profile", {}).get("name") for g in guests]
        require(all(isinstance(p, str) and p for p in profiles) and len(set(profiles)) == 1,
                "missing/conflicting LAN guest profiles")
        require(profile is None or profile == profiles[0], "conflicting LAN parent profile")
        profile = profiles[0]
    return profile


def runner_result(root, gate, summary, hashes, reader=None):
    """Consume verdicts, including all declared cases, with their actual media identities."""
    cases, inputs = suite_definition(root, gate["suite"], reader)
    require(summary.get("schema_version") == 1 and summary.get("suite") == gate["suite"], "wrong runner suite/schema")
    rows = summary.get("cases")
    require(isinstance(rows, list), "runner cases must be a list")
    by_id, problems = {}, []
    failed = False
    for row in rows:
        require(isinstance(row, dict) and isinstance(row.get("case"), str), "invalid runner case")
        evidence = row.get("evidence") or {}
        profile = runner_profile(evidence)
        key = (row["case"], profile, row.get("attempt", 1), row.get("boot_kind", "cold"))
        require(key not in by_id, "duplicate runner case: " + row["case"])
        require(row.get("outcome") in ("pass", "fail", "not_run"), "invalid runner outcome")
        by_id[key] = row
        if row["outcome"] != "pass":
            problems.append(f"{row['case']}: {row['outcome']}")
            failed |= row["outcome"] == "fail"
    missing = {case_key(c) for c in cases} - by_id.keys()
    problems.extend("missing case: " + str(c) for c in sorted(missing, key=str))
    for case in cases:
        name = case.get("id", case.get("probe"))
        row = by_id.get(case_key(case))
        if row is None or row["outcome"] != "pass":
            continue
        evidence = row.get("evidence") or {}
        expected = hashes["iso_sha256" if case.get("iso") else "disk_sha256"]
        actual = evidence.get("image", {}).get("sha256")
        if case.get("_wan"):
            actual = evidence.get("browser_wan_identity", {}).get("image_sha256")
        elif case.get("_import"):
            imports = row.get("imports", [])
            actual = hashes["disk_sha256"] if imports and all(
                r.get("image_sha256") == hashes["disk_sha256"] for r in imports) else None
        elif case.get("base_image"):
            # A separate installed fixture must retain verified lineage. Even
            # a canonical-looking image hash cannot replace a missing record.
            lineage = evidence.get("image", {}).get("lineage") or {}
            if (lineage.get("schema_version") != 1 or
                    lineage.get("fixture_sha256") != actual or
                    not isinstance(actual, str) or not re.fullmatch(r"[0-9a-f]{64}", actual) or
                    not re.fullmatch(r"[0-9a-f]{64}", lineage.get("source_result_sha256", ""))):
                actual = None
            else:
                actual = lineage.get("base_disk_sha256")
        if actual != expected:
            problems.append(name + ": missing/stale media hash")
        if evidence.get("outcome", "pass") != "pass":
            failed = True
            problems.append(name + ": conflicting embedded verdict")
    if gate["suite"] == "acc-t23":
        # Same certificate comparison as dos_extender_matrix.coverage; use the
        # release commit's pins, rather than importing a different checkout's pins.
        for extender in inputs["tests/dos-titles/extenders.json"]["extenders"]:
            expected = {k: extender[k] for k in ("id", "sha256", "fixture_sha256", "behaviors", "vesa_modes", "path")}
            matches = [row for row in rows if row.get("outcome") == "pass" and
                       (row.get("evidence") or {}).get("image", {}).get("sha256") == hashes["disk_sha256"] and
                       expected in (row.get("evidence") or {}).get("extender_coverage", [])]
            if len(matches) != 1:
                problems.append("missing/duplicate extender certificate: " + extender["id"])
    return ("FAIL" if failed else "INCOMPLETE" if problems else "PASS"), problems


def validate_record(record):
    require(record.get("schema_version") == 1 and record.get("result") in RESULTS, "invalid evidence schema/result")
    identity(**record["hashes"])
    require(isinstance(record.get("gate_id"), str), "missing gate id")
    require(re.fullmatch(r"[0-9a-f]{64}", record.get("definition_sha256", "")), "invalid gate definition hash")
    for field in ("recorded_by", "output", "note"):
        require(isinstance(record.get(field), str), "invalid " + field)
    require(record["recorded_by"].strip() and (record["output"].strip() or record["note"].strip()),
            "recorder and output/note required")
    date = datetime.fromisoformat(record["recorded_at"])
    require(date.tzinfo is not None and date.utcoffset().total_seconds() == 0, "record date must be UTC")
    return date


def record_run(root, gate, hashes, recorded_by, *, result=None, note="", output=None, summary=None, reader=None):
    identity(**hashes)
    problems = []
    data = None
    if gate["kind"] == "QEMU suite":
        require(summary is not None and result is None, "runner gate needs --summary; its verdict cannot be overridden")
        data = read_json(summary)
        result, problems = runner_result(root, gate, data, hashes, reader)
        output = str(Path(summary).resolve())
    else:
        require(summary is None and result in RESULTS, "non-runner gate needs --result")
    record = {"schema_version": 1, "gate_id": gate["id"], "result": result,
              "recorded_at": datetime.now(timezone.utc).isoformat(), "hashes": hashes,
              "recorded_by": recorded_by, "output": str(output or ""), "note": note,
              "definition_sha256": definition(root, gate, reader), "problems": problems}
    validate_record(record)
    target = root / RECORDS / uuid.uuid4().hex
    target.mkdir(parents=True, exist_ok=False)
    if data is not None:
        # Retain JSON only: runner summaries/checkpoints are overwritten and
        # passing run directories can be pruned. No disks or captures are copied.
        (target / "runner.json").write_bytes(json_bytes(data) + b"\n")
        record["runner_sha256"] = fingerprint(data)
    (target / "record.json").write_text(json.dumps(record, indent=2) + "\n", encoding="utf-8")
    return target / "record.json"


def report(root, data, hashes, reader=None):
    identity(**hashes)
    gates = inventory(data)
    records, errors = [], []
    for path in sorted((root / RECORDS).glob("*/record.json")):
        try:
            record = read_json(path)
            date = validate_record(record)
            records.append((date, path, record))
        except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
            errors.append(f"invalid evidence {path}: {error}")
    rows = []
    for gate in gates:
        expected = definition(root, gate, reader)
        matching = [(date, path, r) for date, path, r in records if r["gate_id"] == gate["id"] and
                    r["definition_sha256"] == expected and
                    all(r["hashes"][key] == hashes[key] for key in gate["bindings"])]
        status, reason, chosen = "NOT RUN", "missing evidence", None
        if matching:
            # A later FAIL/INCOMPLETE invalidates an earlier PASS for this identity.
            date, chosen, record = max(matching, key=lambda item: (item[0], str(item[1])))
            status, reason = record["result"], record["note"] or record["output"]
            if gate["kind"] == "QEMU suite":
                try:
                    summary = read_json(chosen.parent / "runner.json")
                    require(record.get("runner_sha256") == fingerprint(summary), "runner snapshot hash mismatch")
                    derived, problems = runner_result(root, gate, summary, hashes, reader)
                    require(derived == status, "record contradicts runner verdict")
                    if problems:
                        reason = "; ".join(problems)
                except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
                    status, reason = "INCOMPLETE", "invalid runner evidence: " + str(error)
        elif any(r["gate_id"] == gate["id"] for _, _, r in records):
            reason = "stale evidence (media/source or gate definition differs)"
        rows.append({"id": gate["id"], "required": gate["required"], "result": status,
                     "reason": reason, "record": str(chosen) if chosen else None})
    return {"schema_version": 1, "hashes": hashes, "gates": rows, "errors": errors,
            "ready": not errors and all(r["result"] == "PASS" for r in rows if r["required"])}


def format_report(value):
    lines = ["Release gates: " + ("READY" if value["ready"] else "BLOCKED")]
    lines.extend(f"{key}: {value['hashes'][key]}" for key in HASHES)
    lines.append("Gate | Required | Result | Evidence / reason")
    for row in value["gates"]:
        reason = row["reason"].replace("\n", " ").replace("\r", " ")
        lines.append(f"{row['id']} | {str(row['required']).lower()} | {row['result']} | {reason}")
    lines.extend(value["errors"])
    return "\n".join(lines)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("record", "report"))
    parser.add_argument("--disk-sha256", required=True)
    parser.add_argument("--iso-sha256", required=True)
    parser.add_argument("--source-commit", required=True)
    parser.add_argument("--gate")
    parser.add_argument("--result", choices=RESULTS)
    parser.add_argument("--summary", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--note", default="")
    parser.add_argument("--by")
    parser.add_argument("--json", action="store_true", help="report as JSON")
    args = parser.parse_args(argv)
    try:
        hashes = identity(args.disk_sha256, args.iso_sha256, args.source_commit)
        data = read_json(ROOT / INVENTORY)
        gates = inventory(data)
        if args.action == "record":
            require(args.by and args.by.strip(), "--by is required")
            gate = next((g for g in gates if g["id"] == args.gate), None)
            require(gate is not None, "unknown --gate")
            print(record_run(ROOT, gate, hashes, args.by, result=args.result, note=args.note,
                             output=args.output, summary=args.summary))
            return 0
        value = report(ROOT, data, hashes)
        print(json.dumps(value, indent=2) if args.json else format_report(value))
        return 0 if value["ready"] else 1
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
        print(f"[release-gates] refused: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
