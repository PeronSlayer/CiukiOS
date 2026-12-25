"""Hash-bound release gates, using small JSON fixtures and no guest execution."""

from contextlib import redirect_stdout
from copy import deepcopy
import fnmatch
import hashlib
import importlib
import importlib.util
import inspect
import io
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import release_gates as gates
import release_stable as release


def gate(name="example", kind="host suite", **extras):
    return {"id": name, "kind": kind, "command": "fixture command", "required": True,
            "bindings": ["source_commit"] if kind == "host suite" else ["disk_sha256", "iso_sha256"], **extras}


def save(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data))


def suite_summary(name, hashes):
    """Summary row/boot subsets from run.py and LAN pair/group result writers."""
    cases, inputs = gates.suite_definition(ROOT, name)

    def boot(case):
        return {"schema_version": 1, "case": case.get("id", case.get("probe")), "outcome": "pass",
                "image": {"sha256": hashes["iso_sha256" if case.get("iso") else "disk_sha256"]},
                "qemu": {"profile": {"name": case.get("profile")}}, "cleanup": {"clean": True}}

    rows = []
    for case in cases:
        evidence = boot(case)
        if case.get("guests"):
            # run_pair and run_group have no parent qemu field; children keep
            # the ordinary _run_boot evidence. Only groups add index/slot.
            del evidence["qemu"]
            evidence["guests"] = []
            for index, guest in enumerate(case["guests"]):
                role = guest["lan_fixture"]["role"] if case.get("lan_live") else guest["dos_game"]["role"]
                child = {"case": guest["id"], "role": role,
                         "directory": "local/guest-" + str(index), "evidence": boot(guest)}
                if case.get("lan_live"):
                    child.update(index=index, slot=index)
                evidence["guests"].append(child)
        if case.get("base_image"):
            evidence["image"] = {"sha256": "d" * 64, "lineage": {
                "schema_version": 1, "base_disk_sha256": hashes["disk_sha256"],
                "fixture_sha256": "d" * 64, "source_result_sha256": "e" * 64}}
        if case.get("_wan"):
            evidence = {"browser_wan_identity": {"image_sha256": hashes["disk_sha256"]}}
        rows.append({"case": case.get("id", case.get("probe")), "attempt": case.get("attempt", 1),
                     "boot_kind": case.get("boot_kind", "cold"), "outcome": "pass", "evidence": evidence})
    if name == "acc-t23":
        rows[0]["evidence"]["extender_coverage"] = [
            {k: row[k] for k in ("id", "sha256", "fixture_sha256", "behaviors", "vesa_modes", "path")}
            for row in inputs["tests/dos-titles/extenders.json"]["extenders"]]
    return {"schema_version": 1, "suite": name, "cases": rows}


class GateTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.hashes = gates.identity("a" * 64, "b" * 64, "c" * 40)
        self.host = gate()
        self.manual = gate("physical", "physical machine")
        self.runner = gate("suite", "QEMU suite", suite="fixture")
        self.data = {"schema_version": 1, "gates": [self.host, self.manual, self.runner]}
        self.suite = {"schema_version": 1, "cases": [{"id": "disk"}, {"id": "cd", "iso": "fixture.iso"}]}
        save(self.root / "tests/suites/fixture.json", self.suite)
        self.summary = {"schema_version": 1, "suite": "fixture", "cases": [
            {"case": name, "outcome": "pass", "evidence": {"image": {"sha256": self.hashes[key]}, "outcome": "pass"}}
            for name, key in (("disk", "disk_sha256"), ("cd", "iso_sha256"))]}

    def record(self, item, result="PASS", hashes=None, **options):
        return gates.record_run(self.root, item, hashes or self.hashes, "fixture recorder",
                                result=result, note="fixture observation", **options)

    def runner_record(self, summary=None):
        path = self.root / "summary.json"
        save(path, summary if summary is not None else self.summary)
        return self.record(self.runner, result=None, summary=path)

    def report(self, data=None, hashes=None):
        return gates.report(self.root, data or self.data, hashes or self.hashes)

    def test_inventory_and_hash_validation(self):
        for data in ({}, {"schema_version": 1, "gates": []},
                     {"schema_version": 1, "gates": [self.host, self.host]},
                     {"schema_version": 1, "gates": [gate(bindings=[])]},
                     {"schema_version": 1, "gates": [gate(required=False)]}):
            with self.subTest(data=data), self.assertRaises(ValueError):
                gates.inventory(data)
        for hashes in (("A" * 64, "b" * 64, "c" * 40), ("a", "b" * 64, "c" * 40)):
            with self.assertRaises(ValueError):
                gates.identity(*hashes)

    def test_missing_and_complete_report(self):
        value = self.report()
        self.assertFalse(value["ready"])
        self.assertEqual({r["result"] for r in value["gates"]}, {"NOT RUN"})
        self.record(self.host)
        self.record(self.manual)
        self.runner_record()
        self.assertTrue(self.report()["ready"])
        text = gates.format_report(self.report())
        self.assertIn("READY", text)
        self.assertIn("physical | true | PASS", text)

    def test_optional_gate_does_not_block(self):
        self.record(self.host)
        data = {"schema_version": 1, "gates": [self.host, gate("optional", required=False)]}
        self.assertTrue(self.report(data)["ready"])

    def test_latest_failure_supersedes_pass_for_same_identity(self):
        self.record(self.host)
        self.record(self.host, "FAIL")
        self.assertEqual(self.report()["gates"][0]["result"], "FAIL")
        self.record(self.host, "INCOMPLETE")
        self.assertEqual(self.report()["gates"][0]["result"], "INCOMPLETE")
        self.record(self.host, "NOT RUN")
        self.assertEqual(self.report()["gates"][0]["result"], "NOT RUN")
        self.record(self.host)
        self.assertEqual(self.report()["gates"][0]["result"], "PASS")

    def test_host_commit_and_exact_disk_iso_bindings(self):
        self.record(self.host)
        self.record(self.manual)
        for key in gates.HASHES:
            changed = {**self.hashes, key: "d" * gates.HASHES[key]}
            value = self.report(hashes=changed)
            stale_index = 0 if key == "source_commit" else 1
            self.assertIn("stale", value["gates"][stale_index]["reason"])
            good_index = 1 if key == "source_commit" else 0
            self.assertEqual(value["gates"][good_index]["result"], "PASS")

    def test_inventory_edit_invalidates_evidence(self):
        self.record(self.host)
        changed = deepcopy(self.data)
        changed["gates"][0]["command"] = "more thorough check"
        self.assertIn("stale", self.report(changed)["gates"][0]["reason"])

    def test_selected_missing_duplicate_and_wrong_suite(self):
        for rows in (self.summary["cases"][:1], []):
            outcome, problems = gates.runner_result(self.root, self.runner, {**self.summary, "cases": rows}, self.hashes)
            self.assertEqual(outcome, "INCOMPLETE")
            self.assertTrue(any("missing case" in p for p in problems))
        with self.assertRaisesRegex(ValueError, "duplicate runner"):
            gates.runner_result(self.root, self.runner, {**self.summary, "cases": self.summary["cases"] * 2}, self.hashes)
        with self.assertRaisesRegex(ValueError, "wrong runner suite"):
            gates.runner_result(self.root, self.runner, {**self.summary, "suite": "other"}, self.hashes)

    def test_failures_nonblocking_pending_and_contradictions_never_pass(self):
        for outcome in ("fail", "not_run"):
            summary = deepcopy(self.summary)
            summary["cases"][0].update(outcome=outcome, blocking=False, reason="pending implementation")
            self.assertEqual(gates.runner_result(self.root, self.runner, summary, self.hashes)[0],
                             "FAIL" if outcome == "fail" else "INCOMPLETE")
        summary = deepcopy(self.summary)
        summary["cases"][0]["evidence"]["outcome"] = "fail"
        self.assertEqual(gates.runner_result(self.root, self.runner, summary, self.hashes)[0], "FAIL")

    def test_mixed_stale_or_missing_actual_media_hash(self):
        for value in (None, "d" * 64, self.hashes["disk_sha256"]):
            summary = deepcopy(self.summary)
            summary["cases"][1]["evidence"]["image"]["sha256"] = value
            self.assertEqual(gates.runner_result(self.root, self.runner, summary, self.hashes)[0], "INCOMPLETE")

    def test_snapshot_survives_summary_overwrite_but_tampering_blocks(self):
        path = self.runner_record()
        save(self.root / "summary.json", {})
        self.assertEqual(self.report()["gates"][2]["result"], "PASS")
        save(path.parent / "runner.json", {})
        row = self.report()["gates"][2]
        self.assertEqual(row["result"], "INCOMPLETE")
        self.assertIn("snapshot hash mismatch", row["reason"])

    def test_forged_runner_pass_and_missing_snapshot_block(self):
        summary = deepcopy(self.summary)
        summary["cases"].pop()
        path = self.runner_record(summary)
        record = gates.read_json(path)
        record["result"] = "PASS"
        save(path, record)
        self.assertIn("contradicts", self.report()["gates"][2]["reason"])
        (path.parent / "runner.json").unlink()
        self.assertEqual(self.report()["gates"][2]["result"], "INCOMPLETE")

    def test_runner_verdict_cannot_be_overridden(self):
        with self.assertRaisesRegex(ValueError, "cannot be overridden"):
            self.record(self.runner, summary=self.root / "summary.json")
        with self.assertRaisesRegex(ValueError, "needs --result"):
            self.record(self.host, None)

    def test_invalid_records_block(self):
        path = self.record(self.host)
        record = gates.read_json(path)
        record["recorded_by"] = ""
        save(path, record)
        self.assertTrue(self.report()["errors"])
        self.assertFalse(self.report()["ready"])

    def test_prerequisites_and_definition_changes(self):
        save(self.root / "tests/suites/pre.json", {"schema_version": 1, "cases": [{"id": "pre"}]})
        self.suite["prerequisites"] = ["pre"]
        save(self.root / "tests/suites/fixture.json", self.suite)
        self.assertEqual(gates.runner_result(self.root, self.runner, self.summary, self.hashes)[0], "INCOMPLETE")
        pre = {"case": "pre", "outcome": "pass", "evidence": {"image": {"sha256": self.hashes["disk_sha256"]}}}
        self.runner_record({**self.summary, "cases": [pre, *self.summary["cases"]]})
        self.assertEqual(self.report()["gates"][2]["result"], "PASS")
        self.suite["cases"][0]["timeout"] = 100
        save(self.root / "tests/suites/fixture.json", self.suite)
        self.assertIn("stale", self.report()["gates"][2]["reason"])

    def test_repeated_case_id_requires_each_profile_and_attempt(self):
        self.suite["cases"] = [{"id": "boot", "profile": "fast"},
                               {"id": "boot", "profile": "slow"},
                               {"id": "boot", "profile": "slow", "attempt": 2}]
        save(self.root / "tests/suites/fixture.json", self.suite)
        rows = [{"case": "boot", "attempt": c.get("attempt", 1), "outcome": "pass",
                 "evidence": {"image": {"sha256": self.hashes["disk_sha256"]},
                              "qemu": {"profile": {"name": c["profile"]}}}}
                for c in self.suite["cases"]]
        summary = {"schema_version": 1, "suite": "fixture", "cases": rows}
        self.assertEqual(gates.runner_result(self.root, self.runner, summary, self.hashes)[0], "PASS")
        self.assertEqual(gates.runner_result(self.root, self.runner, {**summary, "cases": rows[:2]}, self.hashes)[0],
                         "INCOMPLETE")

    def test_manual_note_and_recorder_are_required_and_timestamp_is_utc(self):
        with self.assertRaisesRegex(ValueError, "recorder and output/note"):
            gates.record_run(self.root, self.manual, self.hashes, "lead", result="PASS")
        with self.assertRaisesRegex(ValueError, "recorder and output/note"):
            gates.record_run(self.root, self.manual, self.hashes, "", result="PASS", note="observed")
        path = self.record(self.manual)
        record = gates.read_json(path)
        self.assertTrue(record["recorded_at"].endswith("+00:00"))
        record["recorded_at"] = "2000-01-01T00:00:00"
        with self.assertRaisesRegex(ValueError, "must be UTC"):
            gates.validate_record(record)

    def test_release_uses_built_inventory_instead_of_local_relaxation(self):
        save(self.root / gates.INVENTORY, {"schema_version": 1, "gates": [gate("local-only")]})
        info = {"root": self.root, "sha256": self.hashes["disk_sha256"],
                "cd": {"iso": {"sha256": self.hashes["iso_sha256"]}}, "commit": self.hashes["source_commit"]}
        with patch.object(release, "git_json", return_value={"schema_version": 1, "gates": [self.host]}), \
                redirect_stdout(io.StringIO()):
            with self.assertRaisesRegex(release.Refusal, "example"):
                release.check_release_gates(info, False)

    def test_release_refuses_before_transport_or_packaging_and_dry_run_reports(self):
        info = {"root": self.root, "sha256": self.hashes["disk_sha256"],
                "cd": {"iso": {"sha256": self.hashes["iso_sha256"]}}, "commit": self.hashes["source_commit"],
                "signing_key": "B" * 40}
        def oracle(root, commit, path):
            self.assertEqual(commit, self.hashes["source_commit"])
            return self.data if path == gates.INVENTORY else gates.read_json(root / path)
        with patch.object(release, "git_json", side_effect=oracle), redirect_stdout(io.StringIO()) as output:
            self.assertFalse(release.check_release_gates(info, True)["ready"])
            self.assertIn("NOT RUN", output.getvalue())
            with self.assertRaisesRegex(release.Refusal, "release gates blocked.*example.*physical.*suite"):
                release.check_release_gates(info, False)
            (self.root / "build/codex").mkdir(parents=True)
            with patch.object(release, "inputs", return_value=info), patch.object(release, "release_tags") as tags, \
                    patch.object(release, "package") as package:
                with self.assertRaisesRegex(release.Refusal, "release gates blocked"):
                    release.release(self.root, "1.0.0-beta.1", self.hashes["disk_sha256"], False)
                tags.assert_not_called()
                package.assert_not_called()
            self.record(self.host)
            self.record(self.manual)
            self.runner_record()
            self.assertTrue(release.check_release_gates(info, False)["ready"])

    def test_release_missing_inventory_dry_run_only(self):
        info = {"root": self.root, "sha256": self.hashes["disk_sha256"],
                "cd": {"iso": {"sha256": self.hashes["iso_sha256"]}}, "commit": self.hashes["source_commit"]}
        with patch.object(release, "git_json", side_effect=ValueError("missing")), redirect_stdout(io.StringIO()):
            self.assertFalse(release.check_release_gates(info, True)["ready"])
            with self.assertRaisesRegex(release.Refusal, "unavailable"):
                release.check_release_gates(info, False)

    # fx-secusers2 (lead decision 3): a declared pending case counts through
    # the host tests it names (host-sweep of the same source commit) and the
    # recorded gates it names; anything else keeps the gate INCOMPLETE.
    def pending_fixture(self, row=None, **pending):
        declaration = {"directive": "H03", "reason": "fixture",
                       "host_tests": ["tests/host/security/test_accounts.py"], **pending}
        self.suite["cases"].append({"id": "pend", "pending": declaration})
        save(self.root / "tests/suites/fixture.json", self.suite)
        self.sweep = gate(gates.HOST_SWEEP)
        self.hardware = gate("t23-standby-resume", "physical machine")
        self.pending_data = {"schema_version": 1, "gates": [self.sweep, self.hardware, self.runner]}
        evidence = {"outcome": "not_run", "reason": "pending H03: fixture",
                    "image": {"sha256": self.hashes["disk_sha256"]}}
        pend = {"case": "pend", "outcome": "not_run", "evidence": evidence, **(row or {})}
        return {**self.summary, "cases": [*self.summary["cases"], pend]}

    def runner_row(self, hashes=None):
        return next(r for r in self.report(self.pending_data, hashes)["gates"] if r["id"] == "suite")

    def test_pending_case_counts_through_the_host_sweep_of_its_commit(self):
        path = self.runner_record(self.pending_fixture())
        record = gates.read_json(path)
        # The record keeps the runner's own verdict: the case did not run.
        self.assertEqual(record["result"], "INCOMPLETE")
        self.assertIn("pend: not_run (pending; the report counts it only through host-sweep)", record["problems"])
        row = self.runner_row()
        self.assertEqual(row["result"], "INCOMPLETE")   # missing evidence
        self.assertIn("pend: pending, evidence not passed: host-sweep NOT RUN (missing evidence)", row["reason"])
        self.record(self.sweep)
        row = self.runner_row()
        self.assertEqual(row["result"], "PASS")
        self.assertIn("pending, counted through named evidence: pend", row["reason"])
        self.record(self.hardware)   # the inventory's other required gate
        self.assertTrue(self.report(self.pending_data)["ready"])
        # A forged record cannot claim the PASS the runner did not give.
        record["result"] = "PASS"
        save(path, record)
        self.assertIn("contradicts", self.runner_row()["reason"])

    def test_pending_case_failed_or_incomplete_host_sweep_blocks(self):
        self.runner_record(self.pending_fixture())
        for result in ("FAIL", "INCOMPLETE", "NOT RUN"):
            with self.subTest(result=result):
                self.record(self.sweep, result)
                row = self.runner_row()
                self.assertEqual(row["result"], "INCOMPLETE")
                self.assertIn(f"host-sweep {result} (fixture observation)", row["reason"])
        self.record(self.sweep)
        self.assertEqual(self.runner_row()["result"], "PASS")
        self.record(self.sweep, "FAIL")   # a later failure supersedes the pass
        self.assertEqual(self.runner_row()["result"], "INCOMPLETE")

    def test_pending_case_needs_the_host_sweep_of_the_same_commit(self):
        self.runner_record(self.pending_fixture())
        other = {**self.hashes, "source_commit": "d" * 40}
        self.record(self.sweep, hashes=other)
        row = self.runner_row()
        self.assertEqual(row["result"], "INCOMPLETE")
        self.assertIn("host-sweep NOT RUN (stale evidence", row["reason"])
        # The same media and runner record count for the commit whose sweep passed.
        self.assertEqual(self.runner_row(other)["result"], "PASS")
        # A changed host-sweep definition makes its old record stale as well.
        changed = deepcopy(self.pending_data)
        changed["gates"][0]["command"] = "another sweep"
        row = next(r for r in self.report(changed, other)["gates"] if r["id"] == "suite")
        self.assertEqual(row["result"], "INCOMPLETE")

    def test_pending_case_hardware_record_missing_then_present(self):
        self.runner_record(self.pending_fixture(evidence_gates=["t23-standby-resume"]))
        self.record(self.sweep)
        row = self.runner_row()
        self.assertEqual(row["result"], "INCOMPLETE")
        self.assertIn("t23-standby-resume NOT RUN (missing evidence)", row["reason"])
        self.record(self.hardware, hashes={**self.hashes, "disk_sha256": "d" * 64})   # other media
        self.assertIn("t23-standby-resume NOT RUN (stale evidence", self.runner_row()["reason"])
        self.record(self.hardware, "FAIL")
        self.assertIn("t23-standby-resume FAIL", self.runner_row()["reason"])
        self.record(self.hardware)
        row = self.runner_row()
        self.assertEqual(row["result"], "PASS")
        self.assertTrue(self.report(self.pending_data)["ready"])
        # The hardware record alone never replaces the host sweep.
        self.record(self.sweep, "FAIL")
        self.assertEqual(self.runner_row()["result"], "INCOMPLETE")

    def test_pending_evidence_never_weakens_other_outcomes(self):
        cases = {
            "fail row": ({"outcome": "fail"}, {}, "FAIL"),
            "embedded fail": ({"evidence": {"outcome": "fail", "reason": "pending H03: fixture",
                                            "image": {"sha256": "a" * 64}}}, {}, "FAIL"),
            "not a pending end": ({"evidence": {"outcome": "not_run", "reason": "prerequisite failed",
                                                "image": {"sha256": "a" * 64}}}, {}, "INCOMPLETE"),
            "required pending": ({"evidence": {"outcome": "not_run", "reason": "required pending H03: fixture",
                                               "image": {"sha256": "a" * 64}}}, {"blocking": True}, "INCOMPLETE"),
            "blocking declaration": ({}, {"blocking": True}, "INCOMPLETE"),
            "no host tests": ({}, {"host_tests": []}, "INCOMPLETE"),
            "malformed host test": ({}, {"host_tests": ["tests/host/security/accounts_test.c"]}, "INCOMPLETE"),
            "stale media": ({"evidence": {"outcome": "not_run", "reason": "pending H03: fixture",
                                          "image": {"sha256": "d" * 64}}}, {}, "INCOMPLETE"),
            "unknown gate": ({}, {"evidence_gates": ["absent-gate"]}, "INCOMPLETE"),
            "runner gate": ({}, {"evidence_gates": ["suite"]}, "INCOMPLETE"),
        }
        for label, (row, pending, expected) in cases.items():
            with self.subTest(case=label):
                self.setUp()
                summary = self.pending_fixture(row, **pending)
                self.record(self.sweep)
                self.record(self.hardware)
                if expected == "FAIL":
                    self.assertEqual(gates.runner_result(self.root, self.runner, summary, self.hashes)[0], "FAIL")
                self.runner_record(summary)
                self.assertEqual(self.runner_row()["result"], expected)
        # The lookup is the report's: without it a pending case stays INCOMPLETE.
        self.setUp()
        summary = self.pending_fixture()
        self.assertEqual(gates.runner_result(self.root, self.runner, summary, self.hashes)[0], "INCOMPLETE")
        counted = []
        self.assertEqual(gates.runner_result(self.root, self.runner, summary, self.hashes,
                                             lookup=lambda name: ("PASS", "fixture"), counted=counted), ("PASS", []))
        self.assertEqual(counted, ["pend"])

    # fx-hostprereq: the runner's host-test prerequisite takes the host-sweep
    # record report() would select for the commit, and only when it is PASS.
    def sweep_inventory(self, **changes):
        self.sweep = gate(gates.HOST_SWEEP, **changes)
        data = {"schema_version": 1, "gates": [self.sweep, self.manual, self.runner]}
        save(self.root / gates.INVENTORY, data)
        return data

    def dated(self, path, when):
        record = gates.read_json(path)
        record["recorded_at"] = when
        save(path, record)
        return path

    def sweep_row(self, data, hashes=None):
        return next(r for r in self.report(data, hashes)["gates"] if r["id"] == gates.HOST_SWEEP)

    def test_host_sweep_record_is_the_reports_pass_of_the_commit(self):
        data = self.sweep_inventory()
        commit = self.hashes["source_commit"]
        self.assertEqual(gates.host_sweep_record(self.root, commit), (None, "no host-sweep record"))
        path = self.dated(self.record(self.sweep), "2026-12-23T10:00:00+00:00")
        found, reason = gates.host_sweep_record(self.root, commit)
        self.assertIsNone(reason)
        self.assertEqual(found, {"path": str(path), "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
                                 "source_commit": commit, "recorded_at": "2026-12-23T10:00:00+00:00",
                                 "definition_sha256": gates.definition(self.root, self.sweep)})
        self.assertEqual(self.sweep_row(data)["record"], str(path))
        # Any later verdict that is not PASS withdraws it, as in the report.
        for index, result in enumerate(("FAIL", "INCOMPLETE", "NOT RUN")):
            with self.subTest(result=result):
                self.dated(self.record(self.sweep, result), f"2026-12-23T1{2 * index + 1}:00:00+00:00")
                found, reason = gates.host_sweep_record(self.root, commit)
                self.assertIsNone(found)
                self.assertIn(f"the newest host-sweep record of this commit is {result}", reason)
                self.assertEqual(self.sweep_row(data)["result"], result)
                later = self.dated(self.record(self.sweep), f"2026-12-23T1{2 * index + 2}:00:00+00:00")
                self.assertEqual(gates.host_sweep_record(self.root, commit)[0]["path"], str(later))
                self.assertEqual(self.sweep_row(data)["result"], "PASS")

    def test_host_sweep_record_refuses_other_commits_definitions_and_invalid_records(self):
        data = self.sweep_inventory()
        commit = self.hashes["source_commit"]
        other = {**self.hashes, "source_commit": "d" * 40}
        self.record(self.sweep, hashes=other)
        found, reason = gates.host_sweep_record(self.root, commit)
        self.assertIsNone(found)
        self.assertEqual(reason, "no host-sweep record of this commit and gate definition")
        self.assertIsNotNone(gates.host_sweep_record(self.root, other["source_commit"])[0])
        # Only source_commit binds: other media hashes do not matter.
        self.record(self.sweep, hashes={**self.hashes, "disk_sha256": "e" * 64})
        self.assertIsNotNone(gates.host_sweep_record(self.root, commit)[0])
        self.assertEqual(self.sweep_row(data)["result"], "PASS")
        changed = self.sweep_inventory(command="a more thorough sweep")
        self.assertEqual(gates.host_sweep_record(self.root, commit),
                         (None, "no host-sweep record of this commit and gate definition"))
        self.assertIn("stale", self.sweep_row(changed)["reason"])
        self.record(self.sweep)
        self.assertIsNotNone(gates.host_sweep_record(self.root, commit)[0])
        broken = self.record(self.host)   # any invalid record blocks, as it blocks the report
        record = gates.read_json(broken)
        record["recorded_by"] = ""
        save(broken, record)
        found, reason = gates.host_sweep_record(self.root, commit)
        self.assertIsNone(found)
        self.assertIn("1 invalid evidence record(s): invalid evidence", reason)
        self.assertTrue(self.report(changed)["errors"])
        broken.unlink()
        self.assertIsNotNone(gates.host_sweep_record(self.root, commit)[0])
        for value in ("C" * 40, "c" * 39, None):
            with self.subTest(commit=value):
                self.assertEqual(gates.host_sweep_record(self.root, value),
                                 (None, "host-sweep evidence unavailable: invalid source commit"))
        save(self.root / gates.INVENTORY, {"schema_version": 1, "gates": [self.manual]})
        self.assertIn("no host-sweep host suite", gates.host_sweep_record(self.root, commit)[1])
        save(self.root / gates.INVENTORY, {"schema_version": 1, "gates": [
            gate(gates.HOST_SWEEP, "physical machine"), self.runner]})
        self.assertIn("no host-sweep host suite", gates.host_sweep_record(self.root, commit)[1])
        (self.root / gates.INVENTORY).unlink()
        self.assertIn("host-sweep evidence unavailable", gates.host_sweep_record(self.root, commit)[1])

    # Owner decision 2026-12-25 (1.0.0-beta.1, "prova ridotta"): an approved carry
    # lets the source identity's own PASS stand for a candidate without a record.
    def carry(self, item, source, hashes=None, approval="owner decision fixture"):
        return gates.record_carry(self.root, item, hashes or self.hashes, source, "fixture recorder", approval)

    def source_records(self, source):
        self.record(self.host, hashes=source)
        summary = deepcopy(self.summary)
        for row, key in zip(summary["cases"], ("disk_sha256", "iso_sha256")):
            row["evidence"]["image"]["sha256"] = source[key]
        path = self.root / "source-summary.json"
        save(path, summary)
        return self.record(self.runner, result=None, summary=path, hashes=source)

    def test_carry_counts_the_source_pass_only_without_a_candidate_record(self):
        source = gates.identity("1" * 64, "2" * 64, "3" * 40)
        self.source_records(source)
        self.record(self.manual)
        results = lambda: {r["id"]: r["result"] for r in self.report()["gates"]}
        self.assertEqual(results(), {"example": "NOT RUN", "physical": "PASS", "suite": "NOT RUN"})
        self.carry(self.host, source)
        self.carry(self.runner, source)
        value = self.report()
        self.assertTrue(value["ready"])
        for row in (value["gates"][0], value["gates"][2]):
            self.assertIn("carried from disk 1111111111111111 commit 333333333 (owner decision fixture", row["reason"])
            self.assertIsNotNone(row["record"])
        # Any record of the candidate, even a FAIL, wins over the carry.
        self.record(self.host, "FAIL")
        self.assertEqual(results()["example"], "FAIL")
        self.assertFalse(self.report()["ready"])
        self.record(self.host)
        self.assertTrue(self.report()["ready"])

    def test_carry_refusals_and_fail_closed_sources(self):
        source = gates.identity("1" * 64, "2" * 64, "3" * 40)
        for item in (self.manual, gate("image", "static image check"), gate("vm", "virtual machine import")):
            with self.subTest(kind=item["kind"]), self.assertRaisesRegex(ValueError, "cannot be carried"):
                self.carry(item, source)
        with self.assertRaisesRegex(ValueError, "another identity"):
            self.carry(self.host, {**source, "source_commit": self.hashes["source_commit"]})
        with self.assertRaisesRegex(ValueError, "invalid approval"):
            self.carry(self.host, source, approval=" ")
        row = lambda data=None: self.report(data)["gates"][0]
        self.carry(self.host, source)
        self.assertEqual(row()["result"], "NOT RUN")   # the source identity has no record
        self.assertIn("carried from", row()["reason"])
        self.record(self.host, "FAIL", hashes=source)
        self.assertEqual(row()["result"], "FAIL")      # the source verdict is kept
        self.record(self.host, hashes=source)
        self.assertEqual(row()["result"], "PASS")
        # A changed gate definition leaves the carry (and the source record) stale.
        changed = {**self.data, "gates": [gate(command="another command"), self.manual, self.runner]}
        self.assertEqual(row(changed)["result"], "NOT RUN")
        self.assertIn("stale", row(changed)["reason"])
        # Carries never chain: source -> middle -> candidate needs a record of the middle.
        middle = gates.identity("4" * 64, "5" * 64, "6" * 40)
        other = gates.identity("7" * 64, "8" * 64, "9" * 40)
        self.carry(self.host, middle, hashes=other)
        self.carry(self.host, source, hashes=middle)
        self.assertEqual(self.report(hashes=middle)["gates"][0]["result"], "PASS")
        self.assertEqual(self.report(hashes=other)["gates"][0]["result"], "NOT RUN")
        # An invalid carry blocks the report like an invalid record.
        broken = self.carry(self.host, source, hashes=other)
        item = gates.read_json(broken)
        item["approval"] = ""
        save(broken, item)
        value = self.report()
        self.assertFalse(value["ready"])
        self.assertIn("invalid carry", value["errors"][0])
        save(self.root / gates.INVENTORY, {"schema_version": 1, "gates": [gate(gates.HOST_SWEEP)]})
        self.assertIn("1 invalid evidence record(s): invalid carry", gates.host_sweep_record(self.root, "c" * 40)[1])

    def test_pending_case_counts_through_a_carried_host_sweep(self):
        self.runner_record(self.pending_fixture())
        parent = {**self.hashes, "source_commit": "d" * 40}
        self.record(self.sweep, hashes=parent)
        self.assertIn("host-sweep NOT RUN", self.runner_row()["reason"])
        self.carry(self.sweep, parent)
        self.assertEqual(self.runner_row()["result"], "PASS")
        self.record(self.hardware)
        self.assertTrue(self.report(self.pending_data)["ready"])
        self.record(self.sweep, "FAIL", hashes=parent)   # a later parent verdict withdraws it
        self.assertIn("pending, evidence not passed: host-sweep FAIL", self.runner_row()["reason"])

    def test_host_sweep_record_follows_an_approved_carry(self):
        data = self.sweep_inventory()
        commit = self.hashes["source_commit"]
        parent = {**self.hashes, "source_commit": "d" * 40}
        swept = self.record(self.sweep, hashes=parent)
        self.assertEqual(gates.host_sweep_record(self.root, commit),
                         (None, "no host-sweep record of this commit and gate definition"))
        moved = self.carry(self.sweep, parent)
        found, reason = gates.host_sweep_record(self.root, commit)
        self.assertIsNone(reason)
        self.assertEqual((found["path"], found["source_commit"], found["carried_to"], found["carry"], found["approval"]),
                         (str(swept), "d" * 40, commit, str(moved), "owner decision fixture"))
        self.assertEqual(self.sweep_row(data)["result"], "PASS")
        self.assertIsNone(gates.host_sweep_record(self.root, commit, carry=False)[0])
        self.record(self.sweep, "FAIL", hashes=parent)
        found, reason = gates.host_sweep_record(self.root, commit)
        self.assertIsNone(found)
        self.assertIn("carried host-sweep: the newest host-sweep record of this commit is FAIL", reason)
        self.record(self.sweep, "FAIL")   # the candidate's own record wins
        self.assertIn("of this commit is FAIL", gates.host_sweep_record(self.root, commit)[1])
        self.assertNotIn("carried", gates.host_sweep_record(self.root, commit)[1])

    def test_cli_carry(self):
        save(self.root / gates.INVENTORY, {"schema_version": 1, "gates": [self.host]})
        args = ["--disk-sha256", self.hashes["disk_sha256"], "--iso-sha256", self.hashes["iso_sha256"],
                "--source-commit", self.hashes["source_commit"], "--gate", "example", "--by", "lead"]
        source = ["--from-disk-sha256", "1" * 64, "--from-iso-sha256", "2" * 64, "--from-source-commit", "3" * 40]
        with patch.object(gates, "ROOT", self.root), redirect_stdout(io.StringIO()), \
                patch("sys.stderr", io.StringIO()) as errors:
            self.assertEqual(gates.main(["carry", *args, *source]), 2)
            self.assertIn("--approval", errors.getvalue())
            self.assertEqual(gates.main(["carry", *args, *source, "--approval", "owner decision"]), 0)
        self.assertEqual(len(list((self.root / gates.RECORDS).glob("*/" + gates.CARRY))), 1)

    def test_cli_record_and_report(self):
        save(self.root / gates.INVENTORY, {"schema_version": 1, "gates": [self.host]})
        args = ["--disk-sha256", self.hashes["disk_sha256"], "--iso-sha256", self.hashes["iso_sha256"],
                "--source-commit", self.hashes["source_commit"]]
        with patch.object(gates, "ROOT", self.root), redirect_stdout(io.StringIO()) as output:
            self.assertEqual(gates.main(["report", *args]), 1)
            self.assertEqual(gates.main(["record", *args, "--gate", "example", "--result", "PASS",
                                         "--by", "lead", "--note", "fixture check"]), 0)
            self.assertEqual(gates.main(["report", *args, "--json"]), 0)
            self.assertIn('"ready": true', output.getvalue())


