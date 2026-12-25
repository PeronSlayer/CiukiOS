"""Shared DDX contract: one upstream inventory and collision-free target ports.

Host compilation/linking only; no kernel image and no emulator.
"""
from pathlib import Path
import hashlib
import json
import runpy
import subprocess
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VIDEO = ROOT / 'src/kernel/drivers/video'
SERVER = ROOT / 'third_party/xorg-server-headers'


def run(argv, **kwargs):
    return subprocess.run([str(a) for a in argv], check=True, **kwargs)


class XddxTests(unittest.TestCase):
    def test_single_upstream_inventory(self):
        record = json.loads((SERVER / 'UPSTREAM.json').read_text())
        listed = dict(reversed(row.split('  ', 1)) for row in (SERVER / 'SHA256SUMS').read_text().splitlines())
        self.assertEqual(listed, {**record['files'], record['archive']: record['archive_sha256']})
        self.assertEqual(set(record['files']), set(record['original_paths']))
        # No duplicated VBE header or COPYING from the two imports.
        originals = list(record['original_paths'].values())
        self.assertEqual(len(originals), len(set(originals)))
        for name, digest in listed.items():
            self.assertEqual(hashlib.sha256((SERVER / name).read_bytes()).hexdigest(), digest, name)
        archive = SERVER / 'xorg-server-1.7.7.tar.bz2'
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), record['archive_sha256'])
        with tarfile.open(archive) as tar:
            for name, original in record['original_paths'].items():
                self.assertEqual((SERVER / name).read_bytes(),
                                 tar.extractfile('xorg-server-1.7.7/' + original).read(), name)
        self.assertFalse((ROOT / 'third_party/xorg-server-1.7.7-vbe').exists())
        self.assertFalse((SERVER / 'upstream').exists())

    def test_all_platform_headers_and_private_objects(self):
        build = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-', dir=folder) as temp:
            out = Path(temp)
            # Both kernel consumers see exactly the same services definition.
            header = out / 'headers.c'
            header.write_text('#include "src/kernel/drivers/video/vesa/ddx.h"\n'
                              '#include "src/kernel/drivers/video/s3savage/ddx.h"\n'
                              '#include "third_party/xf86-video-s3virge-1.10.4/ciuki/s3v_port.h"\n'
                              '#include "src/kernel/drivers/video/mach64/ddx.h"\n'
                              '#include "third_party/xf86-video-tdfx-1.5.0/ciuki/tdfx_port.h"\n'
                              '#include "third_party/xf86-video-sis-0.12.0/ciuki/sis_port.h"\n'
                              '#include "src/kernel/drivers/video/trident/ddx.h"\n'
                              '#include "src/kernel/drivers/video/cirrus/ddx.h"\n'
                              '#include "third_party/xf86-video-mga-2.0.1/ciuki/mga_port.h"\n'
                              '#include "third_party/xf86-video-nv-2.1.17/ciuki/riva_port.h"\n'
                              '#include "third_party/xf86-video-intel-2.21.15/ciuki/intel_port.h"\n'
                              'static const struct xddx_services services = {0};\n'
                              'const struct xddx_services *test(void) { return &services; }\n')
            run(['clang', *build['CFLAGS'], '-I', ROOT, '-I', VIDEO / 'xddx/include', '-I', ROOT / 'src/kernel/include',
                 '-fsyntax-only', header])
            ports, exported = [], set()
            for family, prefix in (('vesa', 'vesa_ddx_'), ('s3virge', 's3v_port_'), ('s3savage', 'savage_ddx_'),
                                   ('mach64', 'm64_port_'), ('tdfx', 'tdfx_port_'), ('sis', 'sis_port_'),
                                   ('rage128', 'r128_port_'), ('trident', 'trident_port_'), ('cirrus', 'cirrus_port_'),
                                   ('matrox', 'mga_port_'), ('riva128', 'riva_port_'),
                                   ('intelddx', 'intel_ddx_')):
                recipe = runpy.run_path(str(VIDEO / family / 'build.py'))
                objects = []
                for index, source in enumerate(recipe['sources']()):
                    obj = out / f'{family}-{index}.o'
                    run(['clang', *build['CFLAGS'], *recipe['flags'](build['KERNEL_FRAME_LIMIT']),
                         *recipe['includes'](), '-c', source, '-o', obj])
                    objects.append(obj)
                port = recipe['combine'](run, objects, out / f'{family}.o')
                listing = run(['llvm-nm', '--defined-only', '--extern-only', port],
                              capture_output=True, text=True).stdout
                names = {line.split()[-1] for line in listing.splitlines()}
                self.assertTrue(names)
                self.assertTrue(all(n.startswith(prefix) for n in names), sorted(names))
                self.assertFalse(exported & names, sorted(exported & names))
                exported |= names
                undefined = run(['llvm-nm', '-u', port], capture_output=True, text=True).stdout
                self.assertLessEqual({line.split()[-1] for line in undefined.splitlines()},
                                     recipe['ALLOWED_UNDEFINED'])
                dis = run(['llvm-objdump', '-d', '--no-show-raw-insn', port],
                          capture_output=True, text=True).stdout
                self.assertEqual(build['audit_disassembly'](dis, {}), [])
                print(f'{family}: {len(names)} private-prefix exports; nm, undefined-symbol and FPU audit PASS')
                ports.append(port)
            # Duplicate external definitions fail the actual relocatable link.
            run(['ld.lld', '-m', 'elf_i386', '-r', *ports, '-o', out / 'both.o'])


