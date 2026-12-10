"""fx-deskaccel: hardware-composited desktop host evidence.

1. deskaccel_test.c: the production compositor with apps/desktop/accel_backend.c
   over a fake display whose engine is the backend's CPU model of the EXA
   operations; T23 virtual-time measurements before/after (drag of photographic
   windows, wallpaper exposure, Files thumbnails, scrolling), the oracle check of
   every measured scanout, fallbacks (no engine, quarantine mid-drag, no retrace
   wait) and the EXA off-screen manager.
2. accel_test.c (the f2-92/f2-96 visible-frame suite) linked with the backend:
   every frame equals the software scene, plain and queued.
Diagnostics, not a gate of the hardware (AGENTS.md driver rule 1).
Run with nice -n 19. SPDX-License-Identifier: MIT
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
DESKTOP = ["protocol.c", "client.c", "input.c", "compositor.c", "accel_backend.c", "anim3d.c", "theme.c", "shell.c", "autoplay.c",
           "autoplay_content.c", "settings.c", "power_policy.c", "wallpaper.c", "keymap.c", "folder.c",
           "../files/model.c", "../files/transfer.c"]
DESKUI = ["draw.c", "widgets.c", "list.c", "menu.c", "dialog.c", "controls.c", "commdlg.c", "textarea.c", "icons.c",
          "icon_map.c", "iconx.c", "fileicon.c"]


def sources(test, root=ROOT):
    # Round 4: deskaccel_test.c runs batches through the kernel's validator and
    # software DIB executor (as commands_test.c does).
    kernel = ([root / "src/kernel/drivers/video/swdib.c", root / "src/kernel/drivers/video/batch.c"]
              if test == "deskaccel_test.c" else [])
    return ([root / "apps/desktop" / n for n in DESKTOP] + [root / "apps/libdeskui" / n for n in DESKUI] +
            [root / "tests/host/desktop/fake.c", root / "tests/host/desktop" / test] + kernel)


class DeskAccelTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # Each replay runs in a fresh process. Compile identical source/flag
        # sets once per suite instead of rebuilding the same compositor for
        # every case (especially the animation and recovery replays).
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        cls._compiled = tempfile.TemporaryDirectory(prefix="deskaccel-build-", dir=parent)
        cls._binaries = {}

    @classmethod
    def tearDownClass(cls):
        cls._compiled.cleanup()

    def build(self, folder, test, extra=(), root=ROOT):
        key = (str(root), test, tuple(extra))
        if key in self._binaries:
            return self._binaries[key]
        binary = Path(self._compiled.name) / f"{len(self._binaries)}-{Path(test).stem}"
        accounting = (["-include", str(ROOT / "tests/host/desktop/deskaccel_alloc.h")]
                      if test == "deskaccel_test.c" else [])
        subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", *extra,
                        "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                        *accounting,
                        "-I", str(root / "src/kernel/include"), "-I", str(root / "apps/desktop"),
                        *map(str, sources(test, root)), "-o", str(binary)], check=True)
        self._binaries[key] = binary
        return binary

    def test_views_current(self):
        subprocess.run(["python3", "-B", str(ROOT / "third_party/xorg-server-headers/ciuki/generate.py"), "--check"], check=True)

    def test_unpublished_first_paint_scroll(self):
        binary = self.build(self._compiled.name, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
        for hinted in ('0', '1'):
            with self.subTest(hinted=hinted):
                result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=120,
                    env={**os.environ, "DESKACCEL_ONLY": "unpublished-scroll", "DESKACCEL_SCROLL_HINT": hinted})
                self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
                self.assertIn("refuses 3120 unpublished", result.stdout)
                print(result.stdout, end="")

    def test_savage_recovery(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="deskaccel-recovery-", dir=parent) as folder:
            binary = self.build(folder, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=120,
                                    env={**os.environ, "DESKACCEL_ONLY": "savage-recovery"})
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS fx-savagehang desktop recovery", result.stdout)

    def test_stale_sdk_abi_fails_loudly(self):
        """An abi.h without CIUKI_ACCEL_VBLANK (an SDK sysroot built before
        fx-deskaccel) must stop the build instead of compiling the retrace wait
        out; build_desktop.py refuses such an SDK too."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="deskaccel-abi-", dir=parent) as folder:
            stale = Path(folder) / "ciuki"
            stale.mkdir()
            text = (ROOT / "src/kernel/include/ciuki/abi.h").read_text()
            self.assertIn("#define CIUKI_ACCEL_VBLANK", text)
            (stale / "abi.h").write_text("\n".join(l for l in text.splitlines() if "CIUKI_ACCEL_VBLANK" not in l) + "\n")
            def compile_with(*first):
                return subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-fsyntax-only",
                                       "-include", str(ROOT / "tests/host/desktop/replay_base.h"), *first,
                                       "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "apps/desktop"),
                                       str(ROOT / "apps/desktop/accel_backend.c")], capture_output=True, text=True)
            current = compile_with()
            self.assertEqual(current.returncode, 0, current.stderr)
            result = compile_with("-I", folder)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("SDK sysroot is stale", result.stderr)
        script = (ROOT / "apps/desktop/build_desktop.py").read_text()
        self.assertIn('(SDK / "sysroot/include/ciuki/abi.h").read_bytes() != (ROOT / "src/kernel/include/ciuki/abi.h").read_bytes()', script)

    def test_measurements(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="deskaccel-", dir=parent) as folder:
            binary = self.build(folder, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=1800,
                                    env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"})
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            for marker in ("PASS fx-deskaccel EXA model", "PASS fx-deskaccel EXA off-screen manager", "PASS fx-deskaccel cache slots",
                           "PASS fx-deskaccel fallback: no engine", "PASS fx-deskaccel fallback: an engine fault",
                           "PASS fx-deskaccel fallback: a driver without", "PASS fx-deskaccel flip text",
                           "PASS fx-deskaccel drags", "PASS fx-deskaccel about drag", "PASS fx-deskaccel text repaint",
                           "PASS fx-deskaccel scroll hints", "PASS fx-deskaccel t23 profile",
                           "PASS fx-deskaccel measurements", "PASS fx-deskmotion2 markers",
                           "PASS fx-deskopen held animations", "PASS fx-animhw calibrated T23 profile",
                           "PASS fx-animfluid window image motions", "PASS fx-picfreeze refused engine"):
                self.assertIn(marker, result.stdout)

    def test_picfreeze_refused_engine(self):
        """fx-picfreeze round 3 (upd12q, three 3 s stalls): the production
        compositor over a kernel that refuses every batch (EINVAL, EAGAIN) or
        the whole engine (EBUSY, another process's 3D claim) while a window is
        dragged and another repaints, with a stale errno (EBADF) before every
        frame: at most one refused frame in a row, the next is a CPU frame
        equal to the scene, the record names the refusal, never errno 9."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="deskaccel-picfreeze-", dir=parent) as folder:
            binary = self.build(folder, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600,
                                    env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0", "DESKACCEL_ONLY": "picfreeze"})
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertIn("PASS fx-picfreeze refused engine", result.stdout)
            for record in ("engine-recover op=batch record=0 error=22 frame=refused action=reset",
                           "engine-recover op=batch record=0 error=16 frame=completed action=cpu",
                           "engine-recover op=batch record=0 error=11 frame=refused action=reset"):
                self.assertIn(record, result.stderr)
            # fx-uiperf round 2: the drag's move copy refused by the 3D claim. The
            # desktop now takes its retrace anchor in idle turns (compositor.c
            # desk_accel_cache_step), so the drag's first copy may already be the
            # marked one (CIUKI_ACCEL_COPY_MARK, fx-deskmotion2) instead of the
            # synchronous copy: either names the same refusal.
            self.assertRegex(result.stderr, r"engine-recover op=copy(-mark)? record=0 error=16 frame=refused action=cpu-frame")
            # fx-gldemo2 merge: a claim held when the frames begin (ebusy-claim-held)
            # is met with CPU frames and no refusal: its record, not an engine-recover.
            self.assertRegex(result.stderr, r"\[desktop\] engine-busy window_ms=\d+ runs=\d+ cpu_frames=[1-9]\d* refusals=0 ")
            self.assertNotIn("error=9 ", result.stderr)

    def test_deskselect(self):
        """fx-deskselect (owner 2026-12-08, T23 upd13s boot 156: "if I select
        several items on the desktop it starts to lag"; turns of 4,484 and
        5,688 ms in the pause stage). The boot's eleven icons on the T23
        profile at 16 bpp: a Ctrl+click writes only the changed icons' boxes
        to the off-screen copy (the whole screen before), and a 4.5 s rubber
        band of 200 Hz moves costing 6 ms each (the base: one 5.4 s turn)
        draws a frame every turn, no turn over two refresh periods."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="deskaccel-deskselect-", dir=parent) as folder:
            binary = self.build(folder, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600,
                                    env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0", "DESKACCEL_ONLY": "deskselect"})
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertIn("PASS fx-deskselect multi-selection", result.stdout)
            self.assertRegex(result.stdout, r"deskselect band reports=900 handled=\d+ coalesced=[1-9]\d* cuts=[1-9]\d* ")

    def test_cached_rows_refused(self):
        """upd13c (owner 2026-12-02 10:53, trial machine boot 106): after a 3D
        game only the batches that copy from the cached rows are refused
        (EAGAIN) and every other frame is served; the first refusal learns
        the caches again, the drag goes on with the engine."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="deskaccel-cachedrows-", dir=parent) as folder:
            binary = self.build(folder, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600,
                                    env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0", "DESKACCEL_ONLY": "cachedrows"})
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertIn("PASS upd13c cached rows refused", result.stdout)
            self.assertIn("engine-recover op=batch record=0 error=11 frame=refused action=reset", result.stderr)

    def test_anim3d(self):
        """fx-anim3d: maximised and 800x600 closes and minimises through the 3D
        engine (apps/desktop/anim3d.c over a T23-priced model of the Mesa
        backend at XRGB8888), every frame against the software scene; faults,
        yields and refusals.
        The real Mesa stream is tests/host/mesa_anim3d_test.c."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="deskaccel-anim3d-", dir=parent) as folder:
            binary = self.build(folder, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=1800,
                                    env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0", "DESKACCEL_ONLY": "anim3d"})
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr)
            self.assertIn("PASS fx-anim3d maximised and 800x600", result.stdout)
            # fx-uiperf round 3: review finding 2 (a repaint behind a 3D open) and finding 5 (the yield to the CPU path)
            self.assertIn("PASS fx-uiperf round 3 repaint behind a 3D open", result.stdout)
            self.assertIn("TABLE t23hw anim3d-unfocused-close-press-d1", result.stdout)
            self.assertIn(" yielded=1", result.stdout)

    def test_anim_warm_gates(self):
        """fx-uiperf round 3 (review finding 7): the animation pool's idle refill
        waits for a second without input and never runs under the memory notice."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="deskaccel-animwarm-", dir=parent) as folder:
            binary = self.build(folder, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600,
                                    env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0", "DESKACCEL_ONLY": "anim-warm"})
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertIn("PASS fx-uiperf round 3 animation pool", result.stdout)

    def test_gldemo(self):
        """fx-gldemo2 (T23 upd12q boot 70): typing and pointer motions beside a
        windowed 3D client whose claim is never given back (Graphics Demo's
        cube on the Savage's Mesa path): every glyph and motion on the screen
        within three refreshes on the T23 model, no whole-screen recovery
        frame, no display-watchdog action; the kernel before fx-gldemo2 left
        both frozen (tests/host/fbdev_test.c and tests/host/proc/desktop_test.c
        hold the kernel half)."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="deskaccel-gldemo-", dir=parent) as folder:
            binary = self.build(folder, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600,
                                    env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0", "DESKACCEL_ONLY": "gldemo"})
            print("".join(line + "\n" for line in result.stdout.splitlines() if line.startswith(("TABLE", "PASS"))), end="")
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertIn("PASS fx-gldemo2 desktop and pointer beside a windowed 3D client", result.stdout)

    def test_precise_clock(self):
        """fx-animsmooth: apps/desktop/precise_clock.h, the desktop's
        sub-millisecond clock over the 1 ms CLOCK_MONOTONIC."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="precise-clock-", dir=parent) as folder:
            binary = Path(folder) / "precise_clock_test"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=undefined", str(ROOT / "tests/host/desktop/precise_clock_test.c"),
                            "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=300)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS fx-animsmooth precise clock", result.stdout)

    def test_animsmooth(self):
        """fx-animsmooth: the window animations the trial machine logged on
        upd12p (boot 65), replayed on the T23 model under the trial's
        conditions (deskaccel_test.c animsmooth): the turn's own work before
        each frame, device-level bursts, the starting program at the
        compositor's level unless the frame boost is granted. Every frame
        within one refresh with the boost; the 3D calibration taken under
        load is replaced by its later samples."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        trial = {"SMOOTH_TURN_NS": "1500000", "SMOOTH_INTF_PERIOD": "15000000", "SMOOTH_INTF_BURST": "1500000",
                 "SMOOTH_PEER_PERIOD": "20000000", "SMOOTH_PEER_BURST": "10000000"}
        with tempfile.TemporaryDirectory(prefix="deskaccel-animsmooth-", dir=parent) as folder:
            binary = self.build(folder, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
            base = {**os.environ, "ASAN_OPTIONS": "detect_leaks=0", "DESKACCEL_ONLY": "animsmooth", "SMOOTH_STRICT": "1"}
            for env, marker in (({**trial, "SMOOTH_BOOST": "1"}, "PASS fx-animsmooth logged cases"),
                                ({"SMOOTH_CALIBRATION": "1"}, "PASS fx-animsmooth calibration under load")):
                result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=1800, env={**base, **env})
                print(result.stdout, end="")
                self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
                self.assertIn(marker, result.stdout)
            # Negative control: the same code without the frame boost (a kernel
            # that refuses CIUKI_PRIORITY_FRAME) misses frames under the same load.
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=1800,
                                    env={**base, **trial, "SMOOTH_STRICT": ""})
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertNotIn("animsmooth missed=0", result.stdout)

    def test_u13anim(self):
        """RGB565 T23 animation replay including cold preparation and poll rounding."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="deskaccel-u13anim-", dir=parent) as folder:
            binary = self.build(folder, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=1800,
                                    env={**os.environ, "DESKACCEL_ONLY": "u13anim", "DESKACCEL_BPP": "16"})
            print(result.stdout, end="")
            if os.environ.get("SMOOTH_DEBUG"):
                print(result.stderr, end="")
            self.assertEqual(result.returncode, 0, result.stdout[-8000:] + result.stderr[-4000:])
            self.assertIn("PASS fx-u13anim RGB565 animation replay", result.stdout)
            self.assertRegex(result.stdout, r"PASS fx-u13leak allocations: half=[1-9][0-9]*/[1-9][0-9]* state=[1-9][0-9]*/[1-9][0-9]* live_bytes=0")

    def test_animhw2(self):
        """Hardware-calibrated CPU image work and the native post-redraw wake."""
        binary = self.build(None, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
        env = {**os.environ, "DESKACCEL_ONLY": "animhw2", "DESKACCEL_BPP": "32"}
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=1800, env=env)
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout[-8000:] + result.stderr[-4000:])
        self.assertIn("u13anim missed=0", result.stdout)
        self.assertIn("PASS fx-animhw2 XRGB8888 hardware-calibrated animation replay", result.stdout)
        self.assertRegex(result.stdout, r"overdue=[1-9][0-9]*")
        bad = subprocess.run([str(binary)], capture_output=True, text=True, timeout=1800,
                             env={**env, "ANIMHW2_OLD_WAKE": "1"})
        print(bad.stdout, end="")
        self.assertNotEqual(bad.returncode, 0, "former wake policy must miss hardware-calibrated cadence")
        self.assertIn("target=missed", bad.stdout)

    def test_round11_scroll(self):
        """fx-animhw2 round 11 (F1): frames that carry their damage by the engine teach the completion rate nothing."""
        binary = self.build(None, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600,
                                env={**os.environ, "DESKACCEL_ONLY": "round11-scroll"})
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout[-8000:] + result.stderr[-4000:])
        self.assertEqual(result.stdout.count("PASS fx-animhw2 round 11 scroll:"), 6)

    def test_u13anim_reveal(self):
        """The reveal budget is checked even when window cadence fails."""
        binary = self.build(None, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600,
                                env={**os.environ, "DESKACCEL_ONLY": "reveal", "DESKACCEL_BPP": "16"})
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout[-8000:] + result.stderr[-4000:])
        self.assertIn("over_refresh=0", result.stdout)

    def test_u13anim_preparation(self):
        """Sustained real producer damage shares the preparation budget."""
        binary = self.build(None, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600,
                                env={**os.environ, "DESKACCEL_ONLY": "u13anim-preparation", "DESKACCEL_BPP": "16"})
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout[-8000:] + result.stderr[-4000:])
        self.assertIn("REPAINT turns=", result.stdout)

    def test_u13anim_recovery_budget(self):
        """Fault/replacement frame cost has its own one-period gate."""
        binary = self.build(None, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600,
                                env={**os.environ, "DESKACCEL_ONLY": "u13anim-fences", "DESKACCEL_BPP": "16", "U13_RECOVERY_GATE": "1"})
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout[-8000:] + result.stderr[-4000:])
        self.assertIn("RECOVERY timing_misses=0", result.stdout)
        self.assertIn("PASS fx-u13leak allocations:", result.stdout)

    def test_u13anim_late_gpu_damage(self):
        """The last GPU frame's late first paint also completes within a refresh."""
        binary = self.build(None, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600,
                                env={**os.environ, "DESKACCEL_ONLY": "u13anim-fences", "DESKACCEL_BPP": "32",
                                     "U13_RECOVERY_GATE": "1", "U13_LATE_DAMAGE": "1"})
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout[-8000:] + result.stderr[-4000:])
        self.assertIn("RECOVERY timing_misses=0", result.stdout)
        self.assertIn("PASS fx-u13leak allocations:", result.stdout)

    def test_u13anim_fences(self):
        """The scanout oracle distinguishes submission from completion."""
        binary = self.build(None, "deskaccel_test.c", ("-fno-builtin-memcmp", "-Wl,--wrap=memcmp"))
        env = {**os.environ, "DESKACCEL_ONLY": "u13anim-fences", "DESKACCEL_BPP": "16"}
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600, env=env)
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout[-8000:] + result.stderr[-4000:])
        self.assertIn("PASS fx-u13anim completion ordering:", result.stdout)
        self.assertIn("PASS fx-u13leak allocations:", result.stdout)
        # A deliberately premature fake copy must fail the pixel assertion,
        # even though its queue/fence state has not changed.
        bad = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600,
                             env={**env, "U13_PREMATURE_COPY": "1"})
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn("gpu_before_exact", bad.stderr)

    def test_visible_frames_with_backend(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="deskaccel-frames-", dir=parent) as folder:
            binary = self.build(folder, "accel_test.c", ("-include", str(ROOT / "tests/host/desktop/paint_probe.h")))
            for queued in (False, True):
                result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=1800,
                                        env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0",
                                             **({"CIUKI_TEST_QUEUED": "1"} if queued else {})})
                self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
                self.assertIn("visible-frame equivalence", result.stdout)


if __name__ == "__main__":
    unittest.main()
