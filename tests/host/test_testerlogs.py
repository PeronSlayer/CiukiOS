"""fx-testerlogs: Collect logs for CiukiOS (bundle, privacy filter, adapters); no guest image.

testerlogs_review_test.c: the reproductions of the round-1 design review.
testerlogs_review3_test.c: the reproductions of the round-2 design review
(build/codex/review-testerlogs-2.md, round 3). testerlogs_review4_test.c:
those of the round-3 review (build/codex/review-testerlogs-3.md, round 4);
its --filter mode filters the generated fuzz of every schema key. The
schema (apps/hwreport/log_schema.inc) must be current with the sources
(scripts/gen_log_schema.py --check), so a new tag, key or message text
fails here; the kernel task names of scrub.c are checked against them.
testerlogs_test.c: the ZIP writer read back by the XF-6 reader, the privacy
filter fixtures, the boot selection and every failure path; the archive it
writes is opened here again with Python's zipfile (CRC of every member) and
searched for the fixtures' personal strings. testerlogs_native_test.c: the
running system's adapter (log service, older-kernel fallback, EPERM, names,
Safe Mode, atomic save, medium change, full disk, cancel)."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[2]
_spec = importlib.util.spec_from_file_location("gen_log_schema", ROOT / "scripts/gen_log_schema.py")
GEN = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(GEN)
SAN = ["-fsanitize=" + os.environ.get("CIUKI_TESTERLOGS_SANITIZERS", "address,undefined"), "-fno-sanitize-recover=undefined"]
CORE = [ROOT / "apps/hwreport/bundle.c", ROOT / "apps/hwreport/scrub.c", ROOT / "apps/hwreport/archive.c",
        *sorted((ROOT / "sdk/libzip").glob("*.c"))]
SECRETS = [b"Mario", b"mario", b"Giulia", b"STUDIO", b"ROSSI", b"192.168.1.37", b"93.184.216.34", b"00:0c:29:ab:cd:ef",
           b"rossi-casa", b"example", b"lettera", b"MARIO_USB", b"FotoVacanze", b"mare.jpg", b"Giochi", b"segreto"]


def build(temp, source, output, extra=()):
    subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                    "-D_POSIX_C_SOURCE=200809L", "-D_DEFAULT_SOURCE", "-DUSE_FILE32API", *SAN, *extra,
                    "-I", str(ROOT / "src/kernel/include"), str(source), *map(str, CORE), "-o", str(output)],
                   check=True, env={**os.environ, "TMPDIR": temp})


def numeric_pattern_matcher(patterns):
    """Only complete schema patterns made of literals and hex/dec slots.

    Other classes keep their fuzz, even alongside a numeric slot. Literal
    separators are escaped so dotted firmware versions cannot match prose.
    """
    slots = {"hex": r"(?:(?:0[xX])?[0-9a-fA-F]+|\(nil\))", "dec": r"[+-]?[0-9]+"}
    expressions = []
    for pattern in patterns:
        parts = []
        for part in pattern:
            if part[0] == "L":
                parts.append(re.escape(part[1]))
            elif part[0] == "S" and part[1] in slots:
                slot = slots[part[1]]
                parts.append(r" *" + slot + r" *" if part[2] else slot)
            else:
                break
        else:
            expressions.append("".join(parts))
    return re.compile("(?:" + "|".join(expressions) + ")" if expressions else r"(?!)")


class TesterLogs(unittest.TestCase):
    def test_numeric_finalisation_budget(self):
        parent=ROOT / "build/host"
        parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="isocollect-filter-",dir=parent) as temp:
            binary=Path(temp) / "filter"
            subprocess.run(["clang","-std=c17","-O1","-g","-Wall","-Wextra","-Werror",*SAN,
                            "-I",str(ROOT / "src/kernel/include"),
                            str(ROOT / "tests/host/isocollect_filter_test.c"),
                            str(ROOT / "apps/hwreport/bundle.c"),str(ROOT / "apps/hwreport/archive.c"),
                            "-o",str(binary)],check=True)
            result=subprocess.run([binary],capture_output=True,text=True,timeout=5)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def test_bundle_filter_and_zip(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-", dir=parent) as temp:
            binary = Path(temp) / "bundle"
            build(temp, ROOT / "tests/host/testerlogs_test.c", binary)
            archive = Path(temp) / "CIUKILOG.ZIP"
            result = subprocess.run([str(binary), str(archive)], capture_output=True, text=True,
                                    env={**os.environ, "TMPDIR": temp})
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for line in ("PASS zip writer", "PASS privacy filter", "PASS bundle"):
                self.assertIn(line, result.stdout)
            with zipfile.ZipFile(archive) as z:
                self.assertIsNone(z.testzip())
                names = z.namelist()
                for name in ("README.TXT", "MANIFEST.TXT", "BOOT/BOOT.LOG", "BOOT/BOOT1.LOG", "BOOT/BOOT2.LOG",
                             "STATE/RECORDS.TXT", "STATE/DRIVERS.TXT", "HARDWARE/CIUKIREP.TXT"):
                    self.assertIn(name, names)
                self.assertEqual(len(names), len(set(names)))
                for info in z.infolist():
                    self.assertIn(info.compress_type, (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED))
                    self.assertEqual(info.flag_bits & 0x0809, 0)   # no encryption, descriptor or UTF-8 names
                    data = z.read(info)
                    for secret in SECRETS:
                        self.assertNotIn(secret, data, f"{secret!r} in {info.filename}")
                manifest = z.read("MANIFEST.TXT").decode("ascii")
                self.assertIn("boot 2 BOOT2.LOG end=failed kept=1", manifest)
                self.assertIn("missing  SYSTEM/BASE.TXT", manifest)

    def test_review_reproductions(self):
        """Round 2: build/codex/review-testerlogs-1.md findings 1-5 and 10-12
        (the same file builds against the round-1 sources, where 30 of its
        35 cases fail)."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-review-", dir=parent) as temp:
            binary = Path(temp) / "review"
            build(temp, ROOT / "tests/host/testerlogs_review_test.c", binary)
            result = subprocess.run([str(binary)], capture_output=True, text=True, env={**os.environ, "TMPDIR": temp})
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("\n0 of ", result.stdout)
            self.assertNotIn("FAIL", result.stdout)

    def test_review3_reproductions(self):
        """Round 3: build/codex/review-testerlogs-2.md P1-1..P1-5 and the bundle
        parts of P2-8..P2-10 (against the round-2 sources 31 of its 37
        round-2-buildable cases fail)."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-review3-", dir=parent) as temp:
            binary = Path(temp) / "review3"
            build(temp, ROOT / "tests/host/testerlogs_review3_test.c", binary)
            result = subprocess.run([str(binary)], capture_output=True, text=True, env={**os.environ, "TMPDIR": temp})
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("\n0 of ", result.stdout)
            self.assertNotIn("FAIL", result.stdout)

    def test_review4_reproductions(self):
        """Round 4: build/codex/review-testerlogs-3.md P1-1..P1-7 and P2-9, and
        the lead's items (own file names, Uninstall command lines)."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-review4-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary)], capture_output=True, text=True, env={**os.environ, "TMPDIR": temp})
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("\n0 of ", result.stdout)
            self.assertNotIn("FAIL", result.stdout)

    def test_round5_names_without_provenance(self):
        """Owner decision: diagnostic names survive, personal data does not."""
        cases = [
            ("Executable: portable_game.exe", ("portable_game.exe",), ()),
            ("Program: Portable Game.exe (PID 7, thread 7)", ("Portable Game.exe", "PID 7"), ()),
            ("Module: private_plugin.dll + 00001234", ("private_plugin.dll + 00001234",), ()),
            ("[win32] exe=Portable & Friends.exe", ("Portable & Friends.exe",), ()),
            ("[win32] exe=game_192.168.7.77.exe", (), ("192.168.7.77",)),
            ("[win32] exe=portable_game.exe dll=private_plugin.dll symbol=PrivateEntry@12", ("exe=portable_game.exe", "dll=private_plugin.dll", "symbol=PrivateEntry@12"), ()),
            ("[win32] symbol=@FastCall@16", ("symbol=@FastCall@16",), ()),
            ("[win32] symbol=PrivateExport", ("symbol=PrivateExport",), ()),
            ("[win32] symbol=?bob@private", (), ("bob", "private")),
            ("[win32] symbol=?Render@Game@@QAEXXZ", ("symbol=?Render@Game@@QAEXXZ",), ()),
            ("[win32] exe=C:\\Users\\alice\\Documents\\portable_game.exe", ("<path>", "portable_game.exe"), ("alice", "Users", "Documents")),
            ("[win32] exe=../../Documents/portable_game.exe", ("<path>", "portable_game.exe"), ("Documents", "..")),
            ("[win32] dll=\\\\private-pc\\family\\private_plugin.dll", ("<path>", "private_plugin.dll"), ("private-pc", "family")),
            ("[launch] name=Portable Game error=-5 path=/Users/alice/Documents/portable_game.exe operation=spawn", ("name=Portable Game", "error=-5"), ("alice", "Documents")),
            ("[files] path=C:\\Users\\alice\\Desktop\\Portable Game.lnk", ("<path>", "Portable Game.lnk"), ("alice", "Desktop")),
            ("[launch] name=alice Diary error=-5", (), ("alice",)),
            ("[win32] exe=alice_diary.exe symbol=AliceSecretExport", (), ("alice", "Alice")),
            ("[win32] dll=private.example.org symbol=alice@private.example.net", (), ("private", "example", "alice")),
            ("[win32] exe=192.168.7.77 dll=00:11:22:33:44:55 symbol=2001:db8::192.0.2.1", (), ("192.168.7.77", "00:11:22:33:44:55", "2001:db8", "192.0.2.1")),
            ("[win32] dll=\\\\private-pc\\family", (), ("private-pc", "family")),
            ("[win32] exe=//private-pc/family", (), ("private-pc", "family")),
            ("[files] path=\\\\private-pc\\family.lnk", (), ("private-pc", "family")),
            ("[win32] exe=C:\\Users\\unknown_account", (), ("unknown_account",)),
            ("[win32] symbol=bob@private", (), ("bob", "private")),
            ("[win32] symbol=?Render@Game@@QAEXXZ dll=bad@example.com", ("?Render@Game@@QAEXXZ",), ("bad", "example")),
            ("[cpu] task=usb-00:11:22:33:44:55", (), ("00:11:22:33:44:55",)),
            ("[win32] title=Portable Game text=secret clipboard=secret", (), ("Portable Game", "secret")),
            ("[console] portable_game.exe says secret", (), ("portable_game.exe", "secret")),
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-round5-", dir=parent) as temp:
            binary = Path(temp) / "filter"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(c[0] for c in cases)+"\n",
                                    capture_output=True, text=True, check=True, env={**os.environ, "TMPDIR": temp})
        outputs = result.stdout.splitlines()
        self.assertEqual(len(outputs), len(cases))
        for (line, kept, removed), out in zip(cases, outputs):
            with self.subTest(line=line):
                for value in kept:
                    self.assertIn(value, out)
                for value in removed:
                    self.assertNotIn(value, out)

    def test_schema_current(self):
        """Round 4: the generated schema matches the sources (a new tag, key
        or message text, or a changed declaration, makes this fail)."""
        result = subprocess.run(["nice", "-n", "19", sys.executable, "-B", str(ROOT / "scripts/gen_log_schema.py"), "--check"],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_gtad3d_wine_text_records_survive_the_filter(self):
        """fx-gtad3d round 2 (review r1 finding 1): a wine-text record is a line of the kernel's WineD3D message
        table and its numbers (diagnostics.c wine_text_lines), so the bundle keeps it whole; a forged message, or
        the round-1 form that carried the received text, keeps no program or user text."""
        lines = [
            "[win32] wine-text pid=28 tid=79 class=warn channel=d3d function=wined3d_adapter_gl_init "
            "message=No_suitable_pixel_formats_found. values=0:0:0",
            "[win32] wine-text pid=28 tid=79 class=err channel=winediag function=wined3d_adapter_gl_init "
            "message=You_are_using_the_backbuffer_for_offscreen_rendering._This_is_unsupported_and_will_be_removed_in_a_"
            "future_version. values=0:0:0",
            "[win32] wine-text pid=28 tid=79 class=err channel=d3d function=wined3d_driver_info_init "
            "message=No_driver_version_info_found_for_device_$_$_driver_model_$. values=8086:3582:5",
            "[win32] wine-text pid=28 tid=79 class=err channel=d3d function=wined3d_adapter_create_output "
            "message=Failed_to_initialise_output*hr_$. values=80004005:0:0",
            "[win32] wine-text pid=28 tid=79 class=err channel=d3d function=wined3d_adapter_gl_init message=unlisted values=0:0:0",
            "[win32] wine-text pid=28 suppressed",
        ]
        forged = [
            "[win32] wine-text pid=28 tid=79 class=err channel=d3d function=wined3d_adapter_gl_init "
            "message=C_Users_Mario_FotoVacanze_mare.jpg values=0:0:0",
            "[win32] wine-text pid=28 tid=79 class=err channel=d3d function=wined3d_adapter_gl_init "
            "text=C_Users_Mario_segreto_lettera",
            "[win32] wine-text pid=28 tid=79 class=Mario channel=Giulia function=wined3d_init message=unlisted values=0:0:0",
        ]
        # (function= falls back to the [win32] tag's symbol class, fx-oopcom's wine record: an identifier-shaped word
        # survives there in any forged line; the kernel prints only wine_text_lines' function names.)
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-gtad3d-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines + forged) + "\n", capture_output=True,
                                    text=True, env={**os.environ, "TMPDIR": temp}, check=True)
        out = result.stdout.split("\n")
        self.assertEqual(out[:len(lines)], lines)
        rest = "\n".join(out[len(lines):]).encode()
        for secret in SECRETS:
            self.assertNotIn(secret, rest)

    def test_gtad3d_query_and_handover_records_survive_the_filter(self):
        """fx-gtad3d round 2 (review r1 finding 3): IDirect3D8/9 answers (the kernel's API names and numbers) and
        the protection trace's hand-over line (the kernel's module names) reach the lead whole."""
        lines = [
            "[win32] d3d-query pid=28 tid=79 version=8 api=GetAdapterModeCount adapter=0 args=0:0:0 result=00000014 "
            "values=0:0:0:0",
            "[win32] d3d-query pid=28 tid=79 version=8 api=EnumAdapterModes adapter=0 args=5:0:0 result=00000000 "
            "values=280:1e0:3c:16",
            "[win32] d3d-query pid=28 tid=79 version=8 api=GetDeviceCaps adapter=0 args=1:0:0 result=8876086a "
            "values=0:0:0:0",
            "[win32] d3d-query pid=28 tid=79 version=9 api=CreateDevice adapter=0 args=1:20:16 result=00000000 "
            "values=280:1e0:1:50",
            "[win32] d3d-query pid=28 suppressed",
            "[win32] trace pid=28 tid=79 event=handover module=ddraw.dll",
            "[win32] trace pid=28 tid=79 event=handover module=ciukigl",
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-gtad3d-q-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True,
                                    text=True, env={**os.environ, "TMPDIR": temp}, check=True)
        self.assertEqual(result.stdout.split("\n")[:len(lines)], lines)

    def test_gtatexconv_pattern_and_device_records_survive_the_filter(self):
        """fx-gtatexconv: where a file's reads landed in an interval (one block read again or a scan) and the
        IDirect3DDevice8 failures (the kernel's API names and numbers) reach the lead whole."""
        lines = [
            "[win32] file-load-pattern pid=50 file=12 seq=7 last=8390656 last_bytes=239616 last_reads=880 prev=0 "
            "prev_bytes=0 prev_reads=0",
            "[win32] file-load-pattern pid=4294967295 file=4294967295 seq=4294967295 last=18446744073709551615 "
            "last_bytes=4294967295 last_reads=4294967295 prev=18446744073709551615 prev_bytes=4294967295 "
            "prev_reads=4294967295",
            "[win32] d3d-query pid=50 tid=79 version=8 api=CreateTexture adapter=0 args=1000100:9:15 result=8007000e "
            "values=0:1:0:0",
            "[win32] d3d-query pid=50 tid=79 version=8 api=LockRect adapter=0 args=2:10:0 result=8876086c "
            "values=15:400040:1:0",
            "[win32] d3d-query pid=50 tid=79 version=8 api=TestCooperativeLevel adapter=0 args=0:0:0 result=88760868 "
            "values=1:0:0:0",
            "[win32] d3d-query pid=50 tid=79 version=8 api=BeginScene adapter=0 args=0:0:0 result=8876086c "
            "values=0:0:0:0",
            "[win32] d3d-query pid=50 tid=79 version=8 api=Present adapter=0 args=0:0:0 result=88760868 "
            "values=1:0:0:0",
            "[win32] d3d-query pid=50 tid=79 version=8 api=Reset adapter=0 args=28001e0:17:2 result=88760868 "
            "values=50:1:1:0",
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-gtatexconv-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True,
                                    text=True, env={**os.environ, "TMPDIR": temp}, check=True)
        self.assertEqual(result.stdout.split("\n")[:len(lines)], lines)

    def test_gtatexconv_round2_create_and_eof_records_survive_the_filter(self):
        """fx-gtatexconv round 2: the files a program created in its own folder (file-create, its limit record) and
        a positioned read at the end of a file (file-fail error=38) reach the lead whole; a path in a user's
        documents is still scrubbed."""
        kept = [
            '[win32] file-create pid=50 tid=79 handle=1c disposition=2 existed=0 creates=1 '
            'path="C:\\Programs\\Rockstar Games\\GTAIII\\MODELS\\TXD.IMG"',
            '[win32] file-create pid=4294967295 tid=4294967295 handle=ffffffff disposition=5 existed=1 '
            'creates=4294967295 path="C:\\PROGRAMS\\GTAIII\\DATA\\CAPS.DAT"',
            "[win32] file-create-limit pid=50 tid=79 paths=16",
            '[win32] file-fail pid=50 tid=81 api=ReadFile action=2 error=38 '
            'path="C:\\Programs\\Rockstar Games\\GTAIII\\MODELS\\GTA3.IMG" handle=4 id=f9dd618c',
        ]
        private = ('[win32] file-create pid=50 tid=79 handle=1c disposition=2 existed=0 creates=1 '
                   'path="C:\\Users\\alice\\Documents\\letter.doc"')
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-gtatexconv-r2-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join([*kept, private]) + "\n",
                                    capture_output=True, text=True, env={**os.environ, "TMPDIR": temp}, check=True)
        out = result.stdout.split("\n")
        self.assertEqual(out[:len(kept)], kept)
        self.assertTrue(out[len(kept)].startswith("[win32] file-create pid=50 tid=79 handle=1c disposition=2 "))
        self.assertNotIn("alice", out[len(kept)])
        self.assertNotIn("letter", out[len(kept)])

    def test_gtad3d_round3_stop_records_survive_the_filter(self):
        """fx-gtad3d round 3 (items 2 and 3): why the watchdog ended a lease, the calls an ended process's threads
        were in, and the Savage stop's waits (the kernel's cause, call, wait and task names and numbers) reach the
        lead whole."""
        lines = [
            "[display] present_lease=revoke-cause pid=50 token=7 cause=first-frame granted_ms=10001",
            "[display] present_lease=revoke-cause pid=50 token=7 cause=holder-exit granted_ms=2",
            "[win32] stop-thread pid=50 tid=164 task=213 state=blocked call=Wait:257:0 call_ms=61234 wait=thread "
            "timeout=4294967295 args=00000001:0000012c:00000000:00000000 holder=none#0",
            "[win32] stop-thread pid=50 tid=172 task=221 state=ready call=Render3D:514:12 call_ms=8203 wait=none "
            "timeout=0 args=00000000:00000000:00000000:00000000 holder=display-watchdo#41",
            "[win32] stop-thread pid=50 omitted=3",
            "[accel] savage stop-cost us=80213 sync_us=12 render3d_us=40 engine_us=80011 release_us=150 leave_vt=none "
            "delays=4 delay_us=80000 wait_us=0 level=15",
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-gtad3d-r3-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True,
                                    text=True, env={**os.environ, "TMPDIR": temp}, check=True)
        self.assertEqual(result.stdout.split("\n")[:len(lines)], lines)

    def test_gtad3d_round4_stop_sites_survive_the_filter(self):
        """fx-gtad3d round 4 (item 3): an ended process's threads outside a call, the module and offset of each
        thread's code and waited address, and a waited critical section's owner reach the lead whole; so does
        kernel32's record of a thread that ended at its DLL thread attach (item 1)."""
        lines = [
            "[win32] warning check=thread-attach-failed module=kernel32.dll pid=46 tid=92",
            "[win32] stop-thread pid=46 tid=90 task=120 state=user call=none",
            "[win32] stop-site pid=46 tid=90 kind=eip module=mciavi32.dll base=70cf0000 offset=1a2b",
            "[win32] stop-site pid=46 tid=83 kind=return module=quartz.dll base=70d00000 offset=4c1",
            "[win32] stop-site pid=46 tid=86 kind=wait module=user32.dll base=70490000 offset=24dee0",
            "[win32] stop-site pid=46 tid=88 kind=wait module=private base=00a30000 offset=10c",
            "[win32] stop-site pid=46 tid=89 kind=wait module=unmapped base=00000000 offset=10",
            "[win32] stop-lock pid=46 tid=88 lock=00a30100 owner_tid=90 state=user recursion=1 verified=1",
            "[win32] stop-lock pid=46 tid=88 lock=00a30100 owner_tid=91 state=exited recursion=2 verified=0",
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-gtad3d-r4-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True,
                                    text=True, env={**os.environ, "TMPDIR": temp}, check=True)
        self.assertEqual(result.stdout.split("\n")[:len(lines)], lines)

    def test_hlfps_hot_list_records_survive_the_filter(self):
        """fx-hlfps: the lease profiler's 10-second hot list (header, a bucket named from a .csym table, a
        decorated C++ name cut to the table's 47 bytes, a module without a table, an address outside every
        module) reaches the lead whole; its sample count is user_samples=, not user= (a personal key)."""
        lines = [
            "[prof-hot] pid=62 tid=109 window_ms=10000 samples=1100 user_samples=1100 thread=1000 replaced=0 shown=5",
            "[prof-hot] pid=62 tid=109 rank=1 samples=500 module=ntdll.dll rva=000372c0 function=w32_ciuki_call+0x0",
            "[prof-hot] pid=62 tid=109 rank=2 samples=300 module=user32.dll rva=00012000 function=u32_root+0x1c",
            "[prof-hot] pid=62 tid=109 rank=3 samples=80 module=opengl32.dll rva=0001a2b0 "
            "function=?as_assignment@ir_instruction@@UAEPAVir_assignm+0x4",
            "[prof-hot] pid=62 tid=109 rank=4 samples=200 module=hl.exe rva=00012340 function=-",
            "[prof-hot] pid=62 tid=109 rank=5 samples=9 module=unmapped rva=00420000 function=-",
            "[prof-hot] pid=62 crt=748f0000 window_ms=1000 hits=79 missed=4",
            "[prof-hot] pid=62 crt=00000000 window_ms=1000 hits=0 missed=0",
            "[win32] cpu-window pid=62 start_ms=1000 end_ms=2000 call=DB.0.0 count=3 us=6 "
            "call=Diagnostic.11.5 count=36 us=410",
            "[win32] cpu-window pid=62 start_ms=1000 end_ms=2000 call=DeviceControl.2147483648.69 count=1 us=25",
            "[prof-hot] pid=62 rank=1 caller=00412345 samples=24 memmove=20 memcpy=2 memcmp=2 module=hl.exe rva=00012345",
            "[win32] texenv pid=62 class=warn stage=0 color=4:2:1 alpha=2:2:1 d3dformat=31545844 "
            "has_alpha=1 key=0 blend=0 test=1 rt_alpha=0 hr=8876081e applied=2100",
            "[win32] texture-created pid=62 ms=1000 d3dformat=00000015 count=16 bytes=22369600",
            "[3d] textures ms=1000 textured=384 untextured=0 lru=9 mru=99 nonalloc=6 parameters=6",
            "[3d] texture-heap heap=0 size=13037568 used=12589056 largest=448512 placeholder=0",
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-hlfps-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True,
                                    text=True, env={**os.environ, "TMPDIR": temp}, check=True)
        self.assertEqual(result.stdout.split("\n")[:len(lines)], lines)

    def test_hlslow_upload_records_survive_the_filter(self):
        lines = [
            "[3d] driver-upload pid=77 upload_waits=19 upload_tail_waits=4 upload_wait_us=3000 texture_upload_bytes=38912 texture_uploads=19",
            "[3d] calls pid=77 calls_query=1 calls_open=1 calls_close=0 calls_control=0 calls_upload=19 calls_read=0 calls_present=1",
            "[3d] calls-more pid=77 calls_present_plane=0 calls_present_window=0 calls_control_ref=38 calls_present_boxes=0 calls_wait_vblank=0 calls_ages=1 calls_buffers=0",
            "[3d] worker pid=77 worker_upload_us=4200 worker_present_us=1000",
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-hlslow-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True,
                                    text=True, env={**os.environ, "TMPDIR": temp}, check=True)
        self.assertEqual(result.stdout.split("\n")[:len(lines)], lines)

    def test_hllight_stage_records_survive_the_filter(self):
        """fx-hllight: the GPU-ordered upload records (per second and at close; Part 2: the fold's
        folded/flushed/dropped and the waits by cause), the client's staging ring in the heaps record, and
        the AGP heap's evictable placeholder apart from used."""
        lines = [
            "[3d] driver-stage pid=77 staged=31 staged_bytes=158720 folded=30 flushed=1 ring_bytes=524288 ring_live=3",
            "[3d] driver-stage-wait pid=77 stage_full=0 stage_skip=1 stage_unaligned=0",
            "[3d] mesa stage state=close ring_bytes=524288 staged=9120 staged_bytes=46694400 full=2 skip=3 unaligned=0",
            "[3d] mesa stage-fold state=close folded=9101 flushed=19 dropped=0 retired=9117",
            "[3d] mesa heaps width=1024 height=768 color=16 depth=16 card_bytes=7340032 agp_bytes=16777216 "
            "agp_texture=e0000000 agp=on agp_switch=1 present_overlap=1 stage_bytes=524288",
            "[3d] texture-heap heap=1 size=16777216 used=0 largest=0 placeholder=16777216",
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-hllight-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True,
                                    text=True, env={**os.environ, "TMPDIR": temp}, check=True)
        self.assertEqual(result.stdout.split("\n")[:len(lines)], lines)

    def test_setupshow_first_frame_records_survive_the_filter(self):
        lines = [
            "[setup] first-frame elapsed_ms=1234 result=0",
            "[console] [setup] first-frame elapsed_ms=1234 result=-16",
            "[display] legacy-first-present pid=2 target=home row=0 generation=1 result=0",
            "[display] legacy-first-present pid=3 target=home row=0 generation=2 result=-16",
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-setupshow-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True, text=True,
                                    env={**os.environ, "TMPDIR": temp}, check=True)
        self.assertEqual(result.stdout.split("\n")[:len(lines)], lines)

    def test_isofix2_query_and_component_records_survive_the_filter(self):
        lines = [
            "[firstboot] games game_id=1 errno=16",
            "[console] [firstboot] games game_id=2 errno=5",
            "[setup] components unavailable=0x40 selected=0x1f",
            "[console] [setup] components unavailable=0x10 selected=0x4f",
            "[firstboot] games result_code=-5 detail=Bundled game 1 query failed (error 5).",
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-isofix2-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True, text=True,
                                    env={**os.environ, "TMPDIR": temp}, check=True)
        output = result.stdout.split("\n")[:len(lines)]
        self.assertEqual(output[:-1], lines[:-1])
        self.assertTrue(output[-1].startswith("[firstboot] games result_code=-5 detail="), output[-1])

    def test_setup_transaction_errors_survive_the_filter(self):
        lines = [
            "[console] [setup] error class=2 errno=0 phase=0 attempt=0 lba=0 count=0 retryable=0 path=System",
            "[console] [setup] error class=2 errno=22 phase=0 attempt=0 lba=0 count=0 retryable=0 path=BOOT.CFG%20template",
            "[console] [setup] error class=1 errno=5 phase=3 attempt=5 lba=0 count=0 retryable=1 path=System/VMM.ELF",
            "[console] [setup] error class=10 errno=0 phase=3 attempt=0 lba=0 count=0 retryable=0 path=-",
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-setup-errors-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True, text=True,
                                    env={**os.environ, "TMPDIR": temp}, check=True)
        # Collection retains the diagnostic fields and applies the existing
        # path privacy policy; the original path remains in raw serial.log.
        expected = [line.rsplit(' path=', 1)[0] + ' path=' + path
                    for line, path in zip(lines, ('<name>', '<name>', '<path>', '-'))]
        self.assertEqual(result.stdout.split("\n")[:len(lines)], expected)

    def test_isosata_unassigned_ports_survive_the_filter(self):
        lines = [
            "[ata] pci=15ad:07e0 bus=0 device=16 function=0 port=29 present=1 reason=channel_capacity limit=8",
            "[ata] pci=15ad:07e0 bus=0 device=16 function=0 port=28 present=0 reason=channel_capacity limit=8",
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-isosata-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True, text=True,
                                    env={**os.environ, "TMPDIR": temp}, check=True)
        self.assertEqual(result.stdout.split("\n")[:len(lines)], lines)

    # fx-irqchain round 3: the records the shared-IRQ-chain work writes. The
    # schema is an allow-list, so a record of a format it does not declare
    # is stripped from the testers' bundles (the trial's analysers would
    # then read no line-disabled record at all).
    IRQCHAIN_RECORDS = (
        "[irq] quarantined irq=11 owner=usb-1694 unclaimed=99998 window=100000 mode=poll",
        "[irq] quarantined irq=11 owner=net-1690 unclaimed=100000 window=100000 mode=poll",
        "[irq] quarantined irq=11 owner=ac97 unclaimed=2 window=2 mode=masked",
        "[irq] member_detached irq=11 owner=ac97",
        "[cpu] deferred max_turn_us=812 max_service_us=420 coalesced=3 latch_folds=17 turn_violations=0 service_violations=0",
        "CIUKI_TEST v=1 run=00000000 seq=000412 probe=registry event=DATA case=stuck_irq owner=fixture-b window=100000 threshold=99900 restarts=3 passes=100000 "
        "unclaimed=100000 counted=99998 disabled=1 quarantined=0 masked=1 eois=100000 ok=1",
        "CIUKI_TEST v=1 run=00000000 seq=000413 probe=registry event=DATA case=stuck_irq_poll owner=fixture-b gap_ms=100 poll_ms=100 lease_active=1 reported=1 "
        "polls=3 claimed=1 callbacks_if0=3 callbacks_b=100004 rearmed=3 reenabled=1 ok=1",
    )

    def test_irqchain_records_survive_the_filter(self):
        lines = list(self.IRQCHAIN_RECORDS)
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-irq-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True, text=True,
                                    env={**os.environ, "TMPDIR": temp}, check=True)
        self.assertEqual(result.stdout.split("\n")[:len(lines)], lines)

    def test_safedisc_round10_records_survive_the_filter(self):
        """Numeric clock samples survive collection's existing text redaction."""
        lines = [
            "[win32] protect pid=29 tid=103 site=secdrv-ioctl detail=code-ef002407:cmd-3e:in-514:out-c18:error-0:written-1:answer-5278d11b tick_ms=2000 shared_ms=1999 tsc=1234567890",
            "[win32] protect pid=29 tid=103 site=exception detail=vector-14:error-6:code-c0000005:eip-00401000:address-00a1b2c4 tick_ms=2001 shared_ms=2000 tsc=1235567890",
            "[win32] protect pid=29 category=access suppressed",
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-safedisc-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True, text=True,
                                    env={**os.environ, "TMPDIR": temp}, check=True)
        filtered = result.stdout.split("\n")[:len(lines)]
        for before, after in zip(lines[:2], filtered[:2]):
            self.assertTrue(after.startswith("[win32] protect pid=29 tid=103 "), after)
            self.assertTrue(after.endswith(before[before.index(" tick_ms="):]), after)
            self.assertIn("detail=<text>", after)
        self.assertEqual(filtered[2], lines[2])

    def test_safedisc_round12_trace_survives_the_filter(self):
        """The bounded trace's metadata and numeric tuples reach the lead."""
        lines=[
            "[win32] trace pid=34 tid=120 seq=12 event=leave id=8 module=kernel32.dll function=QueryPerformanceCounter args=1:00409000:00000000:00000000:00000000 ecx=00000000 edx=00000000 result=00000000:00000001 error=2 caller=00401000 target=70012345 known=1 entry_only=0 tick_ms=2000 delta_ms=1 kuser=1999 delta_kuser=0 kuser_valid=1 clock=2 valid=1 prior=1 value=9876543210 delta=17",
            "[win32] trace pid=34 tid=120 seq=13 event=handler code=80000004 address=00401234 module=engine.tmp offset=00001234 eip=00401236 handler=00404000 result=00000000 changed=10001 regs=00000001:00000000:00000000:00000000:00000000:00000000:00000000:00409000:00000302 debug=00000000:00000000:00000000:00000000:00000000:00000400 context=0001003f tick_ms=2001 delta_ms=1 kuser=2000 delta_kuser=1 kuser_valid=1",
            "[win32] trace pid=34 tid=120 seq=14 event=gap reason=2 tick_ms=2002 delta_ms=1 kuser=2001 delta_kuser=1 kuser_valid=1",
            "[win32] trace pid=34 event=limit records=4096",
            "[win32] trace pid=34 event=ring records=4094 overwritten=7312 hot=1 reason=end",
            "[win32] trace pid=34 event=count module=ntdll.dll function=memcpy calls=5000",
            "[win32] trace pid=34 event=unavailable reason=memory",
        ]
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='testerlogs-trace-',dir=parent) as temp:
            binary=Path(temp)/'review4';build(temp,ROOT/'tests/host/testerlogs_review4_test.c',binary)
            result=subprocess.run([str(binary),'--filter'],input='\n'.join(lines)+'\n',capture_output=True,text=True,
                env={**os.environ,'TMPDIR':temp},check=True)
        filtered=result.stdout.split('\n')[:len(lines)]
        # Existing collector policy redacts non-module extensions such as
        # .tmp; the private raw trace still holds the actual module name.
        expected=[lines[0],lines[1].replace('module=engine.tmp','module=<program>.tmp'),*lines[2:]]
        self.assertEqual(filtered,expected)

    def test_safedisc_round18_checkpoints_survive_the_filter(self):
        lines=[f"[win32] trace pid=28 event=ring records=511 overwritten=5000 hot=0 reason={reason}"
               for reason in ('child','unload','nonzero-exit')]
        lines.extend([
            '[win32] nt-cdrom-ioctl pid=28 code=00024000 in=0 out=804 result=0 tick_ms=2000',
            '[win32] nt-cdrom-ioctl-unsupported pid=24 code=12345678',
            '[win32] trace pid=24 event=operation device=cdrom code=0002402c command=ffffffff in=2 out=24 result=0 tick_ms=2000',
            '[win32] trace pid=24 event=operation device=secdrv code=ef002407 command=0000003f in=1300 out=3096 result=0 tick_ms=2001',
        ])
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='testerlogs-trace18-',dir=parent) as temp:
            binary=Path(temp)/'review4';build(temp,ROOT/'tests/host/testerlogs_review4_test.c',binary)
            result=subprocess.run([str(binary),'--filter'],input='\n'.join(lines)+'\n',capture_output=True,text=True,
                env={**os.environ,'TMPDIR':temp},check=True)
        self.assertEqual(result.stdout.split('\n')[:len(lines)],lines)

    def test_safedisc_round27_history_survives_the_filter(self):
        lines=[
            '[win32] trace pid=28 tid=70 event=loader-window lookup_seq=36658 failure_seq=36659 samples=1 missed=0 dropped=0',
            '[win32] trace pid=28 tid=70 event=loader-read lookup_seq=36658 structure=NTDLL_ENTRY offset=00000044',
            '[win32] trace pid=28 tid=70 event=loader-window lookup_seq=36660 failure_seq=36663 samples=1 missed=0 dropped=0 excluded=1',
            '[win32] trace pid=28 tid=70 event=loader-read lookup_seq=36660 structure=NTDLL_NAME offset=00000002 index=17',
            '[win32] trace pid=28 tid=70 event=loader-batch lookup_seq=36660 count=2 reads=000d0011:00000002:000a0003:00000001:00000000:00000000:00000000:00000000:00000000:00000000:00000000:00000000:00000000:00000000:00000000:00000000',
            '[win32] trace pid=28 tid=70 seq=36656 event=proc-address api=LdrGetProcedureAddress module=ntdll.dll function=NtQueryInformationProcess handle=70000000 address=70010000 status=00000000 error=123 ordinal=0 name_flags=0 caller=10010000 tick_ms=133333',
            '[win32] trace pid=28 tid=70 seq=36657 event=proc-address api=LdrGetProcedureAddress module=ntdll.dll function=#4096 handle=70000000 address=00000000 status=c0000139 error=123 ordinal=4096 name_flags=1 caller=10010000 tick_ms=133333',
            '[win32] nt-cdrom-ioctl pid=28 code=00024000 in=0 out=804 result=0 tick_ms=133329 raw_tick=133350',
            '[win32] trace pid=28 event=operation device=secdrv code=ef002407 command=00000043 in=1300 out=3096 result=0 tick_ms=133329 tid=70 handle=00000000 bytes=0 ms=0 written=1 driver_value=00000000 raw_tick=133350',
            '[win32] trace pid=28 event=optical-file tid=73 api=ReadFile handle=00000120 drive=3 file_id=77 offset=0 requested=65536 bytes=65536 result=0 ms=2787 tick_ms=133329 raw_tick=133350',
            '[win32] trace pid=28 tid=70 seq=36658 event=enter id=57 module=kernel32.dll function=HeapAlloc args=7:00400200:00000000:6f8756d0:00000000 error=71 caller=10001040 target=70001234 known=1 entry_only=1 tick_ms=133333 regs=00000001:00000002:00000003:00000004:00000005:00000006:0012ef00:0012eee0:00000246 live_seq=0 depth=2 returns=10001060:10001080:00000000:00000000 code_start=10001000 code_bytes=64 code_hex=90909090:90909090:90909090:90909090:90909090:90909090:90909090:90909090:90909090:90909090:90909090:90909090:9090908b:4ef8516a:0052ff15:10200010',
            '[win32] trace pid=28 tid=70 seq=36659 event=leave id=0 module=kernel32.dll function=HeapAlloc args=7:00400200:00000000:00400600:00000000 result=00000000:00000000 error=8 caller=10040432 known=1 entry_only=0 tick_ms=133333 peb=00400300 history_wrapped=0 alloc_seq=2 alloc_ptr=00400600 alloc_bytes=00000f70 released_seq=5',
            '[win32] trace pid=28 tid=70 seq=36660 event=enter id=0 module=kernel32.dll function=HeapFree args=7:00400200:00000000:00400600:00000000 result=00000000:00000000 error=8 caller=10040335 known=1 entry_only=1 tick_ms=133334 peb=00400300 history_wrapped=0 alloc_seq=0 alloc_ptr=00000000 alloc_bytes=00000000 released_seq=0',
            '[win32] trace pid=28 tid=70 seq=36658 event=module-handle api=GetModuleHandleA module=provider.dll name_ptr=00001234 handle=70000000 status=00000000 error=0 name_flags=0 header_state=5 lfanew=00000080 image_base=70000000 image_size=00004000 headers=00000200 sections=2 export_rva=00002200 export_size=00000100 section_align=00001000 entry_rva=00001000 directories=16 tick_ms=133333',
            '[win32] trace pid=28 tid=70 seq=36657 event=module-handle api=LdrGetDllHandle module=missing.dll name_ptr=00005678 handle=00000000 status=c0000135 error=123 name_flags=0 header_state=0 lfanew=00000000 image_base=00000000 image_size=00000000 headers=00000000 sections=0 export_rva=00000000 export_size=00000000 section_align=00000000 entry_rva=00000000 directories=0 tick_ms=133333',
            '[optical] file-read session=0 file_id=37021 offset=4294964736 requested=1024 bytes=1024 first_lba=4697150 last_lba=4800000 steps=2 result=0 start_tick=1500 end_tick=1800 elapsed_ticks=300',
            '[optical] file-read session=0 file_id=31 offset=0 requested=4 bytes=4 first_lba=41 last_lba=41 steps=1 result=0 start_tick=1500 end_tick=1800 elapsed_ticks=300 window=1 block_ticks=300 copy_ticks=0 lookups=12 lookup_ticks=5 view_builds=1',
            '[optical] file-read session=0 file_id=37022 offset=0 requested=1 bytes=0 first_lba=18446744073709551615 last_lba=18446744073709551615 steps=0 result=-2 start_tick=1800 end_tick=1800 elapsed_ticks=0',
            '[optical] trace-summary family=file-read dropped=92 total_dropped=193 window_tick=1000',
            '[optical] trace-summary family=read-result dropped=92 total_dropped=193 window_tick=1000',
            '[win32] trace pid=28 event=ring records=16 overwritten=5 hot=0 reason=end module_records=16 module_dropped=92 cd_dropped=4 secdrv_dropped=3 file_dropped=5',
            '[win32] trace pid=28 event=ring records=16 overwritten=5 hot=0 reason=end module_records=0 module_dropped=2 heap_records=16 heap_dropped=6 cd_dropped=4 secdrv_dropped=3 file_dropped=5',
            '[optical] trace-summary family=file-read dropped=100 total_dropped=192 window_tick=4294967280',
            '[optical] trace-summary family=read-result dropped=100 total_dropped=192 window_tick=4294967280',
            '[win32] trace pid=28 event=operation device=cdrom code=0004100c command=ffffffff in=0 out=4096 result=1 tick_ms=2000 tid=73 handle=50000008 bytes=0 ms=7 written=0 driver_value=00000000',
            '[win32] trace pid=28 event=operation device=secdrv code=ef002407 command=00000043 in=1300 out=3096 result=0 tick_ms=2001 tid=73 handle=00000000 bytes=0 ms=0 written=1 driver_value=12345678',
            '[win32] trace pid=28 event=optical-file tid=73 api=ReadFile handle=00000120 drive=3 file_id=77 offset=4294967335 requested=65536 bytes=65536 result=0 ms=2787 tick_ms=2002',
            '[win32] trace pid=28 event=optical-file tid=73 api=SetFilePointer handle=50000008 drive=26 file_id=0 offset=4294967296 requested=0 bytes=0 result=0 ms=0 tick_ms=2003',
            '[win32] file-load-position pid=28 file=0 seq=0 seek_bytes=0 high=66614 drive=3 file_id=77',
            '[optical] read-result channel=1 unit=0 opcode=28 address=12345 bytes=65536 done=65536 ms=2787 commands=1 deadline_ms=30000 result=0 key=00 asc=00 ascq=00 sense_valid=0',
            '[optical] read-result channel=1 unit=0 opcode=28 address=41 bytes=2048 done=2048 ms=300 commands=1 deadline_ms=30000 result=0 key=00 asc=00 ascq=00 sense_valid=0 start_tick=1500 end_tick=1800 channel_ms=0 poll_busy=0 polls=10 deferred=1 forced=1 dma=1 irqs=1 irq_ms=300',
            '[optical] read-result channel=1 unit=0 opcode=a8 address=7 bytes=2048 done=0 ms=30000 commands=1 deadline_ms=30000 result=-5 key=00 asc=00 ascq=00 sense_valid=0',
            '[win32] trace pid=28 event=operation device=cdrom code=0002403e command=ffffffff in=16 out=4704 result=0 tick_ms=2000 tid=73 handle=50000008 bytes=4704 ms=7 offset=34816 sectors=2 requested=0 transferred=0 scsi_status=ffffffff sense_bytes=0 key=00 asc=00 ascq=00',
            '[win32] trace pid=28 event=operation device=cdrom code=0004d004 command=00000028 in=4780 out=4780 result=0 tick_ms=2000 tid=73 handle=50000008 bytes=62 ms=0 offset=18446744073709551615 sectors=0 requested=2048 transferred=0 scsi_status=00000002 sense_bytes=18 key=03 asc=11 ascq=05',
        ]
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='testerlogs-trace27-',dir=parent) as temp:
            binary=Path(temp)/'review4';build(temp,ROOT/'tests/host/testerlogs_review4_test.c',binary)
            result=subprocess.run([str(binary),'--filter'],input='\n'.join(lines)+'\n',capture_output=True,text=True,
                env={**os.environ,'TMPDIR':temp},check=True)
        self.assertEqual(result.stdout.split('\n')[:len(lines)],lines)

    def test_irqchain_record_formats_are_the_sources(self):
        """The records above are the ones the kernel writes: the format
        strings of registry.c and cpustat.c, with %u/%s filled in."""
        registry = (ROOT / "src/kernel/core/registry.c").read_text()
        self.assertEqual(registry.count('klog("[irq] quarantined irq=%u owner=%s unclaimed=%u window=%u mode=%s"'), 2)
        self.assertIn('poll ? "poll" : "masked"', registry)
        self.assertIn('klog("[irq] member_detached irq=%u owner=%s"', registry)
        cpustat = (ROOT / "src/kernel/core/cpustat.c").read_text()
        self.assertIn("[cpu] deferred max_turn_us=%llu max_service_us=%llu coalesced=%llu latch_folds=%llu "
                      "turn_violations=%llu service_violations=%llu", cpustat)

    def test_biosfast_records_survive_the_filter(self):
        """The lead must receive each firmware call's split and screen state."""
        lines = [
            "[savage-ddx] step=bios-call mode=273 fn=4f02 bx=8111 cx=0000 dx=0000 si=0000 di=0000 es=0000 ax=004f error=0 ms=140",
            "[savage-ddx] step=bios-time mode=273 fn=4f02 bx=8111 wall_us=143 queue_us=0 run_us=143 guest_us=128 monitor_us=10 off_us=5 native=1",
            "[savage-ddx] step=bios-screen mode=273 fn=4f02 bx=8111 sr01=00->00 sr31=10->10 sr54=1f1f1f7f->1f1f1f7f sr58=00600076->00600076",
            "[savage-ddx] step=bios-exits mode=273 fn=4f02 bx=8111 exits=5 irqs=0 io_traps=2 vga_traps=0 timer_io=2",
            "[savage-ddx] step=bios-waits mode=273 fn=4f02 bx=8111 ints=1 hlt=0 resched=1",
            "[savage-ddx] step=bios-int mode=273 fn=4f02 bx=8111 vector=15 ax=8600 cx=0001 dx=2345",
            "[savage-ddx] step=blank mode=273 where=begin bytes=3145728 wanted=3145728 error=0 ms=2",
            "[savage-ddx] step=leave_vt mode=273 error=0 state=5 waited_us=40100 points=41 ms=80 delay_us=40100 poll_us=30000",
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-biosfast-", dir=parent) as temp:
            binary = Path(temp) / "filter"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True, text=True,
                                    env={**os.environ, "TMPDIR": temp}, check=True)
        self.assertEqual(result.stdout.split("\n")[:len(lines)], lines)

    def test_schema_classes_match(self):
        """The value classes of scrub.c (enum ls_class) are the generator's, in order."""
        scrub = (ROOT / "apps/hwreport/scrub.c").read_text()
        body = re.search(r"enum ls_class \{(.*?)\};", scrub, re.S).group(1)
        names = [n.strip() for n in body.replace("\n", " ").split(",") if n.strip()]
        self.assertEqual(names[-1], f"LS_ENUM={GEN.ENUM_BASE}")
        self.assertEqual([n.lower().removeprefix("ls_") for n in names[:-1]], list(GEN.CLASSES))

    def test_kernel_tasks_cover_the_sources(self):
        """Every kernel task name literal is in scrub.c's kernel_tasks table
        (a task= value names the kernel's own task, not a user's program)."""
        scrub = (ROOT / "apps/hwreport/scrub.c").read_text()
        tasks = set(re.findall(r'"([a-z0-9_.-]+)"', re.search(r"kernel_tasks\[\]=\{(.*?)0\};", scrub, re.S).group(1)))
        literal_tasks = set()
        for tree in ("src/kernel", "apps", "sdk"):
            for path in (ROOT / tree).rglob("*"):
                if path.suffix not in (".c", ".h", ".inc") or not path.is_file():
                    continue
                text = path.read_text(errors="replace")
                literal_tasks.update(re.findall(r'(?:task_create_kernel|task_create_user|sys_thread_new)\(\s*"([^"]+)"', text))
        self.assertEqual(sorted(literal_tasks - tasks), [], "kernel task names missing from scrub.c kernel_tasks")

    # The fuzz: values of the wrong class for every key of every schema; none
    # of their personal parts may survive. A hardware string is the one class
    # that keeps a plain name (round 2 finding 5: a known name never replaces
    # a vendor or product field), so the bare-word values are exempt there.
    FUZZ = [("alice", ("alice",), True), ("zqxsecretzq", ("zqxsecret",), True), ('"alice says hi"', ("alice", "says"), True),
            ("alice@example.com", ("alice", "example"), False), ("192.168.7.77", ("192.168.7.77",), False),
            ("00:11:22:33:44:55", ("00:11:22:33:44:55",), False), ("C:\\Users\\alice\\Documents\\diary.doc", ("alice", "diary"), False),
            ("http://alice.example.org/x", ("alice", "example"), False), ("10.1.2.3:8080", ("10.1.2.3",), False),
            ("/CiukiOS/Users/alice/Desktop/x.exe", ("alice",), False), ("\\\\alice-pc\\share\\x", ("alice",), False)]

    def test_numeric_pattern_fuzz_exceptions(self):
        schema, _ = GEN.build()
        bios = numeric_pattern_matcher(schema.tags["3d"]["keys"]["bios"])
        for value in ("192.168.7.77", "01.ab.00.FF"):
            self.assertIsNotNone(bios.fullmatch(value), value)
        for value in ("192x168x7x77", "192.168.7.77@example.com", "192.168.7", "alice", "192.168.7.77\n"):
            self.assertIsNone(bios.fullmatch(value), value)
        # A numeric class elsewhere in a pattern must not exempt a text slot,
        # nor can the firmware shape exempt that value under an unrelated key.
        for cls in GEN.CLASSES:
            if cls in ("hex", "dec", "literal"):
                continue
            with self.subTest(cls=cls):
                matcher = numeric_pattern_matcher([(("S", "hex", False), ("L", "."), ("S", cls, False))])
                self.assertIsNone(matcher.fullmatch("192.168.7.77"))
        dec = numeric_pattern_matcher([(("S", "dec", False),)])
        self.assertIsNone(dec.fullmatch("192.168.7.77"))
        self.assertIsNotNone(dec.fullmatch("-17"))
        literal = numeric_pattern_matcher([(("L", "1.2+3"),)])
        self.assertIsNotNone(literal.fullmatch("1.2+3"))
        self.assertIsNone(literal.fullmatch("1x223"))

    def test_schema_fuzz(self):
        """Round 4: a generated fuzz of each schema: for every tag and key, a
        record with a value of the wrong class (an account name, a word no
        source writes, an e-mail, IPv4, MAC, user paths, a URL, UNC); also as
        prose and as an unknown key. Values of the wrong class never survive."""
        schema, _ = GEN.build()
        lines, checks = [], []
        for tag, entry in sorted(schema.tags.items()):
            if tag == "console":
                continue   # [console] text that is no kernel record is program output (checked below)
            prefix = "" if tag == "" else (tag + " " if tag in GEN.PREFIX_TAGS else f"[{tag}] ")
            for key, patterns in sorted(entry["keys"].items()):
                if "#" in key or not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_.-]*", key):
                    continue
                classes = {part[1] for p in patterns for part in p if part[0] == "S"}
                hardware = "hardware" in classes
                numeric_matcher = numeric_pattern_matcher(patterns)
                for value, secrets, plain in self.FUZZ:
                    if plain and hardware:
                        continue
                    # A dotted VBIOS version can resemble an IPv4 address;
                    # exempt it only for a key that declares its full shape.
                    if numeric_matcher.fullmatch(value):
                        continue
                    lines.append(f"{prefix}{key}={value}")
                    # Round 5: an unknown word is a valid diagnostic name,
                    # not evidence of personal data or of missing provenance.
                    checks.append(() if value == "zqxsecretzq" and classes & {"module", "symbol"} else secrets)
            for value, secrets, _ in self.FUZZ:
                lines.append(f"{prefix}{value} done")
                checks.append(secrets)
                lines.append(f"{prefix}zqxkey={value}")
                checks.append(secrets + ("zqxkey",))
        for value, secrets, _ in self.FUZZ:
            for wrapper in ("[console] ", "[user 7] ", "[blackbox] [console] "):
                lines.append(f"{wrapper}{value} sunflower")
                checks.append(secrets + ("sunflower",))
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-fuzz-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True, text=True,
                                    env={**os.environ, "TMPDIR": temp}, check=True)
        outputs = result.stdout.split("\n")
        self.assertGreaterEqual(len(outputs), len(lines))
        leaks = [f"{line!r} -> {out!r}" for line, out, secrets in zip(lines, outputs, checks)
                 if any(secret in out for secret in secrets)]
        self.assertGreater(len(lines), 20000)
        self.assertEqual(leaks[:20], [], f"{len(leaks)} of {len(lines)} fuzz lines kept a value of the wrong class")

    def test_manifest_schema_filter(self):
        """Every JSON field uses its declared class; unknown keys and free
        text are replaced, while hardware identity survives the filter."""
        def record(context, key, value):
            obj = {key: value}
            if context in ("devices", "failures"):
                obj = {"id": 3, **({"bus": "pci"} if context == "devices" else {}), **obj}
            elif context == "drivers":
                obj = {"name": "ddraw.dll", **obj}
            elif context:
                for part in reversed(context.split(".")):
                    obj = {part: obj}
            else:
                obj = {"schema": "ciukios-hwmanifest/1", **obj}
            text = json.dumps(obj, separators=(",", ":"))
            return text if not context or context in ("devices", "drivers", "failures") else text[1:-1]

        lines, checks = [], []
        for context, keys in GEN.MANIFEST_SCHEMA.items():
            for key, cls in keys.items():
                for value, secrets, plain in self.FUZZ:
                    # str() emits printable strings with quotes/backslashes
                    # replaced by '?'; use exactly the formatter's grammar.
                    value = value.replace('"', '?').replace(chr(92), '?')
                    if cls == "hardware" and (plain or '?' in value):
                        continue
                    lines.append(record(context, key, value))
                    checks.append(() if value == "zqxsecretzq" and cls in ("module", "symbol") else secrets)
            lines.append(record(context, "zqxkey", "sunflower"))
            checks.append(("zqxkey", "sunflower"))
        keep = [
            ('"smbios":{"vendor":"IBM","product":"ThinkPad T23"}', ('"vendor":"IBM"', 'ThinkPad T23')),
            ('{"id":3,"bus":"pci","location":"00:01.0","vendor":"5333","device":"8c2e","subsystem_vendor":"1014","subsystem_device":"01fc","revision":"05","name":"IBM","binding":"ready"}',
             ('"vendor":"5333"', '"device":"8c2e"', '"subsystem_vendor":"1014"', '"subsystem_device":"01fc"', '"revision":"05"', '"name":"IBM"', '"binding":"<text>"')),
            ('{"id":4,"bus":"usb","vendor":"0x12","device":"abcd1","revision":"(nil)"}', ('"vendor":"<value>"', '"device":"<value>"', '"revision":"<value>"')),
            ('{"id":4,"bus":"usb","vendor":"046d","device":"c52b"}', ('"bus":"usb"', '"vendor":"046d"', '"device":"c52b"')),
            ('"display":{"mode":[1024,768,32],"monitor":{"hz":[50,75],"native":[1024,768]}}', ('[1024,768,32]', '[50,75]')),
            ('{"id":3,"kind":"device","state":"quarantined","reason":"ready"}', ('"reason":"<text>"',)),
        ]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-json-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines + [line for line, _ in keep]) + "\n",
                                    capture_output=True, text=True, check=True, env={**os.environ, "TMPDIR": temp})
        outputs = result.stdout.splitlines()
        self.assertEqual(len(outputs), len(lines) + len(keep))
        for line, output, secrets in zip(lines, outputs, checks):
            for secret in secrets:
                self.assertNotIn(secret, output, f"{line!r} -> {output!r}")
        for (_, expected), output in zip(keep, outputs[len(lines):]):
            for value in expected:
                self.assertIn(value, output)
        for output in outputs:
            # Top-level member fragments become complete JSON objects here.
            json.loads("{" + output + "}" if output.startswith('"') else output)

    def test_collect_adapter(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-native-", dir=parent) as temp:
            includes = Path(temp) / "include"
            shutil.copytree(ROOT / "sdk/sysroot-overlay/include/ciuki", includes / "ciuki")
            binary = Path(temp) / "native"
            build(temp, ROOT / "tests/host/testerlogs_native_test.c", binary, ("-I", str(includes), str(ROOT / "apps/hwreport/hwmanifest.c"),
                  str(ROOT / "apps/hwreport/report.c")))
            root = Path(temp) / "root"
            root.mkdir()
            # Includes 24 publication-cancellation cases over the real builder.
            result = subprocess.run([str(binary), str(root)], capture_output=True, text=True,
                                    env={**os.environ, "TMPDIR": temp}, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS collect adapter", result.stdout)
            self.assertIn("PASS collect adapter round 2", result.stdout)
            self.assertIn("PASS collect adapter round 3", result.stdout)
            self.assertIn("PASS collect adapter round 4", result.stdout)
            self.assertIn("PASS isocollect round 3", result.stdout)
            archive = root / "mnt/f/CIUKILOG.ZIP"
            with zipfile.ZipFile(archive) as z:
                self.assertIsNone(z.testzip())
                data = z.read("HARDWARE/HWMANIFEST.JSON")
                manifest = json.loads(data)
                self.assertEqual(manifest["smbios"]["vendor"], "IBM")
                pci, usb = manifest["devices"]
                self.assertEqual([pci[k] for k in ("vendor", "device", "subsystem_vendor", "subsystem_device", "revision")],
                                 ["5333", "8c2e", "1014", "01fc", "05"])
                self.assertEqual(pci["name"], "IBM")
                self.assertEqual((usb["bus"], usb["vendor"], usb["device"]), ("usb", "046d", "c52b"))
                for secret in (b"Rossi", b"10.0.0.7", b"STUDIO-ROSSI"):
                    self.assertNotIn(secret, data)
            ledger = Path(temp) / "ledger.json"
            shutil.copy(ROOT / "config/hardware-support.json", ledger)
            subprocess.run(["python3", "-B", str(ROOT / "scripts/hwledger.py"), "--ledger", str(ledger),
                            "ingest", str(archive), "--report-id", "collector-fixture"], check=True, capture_output=True)
            evidence = json.loads(ledger.read_text())["evidence"]
            self.assertTrue(any(e["family"] == "display.s3.savage" and e["observed"]["revision"] == "05"
                                for e in evidence))


if __name__ == "__main__":
    unittest.main()