# fx-xddxinteg round 5: the kernel's native DDX ports on ONE X server.
KERNEL_RECIPES = ('drivers/video/s3virge/build.py', 'drivers/video/vesa/build.py', 'drivers/video/s3savage/build.py',
                  'drivers/video/mach64/build.py', 'drivers/video/tdfx/build.py', 'drivers/video/sis/build.py',
                  'drivers/video/rage128/build.py', 'drivers/video/trident/build.py', 'drivers/video/cirrus/build.py',
                  'drivers/video/matrox/build.py', 'drivers/video/riva128/build.py',
                  'drivers/video/vmwaresvga/ddx/build.py', 'drivers/video/nv2d/ddx/build.py')
# The server functions whose code differs between the server configuration
# (xorg-server.h: RENDER, PANORAMIX) and a port's configuration without them:
# the two allocations of records with RENDER-dependent members (the larger
# layout serves both) and the ARGB cursor path (only xf86-video-vmware, built
# with RENDER, registers ARGB entry points; the others leave them NULL in the
# server's zeroed record).
CONFIGURATION_DEPENDENT = {'XAACreateInfoRec', 'xf86CreateCursorInfoRec', 'xddx_cursor_load_argb',
                           # f7-family-radeon-r300 21.22: the ramdac record's
                           # ARGB halves (cursor.h:58-60, RENDER only).
                           'xddx_ramdac_decide', 'xddx_ramdac_argb',
                           'xddx_cursor_decide', 'cursor_record', 'xddx_xf86_cursors_init_core',
                           'xf86_crtc_convert_cursor_to_argb', 'xf86_load_cursor_argb',
                           'xf86_load_cursor_image', 'xf86_reload_cursors',
                           # The pinned helper's whole body is under RENDER;
                           # it reads only CRTC/output records, whose layout is invariant.
                           'xf86CrtcSetScreenSubpixelOrder',
                           # Native ARGB preflight is referenced only by the Render cursor core.
                           'xddx_crtc_use_argb',
                           # fx-intelops round 5: xorg-server 1.7.7 dri.c (whole)
                           # refuses a DRI screen under Xinerama only with PANORAMIX
                           # (dri.c 341-349, the global noPanoramiXExtension; no record).
                           'DRIScreenInit'}


def quiet(argv, **kwargs):
    return subprocess.run([str(a) for a in argv], check=True, capture_output=True, text=True, **kwargs)


