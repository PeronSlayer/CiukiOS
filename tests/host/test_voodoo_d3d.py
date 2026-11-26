#!/usr/bin/env python3
"""fx-voodoo12 round 3: the 3dfx Voodoo Graphics / Voodoo2 add-in board as
Direct3D's secondary adapter (docs/design/f7-family-3dfx-voodoo.md,
"Direct3D: the board as a secondary adapter").

1. wgl: the production WGL front end (sdk/win32/opengl32) with fake primary
   and board modules (tests/host/voodoo_wgl_test.c), one process per
   scenario: round 2's selection scenarios unchanged, and the second
   adapter's (one module per adapter, gl_board_query, the board's
   capability and device contexts, refusals).
2. ddraw: the authored DirectDraw's enumeration and creation of the board's
   device (tests/host/voodoo_ddraw_test.c over sdk/win32/ddraw).
3. patch: the Wine 9 platform patch's second-adapter hunks are present and
   the patch is the one config/wine9-d3d.json pins (application with
   --fuzz=0 on the pristine tree is wine9_d3d.prepare, run by the lane's
   report, not here: it needs the 30 MB archive).
4. wine-guid (round 5): the GUID a program passes to Wine's DirectDraw (the
   ddraw-wined3d shim and every Direct3D process: DirectDrawCreate/Ex ->
   DDRAW_Create -> ddraw_init -> ddraw_ciuki_driver_adapter) is taken as
   Windows DirectDraw takes it. The patch's own added lines of
   ddraw_ciuki_board_guid, ddraw_ciuki_driver_adapter and
   CIUKI_VOODOO_DEVICE_GUID are cut out of the patch and run against a
   stub wined3d (primary adapter, optional board adapter with its PCI
   identity): NULL, DDCREATE_HARDWAREONLY/EMULATIONONLY and the primary's
   GUID (IID_D3DDEVICE_D3DUID, the device_identifier Wine 9 lists for it,
   dlls/wined3d/directx.c:57,1774) give the primary; the present board's
   kit GUID the board; the other chip's kit GUID, a random GUID and a board
   of another identity DDERR_INVALIDDIRECTDRAWGUID; plus the wiring of the
   create path in the patch text.
5. wine-initialize (round 5 follow-up): IDirectDraw7::Initialize(guid), the
   COM path (CoCreateInstance(CLSID_DirectDraw) gives an object
   DDRAW_Create(NULL) made on the primary). The patch's ddraw sections are
   applied with --fuzz=0 to the vendored pristine files and the patched
   ddraw7_Initialize, ddraw_ciuki_rebind and ddraw_ciuki_pristine run on a
   stub wined3d that counts devices and stateblocks: NULL, DDCREATE_ and the
   primary's GUID initialise on the primary; the present board's GUID moves
   the object (device and primary stateblock recreated on the board, the
   primary's released, COM state kept); other GUIDs, failures and objects
   used before Initialize leave it as it was and uninitialised; a second
   Initialize and a DirectDrawCreate object answer DDERR_ALREADYINITIALIZED.
ASan/UBSan by default; --ubsan for the UBSan-only tier."""
from pathlib import Path
import hashlib
import json
import os
import re
import runpy
import shutil
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
OUT = ROOT / 'build/host/voodoo-d3d'
UBSAN = '--ubsan' in sys.argv
if UBSAN:
    sys.argv.remove('--ubsan')
SAN = 'undefined' if UBSAN else 'address,undefined'
WGL_SCENARIOS = ('fullscreen', 'refused-relay', 'windowed', 'window-env', 'window-reg', 'disable', 'precedence',
                 'glide-key-first', 'voodoo2-key', 'noboard', 'refusal', 'voodoo1', 'd3d-caps-first',
                 'adapter2-query', 'adapter2-noboard', 'adapter2-disable', 'adapter2-refused', 'adapter2-first')


def run(binary, scenario):
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1')
    return subprocess.run([str(binary), scenario], capture_output=True, text=True, env=env)


