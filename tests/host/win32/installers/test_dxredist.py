"""fx-inst-dxredist: DXSETUP installs the helper DLLs of a redistributable's cabinets.

Authored cabinets only (a test-built MSZIP/stored CAB writer, test-built PE
files with a version resource): no Microsoft bytes. The C core
(sdk/win32/ldr/dxredist.c) runs natively under ASan/UBSan over POSIX files.
SPDX-License-Identifier: LGPL-2.1-or-later
"""
import os
from pathlib import Path
import random
import re
import shutil
import struct
import subprocess
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / 'build/host/win32/dxredist'
SOURCES = [ROOT / 'tests/host/win32/installers/dxredist_test.c', ROOT / 'sdk/win32/ldr/dxredist.c']


def build_driver():
    OUT.mkdir(parents=True, exist_ok=True)
    binary = OUT / 'dxredist-test'
    common = ['-std=c17', '-g', '-O1', '-Wall', '-Wextra', '-Werror', '-DW32_HOST_MODEL',
              '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I' + str(ROOT / 'sdk/win32/include')]
    mspack = ['-DMSPACK_NO_DEFAULT_SYSTEM', '-DSIZEOF_OFF_T=8', '-I' + str(ROOT / 'sdk/win32/lz32/compat'),
              '-I' + str(ROOT / 'sdk/win32/lz32/mspack')]
    objects = []
    for source, extra in ((SOURCES[0], []), (SOURCES[1], []), (ROOT / 'sdk/win32/services/cab_lzx.c', mspack),
                          (ROOT / 'sdk/win32/lz32/mspack/lzxd.c', mspack + ['-Wno-unused-parameter', '-Wno-sign-compare'])):
        obj = OUT / (source.stem + '.o')
        subprocess.run(['clang', *common, *extra, '-c', str(source), '-o', str(obj)], check=True)
        objects.append(str(obj))
    subprocess.run(['clang', '-fsanitize=address,undefined', *objects, '-o', str(binary)], check=True)
    return binary


def make_dll(folder, name, version, machine=0x14c, overlay=b''):
    """A PE32 DLL with a VS_VERSION_INFO of the given (a, b, c, d) FILEVERSION."""
    folder = Path(folder)
    source = folder / (name + '.c')
    source.write_text('int __attribute__((stdcall)) entry(void *a, unsigned b, void *c){return 1;}\n')
    obj = folder / (name + '.obj')
    subprocess.run(['clang', '--target=i686-pc-windows-msvc', '-ffreestanding', '-c', str(source), '-o', str(obj)], check=True)
    rc = folder / (name + '.rc')
    v = ','.join(map(str, version))
    rc.write_text('1 VERSIONINFO\nFILEVERSION %s\nPRODUCTVERSION %s\nFILEOS 0x40004\nFILETYPE 2\nBEGIN\nEND\n' % (v, v))
    res = folder / (name + '.res')
    subprocess.run(['llvm-rc', '/fo', str(res), str(rc)], check=True)
    image = folder / (name + '.dll')
    subprocess.run(['lld-link', '/machine:x86', '/dll', '/noentry', '/nodefaultlib', '/safeseh:no', '/timestamp:0',
                    '/subsystem:windows,4.0', '/osversion:4.0', '/out:' + str(image), str(obj), str(res)], check=True)
    raw = bytearray(image.read_bytes())
    if machine != 0x14c:
        struct.pack_into('<H', raw, struct.unpack_from('<I', raw, 60)[0] + 4, machine)
    return bytes(raw) + overlay


def checksum(body, size, usize):
    def xor(data, seed):
        sum_ = seed
        for i in range(0, len(data) - len(data) % 4, 4):
            sum_ ^= struct.unpack_from('<I', data, i)[0]
        tail = data[len(data) - len(data) % 4:]
        value = 0
        for byte in tail:  # most significant first
            value = (value << 8) | byte
        sum_ ^= value
        return sum_
    return xor(struct.pack('<HH', size, usize), xor(body, 0))


