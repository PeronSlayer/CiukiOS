"""Tango 0.8.90 system icon store and icon map (host tests; never boots QEMU).

The store is pinned by SHA-256 (apps/desktop/tango-store.json and below);
its Python and C readers must reproduce the archive's PNG pixels exactly,
every icon_map.c entry must resolve at 16, 22, 32 and 48 px, and the Public
Domain notice must stay with the archive and in the store. Scratch lives
under build/host; the contact sheet is kept at build/host/icons/contact-sheet-32.png.
"""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import re
import subprocess
import struct
import sys
import tarfile
import tempfile
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
STORE_SHA256 = "5892ae32d3f1a121c6fb06dc0d9848e00923fe080919e72ee42fad5612bfceb4"
STORE_BYTES = 726504
DECODED_SHA256 = "a8a5101d4c0953ea455dacaa5cb5844925659de7ab8f7ca1744ec4c7120904e2"
COPYING_SHA256 = "4f740497cf8ad0e564de90d3416a06c3d6b1d69d6883fe539925e3353d68a466"
AUTHORS = ["Ulisse Perusin", "Steven Garrity", "Lapo Calamandrei", "Ryan Collier", "Rodney Dawes",
           "Andreas Nilsson", "Tuomas Kuosmanen", "Garrett LeSage", "Jakub Steiner"]