class VoodooD3D(unittest.TestCase):
    def test_1_wgl(self):
        from scripts.win32 import gdi32
        tiny = runpy.run_path(str(ROOT / 'sdk/libgl/build.py'))
        small = tiny['host_tinygl'](sanitize=not UBSAN)
        flags = ['-std=c17', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
                 '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=' + SAN,
                 '-fno-sanitize-recover=undefined', '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'),
                 '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'sdk/libgl/vendor/include'),
                 '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host')]
        units = [ROOT / 'tests/host/voodoo_wgl_test.c']
        units += sorted((ROOT / 'sdk/win32/opengl32').glob('*.c'))
        units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
        units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
                  ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('voodoo_wgl_test' + ('-ubsan' if UBSAN else ''))
        subprocess.run(['clang', *flags, *map(str, units), str(small), '-lm', '-pthread', '-o', str(binary)],
                       check=True)
        for scenario in WGL_SCENARIOS:
            r = run(binary, scenario)
            sys.stdout.write(r.stdout[-400:])
            self.assertEqual(r.returncode, 0, scenario + ':\n' + r.stdout[-2000:] + r.stderr[-4000:])

    def test_2_ddraw(self):
        # The units and flags of tests/host/win32/ddraw/test_ddraw.py, with
        # this lane's scenarios in place of its engine.
        from scripts.win32 import ddraw, gdi32
        binary = OUT / ('voodoo_ddraw_test' + ('-ubsan' if UBSAN else ''))
        OUT.mkdir(parents=True, exist_ok=True)
        fixture = ROOT / 'tests/host/win32/ddraw'
        units = [ROOT / 'sdk/win32/ddraw' / n for n in ddraw.SOURCES if n != 'native.c']
        units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
        units += [ROOT / 'sdk/win32/services/bytes.c', fixture / 'support.c', ROOT / 'tests/host/win32/no_environment.c',
                  fixture / 'shim.c', ROOT / 'apps/desktop/protocol.c', ROOT / 'apps/desktop/clipboard.c',
                  ROOT / 'apps/libdeskui/clipstore.c', ROOT / 'tests/host/voodoo_d3d_ddraw_test.c']
        flags = ['-std=c17', '-D_GNU_SOURCE', '-DW32_HOST_MODEL', '-O1', '-g', '-fno-builtin', '-Wall', '-Wextra',
                 '-Werror', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                 '-I' + str(ROOT), '-I' + str(ROOT / 'sdk/win32/include'), '-idirafter',
                 str(ROOT / 'sdk/sysroot-overlay/include'), '-I' + str(ROOT / 'src/kernel/include'),
                 '-fsanitize=' + SAN, '-fno-sanitize-recover=all']
        subprocess.run(['clang', *flags, *map(str, units), '-pthread', '-o', str(binary)], check=True)
        for scenario in ('enumerate', 'enumerate-ex', 'noboard', 'voodoo1', 'create', 'create-nowine'):
            r = run(binary, scenario)
            sys.stdout.write(r.stdout[-400:])
            self.assertEqual(r.returncode, 0, scenario + ':\n' + r.stdout[-2000:] + r.stderr[-4000:])

    def test_3_patch(self):
        patch = ROOT / 'third_party/wine9-d3d/ciuki-platform.patch'
        text = patch.read_text()
        for needle in ('gl_board_query', 'gl_caps_context_board', 'gl_board_context', 'gl_caps_format_board',
                       'CIUKI_VOODOO_DEVICE_GUID', 'DDENUM_NONDISPLAYDEVICES', 'WINED3D_CIUKI_NO_BOARD'):
            self.assertIn(needle, text, needle)
        # The board's DirectDraw GUIDs: the same bytes in the authored
        # DirectDraw and in Wine's; round 4: the ones the 3dfx kit INFs
        # register (Voodoo Graphics 3.01.00 voodoo.inf, Voodoo2 3.02.02
        # voodoo2.inf, HKLM\hardware\DirectDrawDrivers), and their strings.
        def numbers(block):
            return [int(n, 0) for n in re.findall(r'0x[0-9a-fA-F]+', block)]
        wine = re.search(r'CIUKI_VOODOO_DEVICE_GUID\[2\] = (\{\{.*?\}\}\});', text, re.S).group(1)
        device = (ROOT / 'sdk/win32/ddraw/device.c').read_text()
        authored = re.search(r'const DDGUID dd_voodoo_guids\[2\] = (\{.*?\}\}\});', device, re.S).group(1)
        self.assertEqual(numbers(wine), numbers(authored))
        inf = [0x3a0cfd01, 0x9320, 0x11cf, 0xac, 0xa1, 0x00, 0xa0, 0x24, 0x13, 0xc2, 0xe2,
               0x472bea00, 0x40df, 0x11d1, 0xa9, 0xdf, 0x00, 0x60, 0x97, 0xc2, 0xed, 0xb2]
        self.assertEqual(numbers(authored), inf)
        for strings in (device, text):
            self.assertIn('"3dfx DirectX Driver" : "Voodoo2 DirectX 7 Driver"', strings)
            self.assertIn('"mm3dfx" : "3dfxV2"', strings)
        self.assertNotIn('3D Accelerator"', text)
        # Every private opengl32 entry the patch asks for exists (W32API
        # w32_gl_* is exported as gl_*, scripts/win32/opengl32.py).
        sources = ''.join(f.read_text() for f in (ROOT / 'sdk/win32/opengl32').glob('*.c'))
        for name in sorted(set(re.findall(r'"(gl_[a-z_]+)"', text))):
            self.assertRegex(sources, r'W32API w32_' + name + r'\(', name)
        record = json.loads((ROOT / 'config/wine9-d3d.json').read_text())
        digest = hashlib.sha256(patch.read_bytes()).hexdigest()
        print('patch sha256 ' + digest + (' (pinned)' if digest == record['platform_patch_sha256'] else
              ' (config/wine9-d3d.json pins ' + record['platform_patch_sha256'] + ': rebuild and --record)'))
        # Round 5: the pinned record is the current patch (two identical
        # builds, then wine9_d3d.py --record).
        self.assertEqual(digest, record['platform_patch_sha256'])

    def test_4_wine_guid(self):
        text = (ROOT / 'third_party/wine9-d3d/ciuki-platform.patch').read_text()
        files = re.split(r'^--- a/', text, flags=re.M)
        def section(name):
            found = [f for f in files if f.startswith(name + '\n')]
            self.assertEqual(len(found), 1, name)
            return found[0]
        main, private, ddraw = section('dlls/ddraw/main.c'), section('dlls/ddraw/ddraw_private.h'), \
            section('dlls/ddraw/ddraw.c')
        def added(block, start, end):
            lines = block.split('\n')
            at = next(i for i, line in enumerate(lines) if line.startswith('+' + start))
            out = []
            for line in lines[at:]:
                self.assertTrue(line.startswith('+'), line)
                out.append(line[1:])
                if end(line[1:]):
                    return '\n'.join(out) + '\n'
            self.fail(start)
        table = added(private, 'static const GUID CIUKI_VOODOO_DEVICE_GUID[2]', lambda s: s.endswith(';'))
        board = added(main, 'static BOOL ddraw_ciuki_board_guid(', lambda s: s == '}')
        driver = added(main, 'HRESULT ddraw_ciuki_driver_adapter(', lambda s: s == '}')
        # The create path: DDRAW_Create hands the GUID to ddraw_init, which
        # takes its adapter (or the refusal) from ddraw_ciuki_driver_adapter;
        # the board's GUIDs never go to the authored DirectDraw.
        self.assertIn('+    if (FAILED(hr = ddraw_init(ddraw, flags, device_type, guid)))', main)
        self.assertNotIn('+    unsigned int adapter_idx = 0;', main)
        self.assertEqual(main.count('+    if (!ddraw_ciuki_board_guid(driver_guid) && (authored = ddraw_ciuki_authored()))'), 2)
        self.assertIn('+        const GUID *driver_guid)', ddraw)
        self.assertIn('+    if (FAILED(hr = ddraw_ciuki_driver_adapter(ddraw->wined3d, driver_guid, &ddraw->wined3d_adapter)))',
                      ddraw)
        self.assertIn('+        return hr;', ddraw)
        self.assertIn('-    if (!(ddraw->wined3d_adapter = wined3d_get_adapter(ddraw->wined3d, WINED3DADAPTER_DEFAULT)))',
                      ddraw)
        self.assertIn('+        const GUID *driver_guid);', private)
        harness = OUT / 'wine_guid_test.c'
        OUT.mkdir(parents=True, exist_ok=True)
        harness.write_text(WINE_GUID_PRELUDE + table + board + driver + WINE_GUID_MAIN)
        binary = OUT / ('wine_guid_test' + ('-ubsan' if UBSAN else ''))
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + SAN,
                        '-fno-sanitize-recover=all', str(harness), '-o', str(binary)], check=True)
        r = run(binary, 'all')
        sys.stdout.write(r.stdout[-600:])
        self.assertEqual(r.returncode, 0, r.stdout[-2000:] + r.stderr[-4000:])
        self.assertIn('PASS wine ddraw guid', r.stdout)

    def test_5_wine_initialize(self):
        # Round 5 follow-up: IDirectDraw7::Initialize(guid) (IDirectDraw4/2/1
        # forward to it) on an object of the class factory (CoCreateInstance
        # CLSID_DirectDraw/DirectDraw7 -> DDRAW_Create(NULL)) and on one of
        # DirectDrawCreate/Ex (which call Initialize with their own GUID).
        # The ddraw sections of the platform patch are applied with
        # --fuzz=0 to the vendored pristine Wine 9 files, and the patched
        # functions run against a stub wined3d that counts devices and
        # stateblocks.
        text = (ROOT / 'third_party/wine9-d3d/ciuki-platform.patch').read_text()
        work = OUT / 'wine-initialize'
        if work.exists():
            shutil.rmtree(work)
        work.mkdir(parents=True)
        patched = {}
        for name in ('ddraw.c', 'main.c', 'ddraw_private.h'):
            section = re.search(r'(?ms)^--- a/dlls/ddraw/' + re.escape(name) + r'\n.*?(?=^--- a/|\Z)', text).group(0)
            (work / (name + '.diff')).write_text(section)
            r = subprocess.run(['patch', '--batch', '--fuzz=0', '-o', str(work / name),
                                str(ROOT / 'third_party/wine9-d3d/dlls/ddraw' / name), str(work / (name + '.diff'))],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, name + ':\n' + r.stdout + r.stderr)
            self.assertNotRegex(r.stdout, r'(?i)fuzz|offset', name)
            patched[name] = (work / name).read_text()
        def function(source, start):
            at = source.index('\n' + start) + 1
            return source[at:source.index('\n}\n', at) + 3]
        ddraw, main, private = patched['ddraw.c'], patched['main.c'], patched['ddraw_private.h']
        table = private[private.index('static const GUID CIUKI_VOODOO_DEVICE_GUID[2]'):]
        table = table[:table.index(';') + 1] + '\n'
        units = (table + function(main, 'static BOOL ddraw_ciuki_board_guid(')
                 + function(main, 'HRESULT ddraw_ciuki_driver_adapter(')
                 + function(ddraw, 'static BOOL ddraw_ciuki_pristine(')
                 + function(ddraw, 'static HRESULT ddraw_ciuki_rebind(')
                 + function(ddraw, 'static HRESULT WINAPI ddraw7_Initialize('))
        self.assertNotIn('FIXME("Ignoring guid', ddraw)
        # Wiring kept from upstream: DirectDrawCreate/Ex initialise with
        # their own GUID, the class factory creates with NULL, the older
        # interfaces forward to ddraw7_Initialize.
        self.assertIn('if (FAILED(hr = IDirectDraw_Initialize(*ddraw, driver_guid)))', main)
        self.assertIn('hr = IDirectDraw7_Initialize(ddraw7, driver_guid);', main)
        self.assertIn('hr = DDRAW_Create(NULL, obj, UnkOuter, iid);', main)
        for version in ('4', '2', '1'):
            body = function(ddraw, 'static HRESULT WINAPI ddraw' + version + '_Initialize(')
            self.assertIn('return ddraw7_Initialize(&ddraw->IDirectDraw7_iface, guid);', body)
        harness = work / 'wine_initialize_test.c'
        harness.write_text(WINE_INIT_PRELUDE + units + WINE_INIT_MAIN)
        binary = work / ('wine_initialize_test' + ('-ubsan' if UBSAN else ''))
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                        '-fsanitize=' + SAN, '-fno-sanitize-recover=all', str(harness), '-o', str(binary)], check=True)
        r = run(binary, 'all')
        sys.stdout.write(r.stdout[-600:])
        self.assertEqual(r.returncode, 0, r.stdout[-2000:] + r.stderr[-4000:])
        self.assertIn('PASS wine ddraw initialize', r.stdout)


