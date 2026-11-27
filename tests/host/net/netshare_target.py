#!/usr/bin/env python3
"""Compile the peer server and every changed native TU with the pinned i686 SDK."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import argparse
import subprocess
ROOT = Path(__file__).resolve().parents[3]
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--toolkit',type=Path,help='existing libdeskui.a for a native ELF link check (read-only)')
args=parser.parse_args()
OUT = ROOT/'build/host/netshare/target'
OUT.mkdir(parents=True, exist_ok=True)
sources = [*sorted((ROOT/'apps/netshare').glob('*.c')),
           *[ROOT/name for name in ('apps/files/app.c', 'apps/files/files.c',
                                    'apps/control/app.c', 'apps/control/main.c',
                                    'apps/desktop/desktop.c', 'apps/desktop/shell.c', 'apps/desktop/client.c')]]
for source in sources:
    name = str(source.relative_to(ROOT)).replace('/', '_')+'.o'
    subprocess.run([str(ROOT/'build/tools/ciuki-sdk/bin/ciuki-cc'),
                    '-O2', '-Wall', '-Wextra', '-Werror', '-I', str(ROOT/'apps/desktop'),
                    '-I', str(ROOT/'sdk/win32/include'),
                    '-idirafter'+str(ROOT/'src/kernel/include'),
                    '-I', str(ROOT/'third_party/bearssl/src'),
                    '-I', str(ROOT/'third_party/bearssl/inc'),
                    '-c', str(source), '-o', str(OUT/name)], check=True)
    print('PASS i686 '+str(source.relative_to(ROOT)), flush=True)
if args.toolkit:
    objects=[OUT/(str(p.relative_to(ROOT)).replace('/','_')+'.o') for p in sorted((ROOT/'apps/netshare').glob('*.c'))]
    extras=['apps/accessories/acc.c','apps/libprint/print.c',
            *['third_party/bearssl/src/symcipher/'+n for n in ('des_ct.c','des_ct_cbcenc.c','des_support.c')]]
    subprocess.run([str(ROOT/'build/tools/ciuki-sdk/bin/ciuki-cc'),'-O2','-Wall','-Wextra','-Werror',
        '-I',str(ROOT/'third_party/bearssl/src'),'-I',str(ROOT/'third_party/bearssl/inc'),
        *map(str,objects),*[str(ROOT/p) for p in extras],str(args.toolkit),'-o',str(OUT/'netshare')],check=True)
    subprocess.run(['readelf','-h',str(OUT/'netshare')],check=True)
    print('PASS native i686 static netshare ELF link with '+str(args.toolkit),flush=True)
