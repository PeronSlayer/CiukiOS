"""Real production PE walkers, H0 models, and separately labelled H1 execution."""
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright 2026 CiukiOS contributors.
import json
from pathlib import Path
import signal
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(ROOT))
from scripts.win32 import fixtures
from tests.host.win32.adapter import build,wine_compare

class LoaderTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent=ROOT/'build/host/win32';parent.mkdir(parents=True,exist_ok=True)
        cls.temp=tempfile.TemporaryDirectory(prefix='loader-',dir=parent)
        cls.addClassCleanup(cls.temp.cleanup)
        cls.out=Path(cls.temp.name)
        cls.images=cls.out/'images'
        cls.hashes=fixtures.build(cls.images)
        cls.h1=build.build(cls.out/'core')
        cls.h0=build.build_model(cls.out/'model')
        cls.units=build.build_model(cls.out/'units',ROOT/'tests/host/win32/adapter/runtime_tests.c')
        cls.i386_units=build.build(cls.out/'i386-units',ROOT/'tests/host/win32/adapter/runtime_tests.c',windows=False)
        cls.graphs=cls.out/'graphs';cls.graphs.mkdir()
        specs={s['id']:s for s in fixtures.manifests()}
        # The original graph corpus has no relocations and collides at
        # 0x400000. Derive distinct-base layouts; do not overwrite its evidence.
        import shutil
        shutil.copyfile(cls.images/'provider.dll',cls.graphs/'provider.dll')
        names=['cycle-a','cycle-b','forward-cycle','forward-depth-16','forward-depth-17']+[f'fwd{i:02d}' for i in range(1,17)]
        for i,name in enumerate(names):
            raw=bytearray(fixtures.synthetic(specs[name]));struct.pack_into('<I',raw,fixtures.O+28,0x02000000+i*65536)
            (cls.graphs/(name+'.dll')).write_bytes(raw)
        shutil.copyfile(cls.graphs/'forward-cycle.dll',cls.graphs/'fixture.dll')
        for target in ('i686-pc-windows-msvc','i686-w64-mingw32'):
            build.build_shim(cls.out/'core'/target)
        cls.probe=wine_compare.build_fixture(cls.out/'probe','seh_probe')
        probe=subprocess.run([cls.h1,'validate',cls.images/'console.exe'],capture_output=True,text=True,timeout=10)
        cls.i386_available=probe.returncode==0
        cls.i386_reason=f'i386 adapter cannot run here: exit {probe.returncode} (SIGSYS = {-signal.SIGSYS}); H0 is not H1 evidence'
        if not cls.i386_available and probe.returncode not in (-signal.SIGSYS,124):
            raise RuntimeError('i386 adapter failure: '+probe.stdout+probe.stderr)

    def command(self,exe,*args,expected=0):
        p=subprocess.run(list(map(str,[exe,*args])),capture_output=True,text=True,timeout=30)
        self.assertEqual(p.returncode,expected,p.stdout+p.stderr)
        self.assertNotIn('LEAK',p.stdout)
        return p.stdout

    def image(self,spec):
        return next(self.images/name for name in self.hashes if Path(name).stem==spec['id'])

    def test_entire_137_fixture_corpus_against_independent_refusal_manifest(self):
        for spec in fixtures.manifests():
            with self.subTest(fixture=spec['id']):
                error=spec['census'].get('error')
                out=self.command(self.h0,'validate',self.image(spec),expected=1 if error else 0)
                self.assertIn('REFUSE '+error+' 193' if error else 'PASS validate',out)

    def test_every_fixture_mapping_binding_or_exact_runtime_refusal(self):
        overrides={'bound-without-names':('bound-iat-without-names',193),
                   'missing-dll':('missing-dll',126),'missing-export':('missing-export',127),
                   'cycle-a':('relocation-base-collision',193),'cycle-b':('relocation-base-collision',193),
                   'builtin-import':('missing-dll',126)}
        for spec in fixtures.manifests():
            with self.subTest(fixture=spec['id']):
                expected=(spec['census']['error'],193) if 'error' in spec['census'] else overrides.get(spec['id'])
                out=self.command(self.h0,'load',self.image(spec),self.images,'observe',expected=1 if expected else 0)
                self.assertIn(f'REFUSE {expected[0]} {expected[1]}' if expected else 'PASS load',out)

    def test_f5_15c_subsystem_version_record_names_application_image(self):
        """f5-15C: MajorSubsystemVersion is the 16-bit field at optional-header
        offset 48 (Microsoft PE format). Real lld-link headers declare 4.0 and
        load without the record; the corpus image patched to 6.0 is accepted
        with one record naming that image (contract "Accepted images")."""
        for name,major in (('console.exe',4),('gui.exe',4),('new-subsystem-version.exe',6)):
            with self.subTest(image=name):
                raw=(self.images/name).read_bytes()
                optional=struct.unpack_from('<I',raw,60)[0]+24
                self.assertEqual(struct.unpack_from('<H',raw,optional)[0],0x10b)
                self.assertEqual(struct.unpack_from('<HH',raw,optional+48),(major,0))
                out=self.command(self.h0,'load',self.images/name,self.images,'observe')
                self.assertIn('PASS load',out)
                self.assertNotIn('[win32] module ',out)   # fx-gamesquit round 4: preferred base, no record
                records=[l for l in out.splitlines() if 'newer-subsystem-version' in l]
                self.assertEqual(records,['[win32] load '+name+' newer-subsystem-version'] if major>5 else [])
                self.assertNotIn('[win32] load image newer-subsystem-version',out)

    def test_fx_inst_sysfacts_reserved_preferred_base_is_relocated(self):
        """A relocatable application image whose preferred base lies in the
        builtin region (0x70000000 and above) is relocated, as Windows does
        for an unavailable base: setups ship Microsoft system DLLs preferring
        such bases (COMCAT.DLL, SHFOLDER.DLL as Inno Setup's _shfoldr.dll),
        refused before with image-address-range. Without relocations the
        image keeps the refusal."""
        specs={s['id']:s for s in fixtures.manifests()}
        folder=self.out/'reserved-base';folder.mkdir(exist_ok=True)
        for name,base,expected in (('reloc-highlow',0x7d000000,'PASS load'),('reloc-highlow',0x7ffe0000,'PASS load'),
                                   ('no-reloc-dll',0x7d000000,'REFUSE image-address-range 193')):
            with self.subTest(fixture=name,base=hex(base)):
                raw=bytearray(fixtures.synthetic(specs[name]));struct.pack_into('<I',raw,fixtures.O+28,base)
                path=folder/f'{name}-{base:x}.dll';path.write_bytes(raw)
                out=self.command(self.h0,'load',path,folder,'observe',expected=0 if expected.startswith('PASS') else 1)
                self.assertIn(expected,out)
                if expected.startswith('PASS'):
                    self.assertIn('relocated-from-reserved-base',out)
                    # fx-gamesquit round 4: the module record names the
                    # preferred and actual bases and SizeOfImage, which
                    # scripts/symbol_map.py uses to resolve the module.
                    import re
                    size=struct.unpack_from('<I',raw,fixtures.O+56)[0]
                    records=re.findall(r'\[win32\] module (\S+) relocated:([0-9a-f]{8}):([0-9a-f]{8}):([0-9a-f]{8})$',out,re.M)
                    self.assertEqual(len(records),1,out)
                    name,preferred,actual,image_size=records[0]
                    self.assertEqual(name.casefold(),path.name.casefold())
                    self.assertEqual((int(preferred,16),int(image_size,16)),(base,size))
                    self.assertNotEqual(int(actual,16),base)
                else:
                    self.assertNotIn('[win32] module ',out)

    def test_runtime_models(self):
        for mode in ('heap','critical','strings','seh','loader','profile-modules','relocations','resources','stubs','heap-exceptions','process-exit'):
            with self.subTest(mode=mode): self.assertIn('PASS ',self.command(self.units,mode,self.images))
        self.assertIn('PASS cyclic-imports-forwarders',self.command(self.units,'graphs',self.graphs))

    def test_search_order_loaded_basename_and_builtin_over_explicit_path(self):
        specs={s['id']:s for s in fixtures.manifests()}
        raw=bytearray(fixtures.synthetic(specs['exports']))
        known=bytearray(raw);struct.pack_into('<I',known,fixtures.O+28,0x70010000)
        for chosen in range(5):
            with self.subTest(chosen=chosen):
                store=self.out/f'search-{chosen}';store.mkdir()
                for i,name in enumerate(('exe','current','system','windows','path')):
                    directory=store/name;directory.mkdir()
                    if i>=chosen: (directory/'ordinary.dll').write_bytes(raw)
                (store/'known.dll').write_bytes(known);wine=bytearray(raw);struct.pack_into('<I',wine,fixtures.O+28,0x70030000);(store/'wine-known.dll').write_bytes(wine)
                # fx-hlplay-gl round 2: an importer named hw.dll (ddraw.dll!DirectDrawCreate)
                # and Wine's DirectDraw stand-in (the exports image, its export renamed).
                ddraw=bytearray(raw);struct.pack_into('<I',ddraw,fixtures.O+28,0x70040000);name=0x2290-0x2000+0x400
                ddraw[name:name+17]=b'DirectDrawCreate\0';(store/'wine-ddraw.dll').write_bytes(ddraw)
                (store/'exe'/'hw.dll').write_bytes(fixtures.synthetic({'id':'hw','features':['import-name','dll'],
                                                                      'dll':'ddraw.dll','symbol':'DirectDrawCreate'}))
                # fx-wormsdd: the hw.dll importer of ddraw.dll!DirectDrawCreate with IID_IDirect3D, 2, 3
                # and 7 DWORD-aligned in its header page's zero padding, as Worms Armageddon's
                # DirectX2D.dll carries the whole dxguid table (it uses 2D DirectDraw only).
                importer=bytearray((store/'exe'/'hw.dll').read_bytes())
                self.assertEqual(importer[0x300:0x340],bytes(64))
                importer[0x300:0x340]=bytes.fromhex('8000ba3b2124cf11a31a00aa00b93356c11eae6a2a66d011889d00aa00bbb76a'
                                                    '403222bb2be7d011a9b400aa00c0993e779e04f56148d211a40700a0c90629a8')
                struct.pack_into('<I',importer,fixtures.O+28,0x10300000)
                (store/'exe'/'dx2dlike.dll').write_bytes(importer)
                # The authored DirectDraw stand-in: the exports image, export renamed, based 0x70020000.
                authored=bytearray(ddraw);struct.pack_into('<I',authored,fixtures.O+28,0x70020000)
                (store/'authored-ddraw.dll').write_bytes(authored)
                expected=('exe','current','system','windows','path')[chosen]+'\\ordinary.dll'
                result=self.command(self.units,'search',store,expected)
                self.assertIn('PASS search-order-builtin',result)
                self.assertIn('PASS fx-d3dinteg ddraw-wined3d alias',result)
                self.assertIn('PASS fx-d3dinteg ddraw-wined3d(hw.dll)',result)
                self.assertIn('PASS fx-hlplay-gl ddraw-wined3d(hw.dll) delay load',result)
                if chosen==0:self.ddraw_binding(store,raw)

    def ddraw_binding(self,store,raw):
        # fx-wormsdd: no load-time Direct3D classification (fx-d3dsav rounds 1-3 had one): every
        # ddraw.dll import binds the authored DirectDraw; explicit ddraw-wined3d entries decide.
        # Two import descriptors at 0x2700: ddraw.dll!DirectDrawCreate (the original one at 0x2000),
        # then SECOND!SYMBOL, so the IID-holding DLL maps after the ddraw.dll descriptor binds.
        def exe(second,symbol):
            image=bytearray(fixtures.synthetic({'id':'d3dexe','features':['import-name'],'dll':'ddraw.dll',
                                                'symbol':'DirectDrawCreate'}))
            at=lambda r:r-0x2000+0x400
            image[at(0x2700):at(0x2714)]=image[at(0x2000):at(0x2014)]
            struct.pack_into('<IIIII',image,at(0x2714),0x2780,0,0,0x27c0,0x2790)
            struct.pack_into('<II',image,at(0x2780),0x27a0,0);struct.pack_into('<II',image,at(0x2790),0x27a0,0)
            raw_symbol=b'\0\0'+symbol.encode()+b'\0';image[at(0x27a0):at(0x27a0)+len(raw_symbol)]=raw_symbol
            raw_name=second.encode()+b'\0';image[at(0x27c0):at(0x27c0)+len(raw_name)]=raw_name
            struct.pack_into('<II',image,fixtures.O+104,0x2700,60)
            return image
        def library(base,iid=None,export=None):
            image=bytearray(raw);struct.pack_into('<I',image,fixtures.O+28,base)
            if iid:self.assertEqual(image[0x300:0x310],bytes(16));image[0x300:0x310]=bytes.fromhex(iid)
            if export:name=0x2290-0x2000+0x400;image[name:name+len(export)+1]=export.encode()+b'\0'
            return image
        (store/'exe'/'d3dexe.exe').write_bytes(exe('d3dlib.dll','FixtureValue'))
        # fx-d3dsav round 3: the import address table in a read-only section, as lld-link and MSVC
        # place it (.rdata); since fx-wormsdd its ddraw.dll slot binds with the others, before protection.
        readonly=exe('d3dlib.dll','FixtureValue');struct.pack_into('<I',readonly,fixtures.TABLE+40+36,0x40000040)
        (store/'exe'/'d3dro.exe').write_bytes(readonly)
        (store/'exe'/'ddexe.exe').write_bytes(exe('plain.dll','FixtureValue'))
        (store/'exe'/'d3d8exe.exe').write_bytes(exe('d3d8.dll','Direct3DCreate8'))
        (store/'exe'/'d3dlib.dll').write_bytes(library(0x10000000,'779e04f56148d211a40700a0c90629a8'))
        (store/'exe'/'plain.dll').write_bytes(library(0x10100000))
        (store/'exe'/'d3d8.dll').write_bytes(library(0x10200000,export='Direct3DCreate8'))
        self.assertIn('PASS fx-wormsdd no load-time Direct3D classification',
                      self.command(self.units,'ddraw-binding',store))

    def test_section_without_file_data_is_zero_filled(self):
        """fx-inst-engines round 3: PointerToRawData 0 means no file data (Wine 10.0 map_image_into_view); the
        shared PE mechanism copied SizeOfRawData bytes from offset 0 (the MZ header) into a DLL's .bss."""
        out = ROOT / 'build/host/win32/loader'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'pe-bss'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', str(ROOT / 'tests/host/win32/pe_bss_test.c'),
                        str(ROOT / 'sdk/pe/pe.c'), '-o', str(program)], check=True)
        result = subprocess.run([str(program)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-inst-engines PE section without file data (PointerToRawData 0) zero-filled', result.stdout)
        # the kernel's image seeding follows the same rule
        self.assertIn('im->section[i].offset ? im->section[i].raw : 0',
                      (ROOT / 'src/kernel/proc/win32/sections.c').read_text())

    def test_fx_gta3_wrapped_import_layout(self):
        """fx-gta3: a SafeDisc 2 style import table (odd directory and thunk RVAs in a wrapper section, a
        stale OriginalFirstThunk, a short Size, a non-zero terminator) loads and binds as on Wine 10.0 and
        the NT loader; reads outside the mapped image are still refused (synthetic bytes only)."""
        out = self.out / 'pe-import-layout'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'pe-import-layout'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', str(ROOT / 'tests/host/win32/pe_import_layout_test.c'),
                        str(ROOT / 'sdk/pe/pe.c'), '-o', str(program)], check=True)
        images = out / 'images'
        images.mkdir(exist_ok=True)
        result = subprocess.run([str(program), str(images)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for line in ('PASS fx-gta3 wrapped layout', 'PASS fx-gta3 aligned image', 'PASS fx-gta3 odd lookup table across',
                     'PASS fx-gta3 out-of-image reads refused', 'PASS fx-gta3 OriginalFirstThunk below SizeOfHeaders',
                     'PASS fx-gta3 empty thunk list', 'PASS fx-gta3 empty lookup list with a full address table',
                     'PASS fx-gta3 skipped descriptor'):
            self.assertIn(line, result.stdout)
        # Rounds 2-3 (F4 back to contract [F5], F5): the census mirror (scripts/win32/census.py) gives the C loader's outcome on
        # the same bytes: the DLLs it binds, or the same refusal reason.
        from scripts.win32 import census
        expected = {'wrapped': ['KERNEL32.dll', 'KERNEL32.dll', 'USER32.dll'],
                    'empty-lookup-full-iat': ['KERNEL32.dll', 'KERNEL32.dll', 'USER32.dll'],
                    'no-lookup-full-iat': ['KERNEL32.dll', 'KERNEL32.dll', 'USER32.dll'],
                    'skipped-name-across-end': 'rva-bounds', 'skipped-name-unmapped': 'rva-unmapped'}
        for name, want in expected.items():
            with self.subTest(census=name):
                pe = census.PE((images / f'{name}.bin').read_bytes())
                if isinstance(want, str):
                    with self.assertRaises(census.PEError) as caught:
                        pe.imports()
                    self.assertEqual(str(caught.exception), want)
                else:
                    self.assertEqual([i['dll'] for i in pe.imports()], want)
        # The same layout through the production Win32 loader (H0): the odd lookup and address tables of
        # import-name.exe bind provider.dll!FixtureValue, and SafeDisc 2 wrapper section names are named
        # once in the log (contract N2) without refusing the image.
        raw=bytearray((self.images/'import-name.exe').read_bytes())
        at=lambda rva: rva-0x2000+0x400
        raw[at(0x2100):at(0x2130)]=bytes(0x30)
        struct.pack_into('<II',raw,at(0x2102),0x2140,0)
        struct.pack_into('<II',raw,at(0x2122),0x2140,0)
        struct.pack_into('<I',raw,at(0x2000),0x2102)
        struct.pack_into('<I',raw,at(0x2010),0x2122)
        table=fixtures.TABLE
        raw[table:table+8]=b'stxt774\0'
        raw[table+40:table+48]=b'stxt371\0'
        image=out/'wrapped.exe';image.write_bytes(raw)
        text=self.command(self.h0,'validate',image)
        self.assertIn('PASS validate',text)
        loaded=self.command(self.h0,'load',image,self.images,'observe')
        self.assertIn('PASS load',loaded)
        for output in (text,loaded):
            self.assertEqual(output.count('import-thunk-unaligned-accepted'),1,output)
            self.assertEqual(output.count('copy-protection-safedisc2'),1,output)
        plain=self.command(self.h0,'validate',self.images/'import-name.exe')
        self.assertNotIn('copy-protection-safedisc2',plain)
        self.assertNotIn('import-thunk-unaligned-accepted',plain)
        # The kernel caps the two notes as warnings, never as refusals.
        diagnostics = (ROOT / 'src/kernel/proc/win32/diagnostics.c').read_text()
        self.assertIn('"import-thunk-unaligned-accepted"', diagnostics)
        self.assertIn('"import-lookup-outside-image-ignored"', diagnostics)
        self.assertNotIn('"import-thunk-alignment"', (ROOT / 'sdk/pe/pe.c').read_text())

    def test_failed_load_keeps_a_bound_builtin_loadable(self):
        """fx-inst-engines: CONSUMER imports a name KNOWN (a builtin) lacks; the failed load must not forget the
        builtin whose view the production services keep mapped. Before, the next LoadLibrary("known.dll") was
        refused with relocation-base-collision (Ghost Installer's tools after FileMan.dll's missing IMAGEHLP)."""
        specs={s['id']:s for s in fixtures.manifests()}
        known=bytearray(fixtures.synthetic(specs['exports']));struct.pack_into('<I',known,fixtures.O+28,0x70010000)
        consumer=bytearray(fixtures.synthetic(specs['missing-export']))
        at=consumer.find(b'provider.dll\0')
        self.assertGreater(at,0)
        consumer[at:at+13]=b'known.dll\0\0\0\0'
        store=self.out/'builtin-rollback';store.mkdir(exist_ok=True)
        (store/'known.dll').write_bytes(known);(store/'consumer.exe').write_bytes(consumer)
        self.assertIn('PASS builtin-rollback-retained',self.command(self.units,'builtin-rollback',store))

    def test_altered_search_uses_top_dll_folder_and_restores_normal_order(self):
        import shutil
        store=self.out/'altered-search'
        for name in ('exe','other'):
            folder=store/name;folder.mkdir(parents=True)
            shutil.copyfile(self.images/'provider.dll',folder/'provider.dll')
        shutil.copyfile(self.images/'consumer.exe',store/'other/consumer.exe')
        self.assertIn('PASS alternate import folder',self.command(self.units,'altered-search',store))

    def test_fx_wormsauto_program_dll_based_in_system_region(self):
        """A relocatable program DLL whose preferred base is in the builtin
        system region is relocated; one without relocations is refused."""
        import shutil
        store=self.out/'reserved-base';store.mkdir(exist_ok=True)
        shutil.copyfile(self.images/'provider.dll',store/'provider.dll')
        for source,target in (('consumer-dll.dll','highbase.dll'),('no-reloc-dll.dll','highfixed.dll')):
            raw=bytearray((self.images/source).read_bytes())
            pe=struct.unpack_from('<I',raw,60)[0];struct.pack_into('<I',raw,pe+52,0x76ac0000)
            (store/target).write_bytes(raw)
        self.assertIn('PASS reserved-base',self.command(self.units,'reserved-base',store))

    def test_real_i386_runtime_models(self):
        if not self.i386_available: self.skipTest(self.i386_reason)
        for mode in ('heap','critical','strings','seh','loader','profile-modules','relocations','resources','ciuki-stub','process-exit'):
            with self.subTest(mode=mode): self.assertIn('PASS ',self.command(self.i386_units,mode,self.images))
        self.assertIn('PASS cyclic-imports-forwarders',self.command(self.i386_units,'graphs',self.graphs))

    def test_real_compiler_fixture_execution_including_fs_seh_tls_and_packer(self):
        if not self.i386_available: self.skipTest(self.i386_reason)
        for name,value in [('seh-chain',0),('seh-nested',0),('compiled-tls',0),('consumer',18),('packed-code',42)]:
            with self.subTest(fixture=name):
                out=self.command(self.h1,'exec',self.images/(name+'.exe'),self.images)
                self.assertIn('RESULT '+str(value),out)
        out=self.command(self.h1,'load',self.images/'provider-fail.dll',self.images,expected=1)
        self.assertIn('REFUSE dllmain-attach-failed 1114',out)

    RUNTIME_REFUSALS={'bound-without-names':('bound-iat-without-names',193),
                      'missing-dll':('missing-dll',126),'missing-export':('missing-export',127),
                      'cycle-a':('relocation-base-collision',193),'cycle-b':('relocation-base-collision',193),
                      'builtin-import':('missing-dll',126)}

    def test_h1_i386_corpus_validate_and_load(self):
        """The whole corpus through the real i386 build, not only the H0 model."""
        if not self.i386_available: self.skipTest(self.i386_reason)
        for spec in fixtures.manifests():
            with self.subTest(fixture=spec['id']):
                error=spec['census'].get('error')
                out=self.command(self.h1,'validate',self.image(spec),expected=1 if error else 0)
                self.assertIn('REFUSE '+error+' 193' if error else 'PASS validate',out)
                expected=(error,193) if error else self.RUNTIME_REFUSALS.get(spec['id'])
                out=self.command(self.h1,'load',self.image(spec),self.images,'observe',expected=1 if expected else 0)
                self.assertIn(f'REFUSE {expected[0]} {expected[1]}' if expected else 'PASS load',out)

    # Executed on i386 through w32_ldr_start_process. Synthetic entries return
    # their HIGHLOW site (0x402000 at the preferred base).
    EXEC_EXCLUDED={'tls':'synthetic TLS callbacks are not stdcall routines (observer only)',
                   'tls-two':'synthetic TLS callbacks are not stdcall routines (observer only)',
                   'entrypoint-header':'host NX: header pages are not executable on Linux',
                   'builtin-import':'needs kernel32; executed by the exec-core shim test'}

    def test_h1_i386_executes_every_loadable_exe(self):
        if not self.i386_available: self.skipTest(self.i386_reason)
        compiled={'consumer':18,'packed-code':42}
        statuses={126:0xc0000135,127:0xc0000139,193:0xc000007b}
        count=0
        for spec in fixtures.manifests():
            image=self.image(spec)
            if image.suffix!='.exe' or spec['id'] in self.EXEC_EXCLUDED: continue
            with self.subTest(fixture=spec['id']):
                error=spec['census'].get('error')
                refusal=(error,193) if error else self.RUNTIME_REFUSALS.get(spec['id'])
                out=self.command(self.h1,'exec',image,self.images,expected=1 if refusal else 0)
                if refusal:
                    self.assertIn(f'REFUSE {refusal[0]} {refusal[1]} STATUS {statuses[refusal[1]]}',out)
                else:
                    value=compiled.get(spec['id'],0 if spec['kind']=='compiled' else 0x402000)
                    self.assertIn(f'RESULT {value}\n',out)
                count+=1
        self.assertGreater(count,100)

    def test_h1_relocated_exe_execution(self):
        """Preferred base occupied (by the adapter ELF): HIGHLOW applied, entry
        returns the relocated pointer."""
        if not self.i386_available: self.skipTest(self.i386_reason)
        raw=bytearray((self.images/'reloc-highlow.exe').read_bytes())
        struct.pack_into('<I',raw,fixtures.O+28,0x60000000)
        path=self.out/'images'/'relocated-exe.exe';path.write_bytes(raw)
        out=self.command(self.h1,'exec',path,self.images)
        # The code holds 0x402000 (linked for 0x400000); HIGHLOW adds the delta
        # from the declared base 0x60000000 to the first-fit base 0x01000000.
        self.assertIn(f'RESULT {(0x402000+0x01000000-0x60000000)&0xffffffff}\n',out)
        struct.pack_into('<H',raw,0x96,struct.unpack_from('<H',raw,0x96)[0]|1)
        path.write_bytes(raw)
        self.assertIn('REFUSE relocation-base-collision 193',self.command(self.h1,'exec',path,self.images,expected=1))
        path.unlink()

    def test_h1_pe_ntdll_executes_fixtures_and_probe_on_both_targets(self):
        """exec-core: the PE ntdll.dll (MSVC and MinGW targets) is the builtin
        the EXE binds to; faults are delivered to its KiUserExceptionDispatcher."""
        if not self.i386_available: self.skipTest(self.i386_reason)
        for target in ('i686-pc-windows-msvc','i686-w64-mingw32'):
            core=self.out/'core'/target
            for name,value in [('seh-chain',0),('seh-nested',0),('compiled-tls',0),('consumer',18),
                               ('packed-code',42),('builtin-import',0)]:
                with self.subTest(target=target,fixture=name):
                    out=self.command(self.h1,'exec-core',self.images/(name+'.exe'),core)
                    self.assertIn(f'RESULT {value}\n',out)
            with self.subTest(target=target,fixture='seh_probe'):
                self.assertIn('RESULT 0\n',self.command(self.h1,'exec-core',self.probe,core))

    def test_both_pe_target_exports_and_i386_machine_code(self):
        for target in ('i686-pc-windows-msvc','i686-w64-mingw32'):
            dll=self.out/'core'/target/'ntdll.dll'
            out=self.command('llvm-readobj','--file-headers','--coff-imports','--coff-exports',dll)
            self.assertIn('IMAGE_FILE_MACHINE_I386',out)
            for name in ('RtlUnwind','LdrLoadDll','NtCurrentTeb','KiUserExceptionDispatcher',
                         'LdrFindResource_U','LdrAccessResource','RtlImageNtHeader','RtlAllocateHeap'):
                self.assertIn('Name: '+name+'\n',out)
            self.assertNotIn('Import {',out,'ntdll must have no CRT or platform imports')
            assembly=self.command('llvm-objdump','-d',self.out/'core'/target/'context.o')
            self.assertIn('%fs',assembly);self.assertIn('fnsave',assembly)
            self.assertRegex(assembly,r'retl?\s+\$0x4')

    def test_directory_holes_and_relocation_modified_tables_fail_closed(self):
        raw=bytearray((self.images/'console.exe').read_bytes())
        struct.pack_into('<II',raw,fixtures.O+96+1*8,0x1800,40)
        path=self.out/'hole.exe';path.write_bytes(raw)
        self.assertIn('REFUSE rva-unmapped 193',self.command(self.h0,'validate',path,expected=1))
        raw=bytearray((self.images/'import-name.exe').read_bytes())
        # A relocation aimed at FirstThunk must not turn a validated
        # descriptor into an unchecked arbitrary pointer after relocation.
        # fx-gta3: a relocated OriginalFirstThunk outside the image is ignored
        # for FirstThunk (ReactOS LdrpSnapIAT), so the fixup targets FirstThunk.
        struct.pack_into('<II',raw,fixtures.O+96+5*8,0x2700,12)
        struct.pack_into('<IIHH',raw,0xb00,0x2000,12,0x3010,0)
        struct.pack_into('<I',raw,fixtures.O+28,0x01000000)
        path=self.out/'reloc-table.exe';path.write_bytes(raw)
        self.assertIn('PASS validate',self.command(self.h0,'validate',path))
        self.assertIn('PASS relocated-invalid-import-refused',self.command(self.units,'invalid-reloc',path))

if __name__=='__main__': unittest.main()