# Round 5: the stub world of test_4_wine_guid. Types and values as Wine 9
# declares them: GUID (include/guiddef.h), DDCREATE_HARDWAREONLY 1 and
# DDCREATE_EMULATIONONLY 2 (include/ddraw.h), DDERR_INVALIDDIRECTDRAWGUID
# MAKE_DDHRESULT(561) = 0x88760231 (include/ddraw.h), E_FAIL 0x80004005,
# WINED3DADAPTER_DEFAULT 0 (include/wine/wined3d.h); the identifier keeps the
# three members the decision reads; wined3d_adapter_get_identifier answers
# device_identifier = IID_D3DDEVICE_D3DUID for every adapter (wined3d
# directx.c:57,1774) and the board's PCI identity (patch, adapter_gl.c).
WINE_GUID_PRELUDE = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int BOOL;
typedef int32_t HRESULT;
typedef uintptr_t ULONG_PTR;
typedef uint32_t DWORD;
typedef struct { uint32_t Data1; uint16_t Data2, Data3; uint8_t Data4[8]; } GUID;
#define TRUE 1
#define FALSE 0
#define IsEqualGUID(a, b) (!memcmp((a), (b), sizeof(GUID)))
#define DDCREATE_HARDWAREONLY 0x00000001L
#define DDCREATE_EMULATIONONLY 0x00000002L
#define DD_OK ((HRESULT)0)
#define E_FAIL ((HRESULT)0x80004005u)
#define DDERR_INVALIDDIRECTDRAWGUID ((HRESULT)0x88760231u)
#define FAILED(hr) ((HRESULT)(hr) < 0)
#define WINED3DADAPTER_DEFAULT 0
#define DDRAW_CIUKI_BOARD_ADAPTER 1u
struct wined3d_adapter { unsigned int ordinal; DWORD vendor, device; };
struct wined3d { unsigned int count; struct wined3d_adapter adapters[2]; HRESULT identifier_hr; };
struct wined3d_adapter_identifier { char *description; unsigned int description_size;
    DWORD vendor_id, device_id; GUID device_identifier; };
