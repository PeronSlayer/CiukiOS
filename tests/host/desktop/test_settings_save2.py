"""fx-settings-save-2 host tests: the remaining per-user writers under the
machine settings folder (Files, WordPad, CiukPaint, CiukNote, Minesweeper,
Imaging, Scheduled Tasks) keep their state in the session's personal
directory; a standard user's session with read-only machine folders saves,
logs off and on and reads its values back, and another user starts from the
machine copy."""
import hashlib
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


def fingerprint(folder):
    digest = hashlib.sha256()
    for path in sorted(folder.rglob("*")):
        digest.update(str(path.relative_to(folder)).encode())
        if path.is_file():
            digest.update(path.read_bytes())
    return digest.hexdigest()


class SettingsSave2Tests(unittest.TestCase):
    def test_standard_session_round_trip(self):
        scratch = ROOT / "build/host"; scratch.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="settings-save2", dir=scratch) as temp:
            work = (Path(temp) / "work").resolve()
            machine = work / "system/settings"; machine.mkdir(parents=True)
            (machine / "files.view").write_text("CiukiFilesView1\n1001\n")
            (machine / "schedule.cfg").write_text("task=machine\n")
            (machine / "ciukpaint.cfg").write_text("palette=machine\n")
            binary = Path(temp) / "settings-save2"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L", "-Wno-macro-redefined",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            f'-DDESK_MACHINE_SETTINGS_DIR="{machine}"', f'-DSS_PATH="{machine}/schedule.cfg"',
                            "-I", str(ROOT / "src/kernel/include"),
                            str(ROOT / "tests/host/desktop/settings_save2_test.c"), str(ROOT / "apps/files/model.c"),
                            str(ROOT / "apps/files/transfer.c"), "-pthread", "-o", str(binary)], check=True)
            users = {}
            for name in ("alice", "bob"):
                settings = work / "Windows/Profiles" / name / "Settings"; settings.mkdir(parents=True)
                (settings / "desktop.cfg").write_text("wallpaper=none\n")
                documents = work / "Windows/Profiles" / name / "Documents"; documents.mkdir()
                users[name] = (settings, documents)
            (users["alice"][1] / "ciukpaint.cfg").write_text("palette=home\n")
            # The machine folder is read-only for the session (kernel policy
            # PROGRAM: administrators only).
            for path in [*machine.iterdir()]: os.chmod(path, 0o444)
            os.chmod(machine, 0o555)
            before = fingerprint(machine)
            base = {k: v for k, v in os.environ.items() if not k.startswith("CIUKI_") and k != "USERPROFILE"}
            base["ASAN_OPTIONS"] = "detect_leaks=0"

            def run(phase, user=None):
                env = dict(base)
                if user:
                    env["CIUKI_SETTINGS"] = str(users[user][0] / "desktop.cfg")
                    env["HOME"] = str(users[user][1])
                result = subprocess.run([str(binary), phase, str(work)], env=env, capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, phase + ": " + result.stdout + result.stderr)
                return result.stdout

            try:
                self.assertIn("profile-less paths unchanged", run("machine"))
                self.assertIn("settings-save-2 first", run("first", "alice"))      # first logon: adopted, saved
                self.assertIn("settings-save-2 again", run("again", "alice"))      # logoff/logon: own values back
                self.assertIn("settings-save-2 other", run("other", "bob"))        # another user: machine defaults
                self.assertEqual(fingerprint(machine), before)
                self.assertEqual(sorted(p.name for p in machine.iterdir()), ["ciukpaint.cfg", "files.view", "schedule.cfg"])
                alice = users["alice"][0]
                self.assertEqual((alice / "files.view").read_text(), "CiukiFilesView1\n00100010\n")   # fx-gaps-b: + single click, separate windows; 4-flag files still read; fx-sshchk round 6: + the rule digit
                self.assertEqual((alice / "schedule.cfg").read_text(), "task=machine\ntask=mine\n")
                self.assertTrue((alice / "files.drag").is_file())
                self.assertFalse([p for p in alice.iterdir() if p.name.endswith((".new", ".adopt"))])
            finally:
                os.chmod(machine, 0o755)

    def test_explorer_settings_store(self):
        """fx-sshchk round 5: Folder Options in HKCU\\...\\Explorer\\Advanced (Files' store,
        read by Wine's SHELL32 too), files.view migrated once, against the real w32srv model."""
        scratch = ROOT / "build/host"; scratch.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="explorer-settings", dir=scratch) as temp:
            work = (Path(temp) / "work").resolve()
            machine = work / "system/settings"; machine.mkdir(parents=True)
            (machine / "files.view").write_text("CiukiFilesView1\n1001\n")
            binary = Path(temp) / "explorer-settings"
            sources = ["tests/host/desktop/explorer_settings_test.c", "apps/files/model.c", "apps/files/transfer.c"]
            sources += ["apps/w32srv/" + n + ".c" for n in ("registry", "storage", "defaults", "directory", "protocol", "posix_io")]
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L", "-Wno-macro-redefined",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            f'-DDESK_MACHINE_SETTINGS_DIR="{machine}"', "-I", str(ROOT / "src/kernel/include"),
                            "-I", str(ROOT / "sdk/win32/include"), *(str(ROOT / s) for s in sources), "-pthread", "-o", str(binary)], check=True)
            base = {k: v for k, v in os.environ.items() if not k.startswith("CIUKI_") and k != "USERPROFILE"}
            base["ASAN_OPTIONS"] = "detect_leaks=0"
            os.chmod(machine / "files.view", 0o444); os.chmod(machine, 0o555)
            try:
                for name in ("alice", "bob"):
                    settings = work / "Windows/Profiles" / name / "Settings"; settings.mkdir(parents=True)
                    (settings / "desktop.cfg").write_text("wallpaper=none\n")
                    documents = work / "Windows/Profiles" / name / "Documents"; documents.mkdir()
                    env = dict(base, CIUKI_SETTINGS=str(settings / "desktop.cfg"), HOME=str(documents))
                    result = subprocess.run([str(binary), name, str(work)], env=env, capture_output=True, text=True)
                    self.assertEqual(result.returncode, 0, name + ": " + result.stdout + result.stderr)
                    self.assertIn("explorer-settings " + name, result.stdout)
                self.assertEqual((machine / "files.view").read_text(), "CiukiFilesView1\n1001\n")
            finally:
                os.chmod(machine, 0o755)

    def test_foreground_registry_store(self):
        """fx-xprocwin round 3: SPI foreground values mirrored to HKCU\\Control Panel\\Desktop
        (ForegroundLockTimeout, ForegroundFlashCount, REG_DWORD), against the real w32srv model."""
        scratch = ROOT / "build/host"; scratch.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="foreground-settings", dir=scratch) as temp:
            work = (Path(temp) / "work").resolve()
            machine = work / "system/settings"; machine.mkdir(parents=True)
            binary = Path(temp) / "explorer-settings"
            sources = ["tests/host/desktop/explorer_settings_test.c", "apps/files/model.c", "apps/files/transfer.c"]
            sources += ["apps/w32srv/" + n + ".c" for n in ("registry", "storage", "defaults", "directory", "protocol", "posix_io")]
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L", "-Wno-macro-redefined",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            f'-DDESK_MACHINE_SETTINGS_DIR="{machine}"', "-I", str(ROOT / "src/kernel/include"),
                            "-I", str(ROOT / "sdk/win32/include"), *(str(ROOT / s) for s in sources), "-pthread", "-o", str(binary)], check=True)
            base = {k: v for k, v in os.environ.items() if not k.startswith("CIUKI_") and k != "USERPROFILE"}
            base["ASAN_OPTIONS"] = "detect_leaks=0"
            settings = work / "Windows/Profiles/carol/Settings"; settings.mkdir(parents=True)
            (settings / "desktop.cfg").write_text("wallpaper=none\n")
            documents = work / "Windows/Profiles/carol/Documents"; documents.mkdir()
            env = dict(base, CIUKI_SETTINGS=str(settings / "desktop.cfg"), HOME=str(documents))
            result = subprocess.run([str(binary), "foreground", str(work)], env=env, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("explorer-settings foreground", result.stdout)

    def test_static_class_audit(self):
        """No per-user writer of a session names the machine settings folder."""
        def text(path): return (ROOT / path).read_text()
        wordpad = text("apps/wordpad/app.c")
        self.assertIn('desk_session_path(out, cap, "wordpad.cfg")', wordpad)
        self.assertNotIn("a->fs->save(a->fs->ctx, WP_SETTINGS", wordpad)
        self.assertNotIn("a->fs->load(a->fs->ctx, WP_SETTINGS", wordpad)
        self.assertIn('desk_personal_path(settings,sizeof(settings),"ciukpaint.cfg")', text("apps/paint/main.c"))
        self.assertNotIn('"/System/settings"', text("apps/paint/main.c"))
        self.assertNotIn('"/System/settings"', text("apps/games/mines_main.c"))
        self.assertIn('desk_personal_path(own,sizeof(own),"ciuknote.font")', text("apps/ciuknote/main.c"))
        viewer = text("apps/accessories/viewer_main.c")
        self.assertNotIn('"/system/settings/imaging-twain-source"', viewer)
        self.assertIn("profile_temp()", viewer)
        for path in ("apps/files/transfer.c", "apps/files/operations.inc", "apps/files/files.c", "apps/files/operations.h"):
            body = text(path)
            # Only the machine-wide Recycle Bin policy keeps a machine path.
            stripped = body.replace('"/system/settings/recycle.cfg.new"', "")
            self.assertNotRegex(stripped, r'"/system/settings[/"]', path)
        self.assertIn('desk_session_handoff(manifest,"selection-")', text("apps/files/files.c"))
        self.assertIn('desk_session_handoff(path,"open-")', text("apps/desktop/desktop.c"))
        self.assertIn('"/settings/selection-"', text("sdk/win32/tools/sendmail.c"))
        self.assertIn('desk_session_path(resolved, sizeof(resolved), "files.drag")', text("apps/libdeskui/widgets.c"))
        self.assertIn('desk_session_path(drag,sizeof(drag),"files.drag")', text("apps/dosbox/dosbox.c"))
        for path in ("apps/desktop/schedsvc.c", "apps/systools/schedtask_main.c"):
            body = text(path)
            self.assertIn("ss_session_path(path, sizeof(path))", body, path)
            self.assertNotRegex(body, r"(fopen|open|rename)\(SS_PATH", path)
            self.assertNotIn("SS_PATH \".", body, path)
        # Wallpaper cache: the build-seeded machine frames are read only; the
        # session's worker never persists a frame or journal (wallpaper_io.c).
        wall = text("apps/desktop/wallpaper_io.c")
        self.assertIn("if (!w && dir && !make_directory(dir)", wall)
        self.assertIn("if (!w) cache_promote(dir,name);", wall)
        self.assertEqual(len(re.findall(r"write_atomic\(", wall)), 3)  # definition, journal, synchronous seed only


if __name__ == "__main__":
    unittest.main()