SIZES = (16, 22, 32, 48)
FLAGS = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]
# Objects the desktop, its programs and the directive name; identity objects use the portrait.
REQUIRED = {
    "program:cdplayer": "tango-cd-player", "program:netsurf": "internet-web-browser",  # f6-19 the browser application
    "program:files": "system-file-manager", "program:ciuknote": "accessories-text-editor",
    # fx-iconaudit: each disk program its own Tango composite (drive-harddisk + a badge).
    "program:scandisk": "tango-scandisk", "program:diskmgmt": "tango-disk-management", "program:diskmaint": "tango-disk-maintenance",
    "program:tasks": "tango-task-manager", "program:dosbox": "tango-dos-prompt", "program:terminal": "utilities-terminal",
    "tool:defrag": "tango-defragmenter", "tool:cleanup": "tango-disk-cleanup", "tool:convert": "tango-drive-converter",
    "tool:backup": "tango-backup",
    # fx-startcollect: the seeded Collect logs for CiukiOS shortcut (/Programs/hwreport --collect), not Hardware Report's
    # picture and not package-x-generic (the Drivers applet's).
    "tool:collect-logs": "document-save-as",
    "program:demo": None, "program:hello": None, "program:lua": None, "program:libc_smoke": None,
    "menu:settings": None, "menu:run": None, "menu:help": None, "menu:about": "ciuki", "menu:shutdown": None,
    "menu:restart": None, "menu:logout": None, "menu:start": "ciuki",
    "action:back": "go-previous", "action:forward": "go-next", "action:up": "go-up", "action:cut": "edit-cut",
    "action:copy": "edit-copy", "action:paste": "edit-paste", "action:delete": "edit-delete",
    "action:properties": "document-properties", "action:views": None, "action:new-folder": "folder-new",
    "action:refresh": "view-refresh", "action:save": "document-save", "action:open": "document-open",
    "place:computer": "ciuki", "place:home": "user-home", "place:desktop": "user-desktop",
    "place:harddisk": "drive-harddisk", "place:removable": "drive-removable-media", "place:optical": "drive-optical",
    "place:network": "network-workgroup", "device:computer": "ciuki",
    "type:folder": "folder", "type:unknown": None, "type:executable": "application-x-executable",
    "type:.txt": "text-x-generic", "type:.png": "image-x-generic", "type:.wav": "audio-x-generic",
    "type:.avi": "video-x-generic", "type:.zip": "package-x-generic", "type:.com": "application-x-executable",
    "type:.exe": "application-x-executable", "type:.bat": "text-x-script", "type:.lua": "text-x-script",
    "type:.cfg": None, "type:.ini": None,
    "status:volume-high": "audio-volume-high", "status:volume-medium": "audio-volume-medium",
    "status:volume-low": "audio-volume-low", "status:volume-muted": "audio-volume-muted", "status:battery": "battery",
    "device:network": "network-wired", "status:network-offline": "network-offline", "status:network-error": "network-error",
    "dialog:info": "dialog-information", "dialog:warning": "dialog-warning", "dialog:error": "dialog-error",
    "dialog:question": "help-browser",
}


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class IconStoreTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.icons = load("test_icons_convert", ROOT / "apps/desktop/convert_icons.py")
        cls.assets = load("test_icons_assets", ROOT / "tests/host/desktop/icon_assets.py")
        cls.data, cls.record = cls.icons.build_store()
        (ROOT / "build/host").mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix="icons-", dir=ROOT / "build/host")
        cls.folder = Path(cls.temp.name)
        cls.baseline = cls.folder / "tango.cis"
        cls.baseline.write_bytes(cls.data)
        cls.env = dict(os.environ, TMPDIR=cls.temp.name, ASAN_OPTIONS="detect_leaks=0", ICONS_STORE=str(cls.baseline))
        cls.binary = cls.folder / "icons_test"
        subprocess.run([*FLAGS, "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "src/kernel/include"),
                        *cls.assets.defines(), str(ROOT / "tests/host/desktop/icons_test.c"),
                        str(ROOT / "tests/host/desktop/icon_io.c"), "-Wl,--wrap=pread",
                        *(str(ROOT / s) for s in ["apps/libdeskui/draw.c", *cls.assets.SOURCES, "apps/desktop/compositor.c", "apps/desktop/theme.c"]),
                        "-o", str(cls.binary)], check=True, env=cls.env)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def harness(self, *args, env=None):
        result = subprocess.run([str(self.binary), *map(str, args)], env={**self.env, **(env or {})},
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def test_store_deterministic_and_pinned(self):
        again, record = self.icons.build_store()
        self.assertEqual(again, self.data)
        self.assertEqual(record, self.record)
        self.assertEqual(hashlib.sha256(self.data).hexdigest(), STORE_SHA256)
        self.assertEqual(len(self.data), STORE_BYTES)
        self.assertEqual(self.icons.store_record(), self.record)      # tango-store.json is current
        self.assertEqual(self.record["decoded_sha256"], DECODED_SHA256)
        self.icons.check_store(self.data)
        self.icons.check_store_record()                               # every member hash against the archive
        self.assertEqual(self.record["archive_sha256"], self.icons.ARCHIVE_SHA)
        self.assertEqual(hashlib.sha256(self.icons.ARCHIVE.read_bytes()).hexdigest(), self.icons.ARCHIVE_SHA)
        self.assertEqual(len(self.record["members"]), 645)            # every PNG of 16x16, 22x22 and 32x32
        self.assertEqual((self.record["names"], self.record["images"]), (246, 984))
        self.assertEqual(hashlib.sha256(self.baseline.read_bytes()).hexdigest(), STORE_SHA256)
        print(f"PASS store: {len(self.data)} bytes, sha256 {STORE_SHA256[:16]}..., {self.record['names']} names, "
              f"{self.record['images']} images ({self.record['qoi_images']} QOI, {self.record['scaled_images']} scaled)")

    def test_python_reader_round_trip(self):
        parsed = self.icons.parse_store(self.data)
        sources = self.icons.store_sources()
        self.assertEqual(set(parsed) - {""}, set(sources))
        digest = hashlib.sha256()
        for name in sorted(sources, key=lambda n: n.encode()):
            png = sources[name]["png"]
            self.assertEqual(parsed[name]["context"], sources[name]["context"])
            for size in SIZES:
                expected = png[size][2] if size in png else self.icons.area_scale(png[32][2], 32, size)
                self.assertEqual(parsed[name][size], expected, (name, size))
                digest.update(name.encode() + b"\0" + bytes((size,)) + expected)
        self.assertEqual(digest.hexdigest(), DECODED_SHA256)
        state, raw = 12345, bytearray()                               # QOI codec on runs, small/large deltas, alpha
        for k in range(5000):
            state = (state * 1103515245 + 12345) & 0x7fffffff
            mode = state % 5
            last = raw[-4:] if raw else b"\0\0\0\xff"
            raw += (bytes(last) if mode == 0 else bytes(((last[0] + 1) & 255, last[1], (last[2] - 2) & 255, last[3])) if mode == 1
                    else bytes(((last[0] + 20) & 255, (last[1] + 25) & 255, (last[2] + 30) & 255, last[3])) if mode == 2
                    else state.to_bytes(4, "little"))
        raw = bytes(raw)
        self.assertEqual(self.icons.qoi_decode(self.icons.qoi_encode(raw), len(raw) // 4), raw)
        print("PASS Python reader: every name and size equals the archive PNG (48 px: area filter of 32 px)")

    def test_png_decoder_matches_pillow(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("Pillow unavailable (independent PNG cross-check)")
        with tarfile.open(self.icons.ARCHIVE) as archive:
            members = [m for m in archive.getmembers() if m.name.endswith(".png")]
            for member in members:
                raw = archive.extractfile(member).read()
                self.assertEqual(self.icons.png_rgba(raw)[2], Image.open(io.BytesIO(raw)).convert("RGBA").tobytes(), member.name)
        print(f"PASS PNG decoder: {len(members)} members equal Pillow's RGBA (8- and 16-bit)")

    def test_c_reader_round_trip_and_identity(self):
        out = self.folder / "decoded.bin"
        stdout = self.harness("dump", out)
        self.assertIn("DUMP names=246 failures=0", stdout)
        stream = out.read_bytes()
        marker = b"ciuki\0"
        split = stream.index(marker + bytes((16,)))
        self.assertEqual(hashlib.sha256(stream[:split]).hexdigest(), DECODED_SHA256)
        c = load("test_icons_portrait", ROOT / "apps/desktop/convert_portrait.py")
        xrgb = self.assets.portrait().read_bytes()
        self.assertEqual(hashlib.sha256(xrgb).hexdigest(), c.ARRAY_SHA256)
        rgba = b"".join(bytes((xrgb[i + 2], xrgb[i + 1], xrgb[i], 255)) for i in range(0, len(xrgb), 4))
        at = split
        for size in SIZES:
            expected = self.icons.area_scale(rgba, 256, size)
            self.assertEqual(stream[at:at + len(marker) + 1], marker + bytes((size,)))
            at += len(marker) + 1
            self.assertEqual(stream[at:at + size * size * 4], expected, size)
            at += size * size * 4
            if 256 % size == 0:                                       # Files' box filter (app.c shrink)
                block = 256 // size
                for y in range(0, size, 5):
                    for x in range(0, size, 5):
                        for ch in range(3):
                            total = sum(rgba[((y * block + yy) * 256 + x * block + xx) * 4 + ch]
                                        for yy in range(block) for xx in range(block))
                            self.assertEqual(expected[(y * size + x) * 4 + ch], (total + block * block // 2) // (block * block))
        self.assertEqual(at, len(stream))
        print("PASS C reader: 246 names x 4 sizes equal the pinned decoded stream; ciuki = approved portrait, area filter")

    def test_every_mapping_resolves_at_four_sizes(self):
        lines = [l.split() for l in self.harness("map", env={"ICONS_STORE": str(self.assets.store())}).splitlines()]
        table = {l[0]: l[1] for l in lines}
        self.assertEqual(len(table), len(lines), "duplicate icon_map.c objects")
        bad = [l for l in lines if l[2:] != ["16", "22", "32", "48"]]
        self.assertEqual(bad, [])
        store = set(self.icons.parse_store(self.assets.store().read_bytes())) - {""}
        self.assertEqual({t for t in table.values() if t not in store}, {"ciuki"})
        for obj, tango in REQUIRED.items():
            self.assertIn(obj, table)
            if tango:
                self.assertEqual(table[obj], tango, obj)
        programs = set(re.findall(r'"/Programs/([A-Za-z0-9_.-]+)"', (ROOT / "scripts/build_image.py").read_text()))
        self.assertEqual({p for p in programs if f"program:{p}" not in table}, set())
        # Every known program has an explicit icon; no generic executable fallback.
        # fx-iconaudit (owner 2026-11-19): no two programs, disk tools or the bundled DOS games' icon share one.
        owners = {}
        for obj, tango in table.items():
            if obj.startswith(("program:", "tool:")) and not obj.endswith(":*") or obj == "menu:game":
                self.assertNotEqual(tango, table["type:executable"], obj)
                owners.setdefault(tango, []).append(obj)
        self.assertEqual({t: o for t, o in owners.items() if len(o) > 1}, {})
        for obj, tango in table.items():
            if tango == "ciuki":
                self.assertTrue(obj.endswith((":computer", ":about", ":start")), obj)
        print(f"PASS icon map: {len(lines)} objects resolve at 16/22/32/48; every /Programs program mapped; identity = portrait")

    def test_shell_tables_match_icon_map(self):
        """One icon per object (owner feedback 2026-10-12: the icon set must not change from screen to screen): the
        shell's program table, Start menu rows, desktop icons and games use the Tango names of icon_map.c, which
        Files (/Programs) and Task Manager use for the same programs."""
        table = {l.split()[0]: l.split()[1] for l in self.harness("map", env={"ICONS_STORE": str(self.assets.store())}).splitlines()}
        shell = (ROOT / "apps/desktop/shell.c").read_text()
        catalog = (ROOT / "apps/desktop/catalog.h").read_text()
        # fx-iconaudit: every programs[] row, its sixth field the seeded Start Menu group (NULL: no shortcut).
        programs = re.findall(r'\{"(\w+)", (?:N_\()?"[^"]+"\)?, "([a-z-]+)", "(?:programs|accessories|communications|entertainment|developer|system-tools|games|hidden)", (?:NULL|"[^"]*"), (?:NULL|"[^"]*")\}', shell)
        accessories = re.findall(r'\{"(\w+)", "[^"]+", "([a-z-]+)", [01], "[^"]*"\}', catalog)
        self.assertEqual(len(set(programs)), 54)  # fx-area-selftest: hidden Area Self-Test row (one icon, program:areatest in icon_map.c); fx-iconaudit: every row (entertainment and hidden ones too, Sound Recorder and Network Neighborhood and Sharing added); fx-bc-ux1 Welcome; fx-bc-net7 Mail and News and Telnet; integration Programs, G27/G30 tools, Disk Management, Briefcase, Phone Dialer (fx-tapi) and Direct Cable Connection (fx-net-scope)
        self.assertEqual(len(accessories), 37)  # fx-hosttriage: Mail and News and Telnet (fx-bc-net7); fx-bc-ux1 Update and Welcome; integration accessories, G27/G30 tools, Media Player, Quick View, Disk Management, Briefcase, Network Neighborhood and Direct Cable Connection
        for name, tango in programs + accessories:
            self.assertEqual(tango, table[f"program:{name}"], name)
        # f6-19: native application records (name, label, Tango icon, description) agree
        # with the shell's menu row (Programs root) and the icon map; NetSurf is the browser.
        applications = re.findall(r'\{"(\w+)", "([^"]+)", "([a-z-]+)", "([^"]+)"\},', catalog.split("desk_applications[]", 1)[1].split("};", 1)[0])
        self.assertEqual(applications, [("netsurf", "NetSurf", "internet-web-browser", "Web browser")])
        rows_by_name = {m[0]: m for m in re.findall(r'\{"(\w+)", (?:N_\()?"([^"]+)"\)?, "([a-z-]+)", "(programs|accessories|developer|system-tools|games)", (?:NULL|"[^"]*"), (?:NULL|"[^"]*")\}', shell)}
        for name, label, tango, _ in applications:
            self.assertEqual(rows_by_name[name], (name, label, tango, "programs"), name)
            self.assertEqual(table[f"program:{name}"], tango, name)
        games = re.findall(r'\{"[^"]+", "[^"]+", "[^"]+", "([a-z-]+)", [01]\}', catalog)
        self.assertEqual(len(games), 5)  # Four existing demos plus Duke Nukem 3D
        self.assertEqual(set(games), {table["menu:game"]})
        # Keep the final literal fallback for renamed desktop objects and
        # quoted ternary labels such as Magnifier (on) / Magnifier.
        rows = dict(re.findall(r'item\(m,\s*(?:[^,\n]+:\s*)?"([^"]+)",\s*"([a-z-]+)"', shell))
        # fx-l10n: fixed items carry their accelerator in the (translatable) label: item_text(m, C_("menu:x", "&Label"), "icon", ...).
        rows.update((re.sub(r"&(&?)", r"\1", label), icon) for label, icon in
                    re.findall(r'item_text\(m,\s*C_\("[^"]+",\s*"([^"]+)"\),\s*"([a-z-]+)"', shell))
        rows.update(re.findall(r'item\(m,\s*(?:[^,\n]+:\s*)?_\("([^"]+)"\),\s*"([a-z-]+)"', shell))
        settings=(ROOT / "apps/desktop/settings_catalog.h").read_text()
        applets=re.findall(r'\{CP_\w+, CP_CAT_\w+, "[^"]+", "([^"]+)", "([a-z-]+)"\}',settings)
        # sec-user-04: Users and Passwords merged into User Accounts (contract 7.1; "passwords" is a launch alias).
        self.assertEqual(len(applets),33)  # fx-updatedist: CiukiOS Update; fx-cardbus: PC Card (PCMCIA), Hardware and Sound; fx-cpia/cpia3 (one topic per applet): Display, Desktop Themes, Visual Effects, Fonts, Printers, Accessibility Wizard, Desktop Web, Default Programs, Device Manager, Drivers and Performance join the 21 that follow: Display, Taskbar, Sounds, Multimedia, Keyboard, Mouse, Game controllers, Accessibility, Date/Time, Regional, Internet, Network, Modems, Telephony (fx-tapi), Power, Storage, Add Hardware, Add/Remove Programs, User Accounts, Notifications (fx-notify), System
        rows.update(applets)
        objects = {"Programs": "menu:programs", "Documents": "menu:documents", "Settings": "menu:settings", "Help": "menu:help",
                   "Run...": "menu:run", "Shut Down...": "menu:shutdown", "Control Panel": "menu:control-panel", "My Documents": "place:home",
                   "Add/Remove Programs": "settings:installer", "Display": "settings:display", "Mouse": "settings:mouse", "Keyboard": "settings:keyboard",
                   "System Sounds": "settings:sound", "Accessibility Options": "settings:accessibility", "Date and Time": "settings:date-time", "Task Manager": "program:tasks",
                   "Keyboard Shortcuts": "settings:shortcuts", "Refresh": "action:refresh", "Properties": "action:properties",
                   "Close\\tAlt+F4": "action:stop", "About CiukiOS": "menu:about"}
        for label, obj in objects.items():
            self.assertEqual(rows[label], table[obj], label)
        for label in ("System Tools", "Accessories", "Games", "Developer"):   # program groups use the folder icon (Windows 98)
            self.assertEqual(rows[label], table["place:folder"], label)
        # G19: the icon argument may be a setting-dependent expression (My Documents, Recycle Bin): the default is the last literal.
        icons = dict(re.findall(r'icon_add\(d,\s*(?:_\()?"([^"]+)"\)?,\s*"[^"]*",\s*[^;]*?"([a-z-]+)"\s*,\s*SH_ACT_', shell))
        # f2-42: three fixed icons precede the real Desktop folder entries.
        # f4-07: Pictures is an optional shortcut after those entries.
        self.assertEqual(set(icons) - {"Pictures"}, {"My Computer", "My Documents", "Recycle Bin", "Network Neighborhood"})
        if "Pictures" in icons:
            self.assertEqual(icons["Pictures"], table["place:folder"])
            self.assertRegex(shell, r'(?s)if \(d->pictures_exists\) \{.*?icon_add\(d,\s*_\("Pictures"\),\s*"files",\s*path,\s*"folder"')   # G19: under the profile's Documents
        for label, obj in {"My Documents": "place:home", "Recycle Bin": "place:trash", "Network Neighborhood": "place:network"}.items():
            self.assertEqual(icons[label], table[obj], label)
        # fx-regcase: the shortcut extension is found by the registry's folding (ciuki_reg_suffix); a
        # name that is only ".lnk" is not a shortcut (lnk>e->name, the former strlen(e->name)>4).
        self.assertIn('const char *lnk=ciuki_reg_suffix(e->name,".lnk");', shell)
        self.assertIn('e->meta.type==FM_DIR ? "folder" : lnk && lnk>e->name ? "emblem-symbolic-link" : e->meta.exec ? du_icon_file(e->name,0,1) : desk_document_icon(e->name,cat)', shell)
        # fx-iconaudit: a document keeps its type's icon; only a type without one shows its default program's.
        self.assertIn('return cat && type==du_icon_name("type:unknown") ? cat->tango : type;', shell)
        self.assertEqual(icons["My Computer"], "ciuki-computer")    # identity: Tango computer with the approved portrait
        # The shell draws only store sizes: menus and the taskbar 16, dialogs and Alt+Tab 32, desktop icons 48.
        self.assertIn("#define SH_DESKTOP_ICON 48", shell)
        self.assertIn("m->icon = 16;", shell)
        calls = []
        for m in re.finditer(r"desk_shell_icon\(", shell):
            depth, at = 1, m.end()
            while depth:
                depth += {"(": 1, ")": -1}.get(shell[at], 0); at += 1
            args = shell[m.end():at - 1]
            if not args.startswith("const char"):                 # the definition
                calls.append((args[:args.rindex(",")].strip(), args[args.rindex(",") + 1:].strip()))
        # Only the identity portrait ("ciuki") is drawn at other sizes (Ciuki button 18, banner and badges 20).
        sizes = {size for name, size in calls if name != '"ciuki"'}
        # G23 scales the taskbar and tray sizes with the DPI (icon_size, SH_TRAY_ICON_SIZE); the drag image uses the 48 px store size.
        self.assertEqual(sizes - {"16", "32", "48", "SH_DESKTOP_ICON", "SH_TRAY_ICON_SIZE", "icon_size", "m->icon", "size"}, set(), calls)
        print(f"PASS shell/map coherence: {len(programs) + len(accessories)} program rows, {len(objects)} menu rows, desktop icons")

    def test_lookup_rules(self):
        probe = lambda name, size: self.harness("probe", name, size).splitlines()[0]
        self.assertTrue(probe("folder", 16).startswith("OK "))
        self.assertEqual(probe("places/folder", 22), probe("folder", 22))
        self.assertEqual(probe("actions/folder", 16), "NULL")
        self.assertEqual(probe("folder", 24), "NULL")
        self.assertEqual(probe("no-such-icon", 16), "NULL")
        self.assertTrue(probe("process-working-01", 48).startswith("OK "))
        src = (ROOT / "apps/libdeskui/icon_map.c").read_text()
        self.assertIn('{"type:*", "text-x-generic-template"}', src)

    def test_lazy_io_and_memory(self):
        """A directory lookup reads no pixel data; repeated icons do no I/O."""
        import struct
        out = self.harness("stats")
        rows = {r["phase"]: r for line in out.splitlines() if line.startswith("ICONS ")
                for r in [dict(item.split("=", 1) for item in line.split()[1:])]}
        directory_bytes = struct.unpack_from("<I", self.data, 36)[0]
        self.assertEqual(int(rows["directory"]["store_bytes"]), directory_bytes)
        off, length = self.image_span("folder", 32)
        self.assertGreater(off, directory_bytes)
        self.assertEqual(int(rows["folder"]["store_bytes"]), directory_bytes + length)
        self.assertEqual(int(rows["portrait"]["portrait_bytes"]), 262144)
        self.assertIn("PASS lazy cache", out)
        print(out.strip())

    def test_async_icon_storage_isolation(self):
        binary=self.folder/'icons-async'
        subprocess.run([*FLAGS,'-pthread','-I',str(ROOT/'apps/libdeskui'),
                        '-I',str(ROOT/'src/kernel/include'),'-include',str(ROOT/'tests/host/desktop/replay_base.h'),
                        str(ROOT/'tests/host/desktop/icons_async_test.c'),str(ROOT/'apps/libdeskui/icons.c'),
                        '-Wl,--wrap=pread,--wrap=pthread_create','-o',str(binary)],check=True,env=self.env)
        for mode in ('normal','fail'):
            result=subprocess.run([str(binary),str(self.baseline),str(self.assets.portrait()),mode],
                                  capture_output=True,text=True,env=self.env,timeout=15)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            if mode=='normal':
                rgba=self.icons.parse_store(self.data)['drive-optical'][48]
                expected=2166136261
                for i in range(0,len(rgba),4):
                    for b in (rgba[i+2],rgba[i+1],rgba[i],rgba[i+3]): expected=((expected^b)*16777619)&0xffffffff
                self.assertIn(f'hash={expected:08x}',result.stdout)
            print(result.stdout.strip())

    def test_positional_read_boundaries(self):
        normal = self.harness("probe", "folder", 32)
        self.assertEqual(self.harness("probe", "folder", 32,
                                     env={"ICONS_IO_LIMIT": "17", "ICONS_IO_INTERRUPT": "1"}), normal)
        # Premature EOF in the directory refuses the store. EOF in pixel data
        # refuses that icon, while the valid directory remains available.
        self.assertEqual(self.harness("probe", "folder", 32,
                                      env={"ICONS_IO_EOF_AT": "48"}), "NULL\nCOUNT 0\n")
        off, _ = self.image_span("folder", 32)
        self.assertEqual(self.harness("probe", "folder", 32,
                                      env={"ICONS_IO_EOF_AT": str(off)}), "NULL\nCOUNT 246\n")

    def image_span(self, name, size):
        """(offset, length) of the stored pixels of name at size, from the header and tables."""
        import struct
        count, images = struct.unpack_from("<HH", self.data, 12)
        names_off, images_off, strings_off = struct.unpack_from("<III", self.data, 20)
        data_off = struct.unpack_from("<I", self.data, 36)[0]
        for k in range(count):
            n, _, *slots = struct.unpack_from("<II4H", self.data, names_off + 16 * k)
            end = self.data.index(b"\0", strings_off + n)
            if self.data[strings_off + n:end] == name.encode():
                _, encoding, _, off, length, _ = struct.unpack_from("<BBHIII", self.data, images_off + 16 * slots[SIZES.index(size)])
                self.assertEqual(encoding, 0)
                return data_off + off, length
        raise KeyError(name)

    def test_corrupt_store_rejected(self):
        bad = self.folder / "bad.cis"
        def probe(data, name="folder", size=16):
            bad.write_bytes(data)
            out = self.harness("probe", name, size, env={"ICONS_STORE": str(bad)}).split()
            return out[0], out[-1]
        self.assertEqual(probe(self.data), ("OK", "246"))
        self.assertEqual(probe(b"X" + self.data[1:]), ("NULL", "0"))          # magic
        self.assertEqual(probe(self.data[:-1]), ("NULL", "0"))                # truncated
        self.assertEqual(probe(self.data + b"\0"), ("NULL", "0"))             # trailing bytes
        header = bytearray(self.data)
        header[24] ^= 1                                                       # images offset
        self.assertEqual(probe(bytes(header)), ("NULL", "0"))
        off, length = self.image_span("folder", 32)
        damaged = bytearray(self.data)
        damaged[off + length // 2] ^= 0x10                                    # pixels of folder at 32 px
        damaged = bytes(damaged)
        self.assertEqual(probe(damaged, "folder", 32)[0], "NULL")            # FNV-1a check rejects it
        self.assertEqual(probe(damaged, "folder", 48)[0], "NULL")            # derived from the 32 px image
        self.assertEqual(probe(damaged, "folder", 16)[0], "OK")
        self.assertEqual(probe(damaged, "edit-copy", 32)[0], "OK")
        print("PASS corrupt stores: bad magic/layout/length rejected; a damaged image fails alone (checksum)")

    def test_licence_notice_kept(self):
        copying = (ROOT / "assets/icons/upstream/COPYING").read_bytes()
        self.assertEqual(hashlib.sha256(copying).hexdigest(), COPYING_SHA256)
        self.assertIn(b"Public Domain", copying)
        authors = (ROOT / "assets/icons/upstream/AUTHORS").read_text()
        for author in AUTHORS:
            self.assertIn(author, authors)
            self.assertIn(author, self.icons.NOTICE)
        readme = (ROOT / "assets/icons/README.md").read_text()
        self.assertIn(self.icons.ARCHIVE_SHA, readme)
        self.assertIn("Public Domain", readme)
        self.assertIn(STORE_SHA256, readme)
        self.assertIn("Public Domain", self.icons.NOTICE)
        self.assertIn(self.icons.ARCHIVE_SHA, self.icons.NOTICE)
        self.assertEqual(self.icons.parse_store(self.data)[""]["notice"], self.icons.NOTICE)
        self.assertEqual(self.harness("notice").strip(), self.icons.NOTICE)
        build = load("test_icons_build", ROOT / "apps/desktop/build_desktop.py")
        self.assertEqual(build.ICON_NOTICES["TANGO.TXT"], "upstream/COPYING")
        print("PASS licence: COPYING (Public Domain) and AUTHORS kept, notice in the store and shipped as /system/icons/TANGO.TXT")

    def test_contact_sheet(self):
        lines = [l.split() for l in self.harness("map", env={"ICONS_STORE": str(self.assets.store())}).splitlines()]
        cells, groups = [], {}
        for obj, tango, *_ in lines:
            if obj.startswith("type:."):
                groups.setdefault(tango, []).append(obj[5:])
            elif not obj.endswith(":*"):
                cells.append((obj, obj))
        for tango, extensions in groups.items():
            cells.append(("type: " + " ".join(extensions), f"type:{extensions[0]}"))
        listing = self.folder / "sheet.txt"
        listing.write_text("".join(f"{label}\t{obj}\n" for label, obj in cells))
        ppm = self.folder / "contact-sheet-32.ppm"
        stdout = self.harness("sheet", listing, ppm, env={"ICONS_STORE": str(self.assets.store())})
        self.assertIn(f"SHEET cells={len(cells)} missing=0", stdout)
        target = ROOT / "build/host/icons/contact-sheet-32.png"
        write_png(ppm, target)
        print(f"PASS contact sheet: {len(cells)} mapped objects at 32 px -> {target}")


def write_png(ppm, target):
    """P6 PPM -> 8-bit RGB PNG (https://www.w3.org/TR/png/), standard library only."""
    import struct
    import zlib
    data = ppm.read_bytes()
    magic, width, height, depth = data.split(maxsplit=4)[:4]
    assert magic == b"P6" and depth == b"255"
    width, height = int(width), int(height)
    pixels = data[len(data) - width * height * 3:]
    raw = b"".join(b"\0" + pixels[y * width * 3:(y + 1) * width * 3] for y in range(height))
    chunk = lambda kind, body: struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
                       chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


class StartupIconTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from . import icon_assets
        (ROOT / 'build/host').mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='startup-icons-', dir=ROOT / 'build/host')
        cls.folder = Path(cls.temp.name)
        cls.atlas = cls.folder / 'startup.cia'
        cls.icons = icon_assets.load('startup_icons', ROOT / 'apps/desktop/system_icons.py')
        cls.data = cls.icons.startup_atlas()
        cls.binary = cls.folder / 'probe'
        # Match this repository runner's existing ASan/UBSan environment.
        cls.env = dict(os.environ, TMPDIR=cls.temp.name, ASAN_OPTIONS='detect_leaks=0')
        cls.flags = [f'-DDU_ICON_STORE_PATH="{icon_assets.store()}"',
                     f'-DDU_ICON_PORTRAIT_PATH="{icon_assets.portrait()}"',
                     f'-DDU_ICON_STARTUP_PATH="{cls.atlas}"']
        subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
            '-Wl,--gc-sections', '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
            '-I', str(ROOT / 'src/kernel/include'), *cls.flags,
            str(ROOT / 'tests/host/desktop/startup_icons_test.c'), str(ROOT / 'apps/libdeskui/icons.c'),
            str(ROOT / 'tests/host/desktop/icon_io.c'), '-Wl,--wrap=pread,--wrap=calloc',
            '-o', str(cls.binary)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def probe(self, name, size, legacy=False, env=None):
        result = subprocess.run([str(self.binary), name, str(size), *(['legacy'] if legacy else [])],
            capture_output=True, text=True, env={**self.env, **(env or {})}, timeout=10)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        lines = result.stdout.splitlines()
        return lines[0], dict(pair.split('=') for pair in lines[1].split())

    def setUp(self):
        self.atlas.write_bytes(self.data)

    def test_warmed_atlas_survives_mailbox_allocation_failure(self):
        for name, size in (('ciuki', 16), ('folder', 22)):
            with self.subTest(name=name, size=size):
                result = subprocess.run([str(self.binary), name, str(size)], capture_output=True, text=True,
                    env={**self.env, 'ICONS_MAILBOX_FAILURE': '1'}, timeout=10)
                self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
                self.assertIn('PASS fx-uiperf round 5 mailbox failure', result.stdout)

    def test_exact_pixels_and_read_budget(self):
        self.assertEqual(self.data, self.icons.startup_atlas())
        count = struct.unpack_from('<I', self.data, 12)[0]
        self.assertLessEqual(len(self.data), 256 * 1024)
        for i in range(count):
            name, size, _, _, _ = struct.unpack_from('<64sIIII', self.data, 32 + 80 * i)
            name = name.split(b'\0')[0].decode()
            with self.subTest(name=name, size=size):
                actual, stats = self.probe(name, size)
                expected, _ = self.probe(name, size, legacy=True)
                self.assertEqual(actual, expected)
                self.assertEqual((stats['reads'], stats['portrait'], stats['decoded']), ('3', '0', '0'))
                self.assertEqual(int(stats['bytes']), struct.unpack_from('<I', self.data, 16)[0] + size*size*4)
                self.assertLessEqual(int(stats['heap']), 256 * 1024)
        print(f'PASS startup atlas: {count} exact legacy images, {len(self.data)} bytes total; three reads per requested image, warm hits issue no I/O')

    def test_guest_read_limit_and_miss_before_hit(self):
        directory = struct.unpack_from('<I', self.data, 16)[0]
        expected, _ = self.probe('ciuki', 16, legacy=True)
        actual, stats = self.probe('ciuki', 16, env={'ICONS_IO_LIMIT': '65536'})
        self.assertEqual(actual, expected)
        self.assertEqual((stats['reads'], int(stats['bytes']), stats['portrait'], stats['decoded']),
                         ('3', directory + 16*16*4, '0', '0'))
        # Both an absent name and an absent size must avoid pixel allocation/I/O.
        for name, size in (('applications-games', 32), ('folder', 48), ('places/folder', 16)):
            with self.subTest(name=name, size=size):
                expected, legacy = self.probe(name, size, legacy=True)
                actual, miss = self.probe(name, size, env={'ICONS_IO_LIMIT': '65536'})
                self.assertEqual(actual, expected)
                overhead = 0 if '/' in name else directory
                self.assertEqual(int(miss['bytes'])-int(legacy['bytes']), overhead)
                self.assertEqual(int(miss['heap'])-int(legacy['heap']), overhead)
                self.assertEqual(int(miss['reads'])-int(legacy['reads']), 0 if '/' in name else 2)
                self.assertEqual(miss['fds'], legacy['fds'])
        result = subprocess.run([str(self.binary), 'applications-games', '32'], capture_output=True, text=True,
            env={**self.env, 'ICONS_IO_LIMIT': '65536', 'ICONS_NEXT_HIT': '1'}, timeout=10)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        lines = result.stdout.splitlines()
        before = dict(pair.split('=') for pair in lines[1].split())
        after = dict(pair.split('=') for pair in lines[2].split())
        self.assertEqual(after['next'], self.probe('ciuki', 16, legacy=True)[0])
        self.assertEqual(int(after['reads'])-int(before['reads']), 1)
        self.assertEqual(int(after['bytes'])-int(before['bytes']), 16*16*4)
        self.assertEqual(int(after['heap'])-int(before['heap']), 16*16*4)
        self.assertEqual(after['decoded'], before['decoded'])
        result = subprocess.run([str(self.binary), 'applications-games', '32'], capture_output=True, text=True,
            env={**self.env, 'ICONS_IO_LIMIT': '65536', 'ICONS_NEXT_HIT': '1', 'ICONS_REMOVE_ATLAS': '1'}, timeout=10)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        after = dict(pair.split('=') for pair in result.stdout.splitlines()[2].split())
        self.assertEqual(after['next'], self.probe('ciuki', 16, legacy=True)[0])
        self.assertEqual(after['portrait'], '262144')  # failed reopen uses original loader
        print('PASS guest atlas: one range per icon under the 64 KiB cap; misses retain only directory; later hit loads its pixels once')

    def test_missing_corrupt_and_uncached_fallbacks(self):
        expected, _ = self.probe('ciuki', 16, legacy=True)
        self.atlas.unlink()
        self.assertEqual(self.probe('ciuki', 16)[0], expected)
        for offset, value in ((0, 0), (8, 2), (12, 129), (16, 0), (20, 0), (24, 1),
                              (32 + 64, 65535), (32 + 68, 1), (32 + 76, 1)):
            broken = bytearray(self.data)
            struct.pack_into('<I', broken, offset, value)
            self.atlas.write_bytes(broken)
            self.assertEqual(self.probe('ciuki', 16)[0], expected)
        for data in (b'', self.data[:31], self.data[:-1], bytes(256 * 1024 + 1)):
            self.atlas.write_bytes(data)
            self.assertEqual(self.probe('ciuki', 16)[0], expected)
        for kind in ('unterminated', 'duplicate'):
            broken = bytearray(self.data)
            if kind == 'unterminated':
                broken[32:96] = b'x' * 64
            else:
                broken[112:180] = broken[32:100]  # duplicate name/size, retain the next pixel offset
            self.atlas.write_bytes(broken)
            self.assertEqual(self.probe('ciuki', 16)[0], expected)
        # A valid envelope with damaged pixels falls back for that image.
        broken = bytearray(self.data)
        name, size, offset, _, _ = struct.unpack_from('<64sIIII', broken, 32)
        name = name.split(b'\0')[0].decode()
        broken[offset] ^= 1
        self.atlas.write_bytes(broken)
        self.assertEqual(self.probe(name, size)[0], self.probe(name, size, legacy=True)[0])
        self.atlas.write_bytes(self.data)
        for name, size in (('folder', 48), ('places/folder', 16), ('applications-games', 32)):
            self.assertEqual(self.probe(name, size)[0], self.probe(name, size, legacy=True)[0])
        print('PASS startup atlas: missing, truncated, oversized, corrupt metadata/pixels and uncached icons use the original loader')

    def test_short_interrupted_reads_and_payload_manifest(self):
        expected, _ = self.probe('ciuki', 16)
        actual, stats = self.probe('ciuki', 16, env={'ICONS_IO_LIMIT': '257', 'ICONS_IO_INTERRUPT': '1'})
        self.assertEqual(actual, expected)
        self.assertGreater(int(stats['reads']), 1)
        files = self.icons.payloads()
        self.assertEqual(files['startup.cia'], self.data)
        self.assertEqual(set(files), set(self.icons.output_names()) | {'tango.cis'})
        self.assertEqual(json.loads(files['MANIFEST.JSON'])['startup_sha256'], self.icons.sha(self.data))
        print('PASS startup atlas: interrupted/short reads, image payload inclusion and manifest SHA-256')



if __name__ == "__main__":
    unittest.main()