static const GUID IID_D3DDEVICE_D3DUID = {0xaeb2cdd4, 0x6e41, 0x43ea, {0x94,0x1c,0x83,0x61,0xcc,0x76,0x07,0x81}};
static struct wined3d *current;
static unsigned int identifier_calls;
static struct wined3d_adapter *wined3d_get_adapter(const struct wined3d *wined3d, unsigned int idx)
{
    return idx < wined3d->count ? (struct wined3d_adapter *)&wined3d->adapters[idx] : NULL;
}
static HRESULT wined3d_adapter_get_identifier(const struct wined3d_adapter *adapter, uint32_t flags,
        struct wined3d_adapter_identifier *id)
{
    identifier_calls++;
    if (flags || current->identifier_hr) return current->identifier_hr ? current->identifier_hr : E_FAIL;
    id->vendor_id = adapter->vendor;
    id->device_id = adapter->device;
    id->device_identifier = IID_D3DDEVICE_D3DUID;
    return DD_OK;
}
'''

WINE_GUID_MAIN = r'''
static unsigned int checks;
static void expect(struct wined3d *w, const GUID *guid, HRESULT hr, int ordinal, const char *what)
{
    struct wined3d_adapter *adapter = (struct wined3d_adapter *)(ULONG_PTR)1;
    current = w;
    HRESULT got = ddraw_ciuki_driver_adapter(w, guid, &adapter);
    int at = adapter ? (int)adapter->ordinal : -1;
    checks++;
    if (got != hr || at != ordinal) {
        printf("FAIL %s: hr %#x adapter %d, expected %#x adapter %d\n", what, (unsigned)got, at, (unsigned)hr, ordinal);
        _Exit(1);
    }
}
int main(int argc, char **argv)
{
    if (argc != 2 || strcmp(argv[1], "all")) return 2;
    setbuf(stdout, NULL);
    const GUID *null = NULL, *hw = (const GUID *)(ULONG_PTR)DDCREATE_HARDWAREONLY,
               *emu = (const GUID *)(ULONG_PTR)DDCREATE_EMULATIONONLY;
    GUID random = IID_D3DDEVICE_D3DUID, near_board = CIUKI_VOODOO_DEVICE_GUID[1];
    random.Data4[7] ^= 1;
    near_board.Data4[7] ^= 1;
    for (DWORD device = 1; device <= 2; device++) {
        struct wined3d w = {2, {{0, 0x5333, 0x8c2e}, {1, 0x121a, device}}, 0};
        const GUID *present = &CIUKI_VOODOO_DEVICE_GUID[device - 1], *other = &CIUKI_VOODOO_DEVICE_GUID[2 - device];
        expect(&w, null, DD_OK, 0, "NULL");
        expect(&w, hw, DD_OK, 0, "DDCREATE_HARDWAREONLY");
        expect(&w, emu, DD_OK, 0, "DDCREATE_EMULATIONONLY");
        expect(&w, &IID_D3DDEVICE_D3DUID, DD_OK, 0, "primary GUID");
        expect(&w, present, DD_OK, 1, "present board's kit GUID");
        expect(&w, other, DDERR_INVALIDDIRECTDRAWGUID, -1, "other chip's kit GUID");
        expect(&w, &random, DDERR_INVALIDDIRECTDRAWGUID, -1, "random GUID");
        expect(&w, &near_board, DDERR_INVALIDDIRECTDRAWGUID, -1, "kit GUID with one byte changed");
        /* a board adapter of another identity is not the kit's driver */
        w.adapters[1].vendor = 0x10de;
        expect(&w, present, DDERR_INVALIDDIRECTDRAWGUID, -1, "board adapter of another vendor");
        w.adapters[1].vendor = 0x121a; w.adapters[1].device = 3;
        expect(&w, present, DDERR_INVALIDDIRECTDRAWGUID, -1, "board adapter of another device");
        expect(&w, other, DDERR_INVALIDDIRECTDRAWGUID, -1, "board adapter of another device, other GUID");
        w.adapters[1].device = device;
        /* an identifier that cannot be read refuses every GUID but NULL/DDCREATE_ */
        w.identifier_hr = E_FAIL;
        expect(&w, &IID_D3DDEVICE_D3DUID, DDERR_INVALIDDIRECTDRAWGUID, -1, "primary GUID, identifier refused");
        expect(&w, present, DDERR_INVALIDDIRECTDRAWGUID, -1, "board GUID, identifier refused");
        expect(&w, null, DD_OK, 0, "NULL, identifier refused");
    }
    /* no board: its kit GUIDs name no driver */
    struct wined3d one = {1, {{0, 0x8086, 0x7125}}, 0};
    expect(&one, &CIUKI_VOODOO_DEVICE_GUID[0], DDERR_INVALIDDIRECTDRAWGUID, -1, "no board, Voodoo Graphics GUID");
    expect(&one, &CIUKI_VOODOO_DEVICE_GUID[1], DDERR_INVALIDDIRECTDRAWGUID, -1, "no board, Voodoo2 GUID");
    expect(&one, null, DD_OK, 0, "no board, NULL");
    expect(&one, &IID_D3DDEVICE_D3DUID, DD_OK, 0, "no board, primary GUID");
    expect(&one, &random, DDERR_INVALIDDIRECTDRAWGUID, -1, "no board, random GUID");
    /* no adapter at all: upstream's E_FAIL for the primary */
    struct wined3d none = {0, {{0, 0, 0}}, 0};
    unsigned int before = identifier_calls;
    expect(&none, null, E_FAIL, -1, "no adapter, NULL");
    expect(&none, &IID_D3DDEVICE_D3DUID, E_FAIL, -1, "no adapter, primary GUID");
    expect(&none, &CIUKI_VOODOO_DEVICE_GUID[1], DDERR_INVALIDDIRECTDRAWGUID, -1, "no adapter, board GUID");
    if (identifier_calls != before) { printf("FAIL identifier asked without an adapter\n"); return 1; }
    printf("PASS wine ddraw guid: %u checks\n", checks);
    return 0;
}
'''


# Round 5 follow-up: the stub world of test_5_wine_initialize. The ddraw
# object keeps the members the patched functions read or write; values as
# Wine 9 declares them: DDERR_ALREADYINITIALIZED MAKE_DDHRESULT(5),
# DDERR_INVALIDDIRECTDRAWGUID (561), DDERR_NODIRECTDRAWHW (563),
# DDERR_GENERIC E_FAIL (include/ddraw.h); DDRAW_INITIALIZED 1,
# DDRAW_D3D_INITIALIZED 2, DDRAW_RESTORE_MODE 4, DDRAW_NO3D 8,
# DDRAW_STRIDE_ALIGNMENT 8 (dlls/ddraw/ddraw_private.h); WINEDDCAPS_3D 1,
# WINED3D_FEATURE_LEVEL_5/6/7 0x5000/0x6000/0x7000, WINED3D_SBT_PRIMARY 5
# (include/wine/wined3d.h).
WINE_INIT_PRELUDE = r'''
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int BOOL;
typedef int32_t HRESULT;
typedef int32_t LONG;
typedef uintptr_t ULONG_PTR;
typedef uint32_t DWORD;
typedef unsigned int UINT;
typedef void *HWND;
typedef struct { uint32_t Data1; uint16_t Data2, Data3; uint8_t Data4[8]; } GUID;
#define WINAPI
#define TRUE 1
#define FALSE 0
#define IsEqualGUID(a, b) (!memcmp((a), (b), sizeof(GUID)))
#define DDCREATE_HARDWAREONLY 0x00000001L
#define DDCREATE_EMULATIONONLY 0x00000002L
#define DD_OK ((HRESULT)0)
#define E_FAIL ((HRESULT)0x80004005u)
#define DDERR_GENERIC E_FAIL
#define DDERR_ALREADYINITIALIZED ((HRESULT)0x88760005u)
#define DDERR_INVALIDDIRECTDRAWGUID ((HRESULT)0x88760231u)
#define DDERR_NODIRECTDRAWHW ((HRESULT)0x88760233u)
#define FAILED(hr) ((HRESULT)(hr) < 0)
#define SUCCEEDED(hr) ((HRESULT)(hr) >= 0)
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define WINED3DADAPTER_DEFAULT 0
#define DDRAW_CIUKI_BOARD_ADAPTER 1u
#define DDRAW_INITIALIZED 0x00000001
#define DDRAW_D3D_INITIALIZED 0x00000002
#define DDRAW_RESTORE_MODE 0x00000004
#define DDRAW_NO3D 0x00000008
#define DDRAW_STRIDE_ALIGNMENT 8
#define WINEDDCAPS_3D 0x00000001
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
static const char *debugstr_guid(const GUID *guid) { (void)guid; return ""; }
enum wined3d_device_type { WINED3D_DEVICE_TYPE_HAL = 1, WINED3D_DEVICE_TYPE_REF = 2 };
enum wined3d_feature_level { WINED3D_FEATURE_LEVEL_5 = 0x5000, WINED3D_FEATURE_LEVEL_6 = 0x6000,
    WINED3D_FEATURE_LEVEL_7 = 0x7000 };
