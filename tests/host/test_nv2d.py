"""Native PIO/VRAM model, lifecycle and target compilation. Sequential; no guest."""
from pathlib import Path
import importlib.util
import os
import re
import subprocess
import tempfile
import threading
import unittest

ROOT = Path(__file__).resolve().parents[2]
DRIVER = ROOT / "src/kernel/drivers/video/nv2d"
DRM_C = ROOT / "src/kernel/drivers/video/drm/drm.c"   # fx-gpuhist round 26: drm_convert_copy, linked beside the platform test


def run_bounded(cmd, env, needle, timeout, limit=16 << 20, keep=4096):
    """fx-nvops round A6: run a fault-injection case with its output streamed,
    never kept whole: whether a line contained `needle` and the last `keep`
    bytes. Past `limit` bytes or `timeout` seconds the binary is killed (the
    result is then a failure). Returns (returncode, needle seen, tail)."""
    seen, tail, partial, total = False, b'', b'', 0
    want = needle.encode()
    with subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as p:
        timer = threading.Timer(timeout, p.kill)
        timer.start()
        try:
            for chunk in iter(lambda: p.stdout.read1(65536), b''):
                total += len(chunk)
                tail = (tail + chunk)[-keep:]
                parts = (partial + chunk).split(b'\n')
                partial = parts.pop()[-len(want) - 4096:]
                seen = seen or any(want in line for line in parts)
                if total > limit:
                    p.kill()
                    break
        finally:
            timer.cancel()
        if p.poll() is None:
            p.kill()
        rc = p.wait()
    seen = seen or want in partial
    return (rc if total <= limit else -9), seen, tail.decode(errors='replace')

