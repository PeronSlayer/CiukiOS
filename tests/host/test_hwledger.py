"""fx-hwevidence: hardware support ledger, manifest and tester-bundle ingest.

Runs on the host only: the committed ledger against the driver sources, the
checker's refusals, the C manifest formatter (ASan/UBSan), and fixture
bundles through scripts/hwledger.py ingest/record/report."""
# SPDX-License-Identifier: MIT
import copy
import importlib.util
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "scripts/hwledger.py"
spec = importlib.util.spec_from_file_location("hwledger", TOOL)
hw = importlib.util.module_from_spec(spec)
spec.loader.exec_module(hw)

AREA = ("CiukiOS area self-test format=1 run=0000002a request=0000002a build=fixture started=1\n"
        "EVALUATED driver_complete=1 log_slices=4 kernel_checks=6 shots=0\n"
        "CHECK PASS gfx.gl_window kind=gl area=5 ms=900 pid=12 rows=DS-11\n"
        "CHECK PASS kernel.display.2d_engine kind=kernel area=5 ms=1 pid=0 rows=DS-11\n"
        "CHECK FAIL kernel.audio.silent_stream kind=kernel area=8 ms=1 pid=0 rows=MM-3 reason=timeout\n"
        "CHECK PASS kernel.network.nic kind=kernel area=8 ms=1 pid=0 rows=NW-1\n"
        "CHECK PASS kernel.power.apm kind=kernel area=8 ms=1 pid=0 rows=PW-1\n"
        "CHECK SKIP hw.standby kind=standby area=8 ms=0 pid=0 rows=PW-6 reason=standby_not_requested\n"
        "CHECK PASS shell.menu kind=menu area=1 ms=10 pid=3 rows=SM-1\n")

def run(*args, ledger=None, check=False):
    cmd = [sys.executable, "-B", str(TOOL)] + (["--ledger", str(ledger)] if ledger else []) + [str(a) for a in args]
    r = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
    if check and r.returncode:
        raise AssertionError(f"{cmd}: {r.returncode}\n{r.stdout}\n{r.stderr}")
    return r

def device(**kw):
    d = {"id": 1, "bus": "pci", "location": "00:01.0", "vendor": "0000", "device": "0000", "subsystem_vendor": "0000",
         "subsystem_device": "0000", "revision": "00", "class": "000000", "kind": "system", "state": "ready", "flags": "0",
         "name": None, "driver": None, "driver_name": None, "binding": None, "accel_ready": 0, "native_used": 0, "cpu_ready": 0}
    d.update(kw)
    return d

def manifest(devices, display=None, power=None, smbios=None):
    return {"schema": "ciukios-hwmanifest/1", "build": {"kernel_build": "fixture", "build_txt": "missing"}, "cpu": None,
            "memory": None, "smbios": smbios, "display": display, "network": None, "power": power,
            "inventory": {"generation": 1, "flags": "0", "truncated": False, "count": len(devices)},
            "devices": devices, "drivers": [], "failures": []}

def bundle(path, files):
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in files.items():
            z.writestr(name, data if isinstance(data, (bytes, str)) else json.dumps(data))
    return path

