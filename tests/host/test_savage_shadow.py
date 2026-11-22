#!/usr/bin/env python3
"""fx-q3cpu round 5: the Savage DRI shadow status page on the production
owner and DDX (tests/host/savage_shadow_test.c), ASan/UBSan."""
from pathlib import Path
import runpy, subprocess, sys
ROOT=Path(__file__).resolve().parents[2]
OUT=ROOT/'build/host/savage-shadow'
def main():
    OUT.mkdir(parents=True,exist_ok=True)
    sanitizer='undefined' if '--ubsan' in sys.argv else 'address,undefined'
    fixture=(ROOT/'tests/host/savage2d_test.c').read_text().replace('\nint main(void)\n','\nint frozen_2d_main(void)\n')
    (OUT/'savage2d_fixture.inc').write_text(fixture)
    binary=OUT/'savage_shadow_test'
    sources=runpy.run_path(str(ROOT/'tests/host/test_savage_owner.py'))['sources']()
    subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
        '-fsanitize='+sanitizer,'-fno-sanitize-recover=undefined','-I',str(ROOT/'src/kernel/include'),
        '-I',str(ROOT/'tests/host'),'-I',str(OUT),str(ROOT/'tests/host/savage_shadow_test.c'),
        str(ROOT/'src/kernel/lib/fmt.c'),*[str(p) for p in sources],'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
if __name__=='__main__':
    main()
