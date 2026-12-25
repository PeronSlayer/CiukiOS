"""G15B format, navigation and question-driven Help with ASan/UBSan/LSan."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
import json
from pathlib import Path
import subprocess
import signal
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[3]
HERE=Path(__file__).resolve().parent
def module(name,path):
    spec=importlib.util.spec_from_file_location(name,path); result=importlib.util.module_from_spec(spec); spec.loader.exec_module(result); return result

class HelpFormatTests(unittest.TestCase):
    def test_htmlhelp_forwarder(self):
        from scripts.win32 import help as htmlhelp, census, stubs, upper_dlls
        parent=ROOT/'build/host'; parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='htmlhelp-pe-',dir=parent) as tmp:
            record=htmlhelp.build(Path(tmp),0x70900000)
            pe=census.PE((Path(tmp)/record['path']).read_bytes()).census()
            exports={name:e['forwarder'] for e in pe['exports'] for name in e['names']}
            self.assertEqual(exports,{'HtmlHelpA':'user32.CiukiHtmlHelpA','HtmlHelpW':'user32.CiukiHtmlHelpW'})
            self.assertEqual({n:e['ordinal'] for e in pe['exports'] for n in e['names']},{'HtmlHelpA':14,'HtmlHelpW':15})
            self.assertEqual(record['version'],[4,74,8702,0])  # fx-inst-sysfacts: HTML Help 1.3 (98 SE)
            manifest=Path(tmp)/'builtin-store.json'; manifest.write_text(json.dumps({'schema':1,'dlls':[record]}))
            self.assertEqual(stubs.verify_store(manifest),1)
            self.assertEqual(set(upper_dlls.read_images(tmp)),{'hhctrl.ocx'})
            self.assertEqual(stubs.imports('STATIC hhctrl.ocx -> HtmlHelpA, HtmlHelpW'),{'hhctrl.ocx':{'HtmlHelpA','HtmlHelpW'}})
            print('PASS G15B hhctrl.ocx A/W PE forwarders and version resource')

    def test_back_background_job(self):
        fixtures=module('help_back_fixtures',HERE/'help_fixtures.py')
        accessories=module('help_back_accessories',HERE/'test_accessories.py')
        icons=module('help_back_icons',HERE/'icon_assets.py')
        parent=ROOT/'build/host'; parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='help-back-',dir=parent) as tmp:
            out=Path(tmp); (out/'home').mkdir(); (out/'include').mkdir()
            (out/'include/ciuki').symlink_to(ROOT/'sdk/sysroot-overlay/include/ciuki',target_is_directory=True)
            hlp=out/'rich.hlp'; hlp.write_bytes(fixtures.hlp(rich=True))
            chm=out/'rich.chm'; chm.write_bytes(fixtures.chm(rich=True))
            sources=[*accessories.TESTS['help'],*accessories.TOOLKIT,'apps/accessories/acc.c',
                     'apps/libdeskui/client.c','apps/desktop/protocol.c','tests/host/desktop/help_back_job_test.c',
                     'apps/libprint/print.c', 'tests/host/desktop/print_spawn_stub.c','apps/libprint/render.c','apps/libprint/dialog.c']
            binary=out/'help-back'
            subprocess.run([*accessories.FLAGS,*accessories.INCLUDES,*icons.defines(),
                            '-include',str(HERE/'replay_base.h'),'-I',str(out/'include'),
                            '-I',str(ROOT/'sdk/win32/lz32/mspack'),'-DHAVE_INTTYPES_H=1','-DSIZEOF_OFF_T=8',
                            *(str(ROOT/s) for s in sources),'-pthread','-lm',
                            '-Wl,--wrap=fopen,--wrap=du_run,--wrap=du_window_open_resizable,--wrap=du_window_destroy',
                            '-o',str(binary)],check=True)
            result=subprocess.run([str(binary),str(hlp),str(chm)],text=True,capture_output=True,timeout=30,
                                  env={**os.environ,'HOME':str(out/'home'),'TMPDIR':str(out)})
            print(result.stdout,end='')
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def authored_pe_request(self,out,hlp):
        # Build a real PE32 whose only import calls WinHelpA(NULL, path,
        # HELP_CONTEXT, 42), then execute it on the host's i386 Linux ABI.
        source=out/'request.c'
        source.write_text('__declspec(dllimport) int __stdcall WinHelpA(void *,const char *,unsigned,unsigned);\n'
                          'int __stdcall entry(void) { return WinHelpA(0,'+json.dumps(str(hlp))+',1,42); }\n')
        definition=out/'user32.def'; definition.write_text('LIBRARY user32.dll\nEXPORTS\nWinHelpA@16\n')
        lib=out/'user32.lib'; obj=out/'request.obj'; pe=out/'request.exe'
        subprocess.run(['llvm-dlltool','-m','i386','-k','-d',str(definition),'-l',str(lib)],check=True)
        subprocess.run(['clang','--target=i686-pc-windows-msvc','-O1','-ffreestanding','-fno-stack-protector',
                        '-c',str(source),'-o',str(obj)],check=True)
        subprocess.run(['lld-link','/machine:x86','/entry:entry@0','/subsystem:windows,4.0','/nodefaultlib',
                        '/fixed','/base:0x400000','/safeseh:no','/timestamp:0','/out:'+str(pe),str(obj),str(lib)],check=True)
        startup=out/'start.S'
        startup.write_text('.text\n.globl _start\n_start:\n cld\n movl %esp,%eax\n andl $-16,%esp\n subl $12,%esp\n pushl %eax\n call help_start\n ud2\n.section .note.GNU-stack,"",@progbits\n')
        # PE32 stdcall callers guarantee only four-byte stack alignment. The
        # Linux target may emit aligned SSE stack stores in production help.c;
        # realign at the ABI boundary instead of imposing Linux's ABI on the PE.
        flags=['clang','--target=i386-unknown-linux-gnu','-std=c17','-O1','-Wall','-Wextra','-Werror',
               '-ffreestanding','-fno-builtin','-fno-pic','-fno-pie','-fno-stack-protector','-mstackrealign',
               '-ffunction-sections','-fdata-sections','-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include')]
        # fx-integ13v: this Linux host seam supplies stand-in USER locks,
        # not a Windows TEB for SafeDisc's inline lock. Load the real ABI
        # first: defining W32_HOST_MODEL before base.h would erase stdcall
        # and break the authored PE's WinHelpA@16 call boundary.
        host=out/'host-lock.h'
        host.write_text('#include <w32/base.h>\n#define W32_HOST_MODEL 1\n'
                        '_Static_assert(__builtin_types_compatible_p(void (W32API *)(int), '
                        'void (__attribute__((stdcall)) *)(int)), "PE32 stdcall must survive host lock seams");\n')
        sources=[ROOT/'tests/host/desktop/help_pe_bridge.c',ROOT/'sdk/win32/user32/help.c',
                 ROOT/'sdk/win32/services/bytes.c',ROOT/'sdk/pe/pe.c',startup]
        objects=[]
        for i,path in enumerate(sources):
            obj=out/f'pe-bridge-{i}.o'; objects.append(str(obj))
            host_flags=['-include',str(host)] if path.suffix=='.c' else []
            subprocess.run([*flags,*host_flags,'-c',str(path),'-o',str(obj)],check=True)
        binary=out/'pe-help'
        subprocess.run(['ld.lld','-m','elf_i386','-static','--gc-sections','--entry=_start',
                        '--image-base=0x60000000','-o',str(binary),*objects],check=True)
        if os.environ.get('CIUKI_SKIP_I386')=='1' or os.environ.get('CIUKI_SKIP_H1')=='1':
            self.skipTest('authored PE32 bridge compiled/linked; i386 execution deferred by sandbox flag')
        result=subprocess.run([str(binary),str(pe)],capture_output=True,text=True,timeout=20)
        if result.returncode==-signal.SIGSYS:
            self.skipTest('sandbox rejects Linux i386 syscalls (SIGSYS); authored PE32 execution needs lead rerun')
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertTrue(result.stdout.startswith('hlp:1:42:'))
        return result.stdout.strip()

    def test_formats_and_navigation(self):
        fixtures=module('help_fixture_data',HERE/'help_fixtures.py')
        accessories=module('help_format_accessories',HERE/'test_accessories.py')
        icons=module('help_format_icons',HERE/'icon_assets.py')
        parent=ROOT/'build/host'; parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='help-formats-',dir=parent) as tmp:
            out=Path(tmp); (out/'home').mkdir()
            for name,data in {'phrases.hlp':fixtures.hlp(), 'phrases40.hlp':fixtures.hlp(phrases40=True),
                              'compressed.hlp':fixtures.hlp(topic_compressed=True), 'keys.hlp':fixtures.hlp(keywords=True), 'stored.chm':fixtures.chm(),
                              'lzx.chm':fixtures.chm(compressed=True), 'rich.hlp':fixtures.hlp(rich=True),
                              'rich.chm':fixtures.chm(compressed=True,rich=True),
                              'pressure.chm':fixtures.chm(pressure=True),
                              **{f'rich-pack-{i}.hlp':fixtures.hlp(rich=True,image_packing=i) for i in (1,2,3)}}.items(): (out/name).write_bytes(data)
            flags=[f for f in accessories.FLAGS if f!='-Wl,--gc-sections']
            sources=[*accessories.TESTS['help'],*accessories.TOOLKIT,'apps/accessories/acc.c','tests/host/desktop/help_formats_test.c']
            binary=out/'help-formats'
            subprocess.run([*flags,'-Wl,--gc-sections',*accessories.INCLUDES,*icons.defines(),
                            '-I',str(ROOT/'sdk/win32/lz32/mspack'),'-DHAVE_INTTYPES_H=1','-DSIZEOF_OFF_T=8',
                            *(str(ROOT/s) for s in sources),'-lm','-o',str(binary)],check=True)
            env={**os.environ,'HOME':str(out/'home'),'TMPDIR':str(out)}
            # Preserve repository sanitizer settings; no leak-detection override.
            result=subprocess.run([str(binary),tmp],text=True,capture_output=True,env=env,timeout=120)
            print(result.stdout,end='')
            with self.subTest(authored_formats=True): self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            with self.subTest(authored_pe_to_topic=True):
                argument=self.authored_pe_request(out,out/'rich.hlp')
                request=subprocess.run([str(binary),'--request',argument],text=True,capture_output=True,env=env,timeout=120)
                print(request.stdout,end='')
                self.assertEqual(request.returncode,0,request.stdout+request.stderr)
            for mode,name in (('--search','pressure.chm'),('--selection','stored.chm'),('--selection','phrases.hlp')):
                with self.subTest(regression=mode,fixture=name):
                    result=subprocess.run([str(binary),mode,str(out/name)],text=True,capture_output=True,env=env,timeout=120)
                    print(result.stdout,end='')
                    self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            if os.environ.get('CIUKI_HELP_OWNER_MEDIA'):
                media=Path(os.environ['CIUKI_HELP_OWNER_MEDIA'])
                for name in ('HELP/RK98BOOK.CHM','HELP/WIN98RK.CHM','CONFIG/TZEDIT.HLP','FILE/WINDIFF.HLP','DIAGNOSE/DEPENDS.HLP'):
                    with self.subTest(owner_local=name):
                        result=subprocess.run([str(binary),'--real',str(media/name)],text=True,capture_output=True,env=env,timeout=120)
                        print(name+': '+result.stdout,end='')
                        self.assertEqual(result.returncode,0,result.stdout+result.stderr)

if __name__=='__main__': unittest.main()
