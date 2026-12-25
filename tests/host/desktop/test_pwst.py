"""fx-bc pwst: production maintenance jobs, worker UI and i686 compilation."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
import runpy

ROOT = Path(__file__).resolve().parents[3]


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


class PwstTests(unittest.TestCase):
    def build_run(self, name, sources, toolkit=False):
        out = ROOT / "build/host"
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="pwst-", dir=out) as tmp:
            work = Path(tmp)
            env = {**os.environ, "TMPDIR": tmp}
            # Keep LSan enabled; these new checks have no suppression.
            env["ASAN_OPTIONS"] = env.get("ASAN_OPTIONS", "") + ":detect_leaks=1"
            flags = []
            if toolkit:
                ui = module("pwst_deskui", ROOT / "tests/host/desktop/test_deskui.py")
                sources += ui.TOOLKIT
                flags += ui.ICONS.defines()
                include = work / "include/ciuki"
                include.mkdir(parents=True)
                for header in ("channel.h", "surface.h", "recovery.h"):
                    (include / header).symlink_to(ROOT / "sdk/sysroot-overlay/include/ciuki" / header)
                flags += ["-I", str(work / "include")]
            binary = work / name
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-ffunction-sections", "-fdata-sections", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-I", str(ROOT / "src/kernel/include"), "-I",str(ROOT / "sdk/win32/include"), *flags, *(str(ROOT / s) for s in sources),
                            "-Wl,--gc-sections", "-pthread", "-o", str(binary)], check=True, env=env)
            result = subprocess.run([str(binary), *([tmp] if toolkit or name in ("menu","convert-compat") else [])], env=env, capture_output=True, text=True, timeout=30)
            if toolkit:
                review = module("pwst_review", ROOT / "tests/host/desktop/frame_review.py")
                for frame in work.glob("*.xrgb"):
                    review.capture(frame.stem, frame.read_bytes(), 420, 318)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            return result

    def test_jobs(self):
        self.build_run("jobs", ["tests/host/desktop/pwst_jobs_test.c", "tests/host/desktop/fake_vfs.c",
                               "apps/files/maintenance_job.c", "apps/files/model.c", "apps/files/transfer.c",
                               "apps/systools/sched.c", "apps/systools/service.c"])

    def test_converter_compatibility(self):
        self.build_run("convert-compat",["tests/host/desktop/convert_compat_test.c","tests/host/desktop/fake_vfs.c","apps/files/model.c"]+
                       ["apps/w32srv/"+n+".c" for n in ("registry","storage","defaults","directory","protocol","posix_io")])

    def test_scandisk_worker(self):
        self.build_run("scan-ui", ["tests/host/desktop/pwst_scandisk_test.c", "apps/accessories/scandisk_view.c"], toolkit=True)

    def test_menu_seed(self):
        # fx-gta3: the seed records sit beside each session's desktop.cfg, never in its Programs folder, and an
        # earlier release's ".fx-bc-disk-tools" marker is migrated and removed.
        result=self.build_run("menu",["tests/host/desktop/pwst_menu_test.c","apps/desktop/protocol.c","apps/desktop/settings_io.c"])
        self.assertIn("PASS fx-gta3 seed record:", result.stdout)

    def test_i686_browser_units(self):
        cc=ROOT/"build/tools/ciuki-sdk/bin/ciuki-cc"
        source=ROOT/"build/external/netsurf-target/source"
        prefix=ROOT/"build/external/netsurf-target/prefix/include"
        out=ROOT/"build/host";out.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="pwst-browser-",dir=out) as tmp:
            include=Path(tmp)/"include";include.mkdir();(include/"ciuki_port").symlink_to(ROOT/"sdk/netsurf/port",target_is_directory=True)
            (include/"ciuki").mkdir();(include/"ciuki/abi.h").symlink_to(ROOT/"src/kernel/include/ciuki/abi.h")
            (include/"ciuki/desktop.h").symlink_to(ROOT/"apps/desktop/protocol.h")
            for name in ("surface.c","nsfb_surface.c","chrome.c"):
                unit=ROOT/"sdk/netsurf/port"/name
                if name=="nsfb_surface.c":
                    staged=Path(tmp)/name;staged.write_bytes(unit.read_bytes());unit=staged
                subprocess.run([str(cc),"-O2","-Wall","-Wextra","-Werror","-DCIUKI_NETSURF","-D__ciuki__","-Dnsframebuffer",
                    "-I"+str(ROOT),"-I"+str(include),"-I"+str(prefix),"-I"+str(source/"libnsfb/include"),
                    "-I"+str(source/"netsurf"),"-I"+str(source/"netsurf/include"),"-I"+str(source/"netsurf/frontends"),
                    "-I"+str(source/"libnsfb/src"),"-I"+str(source/"libnsfb/src/surface"),"-I"+str(source/"netsurf/frontends/framebuffer/ciuki"),"-I"+str(ROOT/"build/external/netsurf-target/native-headers"),
                    "-idirafter"+str(ROOT/"src/kernel/include"),"-c",str(unit),"-o",str(Path(tmp)/(name+".o"))],check=True)
        print("PASS Web desktop i686: production NetSurf surface, framebuffer binding and chrome")

    def test_i686_units(self):
        cc = ROOT / "build/tools/ciuki-sdk/bin/ciuki-cc"
        self.assertTrue(cc.is_file(), "installed SDK required for i686 compilation")
        out = ROOT / "build/host"
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="pwst-i686-", dir=out) as tmp:
            headers=Path(tmp)/"include/ciuki";headers.mkdir(parents=True)
            (headers/"abi.h").symlink_to(ROOT/"src/kernel/include/ciuki/abi.h")
            (headers/"display.h").symlink_to(ROOT/"sdk/sysroot-overlay/include/ciuki/display.h")
            for source in ("apps/accessories/scandisk_view.c", "apps/accessories/scandisk_main.c", "apps/files/files.c",
                           "apps/files/app.c", "apps/files/backup.c", "apps/files/transfer.c", "apps/files/maintenance_job.c", "apps/files/maintenance_main.c", "sdk/libciuki/fileinfo.c", "sdk/libciuki/posix.c",
                           "apps/desktop/shell.c", "apps/desktop/desktop.c", "apps/desktop/client.c", "apps/desktop/input.c", "apps/desktop/compositor.c", "apps/desktop/settings.c", "apps/desktop/protocol.c", "apps/systools/sched.c", "apps/systools/service.c",
                           "apps/control/app.c", "apps/control/main.c"):
                subprocess.run([str(cc), "-O2", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "sdk/win32/include"),
                                "-I",str(Path(tmp)/"include"), "-I",str(ROOT/"sdk/sysroot-overlay/include"), "-idirafter" + str(ROOT / "src/kernel/include"), "-c", str(ROOT / source),
                                "-o", str(Path(tmp) / (Path(source).stem + ".o"))], check=True)
            sources=["apps/files/maintenance_main.c","apps/files/maintenance_job.c","apps/files/model.c",
                     "apps/files/transfer.c","apps/files/clipboard.c","apps/files/vfs.c"]
            # fx-integfix11: the same tree headers as the units above (the installed SDK may be a shared
            # copy built from an older tree; fx-inuse added ciuki_file_holder to fileinfo.h and abi.h).
            subprocess.run([str(cc),"-O2","-Wall","-Wextra","-Werror","-I",str(ROOT/"sdk/win32/include"),
                            "-I",str(Path(tmp)/"include"),"-I",str(ROOT/"sdk/sysroot-overlay/include"),
                            "-idirafter"+str(ROOT/"src/kernel/include"),*(str(ROOT/s) for s in sources),
                            "-o",str(Path(tmp)/"diskmaint")],check=True)
            flags=runpy.run_path(str(ROOT/"scripts/build_kernel.py"))["CFLAGS"]
            for source in ("src/kernel/fs/fat.c","src/kernel/fs/vfs.c","src/kernel/fs/mount.c","src/kernel/fs/pagefile.c","src/kernel/core/system_settings.c","src/kernel/core/pager.c","src/kernel/drivers/media_dev.c","src/kernel/drivers/fbdev.c","src/kernel/drivers/video/registry.c","src/kernel/proc/posixpath.c","src/kernel/proc/fdtable.c","src/kernel/proc/syscalls_file.c"):
                subprocess.run(["clang",*flags,"-I",str(ROOT/"src/kernel/include"),"-c",str(ROOT/source),
                                "-o",str(Path(tmp)/(Path(source).stem+"-kernel.o"))],check=True)
        print("PASS pwst i686: all changed native compilation units")
        print("PASS pwst i686: diskmaint static ELF link and canonical kernel storage/settings objects")


if __name__ == "__main__":
    unittest.main()
