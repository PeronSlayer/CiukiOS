#!/usr/bin/env python3
"""fx-bciwc: the write-combining mapping of the Savage BCI window.

1. savage_bciwc_test.c: the production store (owner.c hw_write_bci_wc, cut
   out of the source, with s3savage/bci_wc.h) on a bus model that reorders
   WC buffers and partial writes wherever the Intel SDM allows it; the same
   code without its fence, its interrupt masking or its whole-line rule must
   be caught.
2. savage_bciwc_owner_test.c: the word-order qualification on the
   production 2D owner (mapping choice, pass, fail, timeout, forced
   uncached), ASan/UBSan.
3. Round 2 (review F1): owner.c compiled with the kernel's CFLAGS, as
   SAVAGE.CKM is, passes the module FPU/SIMD audit (build_kernel.py
   module_audit): the one SFENCE is inside hw_write_bci_wc, at -O2 and -O0
   (always_inline), and the audit without that allowance rejects it.
4. fx-q3fps4: savage_bciwc_fence_test.c, the fence choice by CPU feature
   (SFENCE with SSE, as Linux's 32-bit wmb() before 2016 and after commit
   d824ed130768; the locked add without) and both real fences, timed on the
   host; the production map(on) takes the fence from bci_wc_use_sfence on
   CPUID.1:EDX and the store and the boot qualification use it.
The mapping itself (PAT, MTRR, none) is mtrr_test.c device_alias_tests
(scripts/test/host_kernel_tests.sh), built and run here too; the 3D owner's
step is test_render3d.py RenderTests.test_owner variants 93-99."""
from pathlib import Path
import re, runpy, subprocess, sys
ROOT=Path(__file__).resolve().parents[2]
OUT=ROOT/'build/host/savage-bciwc'
def main():
    OUT.mkdir(parents=True,exist_ok=True)
    sanitizer='undefined' if '--ubsan' in sys.argv else 'address,undefined'
    base=['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize='+sanitizer,
          '-fno-sanitize-recover=undefined','-I',str(ROOT/'src/kernel/include'),'-I',str(ROOT/'tests/host'),'-I',str(OUT)]
    owner=(ROOT/'src/kernel/drivers/video/s3savage/owner.c').read_text()
    at=re.search(r'^static unsigned hw_write_bci_wc\([^\n]*\)\n\{',owner,re.M)
    assert at,'hw_write_bci_wc'
    body=owner[at.start():owner.index('\n}\n',at.start())+3]
    # The production store uses only the hooks of bci_wc.h: no plain store to either mapping.
    assert body.count('bci_wc_lines(')==1 and body.count('BCI_UC_STORE(')==1 and '] =' not in body,body
    (OUT/'savage_bciwc_store.inc').write_text(body)
    store=OUT/'savage_bciwc_test'
    subprocess.run([*base,str(ROOT/'tests/host/savage_bciwc_test.c'),'-o',str(store)],check=True)
    subprocess.run([str(store)],check=True)
    # fx-q3fps4: the fence by CPU feature, with the production hooks (real
    # SFENCE / lock; addl), no sanitizer so the timed loop is the module's.
    fence=OUT/'savage_bciwc_fence_test'
    subprocess.run(['clang','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',str(ROOT/'src/kernel/include'),
        str(ROOT/'tests/host/savage_bciwc_fence_test.c'),'-o',str(fence)],check=True)
    subprocess.run([str(fence)],check=True)
    # map(on) chooses the fence from CPUID.1:EDX through bci_wc_use_sfence;
    # hw_write_bci_wc passes that choice to every line; the production
    # transport is that store, so the qualification streams through it.
    mapper=owner[owner.index('static int hw_bciwc_map('):owner.index('static unsigned hw_write_bci_wc(')]
    assert re.search(r'cpuid\(1, &a, &b, &c, &d\);',mapper) and 'bciwc_sfence = bci_wc_use_sfence(d);' in mapper,mapper
    assert 'engine.bciwc.sfence = bciwc_sfence;' in mapper and '(d >> 26)' not in mapper
    assert re.search(r'bci_wc_lines\([^;]*bciwc_line, bciwc_sfence,',body),body
    assert 'engine.bciwc.write = hw_write_bci_wc;' in owner
    assert 'render3d_stream(s, bciwc_words' in owner[owner.index('int savage2d_bciwc_qualify('):]
    print('fx-q3fps4: map(on) takes the fence from CPUID SSE; the store and the qualification use it PASS')
    fixture=(ROOT/'tests/host/savage2d_test.c').read_text().replace('\nint main(void)\n','\nint frozen_2d_main(void)\n')
    (OUT/'savage2d_fixture.inc').write_text(fixture)
    binary=OUT/'savage_bciwc_owner_test'
    sources=runpy.run_path(str(ROOT/'tests/host/test_savage_owner.py'))['sources']()
    subprocess.run([*base,'-Wno-unused-function','-Wno-unused-parameter',str(ROOT/'tests/host/savage_bciwc_owner_test.c'),
        str(ROOT/'src/kernel/lib/fmt.c'),*[str(p) for p in sources],'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
    audit_module(OUT)
    mtrr=OUT/'mtrr_test'
    subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-Wno-pointer-to-int-cast',
        '-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-fsanitize=address,undefined',
        '-I',str(ROOT/'src/kernel/include'),str(ROOT/'tests/host/mtrr_test.c'),'-o',str(mtrr)],check=True)
    subprocess.run([str(mtrr)],check=True,stdout=subprocess.DEVNULL)
    print('fx-bciwc: vmm_alias_device_wc PAT / MTRR / none (mtrr_test.c) PASS')
def audit_module(out):
    bk=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))
    for level in ('-O2','-O0'):
        flags=[f for f in bk['CFLAGS'] if not f.startswith('-O') and not f.startswith('-Wframe-larger-than')]+[level]
        if level=='-O2': flags.append(f"-Wframe-larger-than={bk['KERNEL_FRAME_LIMIT']}")
        obj=out/f'owner{level}.o'
        subprocess.run(['clang',*flags,'-I',str(ROOT/'src/kernel/include'),'-c',
            str(ROOT/'src/kernel/drivers/video/s3savage/owner.c'),'-o',str(obj)],check=True)
        dis=subprocess.run(['llvm-objdump','-d','--no-show-raw-insn',str(obj)],capture_output=True,text=True,check=True).stdout
        obj.unlink()
        bad=bk['module_audit'](dis)
        assert not bad,bad[:5]
        allowed={f:bk['FPU_ALLOWED_MNEMONICS'] for f in bk['FPU_ALLOWED']}
        allowed.update({f:m for f,m in bk['FPU_ALLOWED_PER_FUNCTION'].items() if f!='hw_write_bci_wc'})
        without=bk['audit_disassembly'](dis,allowed)
        assert without and all(x.startswith('hw_write_bci_wc: ') and x.endswith('sfence') for x in without),without
    print('fx-bciwc: SAVAGE.CKM owner.c FPU/SIMD module audit clean (-O2, -O0); sfence only in hw_write_bci_wc PASS')
if __name__=='__main__':
    main()
