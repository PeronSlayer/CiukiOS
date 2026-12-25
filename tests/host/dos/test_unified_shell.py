"""fx-batchpause: the CiukiDOS shell fork's inputs (FreeCOM 0.85a, patch 0003):
pins, strict patch application, what the patch changes and nothing else, the
licence ledger, the corresponding-source bundle and the installer's refusal of
an unqualified shell. Fast: no compiler, emulator or image. The build and the
CPU replay are tests/host/dos/run_unified_file.sh (H57) and run_batchpause.sh.
SPDX-License-Identifier: GPL-2.0-only
"""
import importlib.util
import json
from pathlib import Path
import re
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location("unified_shell", ROOT / "scripts/unified_shell.py")
shell = importlib.util.module_from_spec(spec)
spec.loader.exec_module(shell)
u, fork = shell.u, shell.fork


class ShellForkInputs(unittest.TestCase):
    def test_manifest_pins_the_patch_and_its_postimages(self):
        data, raw, patch = shell.manifest()
        self.assertEqual(data["patch"]["sha256"], u.sha(patch))
        self.assertEqual(data["base"], "freecom-0.85a-sources.zip " + u.SOURCE_PINS["shell"][2])
        self.assertEqual(set(data["changed"]), {"include/batch.h", "shell/batch.c", "shell/command.c", "shell/ver.c",
                                                "lib/prprompt.c", "lib/lfnfuncs.c", "cmd/dir.c", "lib/filecomp.c",
                                                "lib/exec.c"})
        self.assertEqual(json.loads(raw)["identity"], shell.IDENTITY)

    def test_patch_applies_exactly_and_changes_nothing_else(self):
        base, patched = u.sources("shell"), shell.shell_sources()
        self.assertEqual(set(base), set(patched))
        changed = {name for name in base if base[name] != patched[name]}
        self.assertEqual(changed, set(shell.manifest()[0]["changed"]))
        # A different byte anywhere in a target refuses the patch.
        _, _, patch = shell.manifest()
        damaged = dict(base, **{"shell/batch.c": base["shell/batch.c"].replace(b"exit_batch (..)", b"exit_batch (...)")})
        with self.assertRaises(ValueError):
            fork.apply_patch(damaged, patch, shell.manifest()[0]["changed"], "patch 0003")
        with mock.patch.object(shell, "IDENTITY", "0.85a - other"):
            with self.assertRaises(ValueError):
                shell.manifest()

    def test_the_shell_announces_prompt_and_batch_files(self):
        """The three call sites and the call itself, as the monitor reads it
        (src/kernel/vm/dosvm.c interrupt_dispatch, dosvm_shell_state)."""
        sources = shell.shell_sources()
        batch = sources["shell/batch.c"].decode("latin-1")
        command = sources["shell/command.c"].decode("latin-1")
        header = sources["include/batch.h"].decode("latin-1")
        body = batch[batch.index("void ciukiShellState(int state)"):]
        body = body[:body.index("\n}\n")]
        for line in ("r.r_ax = 0xC149;", "r.r_bx = 0x4853;", "r.r_cx = 2;",
                     "r.r_dx = ((unsigned)state << 8) | depth;", "intrpt(0x2F, &r);",
                     "if(b->bfnam && depth < 255)"):
            self.assertIn(line, body)
        for name, value in (("CIUKI_SHELL_BUSY", 0), ("CIUKI_SHELL_PROMPT", 1), ("CIUKI_SHELL_BATCH", 2)):
            self.assertRegex(header, rf"#define {name}\s+{value}\b")
        # The prompt brackets the interactive read and nothing else.
        self.assertRegex(command, r"ciukiShellState\(CIUKI_SHELL_PROMPT\);\s+readcommand\(ip = readline, "
                                  r"MAX_INTERNAL_COMMAND_SIZE\);\s+ciukiShellState\(CIUKI_SHELL_BUSY\);")
        self.assertEqual(command.count("ciukiShellState("), 2)
        # A batch file announces its start (batch) and its end (exit_batch,
        # only for a context that was a file, not a FOR context).
        self.assertEqual(batch.count("ciukiShellState(CIUKI_SHELL_BATCH);"), 2)
        start = batch[batch.index("int batch (char * fullname"):batch.index("static int getbline")]
        self.assertRegex(start, r"ciukiShellState\(CIUKI_SHELL_BATCH\);[^\n]*\n\n  return 0;\n}")
        end = batch[batch.index("void exit_batch(void)"):batch.index("struct bcontext *newBatchContext(void)")]
        self.assertIn("int wasfile = bc->bfnam != 0;", end)
        self.assertRegex(end, r"free\(t\);\s+if \(wasfile\)[^\n]*\n\s+ciukiShellState\(CIUKI_SHELL_BATCH\);")
        # The monitor's constants are the shell's.
        internal = (ROOT / "src/kernel/vm/dosvm_internal.h").read_text()
        for name, value in (("DOSVM_SHELL_BUSY", 0), ("DOSVM_SHELL_PROMPT", 1), ("DOSVM_SHELL_BATCH", 2)):
            self.assertRegex(internal, rf"#define {name} {value}u")
        monitor = (ROOT / "src/kernel/vm/dosvm.c").read_text()
        self.assertIn("(uint16_t)f->tf.eax==0xc149 && (uint16_t)f->tf.ebx==0x4853 && (uint16_t)f->tf.ecx==2", monitor)
        self.assertIn("dosvm_shell_state(v,(uint8_t)(f->tf.edx>>8),(uint8_t)f->tf.edx);", monitor)

    def test_version_string_and_fixed_date(self):
        ver = shell.shell_sources()["shell/ver.c"].decode("latin-1")
        code = ver[ver.index('#include "../config.h"'):]
        self.assertNotIn("__DATE__", code)
        self.assertNotIn("__TIME__", code)
        self.assertIn(f'static const char shelldate[] = "{shell.BUILD_DATE}";', ver)
        self.assertNotIn('CiukiDOS 1', code)
        self.assertEqual(shell.IDENTITY, "0.85a - WATCOMC - XMS_Swap")
        upstream = u.sources("shell")["shell/ver.c"].decode("latin-1")
        def version(text):
            return text[text.index("const char shellver[]"):text.index("static const char shelldate[]")]
        self.assertEqual(version(ver), version(upstream))
        # Changed files carry a dated notice of the change (GPL section 2a).
        for name in ("shell/batch.c", "shell/ver.c"):
            self.assertIn("2026/11/27 CiukiOS contributors (CiukiDOS patch 0003)",
                          shell.shell_sources()[name].decode("latin-1"))