def functions(obj):
    """Per-function instruction text with addresses and branch targets removed
    (relocation symbol names kept)."""
    import re
    listing = quiet(['llvm-objdump', '-d', '-r', '--no-show-raw-insn', '--no-leading-addr', obj]).stdout
    found, name = {}, None
    for line in listing.splitlines():
        m = re.match(r'^(?:[0-9a-f]+ )?<(.+)>:$', line)
        if m:
            name = m.group(1)
            found[name] = []
            continue
        words = line.split()
        if not name or not words:
            continue
        if words[0].startswith('R_386'):
            # i386 REL relocations keep the addend in the instruction: an
            # offset into a merged string section or into .text (a static
            # function's address) moves when a configuration adds a message
            # string or code anywhere before it (xorg-server 1.7.7 dri.c
            # DRIScreenInit's PANORAMIX branch, fx-intelops round 5). That is
            # the unit's layout, not a record member, so it is dropped; data
            # and bss addends (which include a static record's member offset)
            # are kept.
            if (words[-1].startswith('.rodata.str') or words[-1] == '.text') and found[name]:
                found[name][-1] = re.sub(r'\s*# imm = 0x[0-9A-F]+$', '',
                                         re.sub(r'\$0x[0-9a-f]+', '$addend', found[name][-1]))
            found[name].append(words[0] + ' ' + re.sub(r'\.L\S+|[+-]0x[0-9a-f]+', '', words[-1]))
        elif words[0].startswith(('j', 'call')):
            found[name].append(words[0])
        else:
            found[name].append(' '.join(words))
    # Alignment padding before the next function is not the function's code:
    # its length follows the function's start address, which earlier
    # configuration-dependent code in the same unit moves (crtc.c's
    # PictureSetSubpixelOrder, f7-family-radeon-r300 21.22).
    for body in found.values():
        while body and body[-1].split()[0].startswith('nop'):
            body.pop()
    return found


