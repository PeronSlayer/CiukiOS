"""Exact DOS/4GW, PMODE/W and CWSDPMI bytes on production V86/DPMI/IFS.
Host instruction replay only. No QEMU or canonical image build.
"""
import argparse
import importlib.util
import json
import os
import shutil
from pathlib import Path
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'build/host/dos/dosproof'
sys.path.insert(0,str(ROOT/'scripts/test'))
import dos_extender_matrix as matrix


def module(name,path):
    spec=importlib.util.spec_from_file_location(name,ROOT/path)
    mod=importlib.util.module_from_spec(spec); spec.loader.exec_module(mod); return mod


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference',action='store_true',help='pinned FreeDOS reference; does not qualify the unified guest/IFS')
    parser.add_argument('--hold',action='store_true',help='also exercise the runtime 20-second VESA dwell')
    args=parser.parse_args()
    OUT.mkdir(parents=True,exist_ok=True)
    memory=module('dosproof_memory','tests/host/dos/dos_memory.py'); memory.OUT=OUT
    ref=memory.unified.reference_module()
    if args.reference:
        files,identity=ref.reference_files(memory.h56.release_folder())
    else:
        # Only a current fork qualification can bypass a local build. Never
        # reuse a leftover KERNEL.SYS or the pre-fork qualification format.
        try:
            files,identity=memory.unified.fork_guest_files()
        except (ValueError,OSError,KeyError) as error:
            print('DOSPROOF current unified qualification unavailable: '+str(error),flush=True)
            memory.unified.FORK_QUALIFIED=OUT/'not-a-qualification.json'
            shutil.rmtree(OUT/'fork',ignore_errors=True)
            files,identity=memory.guest(ref)
    cpu=memory.compile_cpu()
    programs=matrix.build(OUT/'clients')
    programs['DOSREADY.COM']=memory.h56.assemble(ROOT/'src/probes/doscompat/dosready.asm',OUT/'DOSREADY.COM')
    image=OUT/'PROBE.IMG'
    ref.build_reference(image,{'/'+k:v for k,v in programs.items()},('D48',),None,memory.h56.release_folder(),guest=(files,identity))
    results=[]
    for name in ('GWPROOF','PMWPROOF','CWSDPMI'):
        env=dict(os.environ,GUEST_KERNEL='freedos-1.3' if args.reference else 'unified',GUEST_NO_X87='1',
                 ASAN_OPTIONS='detect_leaks=1:halt_on_error=1',UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1',
                 GUEST_INT10_TRACE='1',GUEST_FILE_TRACE='1',GUEST_PLAY_MS='1000')
        log=OUT/(name+'.log')
        argv=[str(cpu),str(image),'\\'+name+'.EXE'+(' --hold' if args.hold else ''),name] if name!='CWSDPMI' else [str(cpu),str(image),'play:CWSDPMI.EXE','CWSDPMI']
        with log.open('w') as stream:
            result=subprocess.run(argv,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        text=log.read_text()
        ok=result.returncode==0 and 'guest runner: PASS' in text
        if name!='CWSDPMI': ok=ok and f'  -> {name} PASS' in text and f'{name} FAIL' not in text
        else: ok=ok and 'returned=1 stopped=0' in text  # coexistence only, never provider closure
        results.append({'name':name,'exit':result.returncode,'status':'PASS' if ok else 'FAIL','log':str(log.relative_to(ROOT))})
        print(json.dumps(results[-1]),flush=True)
        if not ok: print(text[-4000:],flush=True)
    (OUT/'results.json').write_text(json.dumps(results,indent=2)+'\n')
    if all(r['status']=='PASS' for r in results):
        image.unlink(); image.with_suffix('.SHA').unlink(missing_ok=True)
    return int(any(r['status']!='PASS' for r in results))


if __name__=='__main__': raise SystemExit(main())
