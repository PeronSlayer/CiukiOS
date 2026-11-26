#!/usr/bin/env python3
"""Reproduce exact-match compilation views without modifying the release."""
from pathlib import Path
import hashlib, json, sys
HERE = Path(__file__).resolve().parent
TREE = HERE.parent
PATCHES = {
    'via_rop.h': [('(VIAROP[vRop].copy << 24)', '((CARD32)VIAROP[vRop].copy << 24)'),
                  ('(VIAROP[vRop].pattern << 24)', '((CARD32)VIAROP[vRop].pattern << 24)')],
    'via_regs.h': [
        ('#define VIASETREG(addr, data)   *(volatile unsigned int *)(pVia->MapBase + (addr)) = (data)',
         '#define VIASETREG(addr, data)   MMIO_OUT32(pVia->MapBase, (addr), (data))'),
        ('#define VIAGETREG(addr)         *(volatile unsigned int *)(pVia->MapBase + (addr))',
         '#define VIAGETREG(addr)         MMIO_IN32(pVia->MapBase, (addr))')],
    'via_exa_h2.c': [('CARD32 modeMask = (1 << ((1 << tdc->bytesPPShift) << 3)) - 1;',
                      'CARD32 modeMask = (CARD32)((1ULL << ((1u << tdc->bytesPPShift) << 3)) - 1u);')],
    'via_exa_h6.c': [('CARD32 modeMask = (1 << ((1 << tdc->bytesPPShift) << 3)) - 1;',
                      'CARD32 modeMask = (CARD32)((1ULL << ((1u << tdc->bytesPPShift) << 3)) - 1u);')],
    'via_sii164.h': [('const xf86OutputFuncsRec via_sii164_funcs;', 'extern const xf86OutputFuncsRec via_sii164_funcs;')],
    'via_driver.h': [('const xf86CrtcFuncsRec iga1_crtc_funcs;', 'extern const xf86CrtcFuncsRec iga1_crtc_funcs;'), ('const xf86CrtcFuncsRec iga2_crtc_funcs;', 'extern const xf86CrtcFuncsRec iga2_crtc_funcs;')],
    'via_vt1632.h': [('const xf86OutputFuncsRec via_vt1632_funcs;', 'extern const xf86OutputFuncsRec via_vt1632_funcs;')],
    'via_memcpy.c': [('#ifdef __i386__\n', '#if defined(__i386__) && !defined(CIUKI_NO_FPU)\n')],
}
def main():
    record = json.loads((TREE / 'UPSTREAM.json').read_text())
    inventory = {str(p.relative_to(TREE)) for p in (TREE / 'upstream').rglob('*') if p.is_file()}
    inventory.add('xf86-video-openchrome-0.6.0.tar.bz2')
    if inventory != set(record['files']):
        raise SystemExit('upstream file inventory changed')
    sums = ''.join(f'{digest}  {name}\n' for name, digest in record['files'].items())
    if (TREE / 'SHA256SUMS').read_text() != sums:
        raise SystemExit('upstream checksum manifest changed')
    for name, digest in record['files'].items():
        if hashlib.sha256((TREE / name).read_bytes()).hexdigest() != digest:
            raise SystemExit('upstream integrity failure: ' + name)
    generated = {p.name for p in (TREE / 'upstream/src').glob('*') if p.suffix in ('.c', '.h')}
    if '--check' in sys.argv and {p.name for p in (HERE / 'gen').iterdir()} != generated:
        raise SystemExit('compilation view inventory changed')
    for path in sorted((TREE / 'upstream/src').glob('*')):
        if path.suffix not in ('.c', '.h'): continue
        name = path.name
        patches = PATCHES.get(name, [])
        text = (TREE / 'upstream/src' / name).read_bytes().decode('utf-8')
        for old, new in patches:
            if text.count(old) != 1:
                raise SystemExit('compilation view anchor changed: ' + name)
            text = text.replace(old, new)
        out = HERE / 'gen' / name
        if '--check' in sys.argv:
            if not out.is_file() or out.read_bytes() != text.encode('utf-8'):
                raise SystemExit('stale compilation view: ' + name)
        else:
            out.parent.mkdir(exist_ok=True)
            out.write_text(text)
    print('OpenChrome 0.6.0: upstream integrity and compilation views verified')
if __name__ == '__main__':
    main()