enum wined3d_stateblock_type { WINED3D_SBT_PRIMARY = 5 };
struct list { struct list *next, *prev; };
static int list_empty(const struct list *l) { return l->next == l; }
struct wined3d_output { int id; };
struct wined3d_adapter { unsigned int ordinal; DWORD vendor, device, caps3d; int has_output, caps_fail; };
struct wined3d_device_context { int id; };
struct wined3d_device { struct wined3d_adapter *adapter; enum wined3d_device_type type; int ref;
    struct wined3d_device_context context; };
struct wined3d_stateblock_state { int id; };
struct wined3d_stateblock { struct wined3d_device *device; int ref; struct wined3d_stateblock_state s; };
struct wined3d { unsigned int count; struct wined3d_adapter adapters[2]; struct wined3d_output outputs[2];
    int fail_device, fail_state; };
struct wined3d_adapter_identifier { DWORD vendor_id, device_id; GUID device_identifier; };
struct wined3d_caps { struct { DWORD caps; } ddraw_caps; };
struct wined3d_device_creation_parameters { UINT adapter_idx; enum wined3d_device_type device_type;
    HWND focus_window; uint32_t flags; };
struct wined3d_device_parent { const void *ops; };
typedef struct IDirectDraw7 { const void *lpVtbl; } IDirectDraw7;
struct ddraw
{
    IDirectDraw7 IDirectDraw7_iface;
    struct wined3d_device_parent device_parent;
    LONG ref7, ref4, ref2, ref3, ref1, numIfaces;
    struct wined3d *wined3d;
    struct wined3d_adapter *wined3d_adapter;
    struct wined3d_output *wined3d_output;
    struct wined3d_device *wined3d_device;
    struct wined3d_device_context *immediate_context;
    DWORD flags;
    void *primary, *gdi_surface, *wined3d_swapchain, *d3ddevice;
    DWORD cooperative_level;
    HWND focuswindow, devicewindow;
    struct list surface_list;
    UINT numConvertedDecls;
    struct wined3d_stateblock *state;
    const struct wined3d_stateblock_state *stateblock_state;
};
#define impl_from_IDirectDraw7(iface) ((struct ddraw *)((char *)(iface) - offsetof(struct ddraw, IDirectDraw7_iface)))
static const GUID IID_D3DDEVICE_D3DUID = {0xaeb2cdd4, 0x6e41, 0x43ea, {0x94,0x1c,0x83,0x61,0xcc,0x76,0x07,0x81}};
static struct { int locks, devices, stateblocks, created; const struct wined3d_device_parent *parent;
    HWND focus; DWORD behaviour; unsigned int alignment, levels; enum wined3d_feature_level level0; } w;
