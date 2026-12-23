#!/usr/bin/env python3
"""fx-viadrm host tests: the whole Linux v6.1.100 VIA DRM module against a VIA
hardware model (tests/host/via_drm_module_test.c), with the real client PIO
port. ASan+UBSan by default (--ubsan: UBSan only); then the canonical i686
kernel objects of the module are built with scripts/build_kernel.py flags and
combined with the module recipe, which must export only uc_via_*.
Sequential; leak checking is left at the sanitizer default."""
from pathlib import Path
import runpy
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))

ROOT = Path(__file__).resolve().parents[2]
VIA = ROOT / "src/kernel/drivers/video/unichrome/via_drm"


def kernel_objects():
    flags = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))["CFLAGS"]
    recipe = runpy.run_path(str(VIA / "build.py"))
    out = ROOT / "build/host/via-drm-kernel"
    out.mkdir(parents=True, exist_ok=True)
    objs = []
    for c in recipe["sources"]():
        o = out / ("via_drm_" + c.stem + ".o")
        subprocess.run(["clang", *flags, "-fstack-usage", *recipe["flags"](), *recipe["includes"](), "-c", str(c), "-o", str(o)], check=True)
        objs.append(o)
    pio = out / "unichrome_mesa_drm.o"
    subprocess.run(["clang", *flags, "-I", str(ROOT / "src/kernel/include"), "-c",
                    str(ROOT / "src/kernel/drivers/video/unichrome/mesa_drm.c"), "-o", str(pio)], check=True)
    combined = recipe["combine"](lambda a: subprocess.run(a, check=True), objs, out / "via_drm.o")
    exported = [r.split()[2] for r in subprocess.check_output(["nm", "-g", "--defined-only", str(combined)], text=True).splitlines() if len(r.split()) == 3]
    assert exported and all(s.startswith("uc_via_") for s in exported), exported
    undefined = sorted(r.split()[-1] for r in subprocess.check_output(["nm", "-u", str(combined)], text=True).splitlines())
    allowed = {"__divdi3", "memcpy", "memset", "__stack_chk_fail", "__stack_chk_guard",
               "uc_mesa_check", "uc_mesa_owns", "uc_mesa_prologue", "uc_mesa_settle", "uc_mesa_wire_ref"}
    assert set(undefined) <= allowed, set(undefined) - allowed
    pio_syms = {r.split()[2] for r in subprocess.check_output(["nm", "-g", "--defined-only", str(pio)], text=True).splitlines() if len(r.split()) == 3}
    assert {"uc_mesa_check", "uc_mesa_owns", "uc_mesa_prologue", "uc_mesa_settle", "uc_mesa_wire_ref"} <= pio_syms
    assert not (set(exported) & pio_syms)
    ddx=runpy.run_path(str(VIA/'ddx_build.py'))
    ddx_objects=[]
    for c in ddx['sources']():
        obj=out/('via_ddx_'+c.stem+'.o')
        subprocess.run(['clang',*flags,'-fstack-usage',*ddx['flags'](),*ddx['includes'](),'-c',str(c),'-o',str(obj)],check=True)
        ddx_objects.append(obj)
    ddx_obj=ddx['combine'](lambda a:subprocess.run(a,check=True),ddx_objects,out/'via_ddx.o')
    # Full family object compile/link, without an ELF/image build. The
    # production K2 recipe supplies these objects to UNICHROM.CKM only.
    build=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))
    module=next(m for m in build['MODULES'] if m['name']=='UNICHROM.CKM')
    # fx-chromeh6 part 3: with CHROME9_LINK the Chrome9 module staged against the shared layer
    # library (stage_chrome9) is the third prebuilt object; tests/host/test_chrome9_owner.py
    # --module-stage links the whole UNICHROM.CKM with it. Its owner (module sources) and the
    # modesetting DDX port (msddx/build.py, a module recipe) are compiled and audited below.
    # fx-chromeh6 part 6 (review r1 finding 18): the link is on (part 3), so the Chrome9 module is
    # always the third prebuilt object; turning CHROME9_LINK off fails here instead of passing.
    assert build['CHROME9_LINK'] is True, 'CHROME9_LINK must be on (fx-chromeh6 part 3)'
    assert module['prebuilt']==['via_drm','via_ddx','chrome9'], module['prebuilt']
    all_objects=[combined,ddx_obj]
    # Exercise the canonical module importer, not a second private X server.
    # The master includes the whole upstream via_dri.c; audit its external
    # namespace against the operational DDX and every family object.
    for recipe_path in module.get('recipes', ()):
        all_objects.append(build['module_port_object'](recipe_path,out,
            lambda cmd:subprocess.run(cmd,check=True)))
    for rel in module['sources']:
        obj=out/rel.replace('/','_').replace('.c','.o')
        subprocess.run(['clang',*flags,'-fstack-usage','-I',str(ROOT/'src/kernel/include'),'-c',str(ROOT/'src/kernel'/rel),'-o',str(obj)],check=True)
        all_objects.append(obj)
    subprocess.run(['ld.lld','-m','elf_i386','-r','-o',str(out/'unichrome-family.o'),*map(str,all_objects)],check=True)
    disassembly=subprocess.check_output(['llvm-objdump','-d','--no-show-raw-insn',str(out/'unichrome-family.o')],text=True)
    # Only the family's own reviewed allowance (fx-chromeh6 part 3: the Chrome9 owner's
    # chrome9_clflush_range, CLFLUSH for the module's clflush_cache_range). fx-chromeh6 part 6
    # (review r1 finding 17): the exact Chrome9 subset of the kernel table, not the whole table,
    # so an allowance added elsewhere cannot cover this family.
    chrome9_fpu={'chrome9_clflush_range':{'clflush'}}
    assert {f:a for f,a in build['FPU_ALLOWED_PER_FUNCTION'].items() if f.startswith('chrome9_')}==chrome9_fpu
    assert build['audit_disassembly'](disassembly,chrome9_fpu)==[], \
        'unexpected FPU/SIMD in full VIA family'
    exports=set()
    for obj in all_objects:
        syms={p[-1] for row in subprocess.check_output(['nm','-g','--defined-only',str(obj)],text=True).splitlines()
              if len(p:=row.split())==3 and p[1] in ('T','D','B','R','S','C')}
        assert not (exports&syms),exports&syms
        exports|=syms
    for c in ['drm/shared_map.c']:
        subprocess.run(['clang',*flags,'-fstack-usage','-I',str(ROOT/'src/kernel/include'),'-c',
                        str(ROOT/'src/kernel/drivers/video'/c),'-o',str(out/'shared_map.o')],check=True)
    print('UNICHROM.CKM full family relocatable link + OpenChrome DRI1 master + platform/shared VM, nm collision audit PASS',flush=True)
    for su in out.glob("*.su"):
        for line in su.read_text().splitlines():
            assert int(line.split("\t")[1]) <= 4096, line
    print(f"VIA DRM module: i686 kernel objects, combine exports {len(exported)} uc_via_* only, undefined within the kernel/PIO seam, frames <= 4 KiB PASS", flush=True)