class SharedServerTests(unittest.TestCase):
    """One X server linked once for every native port (xddx/build.py
    link_ports, scripts/build_kernel.py xddx_server_objects/ddx_port_objects)."""

    @classmethod
    def setUpClass(cls):
        cls.build = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        cls.xddx = runpy.run_path(str(VIDEO / 'xddx/build.py'))
        cls.folder = ROOT / 'build/host'
        cls.folder.mkdir(parents=True, exist_ok=True)

    def test_kernel_bundle_and_module_port(self):
        # fx-kmod K2 (docs/design/kernel-modules.md section 13.2): every native DDX port is in its
        # family's module and imports the kernel's one X server; the kernel links the server alone
        # (link_server), keeping global exactly what the ports import; only the VESA firmware-profile
        # port stays built in, and Savage's firmware-profile port links its own server view.
        build, xddx = self.build, self.xddx
        with tempfile.TemporaryDirectory(prefix='xddx-shared-', dir=self.folder) as temp:
            out = Path(temp)
            server = build['xddx_server_objects'](out, quiet)
            server_names = xddx['server_globals'](server)
            builtin = [r for r in KERNEL_RECIPES if r not in build['MODULE_RECIPES']]
            self.assertEqual([build['xddx_family'](r) for r in builtin], ['vesa'])
            imported, native = set(), 0
            for recipe_path in sorted(build['MODULE_RECIPES']):
                family = build['xddx_family'](recipe_path)
                objects, exports, is_native = build['ddx_port_objects'](recipe_path, out / 'kmod' / family, quiet)
                module = build['module_port_object'](recipe_path, out / 'kmod' / family, quiet, server_dir=out)
                defined = {line.split()[-1] for line in quiet(['llvm-nm', '-g', '--defined-only', module]).stdout.splitlines()}
                self.assertTrue(defined and all(n.startswith(exports.rstrip('*')) for n in defined), (family, sorted(defined)[:8]))
                undefined = {line.split()[-1] for line in quiet(['llvm-nm', '-u', module]).stdout.splitlines()}
                if is_native:
                    native += 1
                    # A native port compiles none of the server's sources and defines none of its names.
                    self.assertFalse(any(o.name.startswith(family + 'ddx_xserver') for o in objects), family)
                    self.assertFalse(defined & server_names, family)
                    # fx-ddxnouveau: a recipe's own ALLOWED_UNDEFINED (NVIDIA.CKM's DDX transport
                    # imports); fx-r300 continuation 18: a recipe's MODULE_IMPORTS resolve inside its
                    # module (RADEON.CKM: the ATI KMS DDX's libdrm transport over the staged radeon_kms object).
                    recipe = runpy.run_path(str(ROOT / 'src/kernel' / recipe_path))
                    inside = set(recipe.get('MODULE_IMPORTS', ()))
                    allowed = recipe.get('ALLOWED_UNDEFINED', xddx['ALLOWED_UNDEFINED'])
                    self.assertLessEqual(undefined, server_names | allowed | inside, family)
                    self.assertFalse(inside & server_names, family)
                    imported |= undefined & server_names
                else:
                    self.assertEqual(family, 's3savage')       # its own server view, nothing imported from it
                    self.assertLessEqual(undefined, xddx['ALLOWED_UNDEFINED'], family)
                self.assertLess(len(quiet(['llvm-readelf', '-S', module]).stdout.splitlines()), 64)
            self.assertEqual(native, len(build['MODULE_RECIPES']) - 1)
            # The kernel's one server: exactly the imported names stay global, each defined once.
            linked = xddx['link_server'](quiet, server, sorted(imported), out / 'xddx_server.o')
            exported = {line.split()[-1] for line in quiet(['llvm-nm', '-g', '--defined-only', linked]).stdout.splitlines()}
            self.assertEqual(exported, imported)
            for name in ('xddx_current', 'xddx_open', 'xf86Screens', '__adddf3'):
                if name in imported:
                    self.assertEqual(sum(1 for line in quiet(['llvm-nm', linked]).stdout.splitlines()
                                         if line.split()[-1] == name), 1, name)
            self.assertLessEqual({line.split()[-1] for line in quiet(['llvm-nm', '-u', linked]).stdout.splitlines()},
                                 xddx['ALLOWED_UNDEFINED'])
            sections = quiet(['llvm-readelf', '-S', linked]).stdout
            for name in ('.text.', '.rodata.', '.data.', '.bss.'):
                self.assertNotIn(' ' + name, sections)
            dis = quiet(['llvm-objdump', '-d', '--no-show-raw-insn', linked]).stdout
            self.assertEqual(build['audit_disassembly'](dis, {}), [])
            # A name the server does not define cannot be kept.
            with self.assertRaises(SystemExit):
                xddx['link_server'](quiet, server, ['xddx_no_such_name'], out / 'bad_server.o')
            # The firmware-profile VESA port alone through the same link step.
            objects, exports, is_native = build['ddx_port_objects'](builtin[0], out, quiet)
            self.assertFalse(is_native)
            alone = xddx['link_ports'](quiet, [], [(objects, exports)], out / 'vesa.o')
            names = {line.split()[-1] for line in quiet(['llvm-nm', '-g', '--defined-only', alone]).stdout.splitlines()}
            self.assertTrue(names and all(n.startswith(exports.rstrip('*')) for n in names), sorted(names)[:8])
            size = lambda o: sum(int(x) for x in quiet(['llvm-size', o]).stdout.splitlines()[-1].split()[:3])
            print(f'one server for {native} module ports: {len(imported)} imported names, server {size(linked)} bytes PASS')

    def test_port_defining_a_server_symbol_is_refused(self):
        with tempfile.TemporaryDirectory(prefix='xddx-hookdef-', dir=self.folder) as temp:
            out = Path(temp)
            server = out / 'server.c'
            server.write_text('__attribute__((weak)) int xddx_driver_i2c(void) { return 0; }\n'
                              'int server_entry(void) { return xddx_driver_i2c(); }\n')
            port = out / 'port.c'
            port.write_text('int server_entry(void);\nint xddx_driver_i2c(void) { return 1; }\n'
                            'int fix_port_go(void) { return server_entry(); }\n')
            objects = []
            for source in (server, port):
                obj = source.with_suffix('.o')
                quiet(['clang', '--target=i686-unknown-elf', '-O2', '-ffunction-sections', '-fdata-sections',
                       '-c', source, '-o', obj])
                objects.append(obj)
            with self.assertRaises(SystemExit) as refused:
                self.xddx['link_ports'](quiet, [objects[0]], [([objects[1]], 'fix_port_*')], out / 'bundle.o')
            self.assertIn('xddx_driver_i2c', str(refused.exception))

    def test_sections_no_export_reaches_are_dropped(self):
        with tempfile.TemporaryDirectory(prefix='xddx-gc-', dir=self.folder) as temp:
            out = Path(temp)
            server = out / 'server.c'
            server.write_text('int server_used(int x) { return x * 3; }\n'
                              'int server_unused(int x) { return x * 5; }\n'
                              'int server_table[64] = {1};\nint server_dead_table[64] = {2};\n'
                              '__attribute__((noinline)) int by_pointer(int x) { return x * 7; }\n'
                              'int (*volatile server_hook)(int) = by_pointer;\n')
            port = out / 'port.c'
            port.write_text('int server_used(int); extern int server_table[64]; extern int (*volatile server_hook)(int);\n'
                            'int fix_port_go(int i) { return server_used(i) + server_table[i & 63] + server_hook(i); }\n'
                            'int fix_internal_dead(int i) { return i - 1; }\n')
            objects = []
            for source in (server, port):
                obj = source.with_suffix('.o')
                quiet(['clang', '--target=i686-unknown-elf', '-O2', '-fno-inline', '-ffunction-sections',
                       '-fdata-sections', '-c', source, '-o', obj])
                objects.append(obj)
            bundle = self.xddx['link_ports'](quiet, [objects[0]], [([objects[1]], 'fix_port_*')], out / 'bundle.o')
            names = {line.split()[-1] for line in quiet(['llvm-nm', bundle]).stdout.splitlines()}
            self.assertLessEqual({'fix_port_go', 'server_used', 'server_table', 'server_hook', 'by_pointer'}, names)
            self.assertFalse({'server_unused', 'server_dead_table', 'fix_internal_dead'} & names, sorted(names))
            self.assertEqual({line.split()[-1] for line in quiet(['llvm-nm', '-g', '--defined-only', bundle]).stdout.splitlines()},
                             {'fix_port_go'})

    def test_server_configuration_is_layout_safe(self):
        """The server is built with xorg-server.h's RENDER/PANORAMIX; ports may
        be built without them. Every server unit's code is the same in both
        configurations except CONFIGURATION_DEPENDENT, so the server reads no
        member that the configuration moves."""
        build, xddx = self.build, self.xddx
        plain_flags = [f for f in xddx['server_flags'](build['KERNEL_FRAME_LIMIT'])
                       if f not in xddx['SERVER_DEFINES'] and f not in xddx['SECTION_FLAGS']]
        render_flags = [*plain_flags, *xddx['SERVER_DEFINES']]
        self.assertEqual(set(xddx['SERVER_DEFINES']), {'-DRENDER=1', '-DPANORAMIX=1'})
        with tempfile.TemporaryDirectory(prefix='xddx-config-', dir=self.folder) as temp:
            out = Path(temp)
            # RENDER controls the new helper's presence, rather than the
            # layout of the records it reads. Check that separately so its
            # configuration exemption cannot hide a moved field.
            probe = out / 'crtc-layout.c'
            probe.write_text('''#include "xddx.h"
#include "xf86Crtc.h"
const unsigned crtc_layout[] __attribute__((section(".xddx_crtc_layout"))) = {
    sizeof(struct xddx), offsetof(struct xddx, screens),
    sizeof(struct xddx_screen), offsetof(struct xddx_screen, screen),
    sizeof(ScreenRec), offsetof(ScreenRec, myNum), offsetof(ScreenRec, subpixel_order),
    sizeof(ScrnInfoRec), offsetof(ScrnInfoRec, privates),
    sizeof(xf86CrtcConfigRec), offsetof(xf86CrtcConfigRec, num_crtc),
    offsetof(xf86CrtcConfigRec, crtc), offsetof(xf86CrtcConfigRec, num_output),
    offsetof(xf86CrtcConfigRec, output), sizeof(xf86CrtcRec),
    offsetof(xf86CrtcRec, rotation), sizeof(xf86OutputRec),
    offsetof(xf86OutputRec, crtc), offsetof(xf86OutputRec, subpixel_order)
};
''')
            layouts = []
            for tag, flags in (('plain', plain_flags), ('render', render_flags)):
                obj, data = out / (tag + '-layout.o'), out / (tag + '-layout.bin')
                quiet(['clang', *build['CFLAGS'], *flags, *xddx['server_includes'](), '-c', probe, '-o', obj])
                quiet(['llvm-objcopy', '--dump-section=.xddx_crtc_layout=' + str(data), obj])
                layouts.append(data.read_bytes())
            self.assertEqual(layouts[0], layouts[1])
            differing = set()
            for index, source in enumerate(xddx['server_sources']()):
                code = []
                for tag, flags in (('plain', plain_flags), ('render', render_flags)):
                    obj = out / f'{index}-{tag}.o'
                    quiet(['clang', *build['CFLAGS'], '-g0', *flags, *xddx['server_includes'](), '-c', source, '-o', obj])
                    code.append(functions(obj))
                plain, render = code
                differing |= {n for n in set(plain) | set(render) if plain.get(n) != render.get(n)}
            self.assertLessEqual(differing, CONFIGURATION_DEPENDENT, sorted(differing - CONFIGURATION_DEPENDENT))
            self.assertIn('xddx_cursor_load_argb', differing)
            print(f'server configuration: {len(xddx["server_sources"]())} units, differing only in {sorted(differing)} PASS')

    def test_hooks_dispatch_to_the_running_port(self):
        with tempfile.TemporaryDirectory(prefix='xddx-hooks-', dir=self.folder) as temp:
            out = Path(temp)
            flags = ['-std=gnu99', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                     '-fno-omit-frame-pointer', *self.xddx['includes']([], False)]
            objects = []
            for index, source in enumerate(self.xddx['SHARED']):
                obj = out / f'{index}.o'
                quiet(['clang', *flags, '-Wno-everything', '-c', source, '-o', obj])
                objects.append(obj)
            binary = out / 'test'
            quiet(['clang', *flags, '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                   ROOT / 'tests/host/xddx_hooks_test.c', *objects, '-o', binary])
            print(quiet([binary], timeout=60).stdout.strip())
            resource_binary = out / 'resources'
            quiet(['clang', *flags, '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                   ROOT / 'tests/host/xddx_resources_test.c', *objects, '-o', resource_binary])
            print(quiet([resource_binary], timeout=60).stdout.strip())
            mapping_binary = out / 'mappings'
            quiet(['clang', *flags, '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                   ROOT / 'tests/host/xddx_mapping_test.c', *objects, '-o', mapping_binary])
            print(quiet([mapping_binary], timeout=60).stdout.strip())

    def test_unbind_references_and_private_slots(self):
        # fx-kmod K2 (lane unbind): the kernel-resident server's scanner of a
        # module's port (xddx_references) and the release of the ScrnInfo
        # private slots a port allocated (xddx_forget).
        with tempfile.TemporaryDirectory(prefix='xddx-unbind-', dir=self.folder) as temp:
            out = Path(temp)
            flags = ['-std=gnu99', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                     '-fno-omit-frame-pointer', *self.xddx['includes']([], False)]
            objects = []
            for index, source in enumerate(self.xddx['SHARED']):
                obj = out / f'{index}.o'
                quiet(['clang', *flags, '-Wno-everything', '-c', source, '-o', obj])
                objects.append(obj)
            binary = out / 'test'
            quiet(['clang', *flags, '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                   ROOT / 'tests/host/xddx_unbind_test.c', *objects,
                   '-Wl,--wrap=xddx_glx_references', '-o', binary])
            print(quiet([binary], timeout=60).stdout.strip())

    def test_ramdac_force_hw_cursor(self):
        # f7-family-radeon-r300 21.22: xf86ForceHWCursor over the shared
        # ramdac screen record (xorg-server 1.7.7 ramdac/xf86Cursor.c), in the
        # server's RENDER configuration (ARGB cursors) and without it.
        with tempfile.TemporaryDirectory(prefix='xddx-force-cursor-', dir=self.folder) as temp:
            out = Path(temp)
            for tag, defines in (('render', list(self.xddx['SERVER_DEFINES'])), ('plain', [])):
                flags = ['-std=gnu99', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                         '-fno-omit-frame-pointer', *defines, *self.xddx['server_includes'](False)]
                objects = []
                for index, source in enumerate(self.xddx['SHARED']):
                    obj = out / f'{tag}-{index}.o'
                    quiet(['clang', *flags, '-ffunction-sections', '-fdata-sections', '-Wno-everything',
                           '-c', source, '-o', obj])
                    objects.append(obj)
                binary = out / f'{tag}-test'
                quiet(['clang', *flags, '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                       ROOT / 'tests/host/xddx_force_cursor_test.c', *objects, '-Wl,--gc-sections', '-o', binary])
                print(quiet([binary], timeout=60).stdout.strip())

    def test_leave_per_callback_fault(self):
        # f7-family-radeon-r300 21.22: LeaveVT runs on its own fault record.
        with tempfile.TemporaryDirectory(prefix='xddx-leave-fault-', dir=self.folder) as temp:
            out = Path(temp)
            flags = ['-std=gnu99', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                     '-fno-omit-frame-pointer', *self.xddx['SERVER_DEFINES'], *self.xddx['server_includes'](False)]
            objects = []
            for index, source in enumerate(self.xddx['SHARED']):
                obj = out / f'{index}.o'
                quiet(['clang', *flags, '-ffunction-sections', '-fdata-sections', '-Wno-everything',
                       '-c', source, '-o', obj])
                objects.append(obj)
            binary = out / 'test'
            quiet(['clang', *flags, '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                   ROOT / 'tests/host/xddx_leave_fault_test.c', *objects, '-Wl,--gc-sections', '-o', binary])
            print(quiet([binary], timeout=60).stdout.strip())

    def test_dri1_drawable_lock_budget(self):
        # fx-chromefin part 9: the generated DRISpinLockTimeout (dri_generate.py)
        # cut from the native DRI view, run on a controlled clock. No native X
        # window reaches DRIClipNotify/DRILockTree on this platform, so the
        # production text is compiled alone.
        # fx-vialand: the one dri.c view (generate.py L23), on a lent master and
        # on the server's own one.
        text = (VIDEO / 'xddx/gen/dri.c.inc').read_text()
        start = text.index('\nstatic void\nDRIGetSecs(')
        end = text.index('\nstatic void\nDRILockTree(')
        with tempfile.TemporaryDirectory(prefix='xddx-dri-lock-', dir=self.folder) as temp:
            out = Path(temp)
            (out / 'dri_lock_slice.inc').write_text(text[start:end])
            binary = out / 'test'
            libdrm = ROOT / 'third_party/libdrm-2.4.110'
            quiet(['clang', '-std=gnu99', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                   '-fno-omit-frame-pointer', '-Wall', '-Wextra', '-Werror', '-I', out, '-I', libdrm,
                   '-I', libdrm / 'include/drm', ROOT / 'tests/host/xddx_dri_lock_test.c', '-o', binary])
            result = quiet([binary], timeout=300).stdout
            print(result.strip())
            self.assertIn('xddx DRI1 drawable lock budget PASS', result)

    def test_patch_ids_name_one_change(self):
        """f7-family-radeon-r300 21.22: a patch ID names the changes of one
        file in its namespace (the generator's PATCHES list and the PATCHES.md
        it cites). Continuation 8 reused T1-T4 of fi1236.c/msp3430.c/
        tda9885.c for rrtransform.c; ID-set comparisons cannot see that. The
        declared exceptions are E2, D6 and E7 (one change applied to sibling
        files, as their rows explain) and the whole-file include mechanism
        I1, documented once per view family."""
        import collections
        import re
        namespaces = (
            (VIDEO / 'xddx/generate.py', SERVER / 'PATCHES.md', {'E2', 'D6', 'E7'}, {'I1'}),
            (ROOT / 'third_party/xf86-video-vesa-2.3.0/ciuki/generate.py',
             ROOT / 'third_party/xf86-video-vesa-2.3.0/PATCHES.md', set(), set()),
        )
        for generator, document, spanning, mechanisms in namespaces:
            targets = collections.defaultdict(set)
            for patch in runpy.run_path(str(generator))['PATCHES']:
                targets[patch[0]].add(patch[1])
            rows = collections.Counter(re.findall(r'(?m)^\| ([A-Z]{1,2}[0-9]+) \|', document.read_text()))
            label = document.relative_to(ROOT)
            self.assertFalse(set(targets) - set(rows), (label, sorted(set(targets) - set(rows))))
            reused = {i: sorted(f) for i, f in targets.items() if len(f) > 1 and i not in spanning}
            self.assertFalse(reused, (label, reused))
            self.assertEqual({i for i, f in targets.items() if len(f) > 1}, spanning, label)
            repeated = {i: n for i, n in rows.items() if n > 1 and i not in mechanisms}
            self.assertFalse(repeated, (label, repeated))
        # Each generated server view lists only its own file's IDs.
        targets = collections.defaultdict(set)
        for patch in runpy.run_path(str(VIDEO / 'xddx/generate.py'))['PATCHES']:
            targets[patch[0]].add(patch[1])
        views = 0
        for view in sorted((VIDEO / 'xddx/gen').glob('*.inc')):
            head = view.read_text(encoding='utf-8', errors='replace')[:600]
            # One-file views; the composite mode-helper view (E1 selection
            # from several pinned files) names no single source file.
            m = re.search(r'Generated by generate.py from (xorg-server-1\.7\.7/\S+) .*?Patches applied: ([^.]*)\.',
                          head, re.S)
            if not m:
                continue
            name = Path(m.group(1)).name
            for ident in re.findall(r'\b([A-Z]{1,2}[0-9]+)\b', m.group(2)):
                if ident in targets:
                    self.assertIn(name, targets[ident], (view.name, ident))
            views += 1
        self.assertGreater(views, 20)
        print(f'patch IDs: one file per ID in {len(namespaces)} namespaces, {views} views list only their own IDs PASS')


if __name__ == '__main__':
    unittest.main()