class LedgerTests(unittest.TestCase):
    def setUp(self):
        (ROOT / "build/host").mkdir(parents=True, exist_ok=True)
        self.tmp = Path(tempfile.mkdtemp(prefix="hwledger-", dir=ROOT / "build/host"))
        self.ledger = self.tmp / "ledger.json"
        # Ingest fixtures start without the repository's recorded evidence.
        hw.save(hw.new_ledger(hw.load()["families"]), self.ledger)

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def errors(self, ledger):
        return hw.check(ledger)[0]

    def test_committed_ledger_is_current_and_valid(self):
        run("check", check=True)
        run("generate", "--check", check=True)
        ledger = hw.load()
        try:
            import jsonschema
        except ImportError:
            jsonschema = None
        if jsonschema:  # the in-tree validator implements a subset; cross-check with the reference one
            schema = json.loads(hw.SCHEMA_FILE.read_text())
            jsonschema.Draft202012Validator.check_schema(schema)
            jsonschema.validate(ledger, schema)
        fams = {f["id"]: f for f in ledger["families"]}
        # Every class and every matrix GPU row is present, with exact IDs.
        for fid in ("display.s3.savage", "display.s3.virge", "display.ati.rage-pro", "display.ati.rage128",
                    "display.ati.radeon-r100", "display.ati.radeon-r200", "display.ati.radeon-r300", "display.nvidia.riva128",
                    "display.nvidia.nv04", "display.nvidia.nv3x-nv4x", "display.3dfx.voodoo3", "display.3dfx.vsa100",
                    "display.matrox.g200", "display.matrox.g400-g550", "display.intel.i740", "display.intel.i810",
                    "display.intel.gen2", "display.intel.i915g", "display.sis.300", "display.sis.315", "display.via.unichrome",
                    "display.cirrus.gd54xx", "display.trident.blade", "display.vmware.svga", "audio.crystal.cs46xx",
                    "net.realtek.8169", "net.sis.900", "net.nvidia.forcedeth", "storage.amd", "usb.ehci", "power.acpi"):
            self.assertIn(fid, fams)
        self.assertEqual(fams["display.cirrus.gd54xx"]["functions"]["opengl"]["tier"], "not-applicable")
        self.assertEqual(fams["display.s3.virge"]["functions"]["opengl"]["tier"], "absent")
        for family, driver in (("net.realtek.8169", "r8169"), ("net.sis.900", "sis900"),
                               ("net.nvidia.forcedeth", "forcedeth")):
            self.assertEqual(fams[family]["owner"]["driver"], driver)
            self.assertEqual(fams[family]["functions"]["network"]["tier"], "implemented")
        for family in ("net.realtek.r8169-later", "net.nvidia.forcedeth-later"):
            self.assertEqual(fams[family]["owner"]["driver"], None)
            self.assertEqual(fams[family]["functions"]["network"]["tier"], "absent")
        g4 = [e for e in fams["display.matrox.g400-g550"]["ids"] if e["device"] == "0525"]
        self.assertEqual([(e["label"], e["revision"]) for e in g4], [("G400", "00-7f"), ("G450", "80-ff")])
        self.assertEqual(len(fams["display.ati.rage-pro"]["ids"]) + len(fams["display.ati.rage-early"]["ids"]) +
                         len(fams["display.ati.mach64-2d"]["ids"]), 34)
        # A fresh generator invents no evidence; regeneration preserves records.
        self.assertEqual(hw.new_ledger(ledger["families"])["evidence"], [])
        self.assertEqual(hw.new_ledger(ledger["families"], ledger)["evidence"], ledger["evidence"])

    def test_round2_tiers_and_lanes(self):
        ledger = hw.load()
        fams = {f["id"]: f for f in ledger["families"]}
        for fid in ("display.s3.trio64", "display.neomagic", "display.chips.hiqv"):
            for name in ("opengl", "direct3d"):
                self.assertEqual(fams[fid]["functions"][name]["tier"], "not-applicable")
        fid = "display.3dfx.voodoo-graphics"   # one row for both 3D-only add-in boards (fx-tdfxold)
        fam = fams[fid]
        # fx-voodoo12 round 2: the kernel binding owns both IDs (voodoo/driver.c
        # matches, Linux sstfb_id_tbl). Round 3: the Mesa 6.2.1 fxMesa modules
        # and Direct3D's second adapter are staged. fx-gpugates: complete GL
        # is implemented without a board-report hold; reduced Direct3D stays partial.
        self.assertEqual(fam["owner"]["driver"], "voodoo")
        self.assertEqual(fam["ids"], [hw.I("121a", "0001", "Voodoo Graphics"), hw.I("121a", "0002", "Voodoo2")])
        self.assertEqual([fam["functions"][n]["tier"] for n in ("2d", "opengl", "direct3d")],
                         ["not-applicable", "implemented", "partial"])
        bad = copy.deepcopy(ledger)
        row = next(f for f in bad["families"] if f["id"] == fid)
        row["functions"]["opengl"]["tier"] = "implemented"
        row["owner"]["driver"] = None
        self.assertTrue(any("owning driver" in e for e in self.errors(bad)))
        banshee = fams["display.3dfx.banshee"]
        self.assertEqual(banshee["functions"]["opengl"]["tier"], "implemented")   # fx-tdfxold
        self.assertIn("fx-tdfxold", banshee["functions"]["opengl"]["basis"])
        sb = fams["audio.creative.sb16"]
        self.assertEqual(sb["functions"]["audio_capture"]["tier"], "implemented")
        self.assertEqual(hw.entry_status(sb, hw.entry_key(sb["ids"][0]), [])[0], "untested")

    def test_display_admission_is_not_field_status(self):
        ledger = hw.load()
        families = {f["id"]: f for f in ledger["families"]}
        for fid in ("display.ati.radeon-r300", "display.ati.radeon-r4xx"):
            fam = families[fid]
            self.assertEqual(fam["functions"]["opengl"]["tier"], "partial")
            self.assertIn("fx-gpugates", fam["notes"])
            # No field report does not change the implementation tier.
            self.assertEqual(hw.entry_status(fam, hw.entry_key(fam["ids"][0]), [])[0], "untested")
        self.assertIn("diagnostic statuses never gate a feature", hw.report(ledger))

    def test_nv30_owner_ddx_link_hold(self):
        families = {f["id"]: f for f in hw.load()["families"]}
        for fid in ("display.nvidia.nv3x-nv4x", "display.nvidia.g7x"):
            for function in ("opengl", "direct3d"):
                row = families[fid]["functions"][function]
                self.assertEqual(row["tier"], "absent")
                for reason in ("owner decision 2026-11-25", "NOUVEAU61_LINK=False",
                               "X.Org nouveau DDX gives accelerated 2D", "lifted when that DDX lands"):
                    self.assertIn(reason, row["basis"])

    def test_round2_runtime_and_scope(self):
        ledger = hw.load()
        fams = {f["id"]: f for f in ledger["families"]}
        pcx = fams["display.nvidia.pcx-bridged"]
        for name in ("opengl", "direct3d"):
            func = pcx["functions"][name]
            self.assertEqual(func["tier"], "runtime")
            expected = "implemented" if name == "opengl" else "partial"
            self.assertEqual(fams[func["runtime_families"]["NV1x-NV2x"]]["functions"][name]["tier"], expected)
            self.assertEqual(fams[func["runtime_families"]["NV3x-NV4x"]]["functions"][name]["tier"], "absent")
        bad = copy.deepcopy(ledger)
        f = next(f for f in bad["families"] if f["id"] == pcx["id"])
        del f["functions"]["opengl"]["runtime_families"]
        self.assertTrue(any("runtime tier needs" in e for e in self.errors(bad)))
        for fid, late, early in (("display.nvidia.nv3x-nv4x", "0240", "0040"),
                                 ("storage.intel.piix", "27df", "266f")):
            ids = {e["device"]: e for e in fams[fid]["ids"]}
            self.assertEqual(ids[late]["scope"], "beyond-baseline")
            self.assertTrue(ids[late]["scope_basis"])
            self.assertNotIn("scope", ids[early])
        nv = {e["device"]: e for e in fams["display.nvidia.nv3x-nv4x"]["ids"]}
        self.assertNotIn("scope", nv["0161"])  # TurboCache was already available December 2004
        self.assertEqual(nv["0144"]["scope"], "beyond-baseline")
        report = json.loads(hw.report(ledger, "json", True))
        row = next(r for r in report["devices"] if r["entry"] == "pci:8086:27df")
        self.assertEqual(row["scope"], "beyond-baseline")
        self.assertIn("Scope | Status", hw.report(ledger, "md", True))
        bad = copy.deepcopy(ledger)
        f = next(f for f in bad["families"] if f["id"] == "storage.intel.piix")
        del next(e for e in f["ids"] if e["device"] == "27df")["scope_basis"]
        self.assertTrue(any("beyond-baseline needs" in e for e in self.errors(bad)))

    def test_round2_strict_status(self):
        fams = {f["id"]: f for f in hw.load()["families"]}
        fam = fams["display.s3.savage"]
        key = hw.entry_key(fam["ids"][0])
        def evidence(fam, key, names):
            return [dict(family=fam["id"], entry=key, tier="tester", function=n, result="works") for n in names]
        ev = evidence(fam, key, ["2d", "opengl"])
        self.assertEqual(hw.entry_status(fam, key, ev)[0], "partial")
        ev += evidence(fam, key, ["direct3d"])
        self.assertEqual(hw.entry_status(fam, key, ev)[0], "works")
        ev[-1]["result"] = "partial"
        self.assertEqual(hw.entry_status(fam, key, ev)[0], "partial")
        ev[-1]["result"] = "fails"
        self.assertEqual(hw.entry_status(fam, key, ev)[0], "partial")
        pcx = fams["display.nvidia.pcx-bridged"]
        key = hw.entry_key(pcx["ids"][0])
        self.assertEqual(hw.entry_status(pcx, key, evidence(pcx, key, pcx["functions"]))[0], "partial")

    def test_round2_subsystem_wildcard(self):
        fams = hw.load()["families"]
        for vendor in ("1737", "10ec", "0000"):
            dev = device(vendor="1737", device="1032", subsystem_vendor=vendor, subsystem_device="0024")
            match, _ = hw.resolve(fams, dev)
            self.assertEqual(match["id"], "net.realtek.8169")
        dev["subsystem_device"] = "0025"
        match, _ = hw.resolve(fams, dev)
        self.assertIsNone(match)

    def test_source_drift_is_detected(self):
        """A driver that gains or loses an ID breaks generation until the ledger follows."""
        root = self.tmp / "tree"
        for spec_ in hw.FAMILIES:
            if spec_["source"] and not spec_["source"].upstream:
                dst = root / spec_["source"].path
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy(ROOT / spec_["source"].path, dst)
        # Vendored PCI table macros resolve through their pinned header.
        dependency = "third_party/linux-audiotrident/upstream/include/linux/pci_ids.h"
        dst = root / dependency
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(ROOT / dependency, dst)
        families, errors = hw.build_families(root)
        self.assertEqual(errors, [])
        # A macro-only upstream ID change must be detected too.
        dst.write_text(dst.read_text().replace("0x7018", "0x7019"))
        _, macro_errors = hw.build_families(root)
        self.assertIn("audio.sis.7018: 1039:7018 is not matched", "\n".join(macro_errors))
        shutil.copy(ROOT / dependency, dst)
        cirrus = root / "src/kernel/drivers/video/cirrus/driver.c"
        # GD5480 (00bc) is now covered by the merged DDX. Inject a still
        # unlisted synthetic ID so this continues to test added-ID drift.
        cirrus.write_text(cirrus.read_text().replace("{0x1013,0x00b8,3,255}", "{0x1013,0x00b8,3,255},{0x1013,0x00bd,3,255}"))
        ids = root / "src/kernel/drivers/video/s3savage/savage_ids.h"
        ids.write_text(ids.read_text().replace("SAVAGE_DEVICE(0x8a22, SAVAGE_4)\n", ""))
        xl = root / "src/kernel/drivers/net_3c90x.c"
        xl.write_text(xl.read_text().replace("p->device == 0x9055 || ", ""))
        families, errors = hw.build_families(root)
        text = "\n".join(errors)
        self.assertIn("1013:00bd", text)                                  # a new driver ID in no family
        self.assertIn("net.3com.3c90x: 10b7:9055 is not matched", text)   # a hand-listed ID the driver dropped
        savage = next(f for f in families if f["id"] == "display.s3.savage")
        self.assertNotIn("8a22", json.dumps(savage))                      # selected IDs follow the driver
        self.assertNotEqual(families, hw.load(self.ledger)["families"])  # so `generate --check` fails

    def test_hand_edits_overlaps_and_tiers_are_refused(self):
        base = hw.load(self.ledger)
        edited = copy.deepcopy(base)
        edited["families"][0]["ids"].append({"bus": "pci", "vendor": "5333", "device": "8811", "label": "Trio"})
        errs = "\n".join(self.errors(edited))
        self.assertIn("stale or was edited by hand", errs)
        self.assertIn("pci:5333:8811 claimed by display.s3.savage and display.s3.trio64", errs)
        edited = copy.deepcopy(base)
        fam = next(f for f in edited["families"] if f["id"] == "net.sis.900")
        fam["functions"]["network"]["tier"] = "implemented"
        fam["owner"]["driver"] = None
        self.assertIn("net.sis.900: a supported tier needs an owning driver", "\n".join(self.errors(edited)))
        edited = copy.deepcopy(base)
        edited["families"][0]["functions"]["opengl"]["tier"] = "works"
        self.assertTrue(any("not in" in e for e in self.errors(edited)))

    def test_evidence_rules(self):
        base = hw.load(self.ledger)
        good = {"family": "display.s3.savage", "entry": "pci:5333:8c2e", "observed": {"bus": "pci", "vendor": "5333", "device": "8c2e"},
                "function": "opengl", "result": "works", "tier": "qemu",
                "provenance": {"case": "f7-gl", "image_sha256": "a" * 64}, "date": "2026-11-25"}
        good["id"] = hw._evidence_id(good)
        ok = copy.deepcopy(base); ok["evidence"].append(good)
        self.assertEqual(self.errors(ok), [])
        bad = copy.deepcopy(good); bad["provenance"].pop("image_sha256"); bad["id"] = hw._evidence_id(bad)
        led = copy.deepcopy(base); led["evidence"].append(bad)
        self.assertIn("qemu evidence needs provenance.image_sha256", "\n".join(self.errors(led)))
        bad = copy.deepcopy(good); bad["tier"] = "tester"; bad["provenance"] = {"report_id": "TR-1"}; bad["id"] = hw._evidence_id(bad)
        led = copy.deepcopy(base); led["evidence"].append(bad)
        self.assertIn("tester evidence needs provenance.bundle_sha256", "\n".join(self.errors(led)))
        bad = copy.deepcopy(good); bad["entry"] = "pci:5333:9999"; bad["id"] = hw._evidence_id(bad)
        led = copy.deepcopy(base); led["evidence"].append(bad)
        self.assertIn("is not an ID entry", "\n".join(self.errors(led)))
        bad = copy.deepcopy(good); bad["detail"] = "seen at 192.168.1.20"
        led = copy.deepcopy(base); led["evidence"].append(bad)
        self.assertIn("looks like personal data (ip_address)", "\n".join(self.errors(led)))
        bad = copy.deepcopy(good); bad["result"] = "fails"
        led = copy.deepcopy(base); led["evidence"].append(bad)
        self.assertIn("id does not match its content", "\n".join(self.errors(led)))
        # QEMU/host evidence never sets a field status.
        fam = next(f for f in ok["families"] if f["id"] == "display.s3.savage")
        self.assertEqual(hw.entry_status(fam, "pci:5333:8c2e", ok["evidence"])[0], "untested")

    def test_manifest_formatter_and_end_to_end_ingest(self):
        binary = self.tmp / "manifest"
        subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=" + os.environ.get("CIUKI_HWREPORT_SANITIZERS", "address,undefined"),
                        "-fno-sanitize-recover=undefined", "-I", str(ROOT / "src/kernel/include"),
                        str(ROOT / "tests/host/hwmanifest_test.c"), str(ROOT / "apps/hwreport/hwmanifest.c"),
                        str(ROOT / "apps/hwreport/report.c"), str(ROOT / "apps/hwreport/archive.c"),
                        str(ROOT / "apps/hwreport/textlink.c"), "-o", str(binary)], check=True,
                       env={**os.environ, "TMPDIR": str(self.tmp)})
        full, empty = self.tmp / "full.json", self.tmp / "empty.json"
        subprocess.run([binary, full, empty], check=True, env={**os.environ, "TMPDIR": str(self.tmp)})
        m = json.loads(full.read_text())
        self.assertEqual(m["schema"], "ciukios-hwmanifest/1")
        self.assertEqual(m["build"]["kernel_elf_sha256"], "1" * 64)
        self.assertEqual(m["display"]["monitor"]["manufacturer"], "IBM")
        self.assertNotIn("serial", json.dumps(m["display"]["monitor"]))
        self.assertEqual([f["state"] for f in m["failures"]], ["quarantined", "absent"])
        self.assertIsNone(json.loads(empty.read_text())["cpu"])
        before = self.ledger.read_bytes()
        b = bundle(self.tmp / "CIUKILOG.ZIP", {"HARDWARE/HWMANIFEST.JSON": full.read_bytes(), "BOOT/BOOT.LOG": "[cpu] pages=1\n",
                                               "SELFTEST/AREAREPORT.TXT": AREA, "MANIFEST.TXT": "fixture\n"})
        r = run("ingest", b, "--report-id", "TR-0001", "--date", "2026-11-25", ledger=self.ledger, check=True)
        self.assertIn("unattributed: self-test kernel.network.nic PASS: 0 candidate devices", r.stdout)
        ledger = hw.load(self.ledger)
        got = {(e["family"], e["entry"], e["function"], e["result"]) for e in ledger["evidence"]}
        self.assertTrue({("display.s3.savage", "pci:5333:8c2e", "binding", "bound"),
                         ("display.s3.savage", "pci:5333:8c2e", "opengl", "works"),
                         ("display.s3.savage", "pci:5333:8c2e", "2d", "works"),
                         ("audio.intel.ich-ac97", "pci:8086:2485", "audio_playback", "fails"),
                         ("net.intel.e100", "pci:8086:1031", "binding", "fails"),
                         ("storage.intel.piix", "pci:8086:248a", "binding", "bound"),
                         ("usb.hid", "usb:class=03", "binding", "bound"),
                         ("power.apm", "platform:provider=apm", "power", "works")} <= got, got)
        self.assertEqual([u["device"]["vendor"] + ":" + u["device"]["device"] for u in ledger["unknown_devices"]], ["104c:ac55"])
        prov = ledger["evidence"][0]["provenance"]
        self.assertEqual((prov["report_id"], prov["machine"]["product"]), ("TR-0001", "2647LG1"))
        self.assertEqual(len(prov["bundle_sha256"]), 64)
        self.assertNotIn(b"alice", self.ledger.read_bytes())
        self.assertNotEqual(before, self.ledger.read_bytes())
        once = self.ledger.read_bytes()
        run("ingest", b, "--report-id", "TR-0001", "--date", "2026-11-25", ledger=self.ledger, check=True)
        self.assertEqual(once, self.ledger.read_bytes())  # idempotent
        run("check", ledger=self.ledger, check=True)
        report = json.loads(run("report", "--format", "json", ledger=self.ledger, check=True).stdout)
        status = {(d["family"], d["entry"]): d["status"] for d in report["devices"]}
        self.assertEqual(status[("display.s3.savage", "pci:5333:8c2e")], "partial")   # direct3d unobserved
        self.assertEqual(status[("audio.intel.ich-ac97", "pci:8086:2485")], "fails")
        self.assertEqual(status[("net.intel.e100", "pci:8086:1031")], "fails")
        self.assertEqual(status[("storage.intel.piix", "pci:8086:248a")], "untested")  # bound only
        self.assertEqual(status[("power.apm", "platform:provider=apm")], "works")
        self.assertEqual(status[("display.s3.savage", "pci:5333:8c22")], "untested")
        md = run("report", ledger=self.ledger, check=True).stdout
        self.assertIn("| display.s3.savage | `pci:5333:8c2e` | SuperSavage | baseline | partial |", md)
        self.assertIn("| pci | 104c:ac55 |", md)
        # A lab board ingests the same format at the hardware tier with its name.
        run("ingest", b, "--board", "IBM ThinkPad T23", "--report-id", "T23-lab", ledger=self.ledger, check=True)
        self.assertTrue(any(e["tier"] == "hardware" and e["provenance"].get("board") == "IBM ThinkPad T23"
                            for e in hw.load(self.ledger)["evidence"]))

    def test_revision_ranges_and_unknown_ids(self):
        devs = [device(id=1, vendor="102b", device="0525", revision="85", **{"class": "030000"}, kind="display", driver="matrox"),
                device(id=2, vendor="1106", device="3059", revision="10", **{"class": "040100"}, kind="sound", driver=None),
                device(id=3, vendor="1106", device="3059", revision="50", **{"class": "040100"}, kind="sound", driver="via82xx"),
                device(id=4, vendor="1103", device="0004", revision="07", **{"class": "010400"}, kind="system", driver=None),
                device(id=5, vendor="10ec", device="8169", revision="10", **{"class": "020000"}, kind="network", driver=None)]
        b = bundle(self.tmp / "b.zip", {"HARDWARE/HWMANIFEST.JSON": manifest(devs, display={"pci_vendor": "102b", "pci_device": "0525"})})
        run("ingest", b, "--date", "2026-11-25", ledger=self.ledger, check=True)
        ledger = hw.load(self.ledger)
        got = {(e["family"], e["entry"], e["result"]) for e in ledger["evidence"]}
        self.assertIn(("display.matrox.g400-g550", "pci:102b:0525:rev80-ff", "bound"), got)       # G450 by revision
        self.assertIn(("audio.via.82xx", "pci:1106:3059", "bound"), got)                          # VT8235
        self.assertIn(("audio.via.82xx", "pci:1106:3059", "detected"), got)                       # pre-8233, fx-audioroute
        self.assertIn(("net.realtek.8169", "pci:10ec:8169", "detected"), got)                     # no driver: detected only
        unknown = {(u["device"]["vendor"], u["device"]["device"], u["device"]["revision"]) for u in ledger["unknown_devices"]}
        self.assertEqual(unknown, {("1103", "0004", "07")})                                    # foreign RAID stays unknown
        fam = next(f for f in ledger["families"] if f["id"] == "net.realtek.8169")
        self.assertEqual(hw.entry_status(fam, "pci:10ec:8169", ledger["evidence"])[0], "untested")

    def test_ciukirep_fallback(self):
        rep = ("CiukiOS Hardware Report\n\n[SMBIOS]\nVendor: Fixture\nProduct: Board 1\n\n[PCI devices]\n"
               "Inventory generation 1 flags=0x0\n"
               "id=2 01:00.0 102b:0525 class=03:00:00 state=0 flags=0x0\nName: G400\nDriver: matrox\nBinding: native\n"
               "id=3 00:1f.1 8086:248a class=01:01:8a state=0 flags=0x0\nName: IDE\nDriver: ata\nBinding: ready\n"
               "\n[Display]\nAdapter: x\nPCI 102b:0525 VBE=300 VRAM=1 current=1x1x8\n")
        b = bundle(self.tmp / "rep.zip", {"HARDWARE/CIUKIREP.TXT": rep, "SELFTEST/AREAREPORT.TXT": AREA})
        r = run("ingest", b, "--date", "2026-11-25", ledger=self.ledger, check=True)
        self.assertIn("devices taken from CIUKIREP.TXT", r.stdout)
        self.assertIn("pci 102b:0525 matches several ledger entries", r.stdout)       # no revision: never guessed
        got = {(e["family"], e["result"]) for e in hw.load(self.ledger)["evidence"]}
        self.assertEqual(got, {("storage.intel.piix", "bound")})

    def test_bad_bundles_leave_the_ledger_unchanged(self):
        before = self.ledger.read_bytes()
        (self.tmp / "junk.zip").write_bytes(b"not a zip")
        cases = {
            "junk.zip": None,
            "none.zip": {"README.TXT": "x"},
            "schema.zip": {"HARDWARE/HWMANIFEST.JSON": dict(manifest([]), schema="other/1")},
            "hex.zip": {"HARDWARE/HWMANIFEST.JSON": manifest([device(vendor="ZZZZ")])},
            "text.zip": {"HARDWARE/HWMANIFEST.JSON": "{not json"},
        }
        for name, files in cases.items():
            path = self.tmp / name if files is None else bundle(self.tmp / name, files)
            r = run("ingest", path, ledger=self.ledger)
            self.assertEqual(r.returncode, 1, (name, r.stdout, r.stderr))
            self.assertIn("ledger unchanged", r.stderr)
            self.assertEqual(before, self.ledger.read_bytes())
        big = self.tmp / "big.zip"
        with zipfile.ZipFile(big, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("HARDWARE/HWMANIFEST.JSON", b" " * (hw.ENTRY_LIMIT + 1))
        r = run("ingest", big, ledger=self.ledger)
        self.assertEqual((r.returncode, before), (1, self.ledger.read_bytes()))
        self.assertIn("exceeds the entry limit", r.stderr)

    def test_personal_values_are_dropped(self):
        devs = [device(vendor="5333", device="8c2e", subsystem_vendor="1014", subsystem_device="01fc", revision="05",
                       **{"class": "030000"}, kind="display", driver="s3savage", binding="owner alice@example.com")]
        smb = {"vendor": "IBM", "product": "http://intranet.example/board", "bios_vendor": "IBM", "bios_version": "10.0.0.7",
               "bios_date": "01/01/2003"}
        b = bundle(self.tmp / "p.zip", {"HARDWARE/HWMANIFEST.JSON": manifest(devs, smbios=smb)})
        r = run("ingest", b, "--date", "2026-11-25", ledger=self.ledger, check=True)
        self.assertIn("dropped a value that looks like url", r.stdout)
        self.assertIn("dropped a value that looks like ip_address", r.stdout)
        text = self.ledger.read_text()
        for secret in ("alice", "intranet", "10.0.0.7"):
            self.assertNotIn(secret, text)
        run("check", ledger=self.ledger, check=True)

    def test_record_lab_evidence(self):
        r = run("record", "--family", "display.s3.savage", "--entry", "pci:5333:8c2e", "--function", "opengl", "--result", "works",
                "--tier", "qemu", "--case", "f7-gl", ledger=self.ledger)
        self.assertEqual(r.returncode, 1)
        self.assertIn("qemu evidence needs provenance.image_sha256", r.stderr)
        run("record", "--family", "display.s3.savage", "--entry", "pci:5333:8c2e", "--function", "opengl", "--result", "works",
            "--tier", "host", "--test", "tests/host/test_mesa_savage.py", "--date", "2026-11-25", ledger=self.ledger, check=True)
        r = run("record", "--family", "display.s3.savage", "--entry", "pci:5333:8c2e", "--function", "opengl", "--result", "works",
                "--tier", "host", "--test", "tests/host/test_mesa_savage.py", "--date", "2026-11-25", ledger=self.ledger, check=True)
        self.assertIn("already recorded", r.stdout)
        r = run("record", "--family", "display.s3.savage", "--entry", "pci:5333:8c2e", "--function", "audio_playback",
                "--result", "works", "--tier", "host", "--test", "x", ledger=self.ledger)
        self.assertIn("function audio_playback is not listed", r.stderr)
        report = json.loads(run("report", "--format", "json", ledger=self.ledger, check=True).stdout)
        row = next(d for d in report["devices"] if d["entry"] == "pci:5333:8c2e")
        self.assertEqual((row["status"], row["lab_evidence"]), ("untested", ["host:opengl=works"]))

if __name__ == "__main__":
    unittest.main()