def host_test(ubsan):
    san = "undefined" if ubsan else "address,undefined"
    out = ROOT / "build/host" / ("via-drm-ubsan" if ubsan else "via-drm-sanitize")
    out.mkdir(parents=True, exist_ok=True)
    binary = out / "via_drm_module_test"
    subprocess.run(["clang", "-std=gnu17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                    "-fsanitize=" + san, "-fno-sanitize-recover=undefined", "-fno-omit-frame-pointer",
                    "-I", str(VIA / "include"), "-I", str(ROOT / "src/kernel/include"),
                    str(ROOT / "tests/host/via_drm_module_test.c"), str(VIA / "services.c"),
                    str(ROOT / "src/kernel/drivers/video/unichrome/mesa_drm.c"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=600)


def platform_tests(ubsan):
    san='undefined' if ubsan else 'address,undefined'
    out=ROOT/'build/host'/('via-platform-ubsan' if ubsan else 'via-platform-sanitize');out.mkdir(parents=True,exist_ok=True)
    video=ROOT/'src/kernel/drivers/video'
    for test,units in [('drm_shared_map_test.c',['drm/shared_map.c']),
                       ('via_drm_platform_test.c',['unichrome/via_platform.c','drm/dri1_irq.c'])]:
        binary=out/Path(test).stem
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize='+san,
            '-fno-sanitize-recover=all','-I',str(ROOT/'src/kernel/include'),str(ROOT/'tests/host'/test),
            *[str(video/u) for u in units],'-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True,timeout=30)


def mesa_replay(ubsan):
    import importlib.util
    from via_drm_build import host_library
    san='undefined' if ubsan else 'address,undefined'
    out=ROOT/'build/host'/('via-mesa-ubsan' if ubsan else 'via-mesa-sanitize')
    out.mkdir(parents=True,exist_ok=True)
    spec=importlib.util.spec_from_file_location('via_mesa_build',ROOT/'sdk/mesa/build.py')
    mesa=importlib.util.module_from_spec(spec);spec.loader.exec_module(mesa)
    lib=mesa.build(ROOT/'build/host'/('mesa-savage-ubsan' if ubsan else 'mesa-savage-sanitize'),sanitize=san)
    replay=host_library(out,san,master=True,replay=True)
    def symbols(path):
        return {p[-1] for line in subprocess.check_output(['nm','-g','--defined-only',str(path)],text=True).splitlines()
                if len(p:=line.split())==3 and p[1] in ('T','D','B','R','S','C')}
    assert not (symbols(lib)&symbols(replay)), symbols(lib)&symbols(replay)
    assert symbols(replay) and all(n.startswith('uc_replay_') for n in symbols(replay))
    binary=out/'via_drm_mesa_test'
    subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize='+san,
        '-fno-sanitize-recover=undefined','-I',str(ROOT),'-I',str(ROOT/'tests/host'),
        *[a for p in [str(ROOT/'sdk/mesa'),str(ROOT/'src/kernel/include'),*mesa.includes()] for a in ('-I',p)],
        str(ROOT/'tests/host/via_drm_mesa_test.c'),str(ROOT/'src/kernel/drivers/video/unichrome/mesa_drm.c'),
        str(replay),str(lib),'-lm','-pthread','-o',str(binary)],check=True)
    for mode in [('agp','line'),('agp','poll'),('pci','poll')]:
        subprocess.run([str(binary),*mode],check=True,timeout=120)
    print('VIA complete Mesa + OpenChrome DRI1 master + module replay: nm has no external collision PASS',flush=True)


if __name__ == "__main__":
    if '--platform-only' in sys.argv:
        platform_tests('--ubsan' in sys.argv);sys.exit(0)
    if '--replay-only' not in sys.argv:
        if "--kernel-only" not in sys.argv:
            host_test("--ubsan" in sys.argv)
            platform_tests("--ubsan" in sys.argv)
        kernel_objects()
    if '--kernel-only' not in sys.argv:
        mesa_replay('--ubsan' in sys.argv)
