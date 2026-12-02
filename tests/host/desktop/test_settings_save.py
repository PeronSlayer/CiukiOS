"""fx-settings-save host tests: a standard user's session saves every per-user
Control Panel setting in its profile (no write right on the machine folders)
and reads it back after logoff/logon; the Display Properties theme Apply path
end to end, including a sound scheme that cannot be saved."""
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

import runpy
CONTROL_INCLUDES = runpy.run_path(str(ROOT / "tests/host/control_host.py"))["INCLUDES"]
LIBREG = ["sdk/libreg/registry.c", "sdk/libreg/storage.c", "sdk/libreg/hardware.c", "sdk/libreg/transport.c"]


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    return m


class SettingsSaveTests(unittest.TestCase):
    def harness(self, name, sources, *args, extra=(), libraries=()):
        scratch = ROOT / "build/host"; scratch.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix=name, dir=scratch) as temp:
            binary = Path(temp) / name
            inc = Path(temp) / "include/ciuki"; inc.mkdir(parents=True)
            for header in ("audio.h", "display.h", "font.h", "registry.h", "devices.h"):
                (inc / header).write_bytes((ROOT / "sdk/sysroot-overlay/include/ciuki" / header).read_bytes())
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-D_POSIX_C_SOURCE=200809L", "-Wno-macro-redefined",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "apps/control"),
                            "-I", str(Path(temp) / "include"), "-I", str(ROOT / "src/kernel/include"), "-pthread",
                            *extra, *(str(ROOT / s) for s in sources), *libraries, "-lm", "-o", str(binary)], check=True)
            work = Path(temp) / "work"; work.mkdir()
            env = {k: v for k, v in os.environ.items() if not k.startswith("CIUKI_") and k != "USERPROFILE"}
            env["ASAN_OPTIONS"] = "detect_leaks=0"
            result = subprocess.run([str(binary), str(work.resolve()), *map(str, args)], env=env,
                                    capture_output=True, text=True)
            # Restore write permission for the cleanup even after a failure.
            for path, dirs, _ in os.walk(work):
                for d in dirs: os.chmod(Path(path) / d, 0o755)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            return result.stdout

    def test_standard_user_profile_settings(self):
        out = self.harness("settings-save", ["tests/host/desktop/settings_save_test.c", "apps/desktop/sounds.c",
                           "apps/desktop/sound_storage.c", "apps/desktop/master_storage.c", *LIBREG])
        self.assertIn("fx-settings-save: standard-user session saved", out)

    def test_theme_apply_end_to_end(self):
        desktop = module("settings_save_toolkit", ROOT / "tests/host/desktop/test_deskui.py")
        sources = ["tests/host/desktop/theme_apply_test.c", "apps/control/app.c", "apps/libprint/netware_config.c", "apps/libprint/pointprint_nds_name.c", "src/kernel/lib/sha256.c",
                   "apps/desktop/power_policy.c", "apps/systools/devctl.c", "apps/systools/profiles.c",
                   "apps/control/driver_pack_ui.c", "apps/control/display.c", "apps/desktop/protocol.c",
                   "apps/desktop/sounds.c", "apps/desktop/sound_storage.c", "apps/desktop/settings.c",
                   "apps/desktop/wallpaper.c", "apps/desktop/image.c", "apps/control/fonts.c",
                   "sdk/libfont/font.c", "apps/libdeskui/text_ttf.c", *LIBREG, *desktop.TOOLKIT]
        ft = module("settings_save_freetype", ROOT / "sdk/freetype/build.py")
        out = self.harness("theme-apply", sources, extra=[*CONTROL_INCLUDES, *ft.includes()], libraries=[str(ft.host())])
        self.assertIn("fx-settings-save theme Apply:", out)

    def test_static_class_audit(self):
        # Every per-user writer goes through the profile resolution; no Control
        # Panel or desktop source stages a file in the machine registry folder.
        storage = (ROOT / "apps/desktop/sound_storage.c").read_text()
        self.assertNotIn('"%s/sounds.cpl",directory', storage)
        self.assertIn("sound_root_directory(registry,personal)", storage)
        main = (ROOT / "apps/control/main.c").read_text()
        self.assertNotIn("sound_scheme_list_at(SOUND_SCHEMES_DIR", main)
        self.assertNotIn('CFG_DIR "/control.tmp"', main)
        app = (ROOT / "apps/control/app.c").read_text()
        store = app[app.index("int cp_display_store("):app.index("int cp_display_partial_report(")]
        self.assertNotIn('_("The theme sound scheme could not be saved.")); return -1;', store)
        registry = (ROOT / "sdk/libreg/registry.c").read_text()
        self.assertIn('settings=getenv("CIUKI_SETTINGS")', registry)
        self.assertIn("reg_session_region(r,REG_FILE,reg_session_file())", (ROOT / "sdk/libciuki/locale.c").read_text())
        self.assertIn('k32_regional_file(r,own)', (ROOT / "sdk/win32/kernel32/regional_io.h").read_text())
        # The user's own Start Menu and Recent list, not the All Users / common ones.
        self.assertIn("menu_programs_folder(own)", app)
        self.assertIn('sh_snapshot_load_user(s,cfg,own ? own_programs : NULL)', (ROOT / "apps/control/start_menu_io.inc").read_text())
        customize = (ROOT / "apps/desktop/customize_io.h").read_text()
        self.assertNotIn("sh_recent_clear(SH_RECENT_FILE)", customize)
        self.assertNotIn("sh_recent_merge(&w->cfg,SH_RECENT_FILE)", (ROOT / "apps/desktop/customize_runtime.inc").read_text())
        # Machine settings refused with the Windows wording, not an errno text.
        for name in ("hardware.inc", "fonts.c", "game_properties.inc"):
            self.assertIn('_("You must be an administrator to change this setting.")', (ROOT / "apps/control" / name).read_text(), name)


if __name__ == "__main__":
    unittest.main()
