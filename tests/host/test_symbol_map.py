"""fx-gamesquit round 3 (lead decision 1): the build's symbol map.

Real links with the build's linkers: a built-in-style DLL through lld-link
with `LINK=/map` (as apps/build_apps.py sets it), a native program at
0x400000 and a kernel at 0xC0100000 through ld.lld. Checked: the map takes
the linker map's symbols (static functions included) only when it belongs to
the same link, falls back to the export table otherwise, reads ELF .symtab,
excludes files the build did not produce, is deterministic, resolves the
trial's profile records ([3d] prof/prof64 with the pid's program, [fault]
eip=, relocated DLLs from `[win32] module` records), build_image.write_symbol_map keys it by the SFC.LST identity, and
ciuki_deploy copies only the map of the deployed identity. No network.
"""
from pathlib import Path
import gzip
import hashlib
import io
import json
import os
import shutil
import subprocess
import sys
import types
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
import symbol_map  # noqa: E402

OUT = ROOT / 'build/host/symbol-map'

DLL_SOURCE = r'''
static int helper(int x) { return x * 3 + 1; }
__declspec(dllexport) int __stdcall Api(int x) { return helper(x) + 2; }
__declspec(dllexport) int __stdcall Other(int x) { return x - 7; }
int __stdcall CiukiDllMain(void *h, unsigned r, void *p) { (void)h; (void)r; (void)p; return 1; }
'''
ELF_SOURCE = r'''
static int hidden(int x) { return x ^ 0x5a; }
int visible(int x) { return hidden(x) + 1; }
void _start(void) { for (;;) visible(3); }
'''


def run(*cmd, env=None):
    subprocess.run([str(c) for c in cmd], check=True, cwd=OUT, env=env)


class SymbolMapTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        shutil.rmtree(OUT, ignore_errors=True)
        (OUT / 'win32').mkdir(parents=True)
        (OUT / 'stale').mkdir()
        (OUT / 'a.c').write_text(DLL_SOURCE)
        (OUT / 'n.c').write_text(ELF_SOURCE)
        run('clang', '--target=i686-pc-windows-msvc', '-O1', '-fno-inline', '-c', 'a.c', '-o', 'a.obj')
        link = ['lld-link', '/machine:x86', '/dll', '/brepro', '/entry:CiukiDllMain@12', '/nodefaultlib',
                '/safeseh:no', 'a.obj']
        env = dict(os.environ, LINK='/map')
        plain = dict(os.environ); plain.pop('LINK', None); plain.pop('_LINK_', None)
        run(*link, '/base:0x71230000', '/out:win32/tdll.dll', env=env)    # /brepro: a "Repro mode" map
        run(*link, '/base:0x71250000', '/out:plain.dll', env=plain)
        # A stale map: another link's map (other base) beside a PE of the same stem.
        run(*link, '/base:0x71260000', '/out:stale/old.dll', env=env)
        (OUT / 'stale/old.map').rename(OUT / 'stale/keep.map')
        run(*link, '/base:0x71240000', '/out:stale/old.dll', env=plain)
        (OUT / 'stale/keep.map').rename(OUT / 'stale/old.map')
        # A recipe's own /map:<objdir> (opengl32.py) wins over LINK=/map and is found there.
        (OUT / 'win32/gl-objects').mkdir()
        run(*link, '/base:0x71280000', '/out:win32/gl.dll', '/map:win32/gl-objects/gl.map', env=env)
        assert not (OUT / 'win32/gl.map').exists()
        # A timestamped link (no /brepro): its map binds by timestamp.
        run(*[a for a in link if a != '/brepro'], '/base:0x71270000', '/out:win32/stamp.dll', env=env)
        for name, base in (('demo', '0x400000'), ('vmm', '0xc0100000')):
            run('clang', '--target=i686-unknown-elf', '-O1', '-fno-inline', '-ffreestanding', '-nostdlib', '-static',
                '-fuse-ld=lld', f'-Wl,-Ttext={base}', 'n.c', '-o', name)
        cls.sfc = OUT / 'SFC.LST'
        cls.sfc.write_text('; CiukiOS System File Checker baseline: sha256 size path\n')
        cls.identity = hashlib.sha256(cls.sfc.read_bytes()).hexdigest()
        cls.vendor = OUT.parent / 'symbol-map-vendor.dll'
        shutil.copy2(OUT / 'plain.dll', cls.vendor)   # outside the build root (OUT here): not this build's
        cls.sources = {'/Windows/System/TDLL.DLL': OUT / 'win32/tdll.dll',
                       '/Windows/System/STAMP.DLL': OUT / 'win32/stamp.dll',
                       '/Windows/System/GL.DLL': OUT / 'win32/gl.dll',
                       '/Windows/System/PLAIN.DLL': OUT / 'plain.dll',
                       '/Windows/System/OLD.DLL': OUT / 'stale/old.dll',
                       '/System/tests/demo': OUT / 'demo',
                       '/Programs/vendor.dll': cls.vendor,
                       '/System/SFC.LST': cls.sfc}
        cls.mapping = symbol_map.build_map(cls.sources, OUT / 'vmm', cls.identity, 'ab' * 32, build_root=OUT)
        cls.resolver = symbol_map.Resolver(json.loads(json.dumps(cls.mapping)))

    @classmethod
    def tearDownClass(cls):
        cls.vendor.unlink(missing_ok=True)

    def modules(self):
        return {Path(m['path']).name: m for m in self.mapping['modules']}

    def test_modules_and_sources(self):
        m = self.modules()
        self.assertEqual(sorted(m), ['GL.DLL', 'OLD.DLL', 'PLAIN.DLL', 'STAMP.DLL', 'TDLL.DLL', 'VMM.ELF', 'demo'])
        self.assertEqual(m['GL.DLL']['symbols_from'], 'map')
        self.assertEqual(m['TDLL.DLL']['symbols_from'], 'map')
        self.assertEqual(m['STAMP.DLL']['symbols_from'], 'map')
        self.assertIn('_helper', {row[2] for row in m['STAMP.DLL']['symbols']})
        self.assertEqual(m['PLAIN.DLL']['symbols_from'], 'exports')     # no map: export table
        self.assertEqual(m['OLD.DLL']['symbols_from'], 'exports')       # a map of another link is refused
        self.assertEqual((m['demo']['kind'], m['demo']['symbols_from']), ('elf', 'symtab'))
        self.assertEqual(m['VMM.ELF']['kind'], 'kernel')
        self.assertEqual(m['TDLL.DLL']['base'], 0x71230000)
        names = {row[2] for row in m['TDLL.DLL']['symbols']}
        self.assertTrue({'_Api@4', '_Other@4', '_helper'} <= names, names)   # static functions too
        self.assertEqual({row[2] for row in m['PLAIN.DLL']['symbols']}, {'_Api@4', '_Other@4'})
        self.assertTrue({'hidden', 'visible', '_start'} <= {row[2] for row in m['demo']['symbols']})
        self.assertEqual(self.mapping['identity'], self.identity)

    def address(self, module, name):
        return next(row[0] for row in self.modules()[module]['symbols'] if row[2] == name)

    def test_resolve(self):
        r = self.resolver
        helper = self.address('TDLL.DLL', '_helper')
        self.assertEqual(r.resolve(helper + 2), 'TDLL.DLL!_helper+0x2')
        api = self.address('PLAIN.DLL', '_Api@4')
        self.assertEqual(r.resolve(api), f'PLAIN.DLL+{api - 0x71250000:#x} ~_Api@4')   # module RVA, export as a hint
        visible = self.address('demo', 'visible')
        self.assertIsNone(r.resolve(visible))                            # 0x400000: which program?
        self.assertEqual(r.resolve(visible + 1, 'C:/System/tests/demo'), 'demo!visible+0x1')
        self.assertIsNone(r.resolve(visible, 'quake3.exe'))              # a Win32 program's own code
        kernel = self.address('VMM.ELF', 'hidden')
        self.assertEqual(r.resolve(kernel), 'VMM.ELF!hidden')
        self.assertIsNone(r.resolve(0x10000000))
        self.assertEqual(r.resolve(0x71230000), 'TDLL.DLL+0x0')         # headers, before the first symbol

    def test_profile_records(self):
        api = self.address('TDLL.DLL', '_Api@4')
        visible = self.address('demo', 'visible')
        kernel = self.address('VMM.ELF', 'visible')
        log = [f'[launch-stage] name=demo pid=31 spawn_us=1 elf_us=2\n',
               f'[3d] prof64 pid=31 replaced=4 top={visible:08x}:40,{api + 4:08x}:12,{kernel:08x}:3,10000000:1\n',
               f'[3d] prof pid=31 samples=60 user=50 kernel=10 replaced=0 top={api & ~0xfff:08x}:30\n',
               f'[fault] native pid=31 tid=5 name=demo vector=14 error=00000004 eip={visible:08x} address=00000000\n',
               f'[3d] prof64 pid=99 replaced=0 top={visible:08x}:1\n']
        out = io.StringIO()
        symbol_map.symbolize(log, self.resolver, out)
        text = out.getvalue()
        self.assertIn(f'{visible:08x}    40 line demo!visible', text)
        self.assertIn(f'{api + 4:08x}    12 line TDLL.DLL!_Api@4+0x4', text)
        self.assertIn(f'{kernel:08x}     3 line VMM.ELF!visible', text)
        self.assertIn('10000000     1 line ?', text)
        self.assertIn(f'{api & ~0xfff:08x}    30 page TDLL.DLL!_Api@4', text)   # .text starts the page
        self.assertIn(f'eip {visible:08x} demo!visible', text)
        self.assertIn(f'{visible:08x}     1 line ?', text)                 # pid 99: no program known
        out = io.StringIO()
        symbol_map.symbolize(log, self.resolver, out, pid_filter=99)
        self.assertNotIn('demo!visible', out.getvalue())

    def test_relocated_modules(self):
        """fx-gamesquit round 4: `[win32] module` records (a DLL loaded away
        from its preferred base) move that pid's addresses back onto the map's
        module, or name the module and RVA when the build did not produce it."""
        tdll = self.modules()['TDLL.DLL']
        size = tdll['end'] - tdll['base']
        helper = self.address('TDLL.DLL', '_helper')
        moved = 0x00a10000 + helper - 0x71230000
        log = [f'[win32] module pid=40 name=tdll.dll preferred=71230000 base=00a10000 size={size:08x}\n',
               '[win32] module pid=40 name=client.dll preferred=10000000 base=01230000 size=00010000\n',
               f'[3d] prof64 pid=40 replaced=0 top={moved + 2:08x}:9,01230234:5,{helper:08x}:4\n',
               f'[fault] win32 pid=40 tid=2 vector=14 eip={moved:08x}\n',
               f'[3d] prof64 pid=41 replaced=0 top={moved:08x}:1\n',              # another pid: not relocated
               '[win32] exit pid=40 code=00000000 reason=normal peak_commit=0 peak_handles=0 threads=1\n',
               f'[3d] prof64 pid=40 replaced=0 top={moved:08x}:2\n']               # pid reused after exit
        out = io.StringIO()
        symbol_map.symbolize(log, self.resolver, out)
        text = out.getvalue()
        self.assertIn(f'{moved + 2:08x}     9 line TDLL.DLL!_helper+0x2 @00a10000', text)
        self.assertIn('01230234     5 line client.dll+0x234', text)
        self.assertIn(f'{helper:08x}     4 line TDLL.DLL!_helper', text)     # its preferred range is free again
        self.assertIn(f'eip {moved:08x} TDLL.DLL!_helper @00a10000', text)
        self.assertIn(f'{moved:08x}     1 line ?', text)
        self.assertIn(f'{moved:08x}     2 line ?', text)
        # A record whose size is not the map's module (another build): name and RVA only.
        other = symbol_map.Relocation('tdll.dll', 0x71230000, 0x00a10000, size + 0x1000)
        self.assertEqual(self.resolver.resolve(moved, None, [other]), f'tdll.dll+{helper - 0x71230000:#x}')
        symbol_map.write_map(OUT / 'reloc.json.gz', self.mapping)
        r = subprocess.run([sys.executable, '-B', str(ROOT / 'scripts/symbol_map.py'), 'lookup', '--map', str(OUT / 'reloc.json.gz'),
                            '--relocated', f'TDLL.DLL:71230000:00a10000:{size:08x}', f'{moved:x}'], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(r.stdout.strip(), f'{moved:08x} TDLL.DLL!_helper @00a10000')

    def test_written_map(self):
        a = symbol_map.write_map(OUT / 'one.json.gz', self.mapping).read_bytes()
        b = symbol_map.write_map(OUT / 'two.json.gz', symbol_map.build_map(self.sources, OUT / 'vmm', self.identity, 'ab' * 32, build_root=OUT)).read_bytes()
        self.assertEqual(a, b)                                           # deterministic (gzip mtime 0)
        self.assertEqual(symbol_map.load_map(OUT / 'one.json.gz'), json.loads(gzip.decompress(a)))
        r = subprocess.run([sys.executable, '-B', str(ROOT / 'scripts/symbol_map.py'), 'lookup', '--map', str(OUT / 'one.json.gz'),
                            '--program', 'demo', f"{self.address('demo', 'visible'):x}"], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn('demo!visible', r.stdout)
        r = subprocess.run([sys.executable, '-B', str(ROOT / 'scripts/symbol_map.py'), 'profile', '--map', str(OUT / 'one.json.gz'),
                            '--identity', 'ffff', str(OUT / 'SFC.LST')], capture_output=True, text=True)
        self.assertNotEqual(r.returncode, 0)                             # a map of another identity is refused

    def test_build_image_writes_the_map(self):
        import build_image
        image = OUT / 'image/ciukios.img'
        image.parent.mkdir(exist_ok=True)
        sources = {k: v for k, v in self.sources.items() if k != '/Programs/vendor.dll'}
        build_image.write_symbol_map(image, sources, OUT / 'vmm', 'cd' * 32)
        mapping = symbol_map.load_map(image.parent / symbol_map.NAME)
        self.assertEqual((mapping['identity'], mapping['image_sha256']), (self.identity, 'cd' * 32))
        self.assertIn('/Windows/System/TDLL.DLL', {m['path'] for m in mapping['modules']})

    def test_deploy_copies_the_deployed_identity(self):
        import ciuki_deploy
        image = OUT / 'deploy/ciukios.img'
        image.parent.mkdir(exist_ok=True)
        d = ciuki_deploy.Deploy.__new__(ciuki_deploy.Deploy)
        d.args = types.SimpleNamespace(image=str(image))
        steps = []
        d.step = lambda name, **kw: steps.append((name, kw))
        folder = OUT / 'deploy/logs'
        folder.mkdir(exist_ok=True)
        d.copy_symbol_map(self.identity, folder)
        self.assertEqual(steps[-1][1]['result'], 'absent')
        symbol_map.write_map(image.parent / symbol_map.NAME, self.mapping)
        d.copy_symbol_map('0' * 64, folder)
        self.assertEqual(steps[-1][1]['result'], 'other-identity')
        self.assertFalse((folder / symbol_map.NAME).exists())
        d.copy_symbol_map(self.identity, folder)
        self.assertEqual(steps[-1][1]['result'], 'copied')
        self.assertEqual((folder / symbol_map.NAME).read_bytes(), (image.parent / symbol_map.NAME).read_bytes())


if __name__ == '__main__':
    unittest.main()
