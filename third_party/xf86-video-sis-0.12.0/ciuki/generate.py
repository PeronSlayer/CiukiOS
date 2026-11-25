"""Exact-match SiS compilation views; upstream/ remains pristine."""
from pathlib import Path
import hashlib
import sys
ROOT = Path(__file__).resolve().parents[1]
PATCHES = [
    ('init.c', '1, 1, 2, 2, 3, 4\n   };\n\n   i = 0;', '1, 1, 2, 2, 3, 4\n   };\n\n   queuedata = SiS_Pr->ChipType == SIS_730 ? FQBQData730 : FQBQData;\n   i = 0;', 'Initialize queue table for text-mode restore'),
    ('sis_opt.c', '       pSiS->loadDRI = TRUE;', '#ifdef SISDRI\n       pSiS->loadDRI = TRUE;\n#endif', 'No X DRI heap without X DRI extension'),
    ('sis.h', '#define SISDUALHEAD\t\t/* Include Dual Head code  */', '/* CiukiOS: one display owner; no second X screen. */', 'Single owner'),
    ('sis.h', '#define SISMERGED\t\t/* Include Merged-FB code */', '/* CiukiOS: no X MergedFB desktop. CRT2 mirror/panel paths remain. */', 'MergedFB'),
    ('sis.h', '#define SIS_USE_BIOS_SCRATCH\n', '/* BIOS scratch requires a leased firmware service (not direct low RAM). */\n', 'BIOS scratch'),
    ('sis.h', '#define SISCHECKOSSSE\t\t/* Automatic check OS for SSE; requires SigIll facility */', '/* No signal/SSE probing in the kernel. */', 'No SSE probe'),
]

def render():
    views = {}
    for path in sorted((ROOT / 'upstream/src').iterdir()):
        if path.suffix not in ('.c', '.h'):
            continue
        code = path.read_text()
        for name, old, new, reason in PATCHES:
            if name == path.name:
                if code.count(old) != 1:
                    raise ValueError(f'{name}: {reason}: anchor count {code.count(old)}')
                code = code.replace(old, new)
        if path.name == 'sis_memcpy.c':
            if code.count('#ifndef __GNUC__') != 1:
                raise ValueError('portable memcpy anchor')
            code = code.replace('#ifndef __GNUC__', '#if 1 /* CiukiOS: upstream portable libc copy, no SIMD/signals */')
        views[path.name] = (f'/* GENERATED: ciuki/generate.py; see PATCHES.md. */\n'
                            f'#line 1 "xf86-video-sis-0.12.0/src/{path.name}"\n' + code)
    return views

def verify():
    listed = {}
    for row in (ROOT / 'SHA256SUMS').read_text().splitlines():
        digest, name = row.split('  ', 1)
        listed[name] = digest
        if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest:
            raise ValueError('modified upstream: ' + name)
    actual = {str(p.relative_to(ROOT)) for p in (ROOT/'upstream').rglob('*') if p.is_file()}
    if actual != set(listed):
        raise ValueError('upstream inventory mismatch')
    return len(listed)

if __name__ == '__main__':
    count = verify()
    for name, code in render().items():
        p = ROOT / 'ciuki/gen' / name
        if '--check' in sys.argv:
            if not p.is_file() or p.read_text() != code:
                raise ValueError('stale view: ' + name)
        else:
            p.write_text(code)
    print(f'SiS DDX: {count} pristine release files; compilation views PASS')
