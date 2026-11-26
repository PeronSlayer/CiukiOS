#!/usr/bin/env python3
"""Exact-match compilation views, never changes upstream/. --check writes nothing."""
from pathlib import Path
import hashlib
import sys
ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / 'upstream/src/legacy/i810'
GEN = ROOT / 'ciuki/gen'
PATCHES = [('i810_driver.c', '#include "../legacy.h"', '#include "legacy/legacy.h"')]
for suffix, typ, width in [('8', 'uint8_t', 8), ('16', 'uint16_t', 16), ('', 'uint32_t', 32)]:
    PATCHES.append(('i810_common.h',
        f'#define INREG{suffix}(addr)' + (' ' * (7 if width == 16 else 9 if width == 32 else 8)) + f'*(volatile {typ} *)(RecPtr->MMIOBase + (addr))',
        f'#define INREG{suffix}(addr)        xddx_mmio_read(RecPtr->MMIOBase, (addr), {width})'))
    gap = '  ' if width == 8 else ' '
    PATCHES.append(('i810_common.h',
        f'*(volatile {typ} *)(RecPtr->MMIOBase{gap}+ (addr)) = (val);',
        f'xddx_mmio_write(RecPtr->MMIOBase, (addr), {width}, (val));'))
PATCHES.append(('i810.h', 'const int I810PatternROP[16];', 'extern const int I810PatternROP[16];'))
# The fixed host slot query is a platform capability, not PCI enumeration in
# a kernel shim. Same device the upstream slot-match iterator requests.
text = (SRC / 'i810_driver.c').read_text()
a = text.index('    static const struct pci_slot_match bridge_match')
b = text.index('    return bridge;', a) + len('    return bridge;')
PATCHES.append(('i810_driver.c', text[a:b], '    return xddx_host_bridge();'))
# Upstream ignores cfg-read failures. A missing bridge cannot select a
# guessed 64 MiB aperture: fail PreInit before mappings or programming.
PATCHES.append(('i810_driver.c', '      pci_device_cfg_read_u32 (bridge, & smram_miscc, SMRAM_MISCC);',
    '      if (!bridge || pci_device_cfg_read_u32(bridge, &smram_miscc, SMRAM_MISCC))\n         return FALSE;'))

# X's xnf* terminates a process on OOM; the kernel profile returns NULL.
# Keep initialization failures local and let the shared ledger unwind them.
PATCHES += [
    ('i810_driver.c', '   scrn->driverPrivate = xnfcalloc(sizeof(I810Rec), 1);\n   return TRUE;',
     '   scrn->driverPrivate = xnfcalloc(sizeof(I810Rec), 1);\n   return scrn->driverPrivate != NULL;'),
    ('i810_driver.c', '   clockRanges = xnfcalloc(sizeof(ClockRange), 1);\n',
     '   clockRanges = xnfcalloc(sizeof(ClockRange), 1);\n   if (!clockRanges) return FALSE;\n'),
    ('i810_xaa.c', '      for (i = 0; i < nr_buffers; i++, ptr += width)\n',
     '      if (!pI810->ScanlineColorExpandBuffers) return FALSE;\n      for (i = 0; i < nr_buffers; i++, ptr += width)\n'),
    ('i810_xaa.c', '      infoPtr->NumScanlineColorExpandBuffers = 1;\n',
     '      if (!infoPtr->ScanlineColorExpandBuffers) return FALSE;\n      infoPtr->NumScanlineColorExpandBuffers = 1;\n'),
]

def main():
    check = '--check' in sys.argv
    for line in (ROOT / 'SHA256SUMS').read_text().splitlines():
        digest, name = line.split('  ', 1)
        if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest:
            raise SystemExit('upstream hash mismatch: ' + name)
    if not check: GEN.mkdir(exist_ok=True)
    # Every legacy file is a view so its quoted header includes resolve to
    # the generated headers rather than silently bypassing MMIO transport.
    for source in sorted(SRC.glob('*')):
        if source.suffix not in ('.c', '.h'): continue
        text = source.read_text()
        for name, old, new in PATCHES:
            if source.name != name: continue
            if text.count(old) != 1: raise SystemExit('nonunique patch: ' + name + ': ' + old)
            text = text.replace(old, new)
        dest = GEN / source.name
        if check:
            if not dest.is_file() or dest.read_text() != text: raise SystemExit('stale view: ' + str(dest))
        else: dest.write_text(text)
    module = (ROOT / 'upstream/src/intel_module.c').read_text()
    start = module.index('static const struct intel_device_info intel_generic_info')
    end = module.index('/*\n * intel_identify --', start)
    text = module[:module.index('#ifdef HAVE_CONFIG_H')] + '#include "config.h"\n#include "xf86.h"\n#include "intel_driver.h"\n#include "i915_pciids.h"\n' + module[start:end]
    dest = GEN / 'intel_chipset.c'
    if check:
        if not dest.is_file() or dest.read_text() != text: raise SystemExit('stale chipset view')
    else: dest.write_text(text)
    print('Intel DDX: upstream inventory and exact-match views PASS')
if __name__ == '__main__': main()