def lzx_uncompressed_frame(data, at):
    """Payload of the CFDATA block of frame `at`: LZX holds the whole folder as one
    UNCOMPRESSED block (type 3): intel bit 0, 3-bit type, 24-bit length, aligned to
    16 bits, R0..R2 as 12 bytes, then raw bytes (a pad byte after an odd length);
    later frames carry only raw bytes."""
    chunk = data[at:at + 32768]
    if at:
        body = chunk
    else:
        bits = '0' + '011' + format(len(data), '024b')
        bits += '0' * (-len(bits) % 16)
        header = b''.join(struct.pack('<H', int(bits[i:i + 16], 2)) for i in range(0, len(bits), 16))
        body = header + struct.pack('<III', 1, 1, 1) + chunk
    if at + 32768 >= len(data) and len(data) & 1:
        body += b'\0'
    return body


def cabinet(files, method='mszip', flags=0, folders=1):
    """Single-folder CAB with the cabinet SDK layout; reserve fields as in the
    real redistributable (flags 4: cbCFHeader 12, cbCFFolder 0, cbCFData 0)."""
    data = b''.join(content for _, content in files)
    blocks = []
    window = b''
    for at in range(0, len(data), 32768):
        chunk = data[at:at + 32768]
        if method == 'lzx':
            body = lzx_uncompressed_frame(data, at)
        elif method == 'mszip':
            c = zlib.compressobj(6, zlib.DEFLATED, -15, 8, zlib.Z_DEFAULT_STRATEGY, window[-32768:] or None) \
                if window else zlib.compressobj(6, zlib.DEFLATED, -15)
            body = b'CK' + c.compress(chunk) + c.flush(zlib.Z_FINISH)
        else:
            body = chunk
        window += chunk
        blocks.append((body, len(chunk)))
    reserve = b''
    header_len = 36
    if flags & 4:
        reserve = struct.pack('<HBB', 12, 0, 0) + bytes(12)
        header_len += len(reserve)
    folder_off = header_len
    file_table = b''
    offset = 0
    for name, content in files:
        file_table += struct.pack('<IIHHHH', len(content), offset, 0, 0x2c21, 0x6000, 0x20) + name.encode() + b'\0'
        offset += len(content)
    files_at = folder_off + 8
    data_at = files_at + len(file_table)
    folder = struct.pack('<IHH', data_at, len(blocks), {'mszip': 1, 'stored': 0, 'lzx': 0x1503}[method])
    body = b''.join(struct.pack('<IHH', checksum(b, len(b), u), len(b), u) + b for b, u in blocks)
    total = data_at + len(body)
    head = b'MSCF' + struct.pack('<IIIIIBBHHHHH', 0, total, 0, files_at, 0, 3, 1, 1, len(files), flags, 1234, 0)
    return head + reserve + folder + file_table + body


class DxRedistTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.binary = build_driver()
        OUT.mkdir(parents=True, exist_ok=True)
        cls.tmp = tempfile.TemporaryDirectory(dir=OUT)
        cls.dlls = Path(cls.tmp.name)
        rnd = random.Random(7)
        pattern = bytes(rnd.randrange(256) for _ in range(20000))
        cls.d3dx30 = make_dll(cls.dlls, 'd3dx9_30', (9, 28, 1886, 0), overlay=pattern * 6)  # three MSZIP blocks
        cls.d3dx31 = make_dll(cls.dlls, 'd3dx9_31', (9, 29, 952, 3))
        cls.xinput = make_dll(cls.dlls, 'xinput1_3', (9, 18, 944, 0))
        cls.xact = make_dll(cls.dlls, 'xactengine2_5', (9, 16, 843, 0))
        cls.old = make_dll(cls.dlls, 'old', (1, 0, 0, 1))
        cls.core = make_dll(cls.dlls, 'ddraw', (4, 9, 0, 904))
        cls.x64 = make_dll(cls.dlls, 'x64', (9, 29, 952, 3), machine=0x8664)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_install(self, source, system, protected=None, env=None):
        args = [self.binary, 'install', str(source), str(system)] + ([protected] if protected else [])
        p = subprocess.run(list(map(str, args)), capture_output=True, text=True, timeout=60,
                           env=dict(os.environ, **(env or {})))
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        notes = {}
        for line in p.stdout.splitlines():
            if line.startswith('NOTE '):
                _, name, status, version = line.split()
                notes.setdefault(name, []).append((status, int(version, 16)))
        return notes, p.stdout.strip().splitlines()[-1]

    def folders(self):
        d = tempfile.mkdtemp(dir=OUT)
        self.addCleanup(shutil.rmtree, d, True)
        src, system = Path(d) / 'redist', Path(d) / 'system'
        src.mkdir()
        system.mkdir()
        return src, system

    def test_wanted_names_are_helpers_never_the_core_runtime(self):
        for name in ('d3dx9_24.dll', 'D3DX9_43.DLL', 'd3dx10_43.dll', 'd3dx10.dll', 'xinput1_3.dll', 'xinput9_1_0.dll',
                     'x3daudio1_7.dll', 'xactengine2_10.dll', 'xactengine3_7.dll', 'xapofx1_5.dll', 'xaudio2_7.dll',
                     'd3dcompiler_43.dll', 'Z:\\x\\d3dx9_33.dll'):
            self.assertEqual(subprocess.run([self.binary, 'wanted', name], capture_output=True, text=True).stdout, '1\n', name)
        for name in ('ddraw.dll', 'dsound.dll', 'dinput.dll', 'd3d8.dll', 'd3d9.dll', 'd3dim.dll', 'dplayx.dll', 'dxdiag.exe',
                     'd3dx9.dll', 'd3dx9_33.cat', 'd3dx9_32_x86.inf', 'd3dx9_.dll', 'xinput1_.dll', 'xactengine.dll',
                     'dsetup.dll', 'dxupdate.dll', 'msvcrt.dll'):
            self.assertEqual(subprocess.run([self.binary, 'wanted', name], capture_output=True, text=True).stdout, '0\n', name)

    def test_inflate_matches_zlib_for_stored_fixed_dynamic_and_references(self):
        rnd = random.Random(3)
        samples = [b'', b'a', bytes(rnd.randrange(256) for _ in range(70000)), b'abc' * 40000,
                   (b'The quick brown fox ' * 3000) + bytes(rnd.randrange(256) for _ in range(5000))]
        for i, data in enumerate(samples):
            for level in (0, 1, 6, 9):
                for strategy in (zlib.Z_DEFAULT_STRATEGY, zlib.Z_FIXED):
                    c = zlib.compressobj(level, zlib.DEFLATED, -15, 8, strategy)
                    raw = c.compress(data) + c.flush()
                    d = OUT / ('inflate-%d' % os.getpid())
                    d.mkdir(exist_ok=True)
                    (d / 'in').write_bytes(raw)
                    (d / 'want').write_bytes(data)
                    p = subprocess.run([self.binary, 'inflate', str(d / 'in'), str(len(data)), str(d / 'want')],
                                       capture_output=True, text=True, timeout=60)
                    shutil.rmtree(d)
                    self.assertEqual(p.stdout.strip(), 'OK len=%d same=1' % len(data), (i, level, strategy, p.stdout, p.stderr))

    def test_file_version_reader(self):
        f = self.dlls / 'v.dll'
        f.write_bytes(self.d3dx30)
        out = subprocess.run([self.binary, 'version', str(f)], capture_output=True, text=True).stdout.strip()
        self.assertEqual(out, '%x' % ((9 << 48) | (28 << 32) | (1886 << 16)))
        f.write_bytes(b'MZ' + bytes(300))
        self.assertEqual(subprocess.run([self.binary, 'version', str(f)], capture_output=True, text=True).stdout.strip(), '0')

    def test_helpers_installed_core_ignored_each_with_its_own_version(self):
        src, system = self.folders()
        (src / 'Dec2006_d3dx9_30_x86.cab').write_bytes(cabinet(
            [('d3dx9_30.dll', self.d3dx30), ('d3dx9_30_x86.cat', b'cat'), ('d3dx9_30_x86.inf', b'inf')], flags=4))
        (src / 'Apr2006_xinput_x86.cab').write_bytes(cabinet([('xinput1_3.dll', self.xinput)], flags=4))
        (src / 'DEC2006_XACT_x86.cab').write_bytes(cabinet([('xactengine2_5.dll', self.xact), ('x3daudio1_1.dll', self.xinput)], flags=4))
        (src / 'DirectX.cab').write_bytes(cabinet([('ddraw.dll', self.core), ('dsound.dll', self.core)], flags=4))
        (src / 'DXSETUP.exe').write_bytes(b'MZ')
        notes, result = self.run_install(src, system)
        self.assertEqual(sorted(p.name for p in system.iterdir()),
                         ['d3dx9_30.dll', 'x3daudio1_1.dll', 'xactengine2_5.dll', 'xinput1_3.dll'])
        self.assertEqual((system / 'd3dx9_30.dll').read_bytes(), self.d3dx30)  # byte-exact across 3 MSZIP blocks
        self.assertEqual((system / 'xactengine2_5.dll').read_bytes(), self.xact)
        self.assertEqual(notes['d3dx9_30.dll'], [('installed', (9 << 48) | (28 << 32) | (1886 << 16))])
        self.assertEqual(notes['xinput1_3.dll'], [('installed', (9 << 48) | (18 << 32) | (944 << 16))])
        self.assertNotIn('ddraw.dll', notes)
        self.assertIn('installed=4 cabinets=4', result)
        self.assertIn('failed=0', result)

    def test_rerun_keeps_same_older_never_downgrades_and_builtin_is_protected(self):
        src, system = self.folders()
        (src / 'a_d3dx9_31_x86.cab').write_bytes(cabinet([('d3dx9_31.dll', self.d3dx31)]))
        (src / 'b_xinput_x86.cab').write_bytes(cabinet([('xinput1_3.dll', self.xinput)]))
        (system / 'xinput1_3.dll').write_bytes(self.old)  # older: replaced
        newer = make_dll(self.dlls, 'newer', (99, 0, 0, 0))
        (system / 'd3dx9_31.dll').write_bytes(newer)       # newer: kept
        notes, _ = self.run_install(src, system)
        self.assertEqual(notes['d3dx9_31.dll'][0][0], 'kept-newer')
        self.assertEqual((system / 'd3dx9_31.dll').read_bytes(), newer)
        self.assertEqual(notes['xinput1_3.dll'][0][0], 'installed')
        self.assertEqual((system / 'xinput1_3.dll').read_bytes(), self.xinput)
        notes, result = self.run_install(src, system)  # second run: all same
        self.assertEqual({n: v[0][0] for n, v in notes.items()}, {'d3dx9_31.dll': 'kept-newer', 'xinput1_3.dll': 'kept-same'})
        self.assertIn('installed=0', result)
        before = (system / 'xinput1_3.dll').read_bytes()
        (system / 'xinput1_3.dll').unlink()
        notes, result = self.run_install(src, system, 'XINPUT1_3.dll')
        self.assertEqual(notes['xinput1_3.dll'][0][0], 'protected')
        self.assertFalse((system / 'xinput1_3.dll').exists())
        self.assertEqual(before, self.xinput)

    def test_64_bit_cabinets_and_images_never_reach_a_32_bit_system(self):
        src, system = self.folders()
        (src / 'Apr2006_xinput_x64.cab').write_bytes(cabinet([('xinput1_3.dll', self.x64)]))
        (src / 'b_x86.cab').write_bytes(cabinet([('d3dx9_31.dll', self.x64)]))  # wrong machine inside an x86 name
        notes, _ = self.run_install(src, system)
        self.assertNotIn('xinput1_3.dll', notes)
        self.assertEqual(notes['d3dx9_31.dll'][0][0], 'not-x86')
        self.assertEqual(list(system.iterdir()), [])

    def test_stored_folder_and_unsupported_or_spanned_cabinets(self):
        src, system = self.folders()
        (src / 'stored.cab').write_bytes(cabinet([('xinput1_3.dll', self.xinput)], method='stored'))
        raw = bytearray(cabinet([('d3dx9_31.dll', self.d3dx31)]))
        struct.pack_into('<H', raw, 30, 1)  # cfhdrPREV_CABINET: not a complete folder
        (src / 'span.cab').write_bytes(bytes(raw))
        lzx = bytearray(cabinet([('d3dx9_30.dll', self.d3dx30)]))
        struct.pack_into('<H', lzx, 36 + 6, 0x1503)  # LZX window 21
        (src / 'lzx.cab').write_bytes(bytes(lzx))
        notes, _ = self.run_install(src, system, env={'DXR_NO_LZX': '1'})  # a build without the LZX decoder
        self.assertEqual(notes['xinput1_3.dll'], [('installed', (9 << 48) | (18 << 32) | (944 << 16))])
        self.assertEqual(notes['d3dx9_30.dll'][0][0], 'unsupported-compression')
        self.assertNotIn('d3dx9_31.dll', notes)
        self.assertEqual(sorted(p.name for p in system.iterdir()), ['xinput1_3.dll'])
        # with the decoder, the MSZIP payload relabelled as LZX is garbage: refused, nothing written
        src2, system2 = self.folders()
        (src2 / 'lzx.cab').write_bytes(bytes(lzx))
        notes, _ = self.run_install(src2, system2)
        self.assertEqual(notes['d3dx9_30.dll'][0][0], 'bad-cabinet')
        self.assertEqual(list(system2.iterdir()), [])

    def test_lzx_folder_through_the_pinned_libmspack_decoder(self):
        src, system = self.folders()
        # d3dx9_30 spans three 32 KiB frames and an odd total length; xinput1_3 follows in the same folder
        (src / 'Dec2006_d3dx9_x86.cab').write_bytes(cabinet(
            [('d3dx9_30.dll', self.d3dx30), ('d3dx9_30_x86.inf', b'i'), ('xinput1_3.dll', self.xinput)],
            method='lzx', flags=4))
        notes, result = self.run_install(src, system)
        self.assertEqual(notes['d3dx9_30.dll'], [('installed', (9 << 48) | (28 << 32) | (1886 << 16))])
        self.assertEqual((system / 'd3dx9_30.dll').read_bytes(), self.d3dx30)
        self.assertEqual((system / 'xinput1_3.dll').read_bytes(), self.xinput)
        self.assertIn('installed=2', result)
        # a corrupted frame is caught by the CFDATA checksum before the decoder sees it
        raw = bytearray((src / 'Dec2006_d3dx9_x86.cab').read_bytes())
        raw[-9000] ^= 0x40
        src2, system2 = self.folders()
        (src2 / 'bad.cab').write_bytes(bytes(raw))
        notes, _ = self.run_install(src2, system2)
        self.assertEqual({v[0][0] for v in notes.values()}, {'bad-cabinet'})
        self.assertEqual(list(system2.iterdir()), [])

    def test_private_2007_2010_style_lzx_cabinets_decode_exactly(self):
        """The real x64 LZX cabinets of the December 2006 redistributable (private sample): the
        decoded 64-bit DLL carries the version of its x86 twin (the LZX data and the CFDATA
        checksums both verified; the image itself is refused as not-x86)."""
        sample = ROOT.parent.parent / 'CiukiOS/legacy/local/installers/dx9c/directx_dec2006_redist.exe'
        if not sample.is_file():
            sample = Path('/home/peronslayer/Desktop/CiukiOS/legacy/local/installers/dx9c/directx_dec2006_redist.exe')
        if not sample.is_file() or not shutil.which('cabextract'):
            self.skipTest('private DirectX 9.0c redistributable absent')
        work = Path(tempfile.mkdtemp(dir=OUT))
        self.addCleanup(shutil.rmtree, work, True)
        subprocess.run(['cabextract', '-q', '-d', str(work), '-F', 'DEC2006_d3dx9_32_x64.cab', '-F', 'DEC2006_d3dx9_32_x86.cab',
                        '-F', 'DEC2006_XACT_x64.cab', str(sample)], check=True)
        x64, x86 = work / 'x64', work / 'x86'
        x64.mkdir()
        x86.mkdir()
        shutil.move(work / 'DEC2006_d3dx9_32_x64.cab', x64 / 'renamed.cab')   # the name filter would skip it
        shutil.move(work / 'DEC2006_XACT_x64.cab', x64 / 'renamed2.cab')
        shutil.move(work / 'DEC2006_d3dx9_32_x86.cab', x86 / 'x86.cab')
        out64, _ = self.run_install(x64, work / 's64')
        out86, _ = self.run_install(x86, work / 's86')
        self.assertEqual(out64['d3dx9_32.dll'][0][0], 'not-x86')
        self.assertEqual(out64['d3dx9_32.dll'][0][1], out86['d3dx9_32.dll'][0][1])
        self.assertNotEqual(out64['d3dx9_32.dll'][0][1], 0)
        self.assertEqual(out64['xactengine2_5.dll'][0][0], 'not-x86')
        self.assertGreater(out64['xactengine2_5.dll'][0][1], 0)

    def test_damaged_cabinets_never_crash_or_write_garbage(self):
        src, system = self.folders()
        good = cabinet([('d3dx9_30.dll', self.d3dx30), ('xinput1_3.dll', self.xinput)], flags=4)
        rnd = random.Random(11)
        variants = [good[:n] for n in (0, 10, 36, 40, 60, 100, 200, 400, len(good) // 2, len(good) - 1)]
        for i in range(24):
            raw = bytearray(good)
            for _ in range(1 + i % 5):
                raw[rnd.randrange(len(raw))] ^= 1 << rnd.randrange(8)
            variants.append(bytes(raw))
        for n, raw in enumerate(variants):
            (src / ('v%02d.cab' % n)).write_bytes(raw)
        self.run_install(src, system)
        for p in system.iterdir():  # whatever was written is a complete intact original
            self.assertIn(p.read_bytes(), (self.d3dx30, self.xinput), p.name)

    def test_dsound_ordinal_9_get_device_id(self):
        exe = OUT / 'deviceid'
        subprocess.run(['clang', '-std=gnu17', '-O1', '-g', '-DW32_HOST_MODEL', '-fno-stack-protector',
                        '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/win32/installers/dsound_deviceid_test.c'),
                        str(ROOT / 'sdk/win32/audio/dsound.c'), '-static', '-Wl,--unresolved-symbols=ignore-all', '-o', str(exe)],
                       check=True)
        p = subprocess.run([exe], capture_output=True, text=True)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertIn('PASS GetDeviceID', p.stdout)
        source = (ROOT / 'scripts/win32/audio.py').read_text()
        self.assertIn("'GetDeviceID':9", source)
        self.assertIn("'DirectSoundFullDuplexCreate':10", source)

    def test_single_directx_level_definition(self):
        from scripts.win32 import dx_level
        v = dx_level.level()
        self.assertEqual(v['string'], '%d.%02d.%02d.%04d' % (v['major'], v['minor'], v['build'], v['revision']))
        text = (ROOT / 'sdk/win32/upper/dsetup.c').read_text()
        self.assertIn('W32_DX_VERSION_HIGH', text)
        self.assertIn('W32_DX_SETUP_REVISION', text)
        self.assertNotIn('0x00040007', text)
        self.assertNotIn('revision = 716', text)
        defaults = (ROOT / 'apps/w32srv/defaults.c').read_text()
        self.assertIn('W32_DX_VERSION_STRING', defaults)
        self.assertNotIn('4.07.00.0716', defaults)
        self.assertIn('W32_DX_INSTALLED_LEVEL', defaults)
        installer = (ROOT / 'sdk/win32/ldr/installer.c').read_text()
        self.assertIn('W32_DX_VERSION_STRING', installer)
        self.assertNotIn('0716', installer)
        self.assertEqual(dx_level.file_version(), '%d,%d,%d,%d' % (v['major'], v['minor'], v['build'], v['revision']))
        # fx-d3d89: the DirectX DLLs' Windows 98 version resources follow the header too
        from scripts.win32 import win98_versions
        for name in ('ddraw.dll', 'dsound.dll', 'dinput.dll', 'dinput8.dll', 'dsetup.dll', 'dsetup32.dll'):
            self.assertEqual(win98_versions.version(name), (v['major'], v['minor'], v['build'], v['revision']), name)
        self.assertNotIn('(4, 7, 0, 716)', (ROOT / 'scripts/win32/win98_versions.py').read_text())
        # the native DLL answers the level of the header
        source = OUT / 'level.c'
        source.write_text('#include <stdio.h>\n#include <w32/dxlevel.h>\n#include "' + str(ROOT / 'sdk/win32/upper/dsetup.c') + '"\n'
                          'int main(void){unsigned v=0,r=0;int ok=DirectXSetupGetVersion(&v,&r);'
                          'printf("%d %x %u\\n",ok,v,r);return v!=W32_DX_VERSION_HIGH||r!=W32_DX_SETUP_REVISION;}\n')
        exe = OUT / 'level'
        subprocess.run(['clang', '-std=gnu17', '-DW32_HOST_MODEL', '-I' + str(ROOT / 'sdk/win32/include'), str(source), '-o', str(exe)], check=True)
        p = subprocess.run([exe], capture_output=True, text=True)
        self.assertEqual(p.stdout.strip(), '1 %x %u' % ((v['major'] << 16) | v['minor'], (v['build'] << 16) | v['revision']), p.stderr)

    def test_directx_81_declared_and_setup_not_offered(self):
        """fx-dxextras: DirectX 8.1 is declared (4.08.01.0881, the DirectX 8.1
        redistributable's dxver.inf for Windows 98/Me/2000). A DXSETUP-based
        setup (GTA III's) compares the installed level with the level its
        redistributable carries and offers the installer only when it is
        older: DirectXSetupGetVersion (version, then revision: release in the
        high word, build in the low word; DirectX 7 SDK DirectSetup
        reference) and the registry Version string. 7.0a was older than 8.1,
        8.1 is not. DXSETUP.EXE itself stays intercepted (helpers only)."""
        from scripts.win32 import dx_level
        v = dx_level.level()
        self.assertEqual(v['string'], '4.08.01.0881')
        self.assertEqual((v['major'], v['minor'], v['build'], v['revision'], v['installed']), (4, 8, 1, 881, 8))
        source = OUT / 'level81.c'
        source.write_text('#include <stdio.h>\n#include <w32/dxlevel.h>\n#include "' + str(ROOT / 'sdk/win32/upper/dsetup.c') + '"\n'
                          'int main(void){unsigned v=0,r=0;DirectXSetupGetVersion(&v,&r);printf("%x %x\\n",v,r);return 0;}\n')
        exe = OUT / 'level81'
        subprocess.run(['clang', '-std=gnu17', '-DW32_HOST_MODEL', '-I' + str(ROOT / 'sdk/win32/include'), str(source), '-o', str(exe)], check=True)
        version, revision = (int(x, 16) for x in subprocess.run([exe], capture_output=True, text=True, check=True).stdout.split())
        self.assertEqual((version, revision), (0x00040008, 0x00010371))
        def offers(installed, carried):
            return installed < carried  # (version, revision) tuples, the documented comparison
        dx81 = (0x00040008, 0x00010371)  # DX81Redist.exe
        self.assertFalse(offers((version, revision), dx81))
        self.assertTrue(offers((0x00040007, 716), dx81))  # the former 7.0a declaration
        self.assertFalse(offers((version, revision), (0x00040007, 716)))  # a DirectX 7 title's setup
        def registry(text):
            return tuple(int(x) for x in text.split('.'))
        self.assertGreaterEqual(registry(v['string']), registry('4.08.01.0881'))
        self.assertLess(registry('4.07.00.0716'), registry('4.08.01.0881'))
        installer = (ROOT / 'sdk/win32/ldr/installer.c').read_text()
        self.assertIn('"already-installed-" W32_DX_VERSION_STRING', installer)
        self.assertIn('installer dxsetup already-installed-4.08.01.0881',
                      (ROOT / 'tests/win32/installers/diablo-shareware.json').read_text())
        print('PASS DirectX 8.1 declared: DirectXSetupGetVersion 0x00040008/0x00010371, Version 4.08.01.0881; '
              'a DirectX 8.1 setup does not offer its installer, DXSETUP stays intercepted')

    def test_loader_installs_after_full_process_setup_and_exits_zero(self):
        start = (ROOT / 'sdk/win32/services/start.c').read_text()
        install = start.index('w32_installer_intercept(l, exe)')
        self.assertLess(start.index('w32_ldr_thread_attach(l, NtCurrentTeb())'), install)
        self.assertLess(start.index('"ntdll.dll"'), install)
        self.assertIn('W32_START_INTERCEPTED', start)
        self.assertNotIn('w32_installer_intercept(&process_loader', start)
        installer = (ROOT / 'sdk/win32/ldr/installer.c').read_text()
        self.assertIn('w32_dxredist_install(&io,source,l->system_directory', installer)
        self.assertIn('"already-installed-" W32_DX_VERSION_STRING', installer)  # record kept for fx-installers


if __name__ == '__main__':
    unittest.main()
