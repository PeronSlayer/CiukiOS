"""Hash-bound release gates, using small JSON fixtures and no guest execution."""

from contextlib import redirect_stdout
from copy import deepcopy
import io
import json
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
        self.assertTrue(all(g["required"] for g in inventory))
        for item in inventory:
            gates.definition(ROOT, item)
        cases, _ = gates.suite_definition(ROOT, "acc-t23")
        self.assertEqual(len([c for c in cases if not c.get("_wan")]), 84)
        self.assertTrue(any("selftest" in c for c in cases))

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