class InventoryTests(unittest.TestCase):
    def test_beta_inventory_covers_required_families(self):
        inventory = gates.inventory(gates.read_json(ROOT / gates.INVENTORY))
        suites = {g["suite"] for g in inventory if "suite" in g}
        for path in (ROOT / "tests/suites").glob("acc-*.json"):
            self.assertIn(path.stem, suites)
        for path in (ROOT / "tests/suites").glob("*.json"):
            data = gates.read_json(path)
            if data.get("acceptance") or any(c.get("kind") == "acceptance" for c in data["cases"]):
                self.assertIn(path.stem, suites)
        self.assertTrue({"f0-smoke", "f9-setup-install", "sec-users", "lan-t23", "f5-installers"} <= suites)
        # Owner decision 2026-12-19 (eb9fce4c7, docs/validation/fx-scstart.md "D1 superseded"): the StarCraft
        # CD install is not a 1.0 Beta gate. Owner decision 2026-12-23: 1.0.0-beta.1 is published on
        # 25 December 2026 with the physical-machine gates optional. Owner decisions 2026-12-25: the f5
        # calibration-bound gates are optional, then 1.0.0-beta.1 is published at once with only the
        # build, boot, host and Setup CD boot/install gates required; the other gates stay in the
        # inventory, visible in the report, and run after publication (docs/validation/fx-isogates.md).
        self.assertEqual({g["id"] for g in inventory if g["required"]},
                         {"public-t1", "build-manifest", "f0-smoke", "host-sweep", "h06-fork",
                          "qemu-cd-boot", "qemu-cd-install"})
        for item in inventory:
            gates.definition(ROOT, item)
        cases, _ = gates.suite_definition(ROOT, "acc-t23")
        self.assertEqual(len([c for c in cases if not c.get("_wan")]), 84)
        self.assertTrue(any("selftest" in c for c in cases))

    def test_pending_host_tests_run_unskipped_in_the_host_sweep(self):
        """fx-secusers2: this check is part of the host sweep, so a PASS
        host-sweep record of a commit proves that every host test a pending
        case names there exists, is collected by `make test-host` (unittest
        discovery from tests/host: test*.py modules in regular packages) and
        is not skipped (a skip still ends the run OK). fx-hostpar: the target
        runs scripts/test/host_sweep.py, which runs each module of that
        discovery as its own unit (or, for tests/host/suite_groups.json, as
        its groups); the named module must be one of those units."""
        inventory = {g["id"]: g for g in gates.inventory(gates.read_json(ROOT / gates.INVENTORY))}
        self.assertEqual(inventory[gates.HOST_SWEEP]["kind"], "host suite")
        self.assertEqual(inventory[gates.HOST_SWEEP]["command"], "nice -n 19 make test-host")
        target = (ROOT / "Makefile").read_text().split("\ntest-host:\n", 1)[1].split("\n\n", 1)[0]
        self.assertIn("\t@python3 scripts/test/host_sweep.py\n", target + "\n")
        spec = importlib.util.spec_from_file_location("host_sweep", ROOT / "scripts/test/host_sweep.py")
        sweep = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(sweep)
        self.sweep_units = {unit.name for unit in sweep.build_units()}
        host = ROOT / "tests/host"
        if str(host) not in sys.path:
            sys.path.insert(0, str(host))
        named = 0
        for path in sorted((ROOT / "tests/suites").glob("*.json")):
            for case in gates.read_json(path)["cases"]:
                pending = case.get("pending") or {}
                if "host_tests" not in pending and "evidence_gates" not in pending:
                    continue
                with self.subTest(suite=path.stem, case=case.get("id")):
                    self.assertIsNotNone(gates.pending_evidence(case))
                    for name in pending.get("evidence_gates", []):
                        self.assertIn(inventory[name]["kind"], gates.EVIDENCE_KINDS)
                    for reference in pending["host_tests"]:
                        named += 1
                        self.check_host_test(host, reference)
        self.assertGreaterEqual(named, 7)
        # The check refuses what the sweep would not run: a missing module, a
        # runtime skipTest and the opt-in H06 fork cell (h06-fork's own gate).
        refused = ["tests/host/security/test_absent_fixture.py",
                   "tests/host/test_cxw32zip.py::CxW32Zip.test_target_compilation"]
        if os.environ.get("CIUKI_H06_FORK") != "1":
            refused.append("tests/host/security/test_dos_identity.py::DosIdentityTests.test_absolute_sectors_on_the_fork")
        for reference in refused:
            with self.subTest(refused=reference), self.assertRaises(AssertionError):
                self.check_host_test(host, reference)

    def check_host_test(self, host, reference):
        file, _, member = reference.partition("::")
        module_path = ROOT / file
        self.assertTrue(module_path.is_file(), reference)
        self.assertTrue(fnmatch.fnmatch(module_path.name, "test*.py"), reference)
        relative = module_path.relative_to(host)
        directory = host
        for part in relative.parts[:-1]:   # discovery enters regular packages only
            directory = directory / part
            self.assertTrue((directory / "__init__.py").is_file(), reference)
        module_name = ".".join((*relative.parts[:-1], module_path.stem))
        self.assertTrue("module:" + module_name in self.sweep_units or
                        any(u.startswith(f"group:tests.host.{module_name}/") for u in self.sweep_units), reference)
        module = importlib.import_module(module_name)
        self.assertFalse(hasattr(module, "load_tests"), reference)   # discovery would defer to it
        suite = unittest.defaultTestLoader.loadTestsFromName(module_name + ("." + member if member else ""))

        def flat(item):
            for test in item:
                yield from (flat(test) if isinstance(test, unittest.TestSuite) else (test,))
        tests = list(flat(suite))
        self.assertTrue(tests, reference)
        for test in tests:
            self.assertNotIsInstance(test, unittest.loader._FailedTest, reference)
            cls, method = type(test), getattr(type(test), test._testMethodName)
            self.assertFalse(getattr(cls, "__unittest_skip__", False), test.id())
            self.assertFalse(getattr(method, "__unittest_skip__", False), test.id())
            for code in (method, *(cls.__dict__[n] for n in ("setUp", "setUpClass") if n in cls.__dict__)):
                source = inspect.getsource(getattr(code, "__func__", code))
                self.assertNotRegex(source, r"skipTest|SkipTest", test.id())

    def test_complete_real_suite_shape_needs_live_gate_and_extender_certificates(self):
        hashes = gates.identity("a" * 64, "b" * 64, "c" * 40)
        item = gate("acc-t23", "QEMU suite", suite="acc-t23")
        summary = suite_summary("acc-t23", hashes)
        rows = summary["cases"]
        self.assertEqual(gates.runner_result(ROOT, item, summary, hashes)[0], "PASS")
        certificates = rows[0]["evidence"].pop("extender_coverage")
        self.assertEqual(gates.runner_result(ROOT, item, summary, hashes)[0], "INCOMPLETE")
        rows[0]["evidence"]["extender_coverage"] = certificates
        rows.pop()
        self.assertEqual(gates.runner_result(ROOT, item, summary, hashes)[0], "INCOMPLETE")

    def test_round2_complete_acc_and_lan_nested_guest_profiles(self):
        hashes = gates.identity("a" * 64, "b" * 64, "c" * 40)
        for name, count in (("acc-t23", 10), ("lan-t23", 8)):
            with self.subTest(suite=name):
                item = gate(name, "QEMU suite", suite=name)
                summary = suite_summary(name, hashes)
                guests = [r for r in summary["cases"] if "guests" in r["evidence"]]
                self.assertEqual(len(guests), count)
                self.assertTrue(all("qemu" not in r["evidence"] for r in guests))
                self.assertEqual(gates.runner_result(ROOT, item, summary, hashes), ("PASS", []))
                with tempfile.TemporaryDirectory() as directory:
                    root = Path(directory)
                    path = root / "summary.json"
                    save(path, summary)
                    reader = lambda path: gates.read_json(ROOT / path)
                    gates.record_run(root, item, hashes, "lead", summary=path, reader=reader)
                    self.assertTrue(gates.report(root, {"schema_version": 1, "gates": [item]}, hashes, reader)["ready"])
                for mutation in ("disagree", "missing", "parent", "empty"):
                    broken = deepcopy(summary)
                    row = next(r for r in broken["cases"] if "guests" in r["evidence"])
                    if mutation == "empty":
                        row["evidence"]["guests"] = []
                    elif mutation == "parent":
                        row["evidence"]["qemu"] = {"profile": {"name": "other"}}
                    else:
                        profile = row["evidence"]["guests"][-1]["evidence"]["qemu"]["profile"]
                        profile["name"] = "other" if mutation == "disagree" else None
                    with self.subTest(mutation=mutation), self.assertRaisesRegex(ValueError, "LAN.*profile"):
                        gates.runner_result(ROOT, item, broken, hashes)

    def test_round2_installed_fixture_requires_exact_recorded_lineage(self):
        hashes = gates.identity("a" * 64, "b" * 64, "c" * 40)
        item = gate("acc-hl", "QEMU suite", suite="acc-hl")
        summary = suite_summary("acc-hl", hashes)
        self.assertEqual(gates.runner_result(ROOT, item, summary, hashes), ("PASS", []))
        for mutation in ("missing", "wrong-base", "wrong-fixture", "unrecorded", "canonical-without-lineage"):
            broken = deepcopy(summary)
            image = next(r for r in broken["cases"] if r["case"] == "acc-hl-play")["evidence"]["image"]
            if mutation in ("missing", "canonical-without-lineage"):
                del image["lineage"]
                if mutation == "canonical-without-lineage":
                    image["sha256"] = hashes["disk_sha256"]
            elif mutation == "unrecorded":
                del image["lineage"]["source_result_sha256"]
            else:
                image["lineage"]["base_disk_sha256" if mutation == "wrong-base" else "fixture_sha256"] = "f" * 64
            with self.subTest(mutation=mutation):
                outcome, problems = gates.runner_result(ROOT, item, broken, hashes)
                self.assertEqual(outcome, "INCOMPLETE")
                self.assertIn("acc-hl-play: missing/stale media hash", problems)


if __name__ == "__main__":
    unittest.main()
