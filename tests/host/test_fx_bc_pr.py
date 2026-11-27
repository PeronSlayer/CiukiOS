"""fx-bc-pr production queue regressions and target compilation, no guest."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
class PrintingCompletion(unittest.TestCase):
    def queue_case(self, *args):
        out=ROOT/'build/host/fx-bc-pr';out.mkdir(parents=True,exist_ok=True)
        sources=['tests/host/fx_bc_pr_test.c','apps/libprint/print.c','apps/libprint/render.c','apps/libprint/emf.c',
                 'apps/libdeskui/metafile.c','apps/libdeskui/clipstore.c','apps/desktop/protocol.c']
        binary=out/'queue'
        subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-I'+str(ROOT/'src/kernel/include'),
                        *[str(ROOT/s) for s in sources],'-o',str(binary)],check=True)
        with tempfile.TemporaryDirectory(dir=out) as folder:
            result=subprocess.run([binary,str(Path(folder)/'spool'),*args],capture_output=True,text=True)
            print(result.stdout,end='',flush=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
    def test_emf_recovery_and_offline(self):
        self.queue_case()
    def test_text_emf_output_bound(self):
        self.queue_case('text')
    def test_oversized_cached_render(self):
        self.queue_case('cached')
    def test_truncated_cached_render(self):
        self.queue_case('truncated')
    def test_target_compile(self):
        out=ROOT/'build/host/fx-bc-pr/target';out.mkdir(parents=True,exist_ok=True)
        sysroot=ROOT/'build/tools/ciuki-sdk/sysroot/include'
        self.assertTrue((sysroot/'reent.h').is_file(),'prepared native SDK headers required')
        resource=Path(subprocess.check_output(['clang','-print-resource-dir'],text=True).strip())/'include'
        flags=['--target=i686-unknown-elf','-march=pentiumpro','-mno-sse','-mno-sse2','-mno-mmx',
               '-std=c17','-O2','-Wframe-larger-than=4096','-ffreestanding','-Wall','-Wextra','-Werror','-D__CIUKIOS__=1',
               '-D_DEFAULT_SOURCE=1','-D__DYNAMIC_REENT__','-nostdinc','-isystem',str(resource),
               '-I'+str(ROOT/'sdk/sysroot-overlay/include'),'-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),'-isystem',str(sysroot)]
        for source in ('apps/libprint/print.c','apps/libprint/render.c','apps/libprint/emf.c','apps/libprint/dialog.c','apps/libdeskui/metafile.c','apps/libdeskui/clipfile.c','apps/w32srv/main.c',
                       'apps/printers/main.c','apps/printers/spool.c','apps/accessories/clipbrd_main.c'):
            subprocess.run(['clang',*flags,'-c',str(ROOT/source),'-o',str(out/(source.replace('/','_')+'.o'))],check=True)
        import sys
        sys.path.insert(0,str(ROOT))
        from scripts.win32.gdi32 import FLAGS
        for source in ('printing.c','printprops.c','utilities.c','objects.c'):
            subprocess.run(['clang',*FLAGS,'-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                            '-c',str(ROOT/'sdk/win32/gdi32'/source),'-o',str(out/(source+'.obj'))],check=True)
        # The broker also has a real host seed executable. Link its actual
        # source list so adding the printing doorbell cannot break that build.
        import runpy
        broker=runpy.run_path(str(ROOT/'apps/w32srv/build_w32srv.py'))['SOURCES']
        subprocess.run(['clang','-std=c17','-O2','-Wall','-Wextra','-Werror',
                        '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                        *[str(ROOT/'apps/w32srv'/source) for source in broker],
                        '-o',str(out/'w32srv-host')],check=True)
        print('PASS native and Win32 printing i686 compilation')
if __name__=='__main__':unittest.main()