static void wined3d_mutex_lock(void) { w.locks++; }
static void wined3d_mutex_unlock(void) { w.locks--; }
static struct wined3d_adapter *wined3d_get_adapter(const struct wined3d *wined3d, unsigned int idx)
{
    return idx < wined3d->count ? (struct wined3d_adapter *)&wined3d->adapters[idx] : NULL;
}
static HRESULT wined3d_adapter_get_identifier(const struct wined3d_adapter *adapter, uint32_t flags,
        struct wined3d_adapter_identifier *id)
{
    if (flags) return E_FAIL;
    id->vendor_id = adapter->vendor;
    id->device_id = adapter->device;
    id->device_identifier = IID_D3DDEVICE_D3DUID;
    return DD_OK;
}
static struct wined3d *world;
static struct wined3d_output *wined3d_adapter_get_output(const struct wined3d_adapter *adapter, unsigned int idx)
{
    return !idx && adapter->has_output ? &world->outputs[adapter->ordinal] : NULL;
}
static HRESULT wined3d_get_device_caps(const struct wined3d_adapter *adapter, enum wined3d_device_type type,
        struct wined3d_caps *caps)
{
    (void)type;
    if (adapter->caps_fail) return E_FAIL;
    caps->ddraw_caps.caps = adapter->caps3d ? WINEDDCAPS_3D : 0;
    return DD_OK;
}
static void wined3d_device_get_creation_parameters(const struct wined3d_device *device,
        struct wined3d_device_creation_parameters *p)
{
    memset(p, 0, sizeof(*p));
    p->adapter_idx = device->adapter->ordinal;
    p->device_type = device->type;
}
static HRESULT wined3d_device_create(struct wined3d *wined3d, struct wined3d_adapter *adapter,
        enum wined3d_device_type type, HWND focus, DWORD behaviour, unsigned int alignment,
        const enum wined3d_feature_level *levels, unsigned int level_count,
        struct wined3d_device_parent *parent, struct wined3d_device **device)
{
    if (wined3d != world || wined3d->fail_device) return (HRESULT)0x8876086cu;   /* WINED3DERR_INVALIDCALL */
    struct wined3d_device *d = calloc(1, sizeof(*d));
    if (!d) abort();
    d->adapter = adapter; d->type = type; d->ref = 1;
    w.devices++; w.created++; w.parent = parent; w.focus = focus; w.behaviour = behaviour;
    w.alignment = alignment; w.levels = level_count; w.level0 = levels[0];
    *device = d;
    return DD_OK;
}
static unsigned long wined3d_device_decref(struct wined3d_device *d)
{
    if (--d->ref) return (unsigned long)d->ref;
    w.devices--; free(d); return 0;
}
static struct wined3d_device_context *wined3d_device_get_immediate_context(struct wined3d_device *d) { return &d->context; }
static HRESULT wined3d_stateblock_create(struct wined3d_device *device, const struct wined3d_stateblock *from,
        enum wined3d_stateblock_type type, struct wined3d_stateblock **out)
{
    if (from || type != WINED3D_SBT_PRIMARY || world->fail_state) return E_FAIL;
    struct wined3d_stateblock *s = calloc(1, sizeof(*s));
    if (!s) abort();
    s->device = device; s->ref = 1; w.stateblocks++;
    *out = s;
    return DD_OK;
}
static unsigned long wined3d_stateblock_decref(struct wined3d_stateblock *s)
{
    if (--s->ref) return (unsigned long)s->ref;
    w.stateblocks--; free(s); return 0;
}
static const struct wined3d_stateblock_state *wined3d_stateblock_get_state(const struct wined3d_stateblock *s) { return &s->s; }
'''

WINE_INIT_MAIN = r'''
static unsigned int checks;
#define CHECK(cond, what) do { checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", what, #cond, __LINE__); exit(1); } } while (0)
static struct wined3d world_storage;
/* A ddraw object as DDRAW_Create/ddraw_init leave it on ADAPTER (refs as the
 * class factory's IDirectDraw7 query leaves them). */
