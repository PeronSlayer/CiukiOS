"""Round 12 diagnostics: native mechanisms and compile-only i386 thunks."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import os
from pathlib import Path
import subprocess
import unittest

ROOT=Path(__file__).resolve().parents[3]

class ProtectTraceTests(unittest.TestCase):
    def test_xp_loader_lists(self):
        import struct
        from scripts.win32 import fixtures
        from tests.host.win32.adapter import build
        out=ROOT/'build/host/win32/xp-loader'
        out.mkdir(parents=True,exist_ok=True)
        for name,base in [('main.exe',0x400000),('ntdll.dll',0x70000000),
                          ('kernel32.dll',0x70100000),('next.dll',0x10000000),
                          ('client.dll',0x10100000),('provider.dll',0x10200000)]:
            features=['tls'] if name=='main.exe' else ['dll']
            if name=='client.dll': features.append('import-name')
            if name=='provider.dll': features.append('exports')
            image=bytearray(fixtures.synthetic({'id':name,'features':features}))
            struct.pack_into('<I',image,fixtures.O+28,base)
            struct.pack_into('<I',image,0x88,0x12345678)
            if name=='ntdll.dll': struct.pack_into('<I',image,fixtures.O+16,0)
            (out/name).write_bytes(image)
        program=build.build_model(out/'model',ROOT/'tests/host/win32/xp_loader_test.c')
        for bootstrap in ('0','1'):
            with self.subTest(preloaded=bootstrap):
                result=subprocess.run([program,out,bootstrap],capture_output=True,text=True,timeout=60)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS XP loader lists',result.stdout)

    def test_module_lookup_and_mapped_headers(self):
        import struct
        from scripts.win32 import fixtures
        from tests.host.win32.adapter import build
        from tests.host.win32.test_prologue_share import build_core
        out=ROOT/'build/host/win32/module-lookup';out.mkdir(parents=True,exist_ok=True)
        provider=bytearray(fixtures.synthetic({'id':'provider','features':['exports','dll','reloc']}))
        struct.pack_into('<I',provider,fixtures.O+28,0x70000000)
        (out/'provider.dll').write_bytes(provider)
        program=build.build_model(out/'model',ROOT/'tests/host/win32/module_lookup_test.c')
        dlls=build_core(out/'store')
        result=subprocess.run([program,out,*dlls.values()],capture_output=True,text=True,env=os.environ,timeout=60)
        (out/'headers.log').write_text(result.stdout+result.stderr)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS module lookup:',result.stdout)

    def test_checkpoint_api_boundary(self):
        out=ROOT/'build/host/win32/protect-trace';out.mkdir(parents=True,exist_ok=True)
        binary=out/'checkpoint'
        subprocess.run(['clang','-std=c17','-DW32_HOST_MODEL','-O1','-g','-Wall','-Wextra','-Werror',
            '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/kernel32_checkpoint_test.c'),
            *[str(ROOT/p) for p in ('sdk/win32/kernel32/core.c','sdk/win32/kernel32/modules.c',
                'sdk/win32/kernel32/process.c','sdk/win32/kernel32/unicode.c','sdk/win32/kernel32/wide.c',
                'sdk/win32/kernel32/text.c','sdk/win32/services/bytes.c')],'-o',str(binary)],check=True)
        for case in ('unload','create-a','create-w','exit','heap-ok','heap-fail',
                     'module-ok','module-null','module-miss','module-long','module-escaped','module-invalid','module-released','module-bounded'):
            with self.subTest(case=case):
                result=subprocess.run([binary,case],capture_output=True,text=True,env=os.environ,timeout=60)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS R19 production API checkpoint: '+case,result.stdout)

    def test_numeric_observer_and_production_seh(self):
        out=ROOT/'build/host/win32/protect-trace';out.mkdir(parents=True,exist_ok=True)
        binary=out/'trace'
        subprocess.run(['clang','-std=c17','-DW32_HOST_MODEL','-O1','-g','-Wall','-Wextra','-Werror',
            '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/protect_trace_test.c'),
            str(ROOT/'sdk/win32/ntdll/rtl.c'),
            str(ROOT/'sdk/win32/ntdll/exception.c'),'-o',str(binary)],check=True)
        result=subprocess.run([binary],capture_output=True,text=True,env=os.environ,timeout=60)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS resident HeapAlloc entry',result.stdout)
        self.assertIn('PASS fx-gtad3d hand-over',result.stdout)   # fx-gtad3d round 2
        self.assertEqual(result.stdout.count('PASS '),10,result.stdout)

    def test_signature_table_is_current(self):
        subprocess.run(['python3','-B','-m','scripts.win32.trace_signatures','--check'],cwd=ROOT,check=True)

    def test_real_loader_import_tables(self):
        import struct
        from scripts.win32 import fixtures
        from tests.host.win32.adapter import build
        out=ROOT/'build/host/win32/protect-trace';out.mkdir(parents=True,exist_ok=True)
        images=out/'imports';images.mkdir(exist_ok=True)
        provider=bytearray(fixtures.synthetic({'id':'provider','features':['exports','dll']}))
        struct.pack_into('<I',provider,fixtures.O+28,0x10000000)
        # Match the independent corpus's ordinal 11 (the template defaults 7).
        struct.pack_into('<I',provider,0x2200-0x2000+0x400+16,11)
        # A second export name aliases the same EAT slot. A named ordinary
        # import and an ordinal must both discover the context-sensitive
        # resolved export, even though neither is named RtlCaptureContext.
        struct.pack_into('<I',provider,0x2200-0x2000+0x400+24,2)
        struct.pack_into('<I',provider,0x2250-0x2000+0x400+4,0x22a0)
        struct.pack_into('<H',provider,0x2260-0x2000+0x400+2,0)
        provider[0x22a0-0x2000+0x400:0x22a0-0x2000+0x400+18]=b'RtlCaptureContext\0'
        (images/'provider.dll').write_bytes(provider)
        plain=bytearray(provider)
        plain[0x22a0-0x2000+0x400:0x22a0-0x2000+0x400+18]=b'PlainAlias\0'.ljust(18,b'\0')
        (images/'provider-plain.dll').write_bytes(plain)
        for name,features in [('normal',['import-name']),('fallback',['import-name','iat-fallback']),('bound',['import-name','bound']),('ordinal',['import-ordinal'])]:
            (images/(name+'.exe')).write_bytes(fixtures.synthetic({'id':name,'features':features}))
        (images/'ordinary-ordinal.exe').write_bytes(fixtures.synthetic(
            {'id':'ordinary-ordinal','features':['import-ordinal'],'dll':'provider-plain.dll'}))
        binary=build.build_model(out/'loader-model',ROOT/'tests/host/win32/protect_trace_loader.c')
        result=subprocess.run([binary,images],capture_output=True,text=True,env=os.environ,timeout=60)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS real loader:',result.stdout)

    def test_build_i386_runtime_gate(self):
        """Compile/link only: lead executes the printed binary outside seccomp."""
        out=ROOT/'build/host/win32/protect-trace';out.mkdir(parents=True,exist_ok=True)
        objects=[]
        for source in ('tests/host/win32/protect_trace_i386.c','sdk/win32/ntdll/rtl.c','sdk/win32/ntdll/context.S',
                       'sdk/win32/kernel32/fiber.c','sdk/win32/kernel32/fiber.S'):
            obj=out/(Path(source).name+'.elf.o');objects.append(obj)
            subprocess.run(['clang','--target=i386-unknown-linux-gnu','-march=pentiumpro','-ffreestanding',
                '-fno-builtin','-fno-pic','-fno-pie','-fno-stack-protector',
                '-ffunction-sections','-fdata-sections','-mno-sse','-mno-sse2','-mno-mmx',
                '-O1','-Wall','-Wextra','-Werror','-I'+str(ROOT/'sdk/win32/include'),
                '-I'+str(ROOT/'src/kernel/include'),'-c',str(ROOT/source),'-o',str(obj)],check=True)
        subprocess.run(['ld.lld','-m','elf_i386','-static','--gc-sections','--entry=_start',
            '-o',str(out/'trace-i386'),*map(str,objects)],check=True)

    def test_i386_thunks_compile_for_both_object_formats(self):
        out=ROOT/'build/host/win32/protect-trace';out.mkdir(parents=True,exist_ok=True)
        for target in ('i686-pc-windows-msvc','i386-unknown-linux-gnu'):
            for name in ('context.S','protect_trace.c'):
                obj=out/(target+'-'+name+'.o')
                subprocess.run(['clang','--target='+target,'-march=pentiumpro','-ffreestanding','-fno-builtin',
                    '-mno-sse','-mno-sse2','-mno-mmx','-O1','-Wall','-Wextra','-Werror',
                    '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                    '-c',str(ROOT/'sdk/win32/ntdll'/name),'-o',str(obj)],check=True)
                if name=='context.S':
                    asm=subprocess.run(['llvm-objdump','-d',str(obj)],capture_output=True,text=True,check=True).stdout
                    for insn in ('pushfl','pushal','popal','popfl','cld','fnsave','frstor'):
                        self.assertIn(insn,asm)

if __name__=='__main__':unittest.main()
