"""fx-nativelayout phase 1: coverage and reproducibility of the source audit.

No runtime migration or new filesystem behaviour is implemented here.
Run: nice -n 19 python3 -B -m unittest discover -s tests/host -p test_native_layout_inventory.py
SPDX-License-Identifier: GPL-2.0-only
"""
import importlib.util
import copy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("native_layout_inventory", ROOT / "scripts/native_layout_inventory.py")
audit = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(audit)


class NativeLayoutInventoryTests(unittest.TestCase):
    def fixture(self, files):
        temporary = tempfile.TemporaryDirectory(prefix="ciuki-layout-")
        self.addCleanup(temporary.cleanup)
        root = Path(temporary.name)
        for name, data in files.items():
            path = root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data if isinstance(data, bytes) else data.encode("utf-8"))
        return root

    def test_path_spellings_and_split_assumptions(self):
        cases = {
            '"/Windows/Profiles/u%08x"': {"windows-path", "profile-number"},
            r'"C:\\WINDOWS\\COMMAND\\COMMAND.COM"': {"windows-path", "layout-component"},
            r'"C:\\\\WINDOWS\\\\Start Menu"': {"windows-path", "layout-component"},
            'f"/Windows/Profiles/u{uid:08x}"': {"profile-number"},
            'root = "/Windows/Profiles/u"; for (i=0;i<8;i++) root[n+i]=hex[uid >> (28-4*i)];': {"windows-path"},
            '"/Documents/Desktop"': {"documents-alias", "layout-component"},
            '"/System/Settings"': {"native-system-path"},
            '"/Program Files/Common Files"': {"native-system-path"},
            '"USERPROFILE", "%ALLUSERSPROFILE%", "%windir%", "COMSPEC"': {"environment"},
            '"User Shell Folders", "Shell Folders", CSIDL_PERSONAL, FOLDERID_Desktop': {"shell-folder-api"},
            'GetWindowsDirectoryA(out, cap); GetSystemDirectory(out, cap);': {"shell-folder-api"},
            '"WIN.INI", "SYSTEM.INI", "USER.CRG"': {"windows-format"},
            'POLICY_OWNER; POLICY_SEALED; POLICY_SHARED; POLICY_PUBLIC;': {"owner-policy"},
            'char profile[64]; acct_profile_root_valid(root);': {"profile-assumption", "owner-policy"},
            'node_named(v, trie, "Settings", "System")': {"owner-policy"},
            'SFC_INCLUDE = (...); update_path_allowed(path); "tool.lnk"': {"update-setup-link"},
        }
        for text, wanted in cases.items():
            with self.subTest(text=text):
                found = {name for name, expression in audit.RULES if expression.search(text)}
                self.assertTrue(wanted <= found, (wanted, found))
        self.assertFalse(any(expression.search("int ordinary_variable = 42;") for _, expression in audit.RULES))

    def test_sorted_deduplicated_line_records_and_counts(self):
        root = self.fixture({"sdk/win16/test.c": '"C:/WINDOWS/SYSTEM"\n',
                             "apps/setup/test.c": '// Desktop\n"/Documents"; USERPROFILE;\n',
                             "src/kernel/fs/owner.c": 'POLICY_SHARED; "Profiles";\n'})
        paths = ["sdk/win16/test.c", "src/kernel/fs/owner.c", "apps/setup/test.c"]
        result = audit.inventory(root, paths + paths)
        self.assertEqual(result, audit.inventory(root, reversed(paths)))
        self.assertEqual(result["scanned_files"], 3)
        self.assertEqual(result["total_lines"], 4)
        self.assertEqual(sum(row["lines"] for row in result["counts"]), 4)
        self.assertEqual(result["findings"][0]["subsystem"], "kernel-security-owner")
        row = next(row for row in result["findings"] if row["line"] == 2)
        self.assertEqual(row["text"], '"/Documents"; USERPROFILE;')
        self.assertEqual(row["tags"], ["documents-alias", "environment"])
        self.assertIn("apps/setup/test.c:2:", audit.render_text(result))
        self.assertNotIn("apps/setup/test.c:2:", audit.render_text(result, True))

    def test_digest_changes_even_for_unmatched_source(self):
        root = self.fixture({"src/a.c": "int a;\n"})
        before = audit.inventory(root, ["src/a.c"])
        (root / "src/a.c").write_text("int b;\n")
        after = audit.inventory(root, ["src/a.c"])
        self.assertEqual(before["findings"], after["findings"])
        self.assertNotEqual(before["input_sha256"], after["input_sha256"])

    def test_import_tables_translations_and_extensionless_sources(self):
        root = self.fixture({"sdk/k32.def": "GetWindowsDirectoryA\n",
                             "apps/desktop/po/it.po": 'msgid "/Documents"\n',
                             "sdk/bin/tool": 'export COMSPEC="C:/WINDOWS/COMMAND/COMMAND.COM"\n',
                             "tests/paths.custom": '"/System/Settings"\n'})
        result = audit.inventory(root, ["sdk/k32.def", "apps/desktop/po/it.po", "sdk/bin/tool", "tests/paths.custom"])
        self.assertEqual((result["scanned_files"], result["total_lines"]), (4, 4))
        self.assertEqual(result["excluded"], [])

    def test_exclusions_encoding_and_path_safety(self):
        root = self.fixture({audit.SELF: "Desktop", "src/bytes.c": b"Desktop\x00secret",
                             "assets/logo.png": b"Desktop", "src/old.c": b"// caf\xe9 Desktop\r\n"})
        (root / "src/link.c").symlink_to(root / "src/old.c")
        (root / "linked").symlink_to(root / "src", target_is_directory=True)
        paths = [audit.SELF, "src/bytes.c", "assets/logo.png", "src/old.c", "src/link.c", "linked/old.c"]
        result = audit.inventory(root, paths)
        self.assertEqual(result["scanned_files"], 1)
        self.assertEqual(len(result["excluded"]), 5)
        self.assertEqual(result["findings"][0]["text"], "// café Desktop")
        for name in ("/etc/passwd", "../src/old.c"):
            with self.assertRaises(ValueError):
                audit.inventory(root, [name])
        with self.assertRaises(FileNotFoundError):
            audit.inventory(root, ["src/missing.c"])

    def test_subsystem_boundaries(self):
        expected = {"apps/accounts/codec.c": "accounts-logon-registry", "apps/setup/setup.c": "setup",
                    "apps/update/update_main.c": "update-packages", "scripts/make_update.py": "update-packages",
                    "src/kernel/fs/update_manifest.c": "update-packages", "src/kernel/vm/dos_identity.c": "dos-vm",
                    "sdk/win32/shell/folders.c": "win32", "sdk/win16/ui/export_table.inc": "win16",
                    "tests/host/security/test_accounts.py": "tests/security", "tests/host/test_shell_links.py": "tests/general",
                    "tests/host/win32/wine_specs/dlls/shell32/shell32.spec": "upstream-reference",
                    "src/boot/floppy_stage1.asm": "historical-reference", "docs/design/test.md": "documentation"}
        for name, wanted in expected.items():
            self.assertEqual(audit.subsystem(name), wanted, name)

    def test_discovery_read_only_scoped_and_nul_delimited(self):
        response = subprocess.CompletedProcess([], 0, b"src/z.c\0apps/a space.c\0src/z.c\0")
        deleted = subprocess.CompletedProcess([], 0, b"src/removed.c\0")
        response.stdout += b"src/removed.c\0"
        with patch.object(audit.subprocess, "run", side_effect=[response, deleted]) as run:
            self.assertEqual(audit.source_paths(ROOT, True), ["apps/a space.c", "src/z.c"])
        command = run.call_args_list[0].args[0]
        self.assertEqual(command[:5], ["git", "-C", str(ROOT), "ls-files", "--cached"])
        self.assertIn("-z", command)
        self.assertIn("--exclude-standard", command)
        self.assertIn("docs/design", command)
        self.assertNotIn("build", command)

    def test_cli_reproducible_from_another_directory(self):
        command = [sys.executable, "-B", str(ROOT / audit.SELF), "--format", "json", "--check-classes"]
        def run(cwd):
            # A refused classification is reported with its counts, not as a bare exit status.
            done = subprocess.run(command, cwd=cwd, capture_output=True)
            if done.returncode:
                text = done.stderr.decode(errors="replace")
                try:
                    detail = json.loads(text.split(": ", 1)[1])
                    text = "classification counts {} stale {} unclassified {}; first: {}".format(
                        detail.get("counts"), len(detail.get("stale", [])), len(detail.get("unclassified", [])),
                        (detail.get("stale") or detail.get("unclassified") or [""])[:5])
                except (IndexError, ValueError, AttributeError):
                    text = text[-2000:]
                self.fail(f"native_layout_inventory.py --check-classes from {cwd} exit {done.returncode}: {text}")
            return done.stdout
        first = run("/")
        second = run(ROOT)
        self.assertEqual(first, second)
        result = json.loads(first)
        self.assertFalse(result["include_docs"])
        self.assertGreater(result["scanned_files"], 0)
        self.assertEqual(result["classification"]["unclassified"], [])
        self.assertEqual(result["classification"]["stale"], [])
        self.assertEqual(sum(result["classification"]["counts"].values()),
                         sum(audit.source_hit(row) for row in result["findings"]))
        # Regression anchors across every high-risk lane, not just synthetic matches.
        expected = {("src/kernel/fs/owner_wire.c", "owner-policy"),
                    ("src/kernel/fs/security_policy.c", "owner-policy"),
                    ("src/kernel/proc/spawn.c", "windows-path"),
                    ("src/kernel/vm/dos_identity.c", "windows-path"),
                    ("apps/accounts/codec.c", "profile-assumption"),  # fx-layout round 3: the one root writer
                    ("sdk/win16/ui/export_table.inc", "shell-folder-api"),
                    ("sdk/win32/shell/folders.c", "windows-path"),
                    ("apps/w32srv/storage.c", "shell-folder-api"),
                    ("scripts/make_update.py", "windows-path"),
                    ("scripts/build_image.py", "documents-alias"),
                    ("scripts/shell_links.py", "windows-path")}
        observed = {(row["path"], tag) for row in result["findings"] for tag in row["tags"]}
        self.assertTrue(expected <= observed, expected - observed)

    def test_classification_gate_new_changed_duplicate_removed_and_shifted(self):
        root = self.fixture({"apps/a.c": '"/Windows/Profiles/u%08x"\n',
                             "tests/a.c": '"/Documents"\n'})
        result = audit.inventory(root, ["apps/a.c", "tests/a.c"])
        row = next(row for row in result["findings"] if audit.source_hit(row))
        manifest = {"schema": 1, "basis": "fixture reviewed", "files": {"apps/a.c": [
            {"action": "move", "folders": ["PROFILE"], "reason": "persist allocation",
             "hits": [[audit.fingerprint(row), [1]]]}]}}
        self.assertTrue(audit.classify(result, manifest, {"PROFILE"}))
        shifted = copy.deepcopy(result)
        shifted["findings"][0]["line"] += 100
        self.assertTrue(audit.classify(shifted, manifest, {"PROFILE"}))
        for text in ('"/Windows/Profiles/u%08x"\n"/Documents"\n',
                     '"/Windows/Profiles/u%08x"\n' * 2,
                     '"/Windows/Profiles/u%09x"\n', 'int no_hits;\n'):
            (root / "apps/a.c").write_text(text)
            self.assertFalse(audit.classify(audit.inventory(root, ["apps/a.c"]), manifest, {"PROFILE"}))
        (root / "apps/b.c").write_text(row["text"] + "\n")
        self.assertFalse(audit.classify(audit.inventory(root, ["apps/b.c"]), manifest, {"PROFILE"}))

    def test_classification_rejects_unknown_action_folder_duplicate_and_version(self):
        root = self.fixture({"apps/a.c": '"/System"\n'})
        result = audit.inventory(root, ["apps/a.c"])
        hit = [audit.fingerprint(result["findings"][0]), [1]]
        group = {"action": "move", "folders": ["SYSTEM"], "reason": "native root", "hits": [hit]}
        for changed in (dict(group, action="ignore"), dict(group, folders=["UNKNOWN"]),
                        dict(group, reason=""), dict(group, hits=[hit, hit])):
            with self.assertRaises(ValueError):
                audit.classify(result, {"schema": 1, "basis": "test", "files": {"apps/a.c": [changed]}}, {"SYSTEM"})
        with self.assertRaises(ValueError):
            audit.classify(result, {"schema": 2}, {"SYSTEM"})

    def test_reviewed_native_consumers_and_compatibility_interfaces(self):
        # Independent semantic examples from the 236-line fx-setupL review.
        # A green coverage gate alone cannot detect a wrong subsystem default.
        cases = [
            ('apps/accounts/allocation_store.inc', 'if(strncmp(root,"/Windows/Profiles/",18))', 'move', ['PROFILE', 'USERS']),
            ('apps/accounts/profile_fixup.h', 'nl_fix_recent_file(map,count,recent,256)', 'move', ['RECENT', 'PROFILE']),
            ('apps/dosbox/realmode_views.h', 'FILE *f=fopen(DOSBOX_REAL_ROOT', 'retain', ['UPDATE']),
            ('apps/dosbox/realmode_views.h', 'temp+=!strcmp', 'view', ['TEMP', 'COMPAT_WINDOWS']),
            ('apps/desktop/documents.h', 'return documents_read_at(out,profile_settings(),profile_home())', 'move', ['DOCUMENTS', 'USER_SETTINGS']),
            ('apps/desktop/soundfont.h', '#define SF_SYSTEM_DIR', 'move', ['SYSTEM']),
            ('apps/desktop/soundfont.h', '#define SF_LEGACY_DIR', 'view', ['COMPAT_SYSTEM']),
            ('apps/desktop/soundfont.c', 'else snprintf(settings,260', 'move', ['SETTINGS']),
            ('apps/libdeskui/commdlg.c', 'folder_add_root(s, 0, _("Desktop"), desktop)', 'move', ['DESKTOP']),
            ('apps/files/folder_custom.inc', 'fm_join(path,folder,"desktop.ini"); *text=NULL', 'retain', ['PUBLIC']),
            ('apps/files/namespace.inc', 'static void ns_desktop_path', 'move', ['DESKTOP']),
            ('apps/files/namespace.inc', 'strcpy(machine->printers[0].port', 'move', ['COMMON_DOCUMENTS']),
            ('apps/files/namespace.inc', 'if (cp_user_queue(getenv("USERPROFILE")', 'move', ['PROFILE', 'SPOOL']),
            ('apps/w32srv/help_defaults.inc', '{"chm.file\\\\shell\\\\open\\\\command"', 'view', ['COMPAT_WINDOWS']),
            ('sdk/libdisk/disk.c', 'if (n == -ENOENT) n = b->read_file', 'move', ['SYSTEM']),
            ('src/kernel/fs/owner_layout_roots.c', 'w->table=t; w->security=', 'move', ['SECURITY']),
            ('scripts/win32/wine_help.py', "payloads['/system/licenses/WINE-HELP-build.json']", 'move', ['LICENSES']),
            ('sdk/win32/help/winhelp_wire.h', 'uint16_t command;', 'reference', ['SYSTEM']),
        ]
        manifest = json.loads((ROOT / audit.CLASSES).read_text())
        findings = audit.inventory(ROOT, sorted({case[0] for case in cases}))['findings']
        for path, needle, action, folders in cases:
            with self.subTest(path=path, source=needle):
                rows = [r for r in findings if r['path'] == path and needle in r['text']]
                self.assertEqual(len(rows), 1)
                digest = audit.fingerprint(rows[0])
                groups = [g for g in manifest['files'][path] if any(h[0] == digest for h in g['hits'])]
                self.assertEqual(len(groups), 1)
                self.assertEqual((groups[0]['action'], groups[0]['folders']), (action, folders))


if __name__ == "__main__":
    unittest.main()
