"""Half-Life raster costs and private attribution, production C, H0 only."""
import os
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tarfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
OUT=ROOT/'build/codex/hlmenu8'
BASE='c25b8dfd2'


class Hlmenu8Tests(unittest.TestCase):
    @classmethod
    def gdi(cls):
        if not hasattr(cls,'_gdi'):
            from tests.host.win32.test_gdi32 import Gdi32Tests
            Gdi32Tests.setUpClass();cls._gdi=Gdi32Tests
        return cls._gdi

    def test_freestanding_compilation(self):
        from scripts import build_kernel
        from scripts.win32 import gdi32,codecs
        OUT.mkdir(parents=True,exist_ok=True)
        for name in ('diagnostics','syscall','wait'):
            subprocess.run(['clang',*build_kernel.CFLAGS,'-I'+str(ROOT/'src/kernel/include'),
                '-c',str(ROOT/f'src/kernel/proc/win32/{name}.c'),'-o',str(OUT/(name+'.o'))],check=True)
        for source,flags in (('sdk/win32/ntdll/wine_debug.c',gdi32.FLAGS),
                             ('sdk/win32/gdi32/utilities.c',gdi32.FLAGS),
                             ('sdk/win32/codecs/drawdib.c',codecs.FLAGS)):
            subprocess.run(['clang',*flags,'-I'+str(ROOT/'sdk/win32/include'),
                '-I'+str(ROOT/'src/kernel/include'),'-c',str(ROOT/source),
                '-o',str(OUT/(Path(source).stem+'.obj'))],check=True)
        print('PASS fx-hlmenu8 i686 production flags, kernel stack-frame bound, GDI/NTDLL/DrawDib objects',flush=True)

    def test_wine_symbol_namespace(self):
        from scripts.win32 import gdi32
        OUT.mkdir(parents=True,exist_ok=True)
        obj=OUT/'wine-dibdrv.obj'
        subprocess.run(['clang',*gdi32.FLAGS,'-I'+str(ROOT/'sdk/win32/include'),
            '-I'+str(ROOT/'src/kernel/include'),'-c',str(ROOT/'sdk/win32/gdi32/wine_dibdrv.c'),
            '-o',str(obj)],check=True)
        def symbols(paths):
            text=subprocess.check_output(['llvm-nm','--defined-only','--extern-only',*map(str,paths)],text=True)
            return {n.lstrip('_') for n in re.findall(r'^[0-9a-fA-F]+ [A-Za-z] (\S+)$',text,re.M)}
        own=symbols([obj]);other=[]
        for i,name in enumerate(gdi32.SOURCES):
            if name=='wine_dibdrv.c': continue
            target=OUT/('namespace-'+str(i)+'.obj')
            subprocess.run(['clang',*gdi32.FLAGS,'-I'+str(ROOT/'sdk/win32/include'),
                '-I'+str(ROOT/'src/kernel/include'),'-c',str(ROOT/'sdk/win32/gdi32'/name),
                '-o',str(target)],check=True)
            other.append(target)
        other.append(self.gdi().fontlib)
        self.assertTrue(own);self.assertEqual(own & symbols(other),set())
        print('PASS fx-hlmenu8 llvm-nm: Wine DIB .c inclusions have no external definitions shared with other GDI units or font library',flush=True)

    def test_diagnostic_dispatch(self):
        OUT.mkdir(parents=True,exist_ok=True)
        source=(ROOT/'src/kernel/proc/win32/diagnostics.c').read_text()
        start=source.index('static void gdi_cost_report(')
        (OUT/'gdi_report_production.inc').write_text(source[start:source.index('static struct ciuki_w32_fault',start)])
        start=source.index('    if (gdi) {')
        end=source.index('    if(relocated || startup',start)
        (OUT/'profile_dispatch_production.inc').write_text(source[start:end])
        binary=OUT/'diagnostic-dispatch'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'src/kernel/include'),'-I'+str(OUT),
            str(ROOT/'tests/host/hlmenu8_diagnostic_test.c'),'-o',str(binary)],check=True)
        p=subprocess.run([binary],capture_output=True,text=True,check=True)
        print(p.stdout,flush=True)

    def test_animation_mask_cache(self):
        Gdi32Tests=self.gdi()
        path=OUT/'patch-check';(path/'dlls/comctl32').mkdir(parents=True,exist_ok=True)
        archive=Path(os.environ.get('CIUKI_WINE_ARCHIVE',ROOT/'build/downloads/wine-10.0.tar.xz'))
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(),
                         json.loads((ROOT/'config/wine-pin.json').read_text())['archive_sha256'])
        with tarfile.open(archive) as tar:
            original=tar.extractfile('wine-10.0/dlls/comctl32/animate.c').read()
            private_header=tar.extractfile('wine-10.0/dlls/comctl32/comctl32.h').read()
        (path/'dlls/comctl32/animate.c').write_bytes(original)
        (path/'dlls/comctl32/comctl32.h').write_bytes(private_header)
        subprocess.run(['patch','-p1','--fuzz=0','-i',str(ROOT/'third_party/wine/patches/0057-comctl32-animate-frames.patch')],cwd=path,check=True)
        # Compile the complete upstream translation unit as well as running
        # its production frame functions below. This catches Wine header,
        # calling-convention and integration errors the small host adapter
        # cannot expose; no PE/image build or qualification is implied.
        from scripts.win32 import wine_upper
        include=ROOT/'build/external/wine-10.0/include'
        generated=path/'generated';generated.mkdir(exist_ok=True)
        seen=set()
        def idl_header(name):
            if name in seen: return
            seen.add(name)
            idl=include/(name+'.idl')
            for dependency in re.findall(r'\bimport\s+"([^"/]+)\.idl"',idl.read_text()):
                idl_header(dependency)
            subprocess.run(['widl','--win32','-I'+str(include),'-h','-o',
                str(generated/(name+'.h')),str(idl)],check=True)
        for name in ('objidlbase','objidl','oleidl','oaidl','ocidl','servprov','propidl'):
            idl_header(name)
        subprocess.run(['clang','--target=i686-windows',*wine_upper.CFLAGS.split(),
            '-D__WINESRC__','-D__WINE_USE_MSVCRT','-D_COMCTL32_',
            '-Wno-pragma-pack','-I'+str(generated),'-I'+str(include/'msvcrt'),'-I'+str(include),
            '-c',str(path/'dlls/comctl32/animate.c'),'-o',str(OUT/'animate-wine.obj')],check=True)
        source=(path/'dlls/comctl32/animate.c').read_text()
        start=source.index('static BOOL ANIMATE_SameMask(')
        end=source.index('static BOOL ANIMATE_PaintFrame(',start)
        (OUT/'animate_production.inc').write_text(source[start:end])
        start=source.index('static void ANIMATE_FrameReport(')
        report=source[start:source.index('static BOOL ANIMATE_DoStop(',start)]
        start=source.index('static BOOL ANIMATE_PaintFrame(')
        (OUT/'animate_frame_production.inc').write_text(report+source[start:source.index('static BOOL ANIMATE_DrawFrame(',start)])
        sources=[s for s in Gdi32Tests.sources if s.name!='engine_test.c']+[
            ROOT/'tests/host/win32/gdi32/hlmenu8_animate_test.c']
        binary=OUT/'animate-cache'
        subprocess.run(['clang',*Gdi32Tests.flags,'-I'+str(OUT),'-fsanitize=address,undefined',
            '-fno-sanitize-recover=all','-Wl,--wrap=wine_dib_mono',*map(str,sources),
            str(Gdi32Tests.fontlib),'-pthread','-o',str(binary)],check=True)
        p=subprocess.run([binary],capture_output=True,text=True,check=True,timeout=60)
        print(p.stdout,flush=True)

    def test_conversion_reference_and_costs(self):
        from tests.host.test_hlmenu5 import old_gdi_sources
        Gdi32Tests=self.gdi()
        sources=[s for s in Gdi32Tests.sources if s.name!='engine_test.c']+[
            ROOT/'tests/host/win32/gdi32/hlmenu8_test.c']
        old=old_gdi_sources(BASE)
        results={}
        for label in ('base','fixed'):
            binary=OUT/('conversions-'+label)
            units=[old.get(s,s) if label=='base' else s for s in sources]
            subprocess.run(['clang',*Gdi32Tests.flags,'-mno-sse','-mno-sse2','-mno-mmx',
                '-fno-vectorize','-fno-slp-vectorize',*map(str,units),str(Gdi32Tests.fontlib),
                '-pthread','-o',str(binary)],check=True)
            p=subprocess.run([binary],capture_output=True,text=True,check=True,timeout=120)
            (OUT/('costs-'+label+'.log')).write_text(p.stdout+p.stderr)
            print(label+' '+p.stdout,flush=True)
            results[label]=re.findall(r'COST (.*?) cycles_per_pixel_x1000=(\d+) hash=([0-9a-f]+)',p.stdout)
        self.assertEqual([(n,h) for n,_,h in results['base']],[(n,h) for n,_,h in results['fixed']])
        # A performance gate on the hot mask path, with generous headroom.
        mask={label:next(int(c) for n,c,_ in rows if n.startswith('mono565 ')) for label,rows in results.items()}
        self.assertLess(mask['fixed']*2,mask['base'])
        # Instrumented builds exercise the same frame and odd-width cases.
        binary=OUT/'conversions-sanitized'
        subprocess.run(['clang',*Gdi32Tests.flags,'-fsanitize=address,undefined',
            '-fno-sanitize-recover=all',*map(str,sources),str(Gdi32Tests.fontlib),
            '-pthread','-o',str(binary)],check=True)
        p=subprocess.run([binary],capture_output=True,text=True,check=True,timeout=120)
        print(p.stdout,flush=True)

    def test_private_profiles(self):
        OUT.mkdir(parents=True,exist_ok=True)
        binary=OUT/'profiles'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'src/kernel/include'),str(ROOT/'tests/host/hlmenu8_profile_test.c'),
            '-o',str(binary)],check=True)
        p=subprocess.run([binary],capture_output=True,text=True,check=True)
        print(p.stdout,flush=True)


if __name__=='__main__':
    unittest.main()