static void make(struct ddraw *o, unsigned int adapter, enum wined3d_device_type type)
{
    memset(o, 0, sizeof(*o));
    o->ref7 = 1; o->numIfaces = 1;
    o->wined3d = world;
    o->wined3d_adapter = &world->adapters[adapter];
    o->wined3d_output = &world->outputs[adapter];
    wined3d_device_create(world, o->wined3d_adapter, type, NULL, 0, 8, (const enum wined3d_feature_level[]){WINED3D_FEATURE_LEVEL_7}, 1,
            &o->device_parent, &o->wined3d_device);
    o->immediate_context = wined3d_device_get_immediate_context(o->wined3d_device);
    o->surface_list.next = o->surface_list.prev = &o->surface_list;
    wined3d_stateblock_create(o->wined3d_device, NULL, WINED3D_SBT_PRIMARY, &o->state);
    o->stateblock_state = wined3d_stateblock_get_state(o->state);
    if (!world->adapters[adapter].caps3d) o->flags |= DDRAW_NO3D;
}
static void drop(struct ddraw *o)
{
    wined3d_stateblock_decref(o->state);
    wined3d_device_decref(o->wined3d_device);
}
static HRESULT init(struct ddraw *o, const GUID *guid)
{
    HRESULT hr = ddraw7_Initialize(&o->IDirectDraw7_iface, (GUID *)guid);
    CHECK(!w.locks, "wined3d mutex balanced");
    return hr;
}
/* An Initialize that fails leaves everything as it was and the object uninitialised. */
static void refused(struct ddraw *o, const GUID *guid, HRESULT expected, const char *what)
{
    struct ddraw before = *o;
    int devices = w.devices, stateblocks = w.stateblocks;
    CHECK(init(o, guid) == expected, what);
    CHECK(!memcmp(&before, o, sizeof(*o)), what);
    CHECK(!(o->flags & DDRAW_INITIALIZED), what);
    CHECK(w.devices == devices && w.stateblocks == stateblocks, what);
}
int main(int argc, char **argv)
{
    if (argc != 2 || strcmp(argv[1], "all")) return 2;
    setbuf(stdout, NULL);
    struct ddraw o;
    GUID random = IID_D3DDEVICE_D3DUID;
    random.Data4[0] ^= 0x80;
    const GUID *hw = (const GUID *)(ULONG_PTR)DDCREATE_HARDWAREONLY, *emu = (const GUID *)(ULONG_PTR)DDCREATE_EMULATIONONLY;
    for (DWORD chip = 1; chip <= 2; chip++) {
        world = &world_storage;
        *world = (struct wined3d){2, {{0, 0x5333, 0x8c2e, 1, 1, 0}, {1, 0x121a, chip, 1, 1, 0}}, {{10}, {11}}, 0, 0};
        const GUID *board = &CIUKI_VOODOO_DEVICE_GUID[chip - 1], *other = &CIUKI_VOODOO_DEVICE_GUID[2 - chip];
        /* The class factory's object: NULL, the DDCREATE_ values and the
         * primary's GUID keep it on the primary display. */
        const GUID *primary_guids[] = {NULL, hw, emu, &IID_D3DDEVICE_D3DUID};
        for (unsigned int i = 0; i < 4; i++) {
            make(&o, 0, WINED3D_DEVICE_TYPE_HAL);
            struct wined3d_device *device = o.wined3d_device;
            int created = w.created;
            CHECK(init(&o, primary_guids[i]) == DD_OK, "primary GUID accepted");
            CHECK((o.flags & DDRAW_INITIALIZED) && o.wined3d_device == device && w.created == created, "no rebind on the primary");
            CHECK(init(&o, primary_guids[i]) == DDERR_ALREADYINITIALIZED, "second Initialize");
            CHECK(init(&o, board) == DDERR_ALREADYINITIALIZED && o.wined3d_device == device, "board GUID after Initialize");
            drop(&o);
        }
        /* A GUID that names no driver: refused, the object stays usable. */
        make(&o, 0, WINED3D_DEVICE_TYPE_HAL);
        refused(&o, other, DDERR_INVALIDDIRECTDRAWGUID, "other chip's kit GUID");
        refused(&o, &random, DDERR_INVALIDDIRECTDRAWGUID, "random GUID");
        CHECK(init(&o, NULL) == DD_OK && (o.flags & DDRAW_INITIALIZED), "NULL after refusals");
        drop(&o);
        /* The present board's GUID moves the class factory's object. */
        make(&o, 0, WINED3D_DEVICE_TYPE_HAL);
        o.ref4 = 3; o.ref1 = 2; o.numIfaces = 3; o.flags |= 0x10 /* DDRAW_SCL_DDRAW1 kept */;
        struct ddraw before = o;
        CHECK(w.devices == 1 && w.stateblocks == 1, "one device and stateblock before");
        CHECK(init(&o, board) == DD_OK, "board GUID moves the object");
        CHECK(o.wined3d_adapter == &world->adapters[1] && o.wined3d_output == &world->outputs[1], "board adapter and output");
        CHECK(o.wined3d_device != before.wined3d_device && o.wined3d_device->adapter == &world->adapters[1], "device on the board");
        CHECK(o.wined3d_device->type == WINED3D_DEVICE_TYPE_HAL, "same device type");
        CHECK(w.parent == &o.device_parent && !w.focus && !w.behaviour && w.alignment == 8 && w.levels == 3
              && w.level0 == WINED3D_FEATURE_LEVEL_7, "ddraw_init's device parameters");
        CHECK(o.state != before.state && o.state->device == o.wined3d_device, "stateblock of the board's device");
        CHECK(o.immediate_context == &o.wined3d_device->context && o.stateblock_state == &o.state->s, "derived pointers");
        CHECK(w.devices == 1 && w.stateblocks == 1, "the primary's device and stateblock released");
        CHECK(o.ref7 == 1 && o.ref4 == 3 && o.ref1 == 2 && o.numIfaces == 3 && o.wined3d == before.wined3d, "COM state kept");
        CHECK(o.flags == (DDRAW_INITIALIZED | 0x10), "flags: initialised, kept, 3D");
        CHECK(init(&o, board) == DDERR_ALREADYINITIALIZED && init(&o, NULL) == DDERR_ALREADYINITIALIZED, "second Initialize");
        drop(&o);
        CHECK(!w.devices && !w.stateblocks, "nothing leaked");
        /* the device type the object was created with is kept */
        make(&o, 0, WINED3D_DEVICE_TYPE_REF);
        CHECK(init(&o, board) == DD_OK && o.wined3d_device->type == WINED3D_DEVICE_TYPE_REF, "REF device kept");
        drop(&o);
        /* a board without 3D caps marks the object DDRAW_NO3D, as ddraw_init does */
        world->adapters[1].caps3d = 0;
        make(&o, 0, WINED3D_DEVICE_TYPE_HAL);
        CHECK(init(&o, board) == DD_OK && (o.flags & DDRAW_NO3D), "no 3D caps");
        drop(&o);
        world->adapters[1].caps3d = 1;
        /* failures leave the object on the primary, uninitialised, nothing leaked */
        make(&o, 0, WINED3D_DEVICE_TYPE_HAL);
        world->fail_device = 1; refused(&o, board, (HRESULT)0x8876086cu, "device creation fails"); world->fail_device = 0;
        world->fail_state = 1; refused(&o, board, E_FAIL, "stateblock creation fails"); world->fail_state = 0;
        world->adapters[1].has_output = 0; refused(&o, board, DDERR_NODIRECTDRAWHW, "no output"); world->adapters[1].has_output = 1;
        world->adapters[1].caps_fail = 1; refused(&o, board, DDERR_NODIRECTDRAWHW, "caps fail"); world->adapters[1].caps_fail = 0;
        CHECK(w.devices == 1 && w.stateblocks == 1, "failed rebinds leak nothing");
        /* an object used before Initialize (Wine allows it; Windows answers
         * DDERR_NOTINITIALIZED) is not moved; NULL still initialises it */
        struct list surface;
        for (unsigned int k = 0; k < 8; k++) {
            struct ddraw used = o;
            used.surface_list.next = used.surface_list.prev = &used.surface_list;
            switch (k) {
            case 0: used.cooperative_level = 8; break;
            case 1: used.flags |= DDRAW_RESTORE_MODE; break;
            case 2: used.flags |= DDRAW_D3D_INITIALIZED; break;
            case 3: used.wined3d_swapchain = &surface; break;
            case 4: used.surface_list.next = used.surface_list.prev = &surface; break;
            case 5: used.numConvertedDecls = 1; break;
            case 6: used.focuswindow = (HWND)&surface; break;
            case 7: used.d3ddevice = &surface; break;
            }
            refused(&used, board, DDERR_GENERIC, "used before Initialize");
        }
        drop(&o);
        /* DirectDrawCreate/Ex: DDRAW_Create on the GUID's adapter, then
         * Initialize with the same GUID (no second device), then the
         * program's Initialize answers DDERR_ALREADYINITIALIZED. */
        make(&o, 1, WINED3D_DEVICE_TYPE_HAL);
        int created = w.created;
        CHECK(init(&o, board) == DD_OK && w.created == created && o.wined3d_adapter == &world->adapters[1], "DirectDrawCreate(board)");
        CHECK(init(&o, board) == DDERR_ALREADYINITIALIZED && init(&o, NULL) == DDERR_ALREADYINITIALIZED, "DirectDrawCreate object");
        drop(&o);
        make(&o, 0, WINED3D_DEVICE_TYPE_REF);
        CHECK(init(&o, emu) == DD_OK && init(&o, NULL) == DDERR_ALREADYINITIALIZED, "DirectDrawCreate(DDCREATE_EMULATIONONLY)");
        drop(&o);
        CHECK(!w.devices && !w.stateblocks, "nothing leaked");
    }
    /* no board: its kit GUIDs name no driver */
    *world = (struct wined3d){1, {{0, 0x8086, 0x7125, 1, 1, 0}}, {{10}}, 0, 0};
    make(&o, 0, WINED3D_DEVICE_TYPE_HAL);
    refused(&o, &CIUKI_VOODOO_DEVICE_GUID[0], DDERR_INVALIDDIRECTDRAWGUID, "no board, Voodoo Graphics GUID");
    refused(&o, &CIUKI_VOODOO_DEVICE_GUID[1], DDERR_INVALIDDIRECTDRAWGUID, "no board, Voodoo2 GUID");
    CHECK(init(&o, &IID_D3DDEVICE_D3DUID) == DD_OK, "no board, primary GUID");
    drop(&o);
    CHECK(!w.devices && !w.stateblocks, "nothing leaked");
    printf("PASS wine ddraw initialize: %u checks\n", checks);
    return 0;
}
'''


if __name__ == '__main__':
    unittest.main(verbosity=2)
