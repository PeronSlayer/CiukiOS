"""Sequential host evidence for the display model. No image/guest execution.

UBSan is the default. CIUKI_DISPLAY_ASAN=1 additionally enables ASan with
its default leak detection; no sanitizer option is suppressed here.
"""
from pathlib import Path
import os
import runpy
import importlib.util
import ast
import json
import re
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

class DisplayDriverTests(unittest.TestCase):
    def test_virge_functional_admission(self):
        self.run_host(['tests/host/s3virge_admission_test.c', 'src/kernel/drivers/video/swdib.c'],
                      functions=[('src/kernel/drivers/video/s3virge/driver.c',
                                  'static int probe_pixels(void *ctx)\n',
                                  'static const struct accel_ops *start(',
                                  'virge_admission_fixture.inc')])

    def test_savage_fullscreen_stop(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='savage-fullscreen-', dir=folder) as tmp:
            source = (ROOT / 'tests/host/savage2d_test.c').read_text()
            signature = '\nint main(void)\n'
            self.assertEqual(source.count(signature), 1)
            (Path(tmp) / 'savage_fullscreen_fixture.inc').write_text(
                source.replace(signature, '\nint savage_regression_main(void)\n'))
            self.run_host(['tests/host/savage_fullscreen_test.c', 'src/kernel/lib/fmt.c'],
                          extra=['-I', tmp, '-I', str(ROOT / 'tests/host')])

    def test_savage_accellost(self):
        # fx-accellost: the same production fbdev/Savage fixture replays the
        # T23 3D-fault cursor, refused stop and bounded 2D recovery.
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='savage-accellost-', dir=folder) as tmp:
            source = (ROOT / 'tests/host/savage2d_test.c').read_text()
            signature = '\nint main(void)\n'
            self.assertEqual(source.count(signature), 1)
            (Path(tmp) / 'savage_fullscreen_fixture.inc').write_text(
                source.replace(signature, '\nint savage_regression_main(void)\n'))
            self.run_host(['tests/host/savage_accellost_test.c', 'src/kernel/lib/fmt.c'],
                          extra=['-I', tmp, '-I', str(ROOT / 'tests/host')])

    def test_savage_firmware_handoff(self):
        # fx-q3vbe: the same fixture; a modelled video BIOS (not the T23 ROM)
        # waits for the firmware state every Savage stop must hand back.
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='savage-handoff-', dir=folder) as tmp:
            source = (ROOT / 'tests/host/savage2d_test.c').read_text()
            signature = '\nint main(void)\n'
            self.assertEqual(source.count(signature), 1)
            (Path(tmp) / 'savage_fullscreen_fixture.inc').write_text(
                source.replace(signature, '\nint savage_regression_main(void)\n'))
            self.run_host(['tests/host/savage_firmware_handoff_test.c', 'src/kernel/lib/fmt.c'],
                          extra=['-I', tmp, '-I', str(ROOT / 'tests/host')])

    def test_stretch_operation_tables(self):
        video=ROOT/'src/kernel/drivers/video'
        hooks={p.relative_to(video).as_posix() for p in video.glob('*/*.c')
               if re.search(r'\.stretch_rect\s*=', p.read_text())}
        # fx-gap61 (tdfxddx): the 3dfx 2D owner is the X.Org DDX
        # (xf86-video-tdfx 1.5.0), whose XAA has no stretch blit; the
        # Haiku-derived row-replication engine that was the only STRETCH
        # implementation is retired, and no family offers it.
        self.assertEqual(hooks, set())
        self.assertFalse((video/'tdfx/engine.c').exists())
        print('STRETCH operation tables: no family offers STRETCH (software path) PASS')

    def test_integrated_nomination_tables(self):
        # Check the production build graph, not a second hand-maintained list.
        # Preprocess the real match macros to catch cross-family PCI collisions.
        builder = ast.parse((ROOT/'scripts/build_kernel.py').read_text())
        sources = []
        for node in ast.walk(builder):
            if not isinstance(node, ast.ListComp) or len(node.generators) != 1:
                continue
            part = node.elt
            if not (isinstance(part, ast.BinOp) and isinstance(part.left, ast.BinOp)
                    and isinstance(part.left.right, ast.Constant)
                    and str(part.left.right.value).startswith('drivers/video')):
                continue
            if part.left.right.value != 'drivers/video/xddx':
                sources.extend(part.left.right.value+'/'+name
                               for name in ast.literal_eval(node.generators[0].iter))
        # Private combined DDX objects are built by recipes rather than the
        # kernel's direct source loop. Include their in-tree translation
        # units when checking the complete graph (upstream/server objects
        # are intentionally private to those recipes).
        recipe_paths = {node.value for node in ast.walk(builder)
                        if isinstance(node, ast.Constant) and isinstance(node.value, str)
                        and re.fullmatch(r'drivers/video(/[^/]+)+/build\.py', node.value)}
        self.assertTrue({'drivers/video/vesa/build.py', 'drivers/video/s3virge/build.py'} <= recipe_paths)
        for path in sorted(recipe_paths):
            recipe = runpy.run_path(str(ROOT/'src/kernel'/path))
            for source in recipe['sources']():
                if source.is_relative_to(ROOT/'src/kernel/drivers/video') and 'xddx' not in source.parts:
                    sources.append(source.relative_to(ROOT/'src/kernel').as_posix())
        # drivers/video/xddx is the X server service layer shared by the DDX
        # ports: each port's recipe (for example s3virge/build.py) compiles it
        # into that driver's own object, never as a kernel translation unit.
        expected = {p.relative_to(ROOT/'src/kernel').as_posix()
                    for p in (ROOT/'src/kernel/drivers/video').rglob('*.c')
                    if 'xddx' not in p.parts}
        self.assertIn('drivers/video/s3virge/build.py', (ROOT/'scripts'/'build_kernel.py').read_text())
        # fx-kmod K1: a family with a module.c is linked as a loadable module (scripts/kmod_build.py MODULES),
        # not into VMM.ELF: its units are accounted for as module sources.
        # fx-integfix6: the module sources are the build's own MODULES lists
        # (build_kernel.py), not every unit beside a module.c, so a unit of a
        # module family that no module links is never counted as built.
        modules = next(ast.literal_eval(node.value) for node in builder.body
                       if isinstance(node, ast.Assign) and any(getattr(t, 'id', None) == 'MODULES' for t in node.targets))
        module_sources = {rel for module in modules for rel in module['sources'] if rel.startswith('drivers/video/')}
        self.assertTrue(module_sources)
        for descriptor in (ROOT/'src/kernel/drivers/video').rglob('module.c'):
            self.assertIn(descriptor.relative_to(ROOT/'src/kernel').as_posix(), module_sources)
        # fx-integfix6: admission holds. These units are compiled only by
        # their host and target-object gates until the design's admission
        # transaction (the i740 DDX owner replaces the donor owner, which
        # defines the same i740_driver; the narrow ViRGE packet verifier is a
        # D5 building block); they are in no image and register nothing. Each
        # hold must be stated by its design and exercised by its host gate.
        held = {
            'drivers/video/i740/ddx.c': ('docs/design/i740-ddx-port.md', 'tests/host/test_i740_ddx.py'),
            'drivers/video/i740/platform.c': ('docs/design/i740-ddx-port.md', 'tests/host/test_i740_ddx.py'),
            'drivers/video/i740/owner.c': ('docs/design/i740-ddx-port.md', 'tests/host/test_i740_ddx.py'),
            'drivers/video/historical/s3v_verify.c': ('docs/design/gpu-historical-ports.md', 'tests/host/test_gpuhist.py'),
            'drivers/video/historical/trident_verify.c': ('docs/design/gpu-historical-ports.md', 'tests/host/test_gpuhist.py'),
            'drivers/video/historical/trident_submit.c': ('docs/design/gpu-historical-ports.md', 'tests/host/test_gpuhist.py'),
            'drivers/video/historical/s3v_dma.c': ('docs/design/gpu-historical-ports.md', 'tests/host/test_gpuhist.py'),
            'drivers/video/historical/dri_frontend.c': ('docs/design/gpu-historical-ports.md', 'tests/host/test_gpuhist.py'),
            'drivers/video/historical/trident_ddx.c': ('docs/design/gpu-historical-ports.md', 'tests/host/test_gpuhist.py'),
            'drivers/video/historical/s3v_ddx.c': ('docs/design/gpu-historical-ports.md', 'tests/host/test_gpuhist.py'),
            'drivers/video/historical/dri_backend.c': ('docs/design/gpu-historical-ports.md', 'tests/host/test_gpuhist.py'),
            'drivers/video/drm/dri1_dma.c': ('docs/design/gpu-historical-ports.md', 'tests/host/test_gpuhist.py'),
            'drivers/video/drm/dri1_server.c': ('docs/design/gpu-historical-ports.md', 'tests/host/test_gpuhist.py'),
        }
        hold_text = {'docs/design/i740-ddx-port.md': 'compiled only by host and target-object tests until admission',
                     'docs/design/gpu-historical-ports.md': 'It is not linked or registered by the production build.'}
        for unit, (design, gate) in held.items():
            self.assertNotIn(unit, set(sources) | module_sources, f'{unit} is built: retire its hold')
            self.assertIn(hold_text[design], re.sub(r'\s+', ' ', (ROOT/design).read_text()), unit)
            names = {node.value for node in ast.walk(ast.parse((ROOT/gate).read_text()))
                     if isinstance(node, ast.Constant) and isinstance(node.value, str)}
            path = Path(unit)
            self.assertTrue(any(name.endswith(unit) for name in names) or
                            (path.stem in names and any(name.endswith(path.parent.name+'/') for name in names)),
                            f'{gate} does not compile {unit}')
        self.assertEqual(set(sources) | module_sources | set(held), expected)
        self.assertEqual(len(sources), len(set(sources)))
        # Recipe units are linked into their recipe's own combined object
        # (radeon_dri1.o, mach64_dri1.o, ...) under its own prefix.
        direct = [p for p in sources if not re.search(r'/mesa/[^/]+\.c$', p)]
        objects = [Path(p).parent.name+'_'+Path(p).stem for p in direct]
        self.assertEqual(len(objects), len(set(objects)))
        registry = (ROOT/'src/kernel/drivers/video/registry.c').read_text()
        body = re.search(r'entries\[\]\s*=\s*\{(.*?)\};', registry, re.S)[1]
        # fx-kmod K1: built-in entries and stubs (a stub's driver symbol is <id>_driver, in its module's sources).
        order = [a or b + '_driver' for a, b in re.findall(r'\.builtin=&(\w+)|\.stub_id="(\w+)"', body)]
        entries, owners = {}, {}
        for path in list(dict.fromkeys([*sources, *sorted(module_sources)])):
            source = ROOT/'src/kernel'/path
            if not re.search(r'const struct display_driver\s+\w+\s*=|S3_ADAPTER\(', source.read_text()):
                continue
            text = subprocess.check_output(['clang', '--target=i686-unknown-elf',
                '-ffreestanding', '-I', str(ROOT/'src/kernel/include'),
                '-E', '-P', str(source)], text=True)
            tables = {}
            for name, body in re.findall(r'static const struct display_match\s+(\w+)\s*\[\s*\]\s*=\s*\{(.*?)\};', text, re.S):
                rows = re.findall(r'\{([^{}]+)\}', body)
                tables[name] = [tuple(int(x.strip().rstrip('uUlL'), 0)
                                      for x in row.split(',')) for row in rows]
            for name, body in re.findall(r'const struct display_driver\s+(\w+)\s*=\s*\{(.*?)\};', text, re.S):
                table = re.search(r'\.matches\s*=\s*(\w+)', body)
                if not table or name not in order:
                    continue
                self.assertNotIn(name, entries)
                entries[name] = tables[table[1]]
                for vendor, device, klass, mask in entries[name]:
                    self.assertEqual((klass, mask), (3, 255))
                    key = (vendor, device)
                    self.assertNotIn(key, owners, f'PCI collision {key}: {name}, {owners.get(key)}')
                    owners[key] = name
        self.assertEqual(set(entries), set(order))
        vendors = [entries[name][0][0] for name in order]
        self.assertEqual(vendors, sorted(vendors))
        output = ROOT/'build/host/video-nomination-tables.json'
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(json.dumps(entries, indent=2)+'\n')
        print(f'Integrated nominations: {len(order)} descriptors, {len(owners)} exclusive PCI pairs, {len(sources)} sources PASS')

    def test_attempt_files_cover_every_driver(self):
        # DM8 (lead decision 2026-10-23): retry and the first-boot status work
        # for every registered driver only if each declares every durable
        # attempt file its sources read. Shared marker code counts for the
        # drivers built on it.
        shared = {'s3trio64': ['s3legacy'], 's3virge': ['native.c'],
                  'i740': ['native.c'], 'i810': ['native.c']}
        video = ROOT/'src/kernel/drivers/video'
        registry = (video/'registry.c').read_text()
        # fx-kmod K1: the table is built-in entries and stubs (a manifest provider named by its id;
        # its driver symbol is <id>_driver, declared by the family's module.c as well).
        entries = re.search(r'entries\[\]\s*=\s*\{(.*?)\};', registry, re.S)[1]
        order = [a or b + '_driver' for a, b in re.findall(r'\.builtin=&(\w+)|\.stub_id="(\w+)"', entries)]
        stubs = re.findall(r'\.stub_id="(\w+)"', entries)
        # fx-folderids: a declaration and every marker file a driver names is a leaf of
        # the SETTINGS folder (system_settings_path places it by its folder ID).
        literal = re.compile(r'"([A-Za-z0-9_-]*(?:%04x)?[A-Za-z0-9_-]*\.cfg)"')
        def texts(paths):
            for path in paths:
                for f in ([path] if path.is_file() else sorted(path.rglob('*'))):
                    if f.suffix in ('.c', '.h'): yield f.read_text()
        declared, groups = {}, {}
        for source in sorted(video.rglob('*.c')):
            if 'xddx' in source.parts: continue  # shared X server services: no display_driver, own include path
            # A source of a nested recipe (radeon2d/mesa) is built with that
            # recipe's own include path, exactly as the kernel build does.
            extra = []
            if source.parent.parent != video and source.parent != video:
                nested = source.parent / 'build.py'
                if nested.is_file():
                    recipe = runpy.run_path(str(nested))
                    extra = recipe['includes']()
                    # nv2d/mesa selects the Linux (not BSD) DRM headers with the
                    # recipe's -D__linux__, as the kernel build does.
                    if 'nv2d' in source.parts: extra += ['-D__linux__=1', '-D__KERNEL__']
            elif source.parent == video / 'linuxdrm':
                # fx-svga round 4: the shared Linux DRM layer is a recipe-built
                # library one level down; its own units (not adapter.c or
                # kernel.c, plain kernel files) use the recipe's include path,
                # exactly as scripts/build_kernel.py compiles them.
                recipe = runpy.run_path(str(source.parent / 'build.py'))
                if source in recipe['sources']():
                    extra = [str(f) for f in recipe['includes']()]
            elif source.parent == video / 'radeon_kms':
                # fx-r300 round 6: the R300/R4xx whole module is staged one
                # level down (scripts/build_kernel.py stage_radeon_kms): its
                # units use the recipe's flags and include path (with the
                # generated register tables), owner.c the owner's include
                # path, exactly as the stage compiles them.
                recipe = runpy.run_path(str(source.parent / 'build.py'))
                if source in recipe['sources']():
                    generated = recipe['generate'](ROOT / 'build/host/display-model-radeon-kms-gen')
                    extra = [*recipe['base_flags'](), *[str(f) for f in recipe['includes'](generated)]]
                else:
                    extra = [str(f) for f in recipe['owner_includes']()]
            text = subprocess.check_output(['clang', '--target=i686-unknown-elf', '-ffreestanding',
                '-I', str(ROOT/'src/kernel/include'), *extra, '-E', '-P', str(source)], text=True)
            for name, body in re.findall(r'const struct display_driver\s+(\w+)\s*=\s*\{(.*?)\};', text, re.S):
                if name not in order: continue
                files = re.search(r'\.attempt_files\s*=\s*\{([^}]*)\}', body)
                declared[name] = re.findall(r'"([^"]*)"', files[1]) if files else []
                mask = re.search(r'\.attempt_3d_mask\s*=\s*([^,]+)', body)
                if mask:
                    bits = [int(n.strip().rstrip('uU'), 0) for n in mask[1].split('<<')]
                    value = bits[0] if len(bits) == 1 else bits[0] << bits[1]
                    self.assertLess(value, 1 << len(declared[name]), name + ': mask outside declared paths')
                    for i, path in enumerate(declared[name]):
                        if value & (1 << i):
                            # fx-q3lease3: a 3D owner's keyed marker (accel-3d-*).
                            self.assertTrue(path.startswith('accel-3d-'),
                                            name + ': recovery exemption must guard only 3D')
                folder = source.parent.name
                key = tuple(sorted([folder, *shared.get(folder, [])]))
                groups.setdefault(key, []).append(name)
        self.assertEqual(set(declared), set(order))
        for key, names in groups.items():
            paths = [video/k for k in key]
            sources = '\n'.join(texts(paths))
            found = set(literal.findall(sources))
            patterns = {d for n in names for d in declared[n]}
            for pattern in patterns:
                self.assertTrue(re.fullmatch(r'[A-Za-z0-9%_-]+\.cfg', pattern) and pattern.count('%') <= 1, pattern)
                self.assertTrue(pattern.count('%') == pattern.count('%04x'), pattern)
            def covered(path):
                return any(re.fullmatch(re.escape(d).replace('%04x', '(?:[0-9a-f]{4}|%04x)'), path) for d in patterns)
            missing = sorted(p for p in found if not covered(p))
            self.assertEqual(missing, [], f'{names}: undeclared attempt files')
            for pattern in patterns:
                rx = re.escape(pattern).replace('%04x', '(?:[0-9a-f]{4}|%04x)')
                self.assertTrue(any(re.fullmatch(rx, p) for p in found), f'{names}: stale {pattern}')
            for name in names:
                if not declared[name]:
                    self.assertIn('display_attempt_marker(', sources, f'{name}: no attempt file and no keyed marker')
        for stub in stubs:   # the module's declarations are the driver's (KM9 step 11 compares them with the manifest)
            module = (video/stub/'module.c').read_text()
            leaves = re.search(r'\.attempt_files\s*=\s*\{([^}]*)\}', module)
            self.assertEqual(re.findall(r'"([^"]*)"', leaves[1]) if leaves else [], declared[stub + '_driver'], stub)
            mask = re.search(r'\.attempt_3d_mask\s*=\s*([^,)\s]+)', module)
            self.assertEqual(int(mask[1], 0) if mask else 0, 0, stub)   # K1: no 3D mask yet
        print(f'Attempt files: {len(order)} registered drivers, {sum(map(len, declared.values()))} declarations PASS')

    def run_host(self, sources, extra=(), wrapper=False, arguments=(), functions=()):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='display-model-',dir=folder) as tmp:
            tmp = Path(tmp)
            # These unit fixtures exercise one production function. Including
            # the entire driver also roots its registration tables under ASan,
            # so --gc-sections cannot isolate the unrelated hardware owner.
            # Copy the exact source range, keep its original diagnostics, and
            # instrument it normally; no sanitizer or linker check is disabled.
            for path, first, following, name in functions:
                source = (ROOT/path).read_text()
                self.assertEqual(source.count(first), 1)
                self.assertEqual(source.count(following), 1)
                begin = source.index(first)
                end = source.index(following, begin)
                line = source.count('\n', 0, begin) + 1
                (tmp/name).write_text(f'#line {line} "{ROOT/path}"\n'+source[begin:end])
            if wrapper:
                source = (ROOT/'sdk/libciuki/posix.c').read_text()
                first = source.index('int ciuki_display_engine_info(')
                last = source.index('\nint ciuki_display_info(',first)
                (tmp/'display_query_wrapper.inc').write_text(source[first:last])
            if any('savage_fullscreen_fixture.inc' in (ROOT/p).read_text() for p in sources if str(p).endswith('.c')):
                sources=list(sources)+[str(p.relative_to(ROOT)) for p in runpy.run_path(str(ROOT/'tests/host/test_savage_owner.py'))['sources']()]
            binary = tmp/'test'
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize='+sanitizer,'-fno-sanitize-recover=undefined',
                '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                '-I',str(ROOT/'src/kernel/include'),'-I',str(tmp),*extra,
                *(str(ROOT/s) for s in sources),'-o',str(binary)],check=True)
            subprocess.run([str(binary),*arguments],check=True)

    def test_abi_oracle(self):
        folder=ROOT/'build/host'; folder.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='display-abi-',dir=folder) as tmp:
            output=Path(tmp)/'target.json'
            subprocess.run(['python3',str(ROOT/'scripts/test/abi_layout_dump.py'),'--output',str(output)],check=True)
            # fx-dsound3d: w32/dinput.h includes <w32/user32.h>.
            self.run_host(['tests/host/abi_layout_test.c','sdk/win32/input/formats.c'],arguments=[str(output)],extra=['-I',str(ROOT/'sdk/win32/include'),'-DW32_HOST_MODEL'])

    def test_target_translation_units(self):
        spec=importlib.util.spec_from_file_location('display_kernel_flags',ROOT/'scripts/build_kernel.py')
        module=importlib.util.module_from_spec(spec); spec.loader.exec_module(module)
        sources=[
            'drivers/video/attempt.c',
            'drivers/video/chipshiqv/chipshiqv.c',
            'drivers/video/chipshiqv/hiqv_engine.c',
            'drivers/video/cirrus/driver.c',
            'drivers/video/cirrus/ddx.c',
            'drivers/video/i740/driver.c',
            'drivers/video/i810/driver.c',
            'drivers/video/i810/memory.c',
            'drivers/video/intel2d/driver.c',
            'drivers/video/intel2d/engine.c',
            'drivers/video/mach64/driver.c',
            'drivers/video/mach64/ddx.c',
            'drivers/video/mach64/engine.c',
            'drivers/video/matrox/driver.c',
            'drivers/video/matrox/engine.c',
            'drivers/video/native.c',
            'drivers/video/native_hw.c',
            'drivers/video/neomagic/cursor.c',
            'drivers/video/neomagic/driver.c',
            'drivers/video/neomagic/engine.c',
            'drivers/video/nv2d/adapter.c',
            'drivers/video/nv2d/dma_hw.c',
            'drivers/video/nv2d/engine.c',
            'drivers/video/nv2d/hardware.c',
            'drivers/video/radeon2d/cursor.c',
            'drivers/video/radeon2d/driver.c',
            'drivers/video/radeon2d/engine.c',
            'drivers/video/rage128/driver.c',
            'drivers/video/rage128/engine.c',
            'drivers/video/registry.c',
            'drivers/video/riva128/driver.c',
            'drivers/video/riva128/engine.c',
            'drivers/video/s3legacy/driver.c',
            'drivers/video/s3legacy/engine.c',
            'drivers/video/s3legacy/platform.c',
            'drivers/video/s3savage/register.c',
            'drivers/video/s3savage/owner.c',
            'drivers/video/s3savage/savage3d_owner.c',
            'drivers/video/s3savage/platform.c',
            'drivers/video/s3savage/engine_ddx.c',
            'drivers/video/s3savage/ddx.c',
            'drivers/video/xddx/services.c',
            'drivers/video/xddx/vga_mode.c',
            'drivers/video/xddx/vgahw.c',
            'drivers/video/xddx/resources.c',
            'drivers/video/xddx/dri1.c',
            'drivers/video/s3trio64/engine.c',
            'drivers/video/sis/cursor.c',
            'drivers/video/sis/engine.c',
            'drivers/video/sis/register.c',
            'drivers/video/swdib.c',
            'drivers/video/tdfx/driver.c',
            'drivers/video/tdfx/ddx.c',
            'drivers/video/trident/driver.c',
            'drivers/video/trident/ddx.c',
            'drivers/video/unichrome/driver.c',
            'drivers/video/unichrome/engine.c',
            'drivers/video/vmwaresvga/driver.c',
            'drivers/video/vmwaresvga/engine.c',
            'drivers/video/vmwaresvga/io.c',
            'drivers/video/batch.c',
            'proc/display_batch.c',
            'proc/surface.c',
            'proc/grants.c',
            'drivers/fbdev.c',
            'core/devices.c',
            'core/display.c',
            'core/display_present.c',
            'vm/biosvm.c',
            'core/hardware_check.c',
            'core/hardware_check_model.c',
            'proc/syscalls_desktop.c',
        ]
        folder=ROOT/'build/host'; folder.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='display-target-',dir=folder) as tmp:
            objects=[]
            for source in sources:
                obj=Path(tmp)/(source.replace('/','_')+'.o')
                subprocess.run(['clang',*module.CFLAGS,'-I',str(ROOT/'src/kernel/include'),
                    '-c',str(ROOT/'src/kernel'/source),'-o',str(obj)],check=True)
                objects.append(obj)
            symbols={}
            for obj in objects:
                output=subprocess.check_output(['nm','-g','--defined-only',str(obj)],text=True)
                for line in output.splitlines():
                    fields=line.split()
                    if len(fields)!=3 or fields[1] in ('W','V'): continue
                    name=fields[2]
                    self.assertNotIn(name,symbols,f'duplicate target symbol {name}: {obj}, {symbols.get(name)}')
                    symbols[name]=obj
        builder=(ROOT/'scripts/build_kernel.py').read_text()
        self.assertIn('drivers/video/s3savage/build.py',builder)
        for name in ('registry.c','attempt.c','register.c','swdib.c',
                     'owner.c','platform.c','engine_ddx.c'):
            self.assertIn('"'+name+'"',builder)

    def test_keyed_attempt_markers(self):
        self.run_host(['tests/host/display_attempt_test.c','src/kernel/drivers/video/attempt.c',
            'src/kernel/lib/fmt.c'])

    def test_attempt_automatic_skip_driver(self):
        """fx-glacc: DM8 with the Windows 98 ASD rule (two failed boots), the
        unrelated-panic exemption and the T23 upd12r boot 73 sequence, on the
        production registry with the boot history providers faked. Round 2:
        the record's phase against every storage cut, and the previous boot's
        end known only from the hangdiag breadcrumb (production classifier)."""
        self.run_host(['tests/host/display_attempt_asd_test.c','src/kernel/drivers/video/attempt.c',
            'src/kernel/lib/fmt.c','src/kernel/core/hangdiag_model.c'],['-DDISPLAY_ATTEMPT_HOST'])

    def test_display_class_one_asd_policy(self):
        """fx-glacc round 2: the display class's Automatic Skip Driver count is
        DM8's per-device record only. Whole starts on the production loader
        model, core/bootstat.c, the registry's gate and DM8: two startup hangs
        then the administrator's retry, the unrelated-panic exemption, the
        deliberate exclusions, an older kernel's class skip."""
        self.run_host(['tests/host/display_asd_boot_test.c','src/kernel/drivers/video/attempt.c',
            'src/kernel/drivers/video/registry.c','src/kernel/core/bootstat.c','src/kernel/lib/fmt.c'],
            ['-DDISPLAY_ATTEMPT_HOST','-DFS_HOST','-D_POSIX_C_SOURCE=200809L','-pthread',
             '-I',str(ROOT/'src/kernel/fs')])

    @staticmethod
    def production_attempt_rows():
        """fx-q3lease3: every production display_driver descriptor, as
        compiled (macros expanded), with the 3D owner marker each declares.
        A 3D owner key is a literal passed to display_attempt_marker/bg_marker
        (or MARKER_KEY) that is not the driver's own id."""
        video=ROOT/'src/kernel/drivers/video'
        keys=set()
        for f in video.rglob('*.[ch]'):
            text=f.read_text(errors='replace')
            keys.update(re.findall(r'(?:display_attempt_marker|bg_marker)\(\s*[^,]+,\s*"([a-z0-9_-]+)"',text))
            keys.update(re.findall(r'#define\s+MARKER_KEY\s+"([a-z0-9_-]+)"',text))
        rows=[]
        for f in sorted(video.rglob('*.c')):
            if 'struct display_driver' not in f.read_text(errors='replace'): continue
            text=subprocess.check_output(['clang','-ffreestanding','-E','-P',
                '-I',str(ROOT/'src/kernel/include'),str(f)],text=True)
            for m in re.finditer(r'const struct display_driver\s+(\w+)\s*=\s*\{(.*?)\};',text,re.S):
                body=m[2]
                ident=re.search(r'\.id\s*=\s*"([^"]+)"',body)
                files=re.search(r'\.attempt_files\s*=\s*\{([^}]*)\}',body)
                if not ident or not files: continue
                paths=[p.strip() for p in files[1].split(',') if p.strip()]
                mask=re.search(r'\.attempt_3d_mask\s*=\s*([^,]+?)\s*,',body)
                mask=eval(mask[1].replace('u','')) if mask else 0
                three=None; vendor=0x8086
                for index,path in enumerate(paths):
                    leaf=re.match(r'"accel-([a-z0-9_-]+?)-([0-9a-f]{4})-%04x\.cfg"$',path)
                    if leaf and leaf[1] in keys and leaf[1]!=ident[1]:
                        three=(leaf[1],index); vendor=int(leaf[2],16)
                rows.append((m[1],ident[1],three,vendor,paths,mask))
        return rows

    def test_production_3d_markers_never_veto_2d(self):
        rows=self.production_attempt_rows()
        names={row[0] for row in rows}
        for expected in ('s3savage_driver','mach64_driver','intel2d_gen2_driver','radeon2d_driver',
                         'matrox_driver','sis300_driver','tdfx_driver','unichrome_driver','vmwaresvga_driver'):
            self.assertIn(expected,names)
        for symbol,_,three,_,_,mask in rows:
            if three:
                self.assertTrue(mask & (1<<three[1]),f'{symbol}: 3D owner marker {three[0]} lacks attempt_3d_mask')
        folder=ROOT/'build/host'; folder.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='display-production-',dir=folder) as tmp:
            lines=[]
            for symbol,ident,three,vendor,paths,mask in rows:
                padded=(paths+['0']*3)[:3]
                lines.append(f'{{"{symbol}","{ident}",{chr(34)+three[0]+chr(34) if three else "0"},'
                             f'{vendor},0x1234,{{{",".join(padded)}}},{mask}u}},')
            (Path(tmp)/'display_attempt_production.inc').write_text('\n'.join(lines)+'\n')
            binary=Path(tmp)/'test'
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=undefined','-fno-sanitize-recover=undefined','-DPRODUCTION_DESCRIPTORS',
                '-I',str(ROOT/'src/kernel/include'),'-I',tmp,
                str(ROOT/'tests/host/display_attempt_test.c'),
                str(ROOT/'src/kernel/drivers/video/attempt.c'),str(ROOT/'src/kernel/lib/fmt.c'),
                '-o',str(binary)],check=True)
            subprocess.run([str(binary)],check=True)

    def test_kernel_syscall(self):
        self.run_host(['tests/host/proc/desktop_test.c','tests/host/proc/signal_legacy.c',
            'src/kernel/lib/sha256.c','src/kernel/lib/fmt.c','src/kernel/probes/selector.c'],
            ['-ffunction-sections','-fdata-sections','-Wl,--gc-sections'])

    def test_software_goldens(self):
        self.run_host(['tests/host/swdib_test.c','src/kernel/drivers/video/swdib.c'])

    def test_registry_integration(self):
        self.run_host(['tests/host/display_driver_test.c'])

    def test_adapter_cursor_evidence(self):
        self.run_host(['tests/host/display_adapter_test.c'],
            functions=[('src/kernel/drivers/video/s3savage/register.c',
                        'static int cursor_test(',
                        'extern void savage3d_desktop_presented(',
                        'display_cursor_fixture.inc')])

    def test_sdk_protocol(self):
        self.run_host(['tests/host/display_query_test.c','apps/desktop/protocol.c'],wrapper=True)

if __name__=='__main__': unittest.main()
