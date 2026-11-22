#!/usr/bin/env python3
"""Sequential SDK static-link, stack-frame and external-symbol checks.

Compile/link only: never execute an i686 target or build a kernel/image.
"""
from pathlib import Path
import argparse
import importlib.util
import json
import os
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[2]
def definitions(path):
    seen={}
    for row in subprocess.check_output(['nm','-A','-g','--defined-only',str(path)],text=True).splitlines():
        parts=row.rsplit(None,2)
        if len(parts)!=3 or parts[1] not in ('T','D','B','R','S','C'):continue
        if parts[2] in seen:raise RuntimeError('duplicate strong external '+parts[2]+' in '+str(path))
        seen[parts[2]]=row
    return seen
def check(sdk):
    sdk=Path(sdk).resolve()
    spec=importlib.util.spec_from_file_location('mesa_build',ROOT/'sdk/mesa/build.py')
    mesa=importlib.util.module_from_spec(spec);spec.loader.exec_module(mesa)
    out=ROOT/'build/codex/mesa-sdk';out.mkdir(parents=True,exist_ok=True)
    lib=mesa.build(out,sdk=sdk)
    source=out/'link.c';image=out/'link.elf'
    source.write_text('#include "ciuki_mesa.h"\nint main(void) { struct cm_display d={0}; struct cm_context *c=cm_create(&d,0); if(c) cm_destroy(c); return cm_get_proc("glBegin")==0; }\n')
    subprocess.run([str(sdk/'bin/ciuki-cc'),'-I',str(ROOT/'sdk/mesa'),str(source),str(lib),'-o',str(image)],check=True)
    assert not subprocess.check_output(['nm','-u',str(image)],text=True).strip(),'undefined symbols in final ELF'
    symbols=definitions(lib)
    for other in sorted((sdk/'sysroot/lib').glob('*.a')):
        # Existing SDK archives can contain their own selectable implementations;
        # compare every external definition with Mesa's namespace.
        for row in subprocess.check_output(['nm','-A','-g','--defined-only',str(other)],text=True).splitlines():
            parts=row.rsplit(None,2)
            if len(parts)==3 and parts[1] in ('T','D','B','R','S','C') and parts[2] in symbols:
                raise RuntimeError('Mesa duplicates '+parts[2]+' from '+str(other))
    frames=[]
    for usage in sorted(out.glob('*.su')):
        for row in usage.read_text().splitlines():
            fields=row.split('\t')
            if len(fields)==3:frames.append({'function':fields[0],'bytes':int(fields[1]),'kind':fields[2]})
    assert frames,'compiler stack-usage records missing'
    frames.sort(key=lambda x:x['bytes'],reverse=True)
    (out/'stack-summary.json').write_text(json.dumps({'largest_frames':frames[:12],'dynamic_frames':sum('dynamic' in x['kind'] for x in frames),'functions':len(frames)},indent=2)+'\n')
    print('Mesa SDK: final ELF32 link, zero undefined symbols, no duplicate strong externals against SDK archives PASS')
    print('Largest single target stack frame:',frames[0]['bytes'],'bytes;',sum('dynamic' in x['kind'] for x in frames),'dynamic-frame records; see stack-summary.json')


class MesaSdkTests(unittest.TestCase):
    """The same checks under unittest; the SDK of this checkout (make sdk) or $CIUKI_SDK."""
    def test_static_link_frames_and_externals(self):
        sdk=Path(os.environ.get('CIUKI_SDK',ROOT/'build/tools/ciuki-sdk'))
        if not (sdk/'manifest.json').is_file():
            raise unittest.SkipTest('SDK absent; make sdk is a mandatory prerequisite')
        check(sdk)


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--sdk',type=Path,default=ROOT/'build/tools/ciuki-sdk')
    check(ap.parse_args().sdk)