class NativeTests(unittest.TestCase):
    def test_cpu_view_authority(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='nvvieux-views-', dir=folder) as tmp:
            binary = Path(tmp) / 'views'
            subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-Wno-unused-function', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-I', str(ROOT), '-I', str(ROOT/'src/kernel/include'),
                str(ROOT/'tests/host/nv2d_cpu_views_test.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_bound_pci_services(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='nvvieux-pci-', dir=folder) as tmp:
            binary = Path(tmp) / 'pci'
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
            subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=' + sanitizer, '-fno-sanitize-recover=undefined',
                '-I', str(ROOT/'src/kernel/include'), str(ROOT/'tests/host/nouveau_pci_platform_test.c'),
                '-o', str(binary)], check=True)
            symbols = subprocess.check_output(['nm', '-g', '--defined-only', str(binary)], text=True)
            names = [line.split()[-1] for line in symbols.splitlines() if len(line.split()) == 3]
            self.assertEqual(len(names), len(set(names)))
            subprocess.run([str(binary)], check=True)

    def test_native_display_transaction(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='nvvieux-display-', dir=folder) as tmp:
            binary = Path(tmp) / 'display'
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
            video = ROOT / 'src/kernel/drivers/video'
            subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-Wno-unused-function', '-fsanitize=' + sanitizer, '-fno-sanitize-recover=undefined',
                '-I', str(ROOT), '-I', str(ROOT/'src/kernel/include'),
                str(ROOT/'tests/host/nvvieux_display_test.c'), str(ROOT/'tests/host/nvvieux_display_platform.c'),
                str(video/'nv2d/mesa_owner.c'), str(video/'drm/drm.c'), str(video/'render3d.c'),
                '-o', str(binary)], check=True)
            # Both fixtures include production .c files. Check the final
            # executable: every external definition must be unique.
            symbols = subprocess.check_output(['nm', '-g', '--defined-only', str(binary)], text=True)
            names = [line.split()[-1] for line in symbols.splitlines() if len(line.split()) == 3]
            self.assertEqual(len(names), len(set(names)))
            subprocess.run([str(binary)], check=True)
            subprocess.run([str(binary), '--same'], check=True)
            subprocess.run([str(binary), '--console'], check=True)
            subprocess.run([str(binary), '--dos'], check=True)
            subprocess.run([str(binary), '--dos-post'], check=True)
            subprocess.run([str(binary), '--sleep'], check=True)
            subprocess.run([str(binary), '--sleep-fault'], check=True)   # fx-gpunv review r1 finding 3
            subprocess.run([str(binary), '--console-post'], check=True)
            subprocess.run([str(binary), '--console-oom'], check=True)
            subprocess.run([str(binary), '--console-timeout'], check=True)
            subprocess.run([str(binary), '--boot'], check=True)
            subprocess.run([str(binary), '--boot-oom'], check=True)

    def test_pci_contract(self):
        matches = [int(n, 16) for n in re.findall(r'\{0x10de,0x([0-9a-f]{4}),3,255\}',
            (DRIVER / "matches.h").read_text())]
        # fx-nv30 round 5: 168 + 50 GeForce 7 + 9 nForce IGP rows of NVKnownChipsets + 5 bridged G7x
        self.assertEqual(len(matches), 232)
        self.assertEqual(len(matches), len(set(matches)))
        contract = (ROOT / "docs/design/video-driver-families.md").read_text()
        for family in ("FX", "GeForce6"):
            census = re.search(r'\*\*NVIDIA ' + family + r' \(\d+\):\*\*([^\n]+)', contract)[1]
            self.assertTrue(set(int(n, 16) for n in re.findall(r'10de:([0-9a-f]{4})', census)) <= set(matches))
        for g7x in (0x016a, 0x0090, 0x01d1, 0x0290, 0x0390, 0x02e0, 0x03d0, 0x0531):
            self.assertIn(g7x, matches)
        for excluded in (0x0189, 0x0329, 0x00f5, 0x0191, 0x07e0):
            self.assertNotIn(excluded, matches)

    # fx-nv30 round 9 (design 21.1): the 2D window of a board with more VRAM
    # than BAR1; each mutant must fail nv2d_adapter_test.c.
    ADAPTER_MUTANTS = (
        ("aperture without the registry's BAR1 size", "return bar && bar<bytes ? bar : bytes;", "(void)bar; return bytes;"),
        ("2D window not bounded by the aperture", "    if (vram>window) vram=window;", "    (void)window;"),
        ("view reports the firmware figure as BAR1's size", ".bar1_bytes=aperture(p),",
         ".bar1_bytes=g_boot.display.vram_bytes,"),
        ("ownership checks the firmware figure", "!nv2d_format(f) || !window || f->size>window ||\n        !safe_extent(f->phys,window) ||",
         "!nv2d_format(f) || !window || f->size>window ||\n        !safe_extent(f->phys,g_boot.display.vram_bytes) ||"),
    )

    def test_adapter(self):
        folder = ROOT / "build/host"
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="nv2d-adapter-", dir=folder) as tmp:
            binary = Path(tmp) / "adapter"
            sanitizer = "address,undefined" if os.environ.get("CIUKI_DISPLAY_ASAN") else "undefined"
            def build(*extra):
                subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=" + sanitizer, "-fno-sanitize-recover=undefined", *extra,
                    "-I", str(ROOT / "src/kernel/include"), str(ROOT / "tests/host/nv2d_adapter_test.c"),
                    str(ROOT / "src/kernel/drivers/video/registry.c"),
                    str(DRIVER / "engine.c"), str(DRIVER / "hardware.c"), str(DRIVER / "dma_hw.c"),
                    str(ROOT / "src/kernel/drivers/video/swdib.c"),
                    # fx-gpunv review r1 finding 1: the shared stolen-memory answer, unchanged
                    str(ROOT / "src/kernel/drivers/video/linuxdrm/stolen_kernel.c"),
                    str(ROOT / "src/kernel/lib/fmt.c"), str(ROOT/'tests/host/display_driver_stubs.c'), "-o", str(binary)], check=True)
            build()
            subprocess.run([str(binary)], check=True)
            text = (DRIVER / "adapter.c").read_text()
            for n, (what, old, new) in enumerate(self.ADAPTER_MUTANTS):
                with self.subTest(mutant=what):
                    self.assertEqual(text.count(old), 1, what)
                    source = Path(tmp) / f"adapter_mutant{n}.c"
                    source.write_text(text.replace(old, new))
                    build(f'-DNV2D_ADAPTER_SOURCE="{source}"', "-I", str(DRIVER))
                    done = subprocess.run([str(binary)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                          timeout=300)
                    self.assertNotEqual(done.returncode, 0, f'mutant "{what}" survived')

    def test_model(self):
        folder = ROOT / "build/host"
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="nv2d-", dir=folder) as tmp:
            binary = Path(tmp) / "model"
            sanitizer = "address,undefined" if os.environ.get("CIUKI_DISPLAY_ASAN") else "undefined"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                "-fsanitize=" + sanitizer, "-fno-sanitize-recover=undefined",
                "-I", str(ROOT / "src/kernel/include"), str(ROOT / "tests/host/nv2d_test.c"),
                str(DRIVER / "engine.c"), str(DRIVER / "hardware.c"), str(DRIVER / "dma_hw.c"),
                str(ROOT / "src/kernel/drivers/video/swdib.c"), str(ROOT/'tests/host/display_driver_stubs.c'), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_ddx_adapter(self):
        folder=ROOT/'build/host'; folder.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='nv2d-ddx-adapter-',dir=folder) as tmp:
            binary=Path(tmp)/'test'
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-I',ROOT/'src/kernel/include',ROOT/'tests/host/nv2d_ddx_adapter_test.c',
                ROOT/'src/kernel/drivers/video/registry.c',DRIVER/'engine.c',DRIVER/'hardware.c',
                DRIVER/'dma_hw.c',ROOT/'src/kernel/drivers/video/swdib.c',ROOT/'src/kernel/lib/fmt.c',
                ROOT/'src/kernel/drivers/video/linuxdrm/stolen_kernel.c',   # fx-gpunv review r1
                ROOT/'tests/host/display_driver_stubs.c','-o',binary],check=True)
            subprocess.run([binary],check=True)

    def test_software_3d(self):
        folder = ROOT / "build/host"
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="nv2d-render3d-", dir=folder) as tmp:
            binary = Path(tmp) / "fallback"
            sanitizer = "address,undefined" if os.environ.get("CIUKI_DISPLAY_ASAN") else "undefined"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                "-fsanitize=" + sanitizer, "-fno-sanitize-recover=undefined",
                "-I", str(ROOT / "src/kernel/include"), str(ROOT / "tests/host/nv2d_render3d_test.c"),
                str(ROOT / "src/kernel/drivers/video/registry.c"),
                str(DRIVER / "engine.c"), str(DRIVER / "hardware.c"), str(DRIVER / "dma_hw.c"),
                str(ROOT / "src/kernel/drivers/video/swdib.c"),
                str(ROOT / "src/kernel/drivers/video/render3d.c"),
                str(ROOT / "src/kernel/drivers/video/render3d_scalar.c"),
                str(ROOT / "src/kernel/drivers/video/render3d_native.c"),
                str(ROOT / "src/kernel/drivers/video/render3d_transport.c"),
                str(ROOT / "src/kernel/drivers/video/linuxdrm/stolen_kernel.c"),   # fx-gpunv review r1
                str(ROOT / "src/kernel/lib/fmt.c"), str(ROOT / "tests/host/display_driver_stubs.c"),
                "-o", str(binary)], check=True)
            symbols = subprocess.check_output(["nm", "-g", "--defined-only", str(binary)], text=True)
            names = [line.split()[-1] for line in symbols.splitlines() if len(line.split()) == 3]
            self.assertEqual(len(names), len(set(names)), symbols)
            subprocess.run([str(binary)], check=True)

    # fx-nv30 round 6 (claim audit of the DOS hand-off, design
    # f7-family-nvidia-nv30.md 18.3): the 6.1.100 port's glue against the
    # real resource registry; each mutant puts one defect back.
    NV61_MUTANTS = (
        ("the 3D heap claimed before retiring resident 2D",
         "        e = nv2d_nv61_lend(owner_stop, NULL);",
         "        e = layout();\n        if (!e) e = nv2d_nv61_lend(owner_stop, NULL);"),
        ("the round-5 release of an ACTIVE claim (no quiesce)",
         "        releasing = c;\n        e = registry_quiesce(c->handle, c->generation, claim_unused);\n"
         "        releasing = NULL;\n        if (!e) e = registry_release(c->handle, c->generation);",
         "        e = registry_release(c->handle, c->generation);"),
        ("the heap claim kept after the unbind",
         "    if (nv.heap && !e && !nv.lost && nv2d_mesa_heap_release()) lose();", ""),
        ("a lost port's claims released",
         "    claim_release(&nv.ramin, !e && !nv.lost);", "    claim_release(&nv.ramin, 1);"),
        # fx-nv30 round 8: BAR1 whole, on-demand io mappings, the backend
        ("io_map beyond the 3D heap (the 2D owner's scanout)",
         "offset < nv.heap_first || rel >= nv.heap_bytes ||", "offset < nv.heap_first ||"),
        ("io_map of another BAR", "if (bar != 1 || !nv.heap ||", "if (!nv.heap ||"),
        ("clients' VRAM frames not narrowed to BAR1", "    o->client_bars = 1u << 1;\n", ""),
        ("a leaked io mapping kept after the unbind", "    if (!e && !nv.lost) io_revoke_all();", ""),
        ("PRESENT without nouveau's writers' wait",
         "    int e = linuxdrm_ioctl(file, NV61_GEM_CPU_PREP, &prep, sizeof(prep), (uintptr_t)&prep, NULL);",
         "    int e = 0; (void)prep;"),
        # fx-nv30 round 10 (design 22.1): bound once per mode, OPEN/CLOSE are
        # files; the bind under the session marker; PRESENT pinned
        ("the last CLOSE unbinds again (display setup per GL program)",
         "    nv.r3.closes++;\n}", "    nv.r3.closes++;\n    (void)module_down();\n}"),
        ("the bind without the session marker's BEGIN",
         "    int e = marker(false, &previous);", "    int e = 0;"),
        ("a lost bind's marker ended (the next boot would not count it)",
         "    if (!nv.lost) {\n        int c = marker(true, NULL);",
         "    if (true) {\n        int c = marker(true, NULL);"),
        ("a failed bind retried in its mode", "        nv.failed = generation;\n", ""),
        ("no 2D take-back after a failed bind", "        if (!nv.lost) (void)nv2d_mesa_restart();",
         "        if (0) (void)nv2d_mesa_restart();"),
        ("PRESENT without nouveau's CPU access rule (no pin)",
         "    if (!e) e = nv61_cpu_reach(nv.port, file, r->handle, &pin);", "    (void)0;"),
        # round 9 (design 21.2): the heap ends at nouveau's ram_user
        ("the heap ends at the owner's tail, past nouveau's ram_user",
         "    if (ram_user < end) end = (uint32_t)ram_user & ~(NV61_PAGE - 1u);", "    (void)ram_user;"),
    )

    # fx-nvops round A6 (design section 33): Stand by, retained. Each mutant
    # must fail the NV61_DDX_POWER scenario named beside it.
    NV61_POWER_MUTANTS = (
        ("power_ready accepts D3hot outside the owner's suspend", "cycle",
         'const char *why = !nv.pm.suspending ? "d3_outside_suspend" :', 'const char *why = 0 ? "d3_outside_suspend" :'),
        ("interrupt dispatch left running into D3hot", "cycle",
         '    int e = linuxdrm_irq_suspend(dev);\n    if (e) return pm_refuse("irq_thread", e);', "    int e = 0; (void)e;"),
        ("io mappings left mapped in D3hot", "cycle", "    pm_io_revoke();\n    return 0;", "    return 0;"),
        ("nouveau resumed before its io mappings are back", "cycle",
         "    int e = dev ? pm_io_restore() : -EIO;", "    int e = dev ? 0 : -EIO;"),
        ("the hold kept after a refused module suspend", "cycle",
         "if (e != -EIO && !linuxdrm_quarantined(dev) && !linuxdrm_device_release(dev)) {",
         "if (e != -EIO && !linuxdrm_quarantined(dev)) {"),
        ("the hold without the DDX's views accounted", "cycle",
         "        e = linuxdrm_device_hold_views(dev, nv.drm.views);", "        e = linuxdrm_device_hold_views(dev, 0);"),
        ("no LeaveVT before the module's suspend", "cycle", "        e = nouveau_ddx_leave(nv.ddx);", "        e = 0;"),
        ("no EnterVT at the resume", "cycle",
         "    int e = nouveau_ddx_enter(nv.ddx, &nv.ddx_layout, &nv.ddx_mode);", "    int e = 0;"),
        ("the resident rows not given back after EnterVT", "cycle",
         "    if (!e && nv.resident_enabled) e = nouveau_ddx_resident_rows(nv.ddx, nv.resident_rows);", ""),
        ("a render3d client kept across the cycle", "cycle",
         '        if (nv.consumer) return pm_refuse("client", -EBUSY);\n        if (nv.probing || nv.binding) return pm_refuse("bind", -EBUSY);\n        if (nv.scanout_row)',
         '        if (nv.probing || nv.binding) return pm_refuse("bind", -EBUSY);\n        if (nv.scanout_row)'),
        ("a flipped scanout row kept across the cycle", "cycle",
         '        if (nv.scanout_row) return pm_refuse("flipped", -EBUSY);', ""),
        ("a client attached inside the cycle", "cycle",
         "    if (nv.pm.away) return -EBUSY;    /* round A6: no client joins a Stand by cycle */", ""),
        ("a failed resume not quarantined", "resume_fail",
         '    if (dev) (void)linuxdrm_quarantine_by_owner(dev, "power-resume");', ""),
        # fx-gpunv review r1 finding 3: contained before the quarantine
        ("a failed resume leaves bus mastering and INTx live", "resume_fail",
         '    pm_contain();\n    if (dev) (void)linuxdrm_quarantine_by_owner(dev, "power-resume");',
         '    if (dev) (void)linuxdrm_quarantine_by_owner(dev, "power-resume");'),
        ("a faulted suspend leaves bus mastering and INTx live", "suspend_fail",
         '    pm_contain();\n    (void)linuxdrm_quarantine_by_owner(dev, "power-suspend");',
         '    (void)linuxdrm_quarantine_by_owner(dev, "power-suspend");'),
        ("a failed resume not lost", "resume_fail",
         '    nv.pm.reason = "resume_failed";\n    lose();', '    nv.pm.reason = "resume_failed";'),
        ("a moved front published after EnterVT", "moved",
         "        front.pitch != nv.front.pitch || front.height != nv.resident_rows)) e = -EIO;",
         "        front.pitch != nv.front.pitch || front.height != nv.resident_rows)) e = 0;"),
    )

    def test_nouveau61_platform(self):
        folder = ROOT / "build/host"
        folder.mkdir(parents=True, exist_ok=True)
        flags = ["clang", "-std=gnu11", "-D_GNU_SOURCE", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                 "-Wno-unused-function", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                 "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                 "-I", str(ROOT), "-I", str(ROOT / "src/kernel/include")]
        env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0")
        test = str(ROOT / "tests/host/nv2d_nv61_platform_test.c")
        with tempfile.TemporaryDirectory(prefix="nv2d-nv61-", dir=folder) as tmp:
            binary = Path(tmp) / "platform"
            subprocess.run(["nice", "-n", "19", *flags, test, str(DRM_C), "-o", str(binary)], check=True)
            rc, seen, tail = run_bounded([str(binary)], env, "nv2d nouveau61 platform: all checks PASS", 300)
            self.assertEqual(rc, 0, tail)
            self.assertTrue(seen, tail)
            # fx-nvops round A6: the fault-injection cases' output is
            # streamed and capped (run_bounded), never kept whole.
            for curie in ('', '1'):
                for bad_cap in ('', '1'):
                    rc, seen, tail = run_bounded([str(binary)], dict(env, NV61_PCX='1', NV61_BAD_CAP=bad_cap,
                        **({'NV61_PCX_CURIE': curie} if curie else {})), 'balanced bind/handback PASS', 90)
                    self.assertEqual(rc, 0, tail)
                    self.assertTrue(seen, tail)
            for failure in ('enable', 'disable', 'readback', 'decode', 'inaccessible'):
                rc, seen, tail = run_bounded([str(binary)], dict(env, NV61_DMA_FAULT=failure),
                                             'teardown fault retains claims/heap PASS', 90)
                self.assertEqual(rc, 0, tail)
                self.assertTrue(seen, tail)
            for failure in ('view', 'pin'):
                rc, seen, tail = run_bounded([str(binary)], dict(env, NV61_PRESENT_RELEASE=failure),
                                             "PRESENT release: error propagated", 300)
                self.assertEqual(rc, 0, tail)
                self.assertTrue(seen, tail)
            for case in ('normal', 'fault', '555'):
                rc, seen, tail = run_bounded([str(binary)], dict(env, NV61_DDX_OWNER='1',
                    NV61_DDX_FAULT='1' if case=='fault' else '', NV61_DDX_555='1' if case=='555' else ''),
                    'nv2d production DDX:', 90)
                self.assertEqual(rc, 0, tail)
                self.assertTrue(seen, tail)
            # fx-nvops round A6: Stand by, retained.
            for case in ('cycle', 'resume_fail', 'restore_fail', 'suspend_fail', 'moved'):
                rc, seen, tail = run_bounded([str(binary)], dict(env, NV61_DDX_POWER=case),
                                             'nv2d production DDX power:', 90)
                self.assertEqual(rc, 0, tail)
                self.assertTrue(seen, tail)
            text = (DRIVER / "nouveau61_platform.c").read_text()
            for n, (what, case, old, new) in enumerate(self.NV61_POWER_MUTANTS):
                with self.subTest(power_mutant=what):
                    self.assertEqual(text.count(old), 1, what)
                    source = Path(tmp) / f"power_mutant{n}.c"
                    source.write_text(text.replace(old, new))
                    subprocess.run(["nice", "-n", "19", *flags, f'-DNV2D_NV61_PLATFORM_SOURCE="{source}"',
                                    "-I", str(DRIVER), test, str(DRM_C), "-o", str(binary)], check=True)
                    done = subprocess.run([str(binary)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                          env=dict(env, NV61_DDX_POWER=case), timeout=90)
                    self.assertNotEqual(done.returncode, 0, f'power mutant "{what}" survived')
            for n, (what, old, new) in enumerate(self.NV61_MUTANTS):
                with self.subTest(mutant=what):
                    self.assertEqual(text.count(old), 1, what)
                    source = Path(tmp) / f"mutant{n}.c"
                    source.write_text(text.replace(old, new))
                    subprocess.run(["nice", "-n", "19", *flags, f'-DNV2D_NV61_PLATFORM_SOURCE="{source}"',
                                    "-I", str(DRIVER), test, str(DRM_C), "-o", str(binary)], check=True)
                    done = subprocess.run([str(binary)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                          env=env, timeout=300)
                    self.assertNotEqual(done.returncode, 0, f'mutant "{what}" survived')

    def test_target(self):
        spec = importlib.util.spec_from_file_location("nv2d_flags", ROOT / "scripts/build_kernel.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        folder = ROOT / "build/host"
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="nv2d-target-", dir=folder) as tmp:
            for source in ("adapter.c", "engine.c", "hardware.c", "dma_hw.c", "rom.c"):
                subprocess.run(["clang", *module.CFLAGS, "-I", str(ROOT / "src/kernel/include"),
                    "-c", str(DRIVER / source), "-o", str(Path(tmp) / (source + ".o"))], check=True)
            symbols = subprocess.check_output(["nm", "-g", "--defined-only",
                *(str(p) for p in Path(tmp).glob("*.o"))], text=True)
            names = [line.split()[-1] for line in symbols.splitlines() if len(line.split()) == 3]
            self.assertEqual(len(names), len(set(names)), symbols)
            for name in names:
                self.assertTrue(name.startswith("nv2d_"), name)

if __name__ == "__main__":
    unittest.main()