class ShellForkDistribution(unittest.TestCase):
    def test_ledger_lists_patch_and_manifest(self):
        rows = [l for l in u.LEDGER.read_text().splitlines() if l.startswith("ciuki-shell\t")]
        self.assertEqual(rows, shell.ledger_rows())
        named = {r.split("\t")[1]: r.split("\t")[2] for r in rows}
        self.assertEqual(named["third_party/freedos/unified/" + shell.PATCH], shell.manifest()[0]["patch"]["sha256"])
        self.assertEqual(named["third_party/freedos/unified/ciuki/shell.json"], u.sha(shell.SHELL.read_bytes()))
        # The kernel fork's rows are untouched by the shell's.
        self.assertEqual([l for l in u.LEDGER.read_text().splitlines() if l.startswith("ciuki-fork\t")],
                         fork.ledger_rows())

    def test_corresponding_source_carries_the_shell_fork(self):
        source = (ROOT / "scripts/unified_dos.py").read_text()
        for text in ('files["ciukios/third_party/freedos/unified/ciuki/shell.json"] = shell_raw',
                     'files["ciukios/third_party/freedos/unified/" + shell_manifest["patch"]["path"]] = shell_patch',
                     '"scripts/unified_shell.py"'):
            self.assertIn(text, source)

    def test_qualification_needs_two_identical_builds_of_the_tracked_fork(self):
        data, raw, patch = shell.manifest()
        expected = {n: u.sha(b) for n, b in shell.shell_sources().items()}
        with tempfile.TemporaryDirectory(prefix="shellq-", dir=ROOT / "build") as tmp:
            records = []
            for name, mtime in (("a", 1), ("b", 2)):
                root = Path(tmp) / name
                root.mkdir()
                shells = {}
                for language, binary in shell.LANGUAGES:
                    blob = b"MZ" + language.encode() + shell.IDENTITY.encode() + b"\0"
                    (root / binary).write_bytes(blob)
                    shells[language] = dict(file=binary, sha256=u.sha(blob), size=len(blob), link={})
                records.append(dict(status="ok", modification=shell.MODIFICATION, identity=shell.IDENTITY,
                                    date=shell.BUILD_DATE, root=str(root), input_mtime=mtime,
                                    source_hashes=expected, source_archive_sha256=u.SOURCE_PINS["shell"][2],
                                    shell_manifest_sha256=u.sha(raw), patch_0003_sha256=u.sha(patch),
                                    shells=shells, host={}, tools={}))
            first, second = records
            self.assertEqual(set(shell.qualified(first, second)), {"english", "italian"})
            for change in (dict(root=first["root"]), dict(input_mtime=first["input_mtime"]),
                           dict(status="blocked"), dict(patch_0003_sha256="0" * 64),
                           dict(source_hashes=dict(expected, **{"shell/batch.c": "0" * 64})),
                           dict(shell_manifest_sha256="0" * 64)):
                with self.assertRaises(ValueError, msg=str(change)):
                    shell.qualified(first, dict(second, **change))
            # A build of other sources, even twice, is not the tracked fork.
            other = [dict(r, patch_0003_sha256="0" * 64) for r in records]
            with self.assertRaises(ValueError):
                shell.qualified(*other)
            # A shell that differs between the two roots is refused.
            (Path(second["root"]) / "COMMAND.COM").write_bytes(b"MZ changed")
            with self.assertRaises(ValueError):
                shell.qualified(first, second)

    def test_installer_takes_the_shell_only_from_the_qualification(self):
        source = (ROOT / "scripts/unified_dos.py").read_text()
        installer = source[source.index("def fork_guest_files("):source.index("def system_disk_payloads(")]
        self.assertIn('shells, shell_identity = fork_shells(record)', installer)
        self.assertIn('files["/COMMAND.COM"] = shells["english"]', installer)
        self.assertIn('files[ITALIAN_SHELL_PATH] = shells["italian"]', installer)
        self.assertNotIn("italian_shell(ref)", installer)
        shells = source[source.index("def fork_shells("):source.index("def fork_guest_files(")]
        self.assertIn('blobs = shell.qualified(first, second)', shells)
        self.assertRegex(shells, r'record\["shell_first"\]\)\.read_text.*\n.*record\["shell_second"\]\)\.read_text')
        # A record from before the shell fork names no shell builds: refused
        # with the command that publishes a current one.
        self.assertIn('raise ValueError("fork qualification has no shell fork builds: run '
                      'tests/host/dos/run_unified_file.sh")', shells)

    def test_source_bundle_holds_the_patch_manifest_and_builder(self):
        parent = ROOT / "build/host/dos"
        parent.mkdir(parents=True, exist_ok=True)
        import tarfile
        with tempfile.TemporaryDirectory(dir=parent) as name:
            u.corresponding_source(Path(name) / "source.tar.xz")
            with tarfile.open(Path(name) / "source.tar.xz", "r:xz") as archive:
                prefix = "ciukios/third_party/freedos/unified/"
                data, raw, patch = shell.manifest()
                self.assertEqual(archive.extractfile(prefix + "ciuki/shell.json").read(), raw)
                self.assertEqual(archive.extractfile(prefix + shell.PATCH).read(), patch)
                self.assertEqual(archive.extractfile("ciukios/scripts/unified_shell.py").read(),
                                 (ROOT / "scripts/unified_shell.py").read_bytes())
                self.assertEqual(u.sha(archive.extractfile("upstream/freecom-0.85a-sources.zip").read()),
                                 u.SOURCE_PINS["shell"][2])
                readme = archive.extractfile("README.txt").read().decode()
                self.assertIn("patch 0003", readme)
                self.assertIn("Sybase Open Watcom Public", readme)
                self.assertNotIn("FreeCOM/SHARE are pinned", readme)

    def qualified_guest(self):
        try:
            return u.fork_guest_files()
        except (OSError, ValueError, KeyError) as error:
            self.skipTest("no current H57 qualification: " + str(error))

    def test_notices_name_the_fork_and_readback_refuses_another_shell(self):
        files, identity = self.qualified_guest()
        self.assertEqual(identity["shell"]["personality"], "ciukidos-shell-fork")
        self.assertEqual(identity["shell"]["identity"], shell.IDENTITY)
        self.assertEqual(identity["shell"]["sha256"], u.sha(files["/COMMAND.COM"]))
        self.assertEqual(identity["shell"]["runtime"]["path"], shell.RUNTIME_LIBRARY)
        self.assertIn(shell.IDENTITY.encode() + b"\0", files["/COMMAND.COM"])
        self.assertIn(shell.IDENTITY.encode() + b"\0", files[u.ITALIAN_SHELL_PATH])
        ref = u.reference_module()
        release, pinned = ref.reference_files()
        self.assertEqual(identity["shell"]["upstream_release_sha256"], pinned["shell"]["sha256"])
        self.assertNotEqual(files["/COMMAND.COM"], release["/COMMAND.COM"])
        self.assertEqual(files["/D48/SHELL.LIC"], release["/D48/SHELL.LIC"])     # FreeCOM's licence text stays
        notices, _ = u.notices(identity, dict(archive="source.tar.xz", sha256="1" * 64))
        credits = notices["CIUKIDOS.TXT"].decode()
        self.assertIn("COMMAND.COM: " + shell.MODIFICATION, credits)
        self.assertIn("Sybase Open Watcom Public License 1.0", credits)
        self.assertIn("original SHARE release binary.", credits)
        self.assertNotIn("original FreeCOM and SHARE release binaries", credits)
        # A shell identity that is not the tracked fork's is refused.
        for change in (dict(patch_sha256="0" * 64), dict(shell_manifest_sha256="0" * 64), dict(identity="other"),
                       dict(upstream_release_sha256="0" * 64)):
            bad = dict(identity, shell=dict(identity["shell"], **change))
            with self.subTest(change=change), self.assertRaises(ValueError):
                u.notices(bad, dict(archive="source.tar.xz", sha256="1" * 64))
        image = dict(files, **{"/D48/UNI.JSN": (json.dumps(identity, sort_keys=True, indent=2) + "\n").encode()})
        self.assertTrue(u.readback(image.__getitem__, identity, {}))
        for path, other in (("/COMMAND.COM", release["/COMMAND.COM"]),
                            (u.ITALIAN_SHELL_PATH, u.italian_shell(ref))):
            with self.subTest(path=path), self.assertRaises(ValueError):
                u.readback(dict(image, **{path: other}).__getitem__, identity, {})


if __name__ == "__main__":
    unittest.main()
