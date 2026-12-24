"""fx-resize: every resizable native window laid out at its minimum, default and maximised (1024x768) sizes.

Each case builds the real widget tree of one window with fixture data and runs resize_audit.h's checks (nothing
cut, overlapping or stranded; the status bar's size grip; the default layout restored), plus the toolkit's own
proportional-layout unit test. Frames are written as PNG review copies when CIUKI_RESIZE_SHOTS names a folder
(docs/validation/fx-resize.md lists the reviewed set).
"""
# SPDX-License-Identifier: MIT
import importlib.util
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
FLAGS = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
         "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]
TOOLKIT = ["apps/libdeskui/draw.c", "apps/libdeskui/widgets.c", "apps/libdeskui/list.c",
           "apps/libdeskui/menu.c", "apps/libdeskui/dialog.c", "apps/libdeskui/controls.c", "apps/libdeskui/commdlg.c",
           "apps/libdeskui/textarea.c", "apps/desktop/compositor.c", "apps/desktop/theme.c"]
BASE_INCLUDES = ["apps/libdeskui", "apps/desktop", "src/kernel/include", "tests/host/desktop"]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


ICONS = load("resize_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")

# name -> (sources, extra include folders[, extra compiler flags: defines, libraries]). The include OVERLAY is a
# scratch folder holding only the SDK's <ciuki/...> headers (sdk/sysroot-overlay/include/ciuki), searched first, as
# the apps' own drivers link it.
OVERLAY = "@sysroot-ciuki"
# The source LUA stands for the pinned Lua 5.4.8 sources (build/downloads/newlib, apps/lua/build_lua.py), compiled in
# as tests/host/desktop/test_terminal.py does.
LUA = "@lua-5.4.8"
# The source FREETYPE stands for the host FreeType library and its headers (sdk/freetype/build.py), linked as the
# Control Panel's own host fixtures do (tests/host/desktop/test_control_incremental.py).
FREETYPE = "@freetype"
# The source CHANNEL stands for a scratch include folder holding only the SDK's <ciuki/channel.h> and <ciuki/surface.h>,
# as tests/host/desktop/test_files_keys.py builds Files.
CHANNEL = "@ciuki-channel"
# The source MAILKIT stands for Mail's model units and their TLS and charset inputs (BearSSL, the CA anchors and
# libparserutils), taken from tests/host/desktop/test_mail.py so the window builds as its own test builds it.
MAILKIT = "@mail"
# The source SERIALKIT stands for the Serial Terminal's units as tests/host/desktop/test_games.py builds them (TAPI,
# the registry adapter, libprint).
SERIALKIT = "@serial"
POINTPRINT = load("resize_pointprint", ROOT / "tests/host/pointprint_sources.py").POINTPRINT
REPLAY = ["-include", str(ROOT / "tests/host/desktop/replay_base.h")]
CASES = {
    "layout": (["tests/host/desktop/resize_layout_test.c"], []),
    "tasks": (["apps/tasks/model.c", "apps/tasks/view.c", "tests/host/desktop/resize_tasks_test.c"], ["apps/tasks"]),
    "ciuknote": (["apps/ciuknote/app.c", "apps/ciuknote/doc.c", "tests/host/desktop/resize_ciuknote_test.c"],
                 ["apps/ciuknote"], ["-Wno-macro-redefined"]),
    "wordpad": (["apps/wordpad/rich.c", "apps/wordpad/rtf.c", "apps/wordpad/layout.c", "apps/wordpad/objects.c",
                 "apps/wordpad/ole.c", "apps/wordpad/msword.c", "apps/wordpad/write.c", "apps/wordpad/export.c",
                 "apps/wordpad/links.c", "apps/wordpad/linksrc.c", "apps/wordpad/app.c", "apps/wordpad/image.c",
                 "apps/libdeskui/metafile.c", "apps/ciuknote/doc.c", "apps/libdeskui/recent.c", "apps/libdeskui/keymap.c",
                 "apps/libdeskui/mediaobj.c", "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c",
                 "apps/desktop/protocol.c", "apps/libprint/print.c", "tests/host/desktop/print_spawn_stub.c",
                 "apps/libprint/render.c", "tests/host/desktop/resize_wordpad_test.c"],
                ["apps/wordpad"], ["-Wno-macro-redefined", "-lm", "-pthread"]),
    "paint": (["apps/paint/paint.c", "apps/paint/io.c", "apps/paint/stb.c", "apps/paint/xform.c", "apps/desktop/protocol.c",
               "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "tests/host/desktop/resize_paint_test.c"],
              ["apps/paint"], ["-DCIUKI_SYSTEM_CLIPBOARD=1", "-lm"]),
    "regedit": (["apps/regedit/app.c", "apps/regedit/cmdline.c", "apps/regedit/windows.c",
                 *sorted(str(p.relative_to(ROOT)) for p in (ROOT / "sdk/libreg").glob("*.c")),
                 "tests/host/desktop/resize_regedit_test.c"],
                [OVERLAY, "apps/regedit"], ["-Wno-macro-redefined"]),
    "music": (["apps/music/view.c", "apps/accessories/acc.c", "apps/libdeskui/recent.c", "apps/libdeskui/keymap.c",
               "tests/host/desktop/resize_music_test.c"],
              [OVERLAY, "apps/accessories"], ["-Wno-macro-redefined", "-pthread", "-lm"]),
    "mplayer": (["apps/mplayer/model.c", "apps/libdeskui/mediaobj.c", "apps/accessories/acc.c", "apps/libdeskui/recent.c",
                 "apps/libdeskui/keymap.c", "tests/host/desktop/resize_mplayer_test.c"], ["apps/accessories"]),
    "help": ([*("apps/accessories/" + n for n in ("help_topics.c", "help_view.c", "help_navigation.c", "help_wizard.c",
                                                 "helpfile.c", "help_hlp.c", "help_chm.c", "help_markup.c", "help_render.c",
                                                 "viewer_stb.c", "acc.c")),
              "sdk/win32/lz32/mspack/chmd.c", "sdk/win32/lz32/mspack/lzxd.c", "apps/libdeskui/recent.c",
              "apps/libdeskui/keymap.c", "tests/host/desktop/resize_help_test.c"],
             ["apps/accessories", "sdk/win32/lz32/mspack"], ["-DHAVE_INTTYPES_H=1", "-DSIZEOF_OFF_T=8", "-lm"]),
    "logview": (["apps/accessories/logview_model.c", "apps/accessories/logview_view.c", "apps/accessories/acc.c",
                 "apps/libdeskui/recent.c", "apps/libdeskui/keymap.c", "tests/host/desktop/resize_logview_test.c"],
                ["apps/accessories"], ["-lm"]),
    "quickview": (["apps/accessories/quickview_model.c", "apps/accessories/quickview_view.c",
                   "apps/accessories/quickview_version.c", "apps/accessories/viewer_model.c", "apps/accessories/viewer_stb.c",
                   "apps/accessories/acc.c", "apps/libdeskui/recent.c", "apps/libdeskui/keymap.c",
                   "tests/host/desktop/resize_quickview_test.c"], ["apps/accessories"], ["-lm"]),
    "viewer": ([*("apps/accessories/" + n for n in ("viewer_model.c", "viewer_view.c", "viewer_wang.c", "viewer_stb.c",
                                                   "scan.c", "wallpaper.c", "acc.c")),
                "apps/desktop/settings.c", "apps/desktop/protocol.c", "apps/libdeskui/recent.c", "apps/libdeskui/keymap.c",
                "tests/host/desktop/resize_viewer_test.c"], ["apps/accessories"], ["-lm"]),
    "briefcase": (["apps/accessories/briefcase.c", "apps/accessories/briefcase_view.c", "apps/accessories/acc.c",
                   "apps/files/model.c", "apps/files/vfs.c", "apps/files/smb_client.c", "src/kernel/lib/sha256.c",
                   "apps/libdeskui/recent.c", "apps/libdeskui/keymap.c", "tests/host/desktop/resize_briefcase_test.c"],
                  # vfs.c asks for _DEFAULT_SOURCE (realpath, fx-isofollow 418b7d720); the forced replay header includes the
                  # host headers before it. _XOPEN_SOURCE=700 declares realpath (realpath(3)) and, unlike _DEFAULT_SOURCE on glibc
                  # 2.44, leaves _POSIX_C_SOURCE at the 200809L that model.c and transfer.c define themselves.
                  ["apps/accessories"], ["-D_XOPEN_SOURCE=700", "-Wno-macro-redefined",
                                         "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-lm", "-pthread"]),
    "sysmon": (["apps/systools/sysinfo.c", "apps/systools/resmeter.c", "apps/systools/monitor.c", "apps/systools/sysinfo_view.c",
                "apps/systools/sysmon_view.c", "apps/systools/resmeter_view.c", "tests/host/desktop/resize_sysmon_test.c"],
               ["apps/systools"]),
    "sysinfo": (["apps/systools/sysinfo.c", "apps/systools/resmeter.c", "apps/systools/monitor.c", "apps/systools/sysinfo_view.c",
                 "apps/systools/sysmon_view.c", "apps/systools/resmeter_view.c", "tests/host/desktop/resize_sysinfo_test.c"],
                ["apps/systools"]),
    "terminal": ([*(f"apps/terminal/{n}.c" for n in ("app", "core", "admin", "admin_users", "admin_system", "settings",
                                                     "console", "console_io", "commands", "format", "script", "lua")),
                  "apps/tasks/model.c", "apps/files/model.c", "apps/desktop/power_policy.c", "apps/desktop/settings.c",
                  "apps/desktop/sounds.c", "apps/desktop/console_bridge.c", "tests/host/desktop/fake_vfs.c", LUA,
                  "tests/host/desktop/resize_terminal_test.c"], [], ["-DLUA_COMPAT_5_3", "-lm"]),
    "control": (["tests/host/desktop/resize_control_test.c", "apps/control/app.c", "apps/libprint/netware_config.c",
                 "apps/libprint/pointprint_nds_name.c", "src/kernel/lib/sha256.c", "apps/desktop/power_policy.c",
                 "apps/systools/devctl.c", "apps/systools/profiles.c", "apps/control/driver_pack_ui.c",
                 "apps/control/display.c", "apps/control/fonts.c", "sdk/libfont/font.c", "apps/libdeskui/text_ttf.c",
                 *(f"apps/desktop/{n}.c" for n in ("protocol", "settings", "sounds", "wallpaper", "image")), FREETYPE],
                ["apps/control"], [*REPLAY, "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                                   "-I", str(ROOT / "sdk/win32/include"), "-pthread", "-lm"]),
    "printers": (["tests/host/desktop/resize_printers_test.c", "apps/desktop/settings.c", "apps/libprint/print.c",
                  "tests/host/desktop/print_spawn_stub.c", "apps/libprint/dialog.c", "apps/libprint/render.c",
                  "apps/files/model.c", "apps/accessories/acc.c", "apps/accessories/viewer_model.c",
                  "apps/accessories/viewer_stb.c", "apps/desktop/protocol.c",
                  *POINTPRINT, FREETYPE],
                 ["apps/printers"], [*REPLAY, "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                                     "-DHAVE_INTTYPES_H=1", "-I", str(ROOT / "sdk/win32/include"),
                                     "-I", str(ROOT / "sdk/win32/lz32/mspack"), "-I", str(ROOT / "third_party/bearssl/inc"),
                                     "-I", str(ROOT / "third_party/bearssl/src"), "-Wno-sign-compare",
                                     "-Wno-implicit-fallthrough", "-pthread", "-lm"]),
    "files": (["tests/host/desktop/resize_files_test.c", "tests/host/desktop/fake_vfs.c", "apps/files/model.c",
               "apps/files/transfer.c", "apps/desktop/settings.c", "@ciuki-channel"], ["apps/files"], ["-pthread"]),
    "mail": (["tests/host/desktop/resize_mail_test.c", "apps/mail/mail_view.c", "apps/mail/mail_print.c", "apps/libprint/print.c",
              "tests/host/desktop/print_spawn_stub.c", "apps/libprint/render.c", "apps/libprint/dialog.c", MAILKIT],
             [OVERLAY, "apps/accessories"], [*REPLAY, "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"), "-pthread", "-lm"]),
    "games": (["apps/games/solitaire_model.c", "apps/games/solitaire_view.c", "apps/games/freecell_model.c",
               "apps/games/freecell_view.c", "apps/games/hearts_model.c", "apps/games/hearts_view.c", "apps/games/cards.c",
               "apps/accessories/acc.c", "tests/host/desktop/resize_games_test.c"],
              ["apps/games", "apps/accessories"], ["-lm", "-pthread"]),
    "schedtask": (["tests/host/desktop/resize_schedtask_test.c", "apps/systools/schedtask_ui.c", "apps/systools/sched.c",
                   "apps/systools/service.c"], ["apps/systools"]),
    "serial": (["tests/host/desktop/resize_serial_test.c", "apps/accessories/acc.c", SERIALKIT], ["apps/serial", "apps/accessories"],
               ["-lm", "-pthread"]),
    "ciukide": (["apps/ciukide/app.c", "apps/ciukide/model.c", "apps/ciukide/job.c", "apps/ciuknote/doc.c",
                 "tests/host/desktop/resize_ciukide_test.c"], ["apps/ciukide"], ["-Wno-macro-redefined"]),
}


def png(path, out):
    match = re.search(r"-(\d+)x(\d+)\.xrgb$", path.name)
    if not match:
        return
    from PIL import Image
    width, height = int(match.group(1)), int(match.group(2))
    Image.frombytes("RGB", (width, height), path.read_bytes(), "raw", "BGRX").save(out / (path.stem + ".png"))


class ResizeTests(unittest.TestCase):
    def run_case(self, name):
        sources, includes, *extra = CASES[name]
        extra = extra[0] if extra else []
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="resize-" + name + "-", dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            binary = folder / name
            flags = [*FLAGS]
            if LUA in sources:
                import hashlib
                import json
                lua = load("resize_lua", ROOT / "apps/lua/build_lua.py")
                archive = ROOT / "build/downloads/newlib/lua-5.4.8.tar.gz"
                pin = json.loads((ROOT / "config/sdk-pins.json").read_text())["lua"]["source"]["sha256"]
                self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), pin)
                upstream = lua.extract(archive, folder, "lua-5.4.8") / "src"
                sources = [s for s in sources if s != LUA]
                sources += sorted(str(p) for p in upstream.glob("*.c") if p.name not in ("lua.c", "luac.c"))
                flags += ["-I", str(upstream)]
            if SERIALKIT in sources:
                games = load("resize_games_suite", ROOT / "tests/host/desktop/test_games.py")
                sources = [s for s in sources if s != SERIALKIT] + games.TESTS["serial"]
                flags += ["-I", str(ROOT / "apps/games")]
            if MAILKIT in sources:
                mail = load("resize_mail", ROOT / "tests/host/desktop/test_mail.py")
                tls_flags, tls_libs = mail.tls_inputs()
                sources = [s for s in sources if s != MAILKIT] + mail.MAIL
                flags += tls_flags
                extra = [*extra, *tls_libs]
            if CHANNEL in sources:
                import shutil
                sources = [s for s in sources if s != CHANNEL]
                (folder / "channel/ciuki").mkdir(parents=True)
                for header in ("channel.h", "surface.h"):
                    shutil.copy2(ROOT / "sdk/sysroot-overlay/include/ciuki" / header, folder / "channel/ciuki" / header)
                flags += ["-I", str(folder / "channel")]
            if FREETYPE in sources:
                ft = load("resize_freetype", ROOT / "sdk/freetype/build.py")
                sources = [s for s in sources if s != FREETYPE]
                flags += ft.includes()
                extra = [*extra, str(ft.host())]
            for include in [*includes, *BASE_INCLUDES]:
                if include == OVERLAY:
                    (folder / "include").mkdir()
                    (folder / "include/ciuki").symlink_to(ROOT / "sdk/sysroot-overlay/include/ciuki", target_is_directory=True)
                    flags += ["-I", str(folder / "include")]
                else:
                    flags += ["-I", str(ROOT / include)]
            subprocess.run([*flags, *ICONS.defines(), *(str(ROOT / s) for s in [*sources, *TOOLKIT, *ICONS.SOURCES]),
                            *extra, "-o", str(binary)], check=True, env=env, timeout=600)
            frames = folder / "frames"
            frames.mkdir()
            result = subprocess.run([str(binary), str(frames)], capture_output=True, text=True, env=env, timeout=300)
            log = (result.stdout + result.stderr)[-20000:]
            shots = os.environ.get("CIUKI_RESIZE_SHOTS")
            if shots:
                out = Path(shots)
                out.mkdir(parents=True, exist_ok=True)
                for p in sorted(frames.glob("*.xrgb")):
                    png(p, out)
                (out / (name + ".log")).write_text(log)
            self.assertEqual(result.returncode, 0, log)
            return log

    def test_layout(self):
        self.run_case("layout")

    def test_tasks(self):
        self.run_case("tasks")

    def test_ciuknote(self):
        self.run_case("ciuknote")

    def test_wordpad(self):
        self.run_case("wordpad")

    def test_paint(self):
        self.run_case("paint")

    def test_regedit(self):
        self.run_case("regedit")

    def test_music(self):
        self.run_case("music")

    def test_mplayer(self):
        self.run_case("mplayer")

    def test_help(self):
        self.run_case("help")

    def test_logview(self):
        self.run_case("logview")

    def test_quickview(self):
        self.run_case("quickview")

    def test_viewer(self):
        self.run_case("viewer")

    def test_briefcase(self):
        self.run_case("briefcase")

    def test_sysmon(self):
        self.run_case("sysmon")

    def test_sysinfo(self):
        self.run_case("sysinfo")

    def test_control(self):
        self.run_case("control")

    def test_printers(self):
        self.run_case("printers")

    def test_files(self):
        self.run_case("files")

    def test_mail(self):
        self.run_case("mail")

    def test_games(self):
        self.run_case("games")

    def test_serial(self):
        self.run_case("serial")

    def test_schedtask(self):
        self.run_case("schedtask")

    def test_ciukide(self):
        self.run_case("ciukide")

    def test_terminal(self):
        self.run_case("terminal")


if __name__ == "__main__":
    unittest.main()
