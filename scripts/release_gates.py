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
# fx-secusers2 (lead decision 3): a QEMU suite's pending case counts through
# the host tests it names, which must pass in the host sweep of the same
# source commit, and through any further recorded (non-runner) gates it names.
# A named host test is a unittest module under tests/host, optionally narrowed
# to a class or a method: tests/host/<dir>/test_x.py[::Class[.method]].
# scripts/test/acceptance.py validates the suite field with the same pattern.
HOST_SWEEP = "host-sweep"
HOST_TEST = re.compile(r"tests/host/(?:[a-z0-9_]+/)*test[a-z0-9_]*\.py"
                       r"(?:::[A-Za-z_][A-Za-z0-9_]*(?:\.[A-Za-z_][A-Za-z0-9_]*)?)?")
GATE_ID = re.compile(r"[a-z0-9][a-z0-9-]*")
EVIDENCE_KINDS = ("host suite", "static image check", "virtual machine import", "physical machine")
# Owner decision 2026-12-25 (1.0.0-beta.1, "prova ridotta"): a PASS of a QEMU
# suite or host suite gate may be carried from one release identity to the
# next by a carry record (CARRY, written only by `carry` with an approval).
# It applies only while the candidate identity has no record of that gate (any
# record of the candidate, even a FAIL, wins), only for the current gate
# definition, and only when the source identity's own report row is PASS;
# carries never chain. Image checks, VM imports and physical gates always run
# on the candidate.
CARRY_KINDS = ("QEMU suite", "host suite")
CARRY = "carry.json"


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
        require(isinstance(name, str) and GATE_ID.fullmatch(name)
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


def pending_evidence(case):
    """The evidence a declared pending case names, as (host tests, other gate ids).

    None when the case is not pending, is a required (blocking) pending case,
    names no host test or carries a malformed declaration: such a case never
    counts without running.
    """
    pending = case.get("pending")
    if not isinstance(pending, dict) or pending.get("blocking", False) is not False:
        return None
    tests, others = pending.get("host_tests"), pending.get("evidence_gates", [])
    if not (isinstance(tests, list) and tests and len(set(map(str, tests))) == len(tests) and
            all(isinstance(t, str) and HOST_TEST.fullmatch(t) for t in tests)):
        return None
    if not (isinstance(others, list) and len(set(map(str, others))) == len(others) and
            all(isinstance(g, str) and GATE_ID.fullmatch(g) and g != HOST_SWEEP for g in others)):
        return None
    return tests, others


def pending_row(row):
    """A row the runner ended as a non-blocking pending declaration (acceptance.Session.precheck)."""
    reason = (row.get("evidence") or {}).get("reason") or row.get("reason") or ""
    return row.get("outcome") == "not_run" and isinstance(reason, str) and reason.startswith("pending ")


def runner_result(root, gate, summary, hashes, reader=None, lookup=None, counted=None):
    """Consume verdicts, including all declared cases, with their actual media identities.

    lookup (the report's evidence lookup, gate id -> (result, reason) for the
    reported identity) lets a not-run pending case count through the evidence it names:
    every named host test passed in the host sweep of the same source commit
    (a PASS host-sweep record, whose sweep checks that each named test exists,
    is collected and is not skipped there) and every other named gate has a
    PASS record. Without it (recording time) such a case keeps the runner's
    own verdict INCOMPLETE. The names of counted cases are appended to counted.
    """
    cases, inputs = suite_definition(root, gate["suite"], reader)
    require(summary.get("schema_version") == 1 and summary.get("suite") == gate["suite"], "wrong runner suite/schema")
    rows = summary.get("cases")
    require(isinstance(rows, list), "runner cases must be a list")
    declared = {case_key(c): c for c in cases}
    by_id, problems, deferred = {}, [], []
    failed = False
    for row in rows:
        require(isinstance(row, dict) and isinstance(row.get("case"), str), "invalid runner case")
        evidence_row = row.get("evidence") or {}
        profile = runner_profile(evidence_row)
        key = (row["case"], profile, row.get("attempt", 1), row.get("boot_kind", "cold"))
        require(key not in by_id, "duplicate runner case: " + row["case"])
        require(row.get("outcome") in ("pass", "fail", "not_run"), "invalid runner outcome")
        by_id[key] = row
        if row["outcome"] != "pass":
            case = declared.get(key)
            if case is not None and pending_row(row) and pending_evidence(case) is not None:
                deferred.append((case, row))
                continue
            problems.append(f"{row['case']}: {row['outcome']}")
            failed |= row["outcome"] == "fail"
    missing = {case_key(c) for c in cases} - by_id.keys()
    problems.extend("missing case: " + str(c) for c in sorted(missing, key=str))
    for case, row in deferred:
        name = case.get("id", case.get("probe"))
        _, others = pending_evidence(case)
        evidence_row = row.get("evidence") or {}
        if evidence_row.get("outcome", "not_run") != "not_run":
            failed = True
            problems.append(name + ": conflicting embedded verdict")
            continue
        # The suite ran on the release media and declared this case pending there.
        if evidence_row.get("image", {}).get("sha256") != hashes["iso_sha256" if case.get("iso") else "disk_sha256"]:
            problems.append(name + ": missing/stale media hash")
            continue
        named = [HOST_SWEEP, *others]
        if lookup is None:
            problems.append(f"{name}: not_run (pending; the report counts it only through {', '.join(named)})")
            continue
        unmet = []
        for gate_id in named:
            result, reason = lookup(gate_id)
            if result != "PASS":
                unmet.append(f"{gate_id} {result} ({reason})")
        if unmet:
            problems.append(f"{name}: pending, evidence not passed: " + "; ".join(unmet))
        elif counted is not None:
            counted.append(name)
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


def load_records(root):
    """Every evidence record as (date, path, record), and one error line per invalid record."""
    records, errors = [], []
    for path in sorted((root / RECORDS).glob("*/record.json")):
        try:
            record = read_json(path)
            date = validate_record(record)
            records.append((date, path, record))
        except (OSError, ValueError, KeyError, TypeError, AttributeError, RecursionError) as error:
            errors.append(f"invalid evidence {path}: {error}")
    return records, errors


def validate_carry(carry):
    require(carry.get("schema_version") == 1 and carry.get("kind") == "carried evidence", "invalid carry schema")
    identity(**carry["hashes"])
    identity(**carry["carried_from"])
    require(isinstance(carry.get("gate_id"), str), "missing gate id")
    require(re.fullmatch(r"[0-9a-f]{64}", carry.get("definition_sha256", "")), "invalid gate definition hash")
    for field in ("recorded_by", "approval"):
        require(isinstance(carry.get(field), str) and carry[field].strip(), "invalid " + field)
    date = datetime.fromisoformat(carry["recorded_at"])
    require(date.tzinfo is not None and date.utcoffset().total_seconds() == 0, "carry date must be UTC")
    return date


def record_carry(root, gate, hashes, carried_from, recorded_by, approval, reader=None):
    """Write an owner-approved carry of gate's evidence from carried_from to hashes; never executes a gate."""
    identity(**hashes)
    identity(**carried_from)
    require(gate["kind"] in CARRY_KINDS, f"{gate['id']}: a {gate['kind']} gate cannot be carried")
    require(any(hashes[key] != carried_from[key] for key in gate["bindings"]),
            "a carry needs another identity for the gate's bindings")
    carry = {"schema_version": 1, "kind": "carried evidence", "gate_id": gate["id"],
             "recorded_at": datetime.now(timezone.utc).isoformat(), "hashes": hashes,
             "carried_from": carried_from, "recorded_by": recorded_by, "approval": approval,
             "definition_sha256": definition(root, gate, reader)}
    validate_carry(carry)
    target = root / RECORDS / uuid.uuid4().hex
    target.mkdir(parents=True, exist_ok=False)
    (target / CARRY).write_text(json.dumps(carry, indent=2) + "\n", encoding="utf-8")
    return target / CARRY


def load_carries(root):
    """Every carry record as (date, path, carry), and one error line per invalid carry."""
    carries, errors = [], []
    for path in sorted((root / RECORDS).glob("*/" + CARRY)):
        try:
            carry = read_json(path)
            carries.append((validate_carry(carry), path, carry))
        except (OSError, ValueError, KeyError, TypeError, AttributeError, RecursionError) as error:
            errors.append(f"invalid carry {path}: {error}")
    return carries, errors


def latest_carry(root, gate, carries, hashes, reader=None):
    """The newest valid carry of this gate definition to this identity, or None."""
    if gate["kind"] not in CARRY_KINDS:
        return None
    expected = definition(root, gate, reader)
    matching = [(date, path, c) for date, path, c in carries if c["gate_id"] == gate["id"] and
                c["definition_sha256"] == expected and
                all(c["hashes"][key] == hashes[key] for key in gate["bindings"])]
    return max(matching, key=lambda item: (item[0], str(item[1]))) if matching else None


def latest_record(root, gate, records, hashes, reader=None):
    """The newest valid record of this gate definition and identity, or None.

    hashes needs only the gate's bindings (a host suite binds source_commit).
    """
    expected = definition(root, gate, reader)
    matching = [(date, path, r) for date, path, r in records if r["gate_id"] == gate["id"] and
                r["definition_sha256"] == expected and
                all(r["hashes"][key] == hashes[key] for key in gate["bindings"])]
    # A later FAIL/INCOMPLETE invalidates an earlier PASS for this identity.
    return max(matching, key=lambda item: (item[0], str(item[1]))) if matching else None


def host_sweep_record(root, source_commit, carry=True):
    """fx-hostprereq: the host-sweep record that stands for the host tests of source_commit.

    Returns (evidence, None) when report() would show the host-sweep gate PASS
    for this source commit: the record report() selects (latest_record: the
    newest valid record of the current host-sweep definition and this commit)
    is PASS, and no record under RECORDS is invalid (an invalid record could
    be a newer verdict, and it blocks the report anyway). Otherwise returns
    (None, reason). evidence names the record file, the SHA-256 of the bytes
    that were validated, the commit, the recorded time and the definition.
    Nothing is executed; the caller checks that the checkout is HEAD, clean.
    Without a record of this commit, an owner-approved carry (CARRY) returns
    the source commit's evidence with carried_to (this commit), carry and
    approval added; its source_commit stays the commit the sweep ran on.
    """
    try:
        require(isinstance(source_commit, str) and re.fullmatch("[0-9a-f]{40}", source_commit),
                "invalid source commit")
        gate = next((g for g in inventory(read_json(root / INVENTORY)) if g["id"] == HOST_SWEEP), None)
        require(gate is not None and gate["kind"] == "host suite", "no host-sweep host suite in " + INVENTORY)
        records, errors = load_records(root)
        carries, carry_errors = load_carries(root) if carry else ([], [])
        errors += carry_errors
        if errors:
            return None, f"{len(errors)} invalid evidence record(s): {errors[0]}"
        chosen = latest_record(root, gate, records, {"source_commit": source_commit})
        moved = latest_carry(root, gate, carries, {"source_commit": source_commit}) if chosen is None else None
        if moved is not None:
            # Owner-approved carry (CARRY_KINDS): the source commit's own PASS stands for this commit.
            _, carry_path, item = moved
            found, reason = host_sweep_record(root, item["carried_from"]["source_commit"], carry=False)
            if found is None:
                return None, "carried host-sweep: " + reason
            return {**found, "carried_to": source_commit, "carry": str(carry_path),
                    "approval": item["approval"]}, None
        if chosen is None:
            stale = any(r["gate_id"] == HOST_SWEEP for _, _, r in records)
            return None, ("no host-sweep record of this commit and gate definition" if stale else
                          "no host-sweep record")
        _, path, record = chosen
        if record["result"] != "PASS":
            return None, f"the newest host-sweep record of this commit is {record['result']}: {path}"
        require(path.stat().st_size <= 64 * 1024 * 1024, f"JSON exceeds 64 MiB: {path}")
        data = path.read_bytes()
        require(json.loads(data) == record, "host-sweep record changed while it was read")
        return {"path": str(path), "sha256": hashlib.sha256(data).hexdigest(),
                "source_commit": record["hashes"]["source_commit"], "recorded_at": record["recorded_at"],
                "definition_sha256": record["definition_sha256"]}, None
    except (OSError, ValueError, KeyError, TypeError, AttributeError, RecursionError) as error:
        return None, "host-sweep evidence unavailable: " + str(error)


def report(root, data, hashes, reader=None, carry=True):
    identity(**hashes)
    gates = inventory(data)
    records, errors = load_records(root)
    carries, carry_errors = load_carries(root) if carry else ([], [])
    errors = errors + carry_errors
    by_id = {g["id"]: g for g in gates}
    sources = {}

    def latest(gate):
        return latest_record(root, gate, records, hashes, reader)

    def carried(gate):
        """(result, reason, record) of an owner-approved carry to this identity, or None."""
        moved = latest_carry(root, gate, carries, hashes, reader)
        if moved is None:
            return None
        _, path, item = moved
        source = item["carried_from"]
        key = tuple(source[k] for k in HASHES)
        if key not in sources:
            sources[key] = report(root, data, source, reader, carry=False)
        row = next(r for r in sources[key]["gates"] if r["id"] == gate["id"])
        origin = f"carried from disk {source['disk_sha256'][:16]} commit {source['source_commit'][:9]} ({item['approval']}; {path})"
        # The source row keeps its own verdict (a FAIL stays a FAIL).
        return row["result"], f"{origin}: {row['reason']}", row["record"]

    def absent(gate_id):
        if any(r["gate_id"] == gate_id for _, _, r in records):
            return "stale evidence (media/source or gate definition differs)"
        return "missing evidence"

    def evidence(gate_id):
        """fx-secusers2: the recorded verdict of a non-runner gate a pending case names."""
        item = by_id.get(gate_id)
        if item is None:
            return "NOT RUN", "not in the gate inventory"
        if item["kind"] not in EVIDENCE_KINDS:
            return "INCOMPLETE", "a runner gate is not pending-case evidence"
        chosen = latest(item)
        if chosen is None:
            moved = carried(item)
            return moved[:2] if moved else ("NOT RUN", absent(gate_id))
        return chosen[2]["result"], chosen[2]["note"] or chosen[2]["output"]

    rows = []
    for gate in gates:
        status, reason, chosen = "NOT RUN", "missing evidence", None
        match = latest(gate)
        if match:
            date, chosen, record = match
            status, reason = record["result"], record["note"] or record["output"]
            if gate["kind"] == "QEMU suite":
                try:
                    summary = read_json(chosen.parent / "runner.json")
                    require(record.get("runner_sha256") == fingerprint(summary), "runner snapshot hash mismatch")
                    # The record keeps the runner's own verdict; pending cases
                    # count through their named evidence only here, for the
                    # identity this report is about.
                    derived, problems = runner_result(root, gate, summary, hashes, reader)
                    require(derived == status, "record contradicts runner verdict")
                    counted = []
                    status, problems = runner_result(root, gate, summary, hashes, reader, evidence, counted)
                    if problems:
                        reason = "; ".join(problems)
                    elif counted:
                        reason = (reason + "; " if reason else "") + \
                            "pending, counted through named evidence: " + ", ".join(counted)
                except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
                    status, reason = "INCOMPLETE", "invalid runner evidence: " + str(error)
        elif (moved := carried(gate)) is not None:
            status, reason, chosen = moved
        else:
            reason = absent(gate["id"])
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
    parser.add_argument("action", choices=("record", "report", "carry"))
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
    parser.add_argument("--from-disk-sha256", help="carry: the identity whose PASS is carried")
    parser.add_argument("--from-iso-sha256")
    parser.add_argument("--from-source-commit")
    parser.add_argument("--approval", help="carry: the owner decision that approves it")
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
        if args.action == "carry":
            require(args.by and args.by.strip() and args.approval and args.approval.strip(),
                    "--by and --approval are required")
            gate = next((g for g in gates if g["id"] == args.gate), None)
            require(gate is not None, "unknown --gate")
            source = identity(args.from_disk_sha256, args.from_iso_sha256, args.from_source_commit)
            print(record_carry(ROOT, gate, hashes, source, args.by, args.approval))
            return 0
        value = report(ROOT, data, hashes)
        print(json.dumps(value, indent=2) if args.json else format_report(value))
        return 0 if value["ready"] else 1
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
        print(f"[release-gates] refused: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
