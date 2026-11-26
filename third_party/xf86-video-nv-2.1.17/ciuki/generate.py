#!/usr/bin/env python3
"""Auditable NV03 compilation views; never writes upstream/ (PATCHES.md)."""
from pathlib import Path
import hashlib
import re
import sys

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / 'upstream/src'

def replace(code, old, new):
    if code.count(old) != 1:
        raise ValueError(f'anchor occurs {code.count(old)} times: {old!r}')
    return code.replace(old, new)

def render(name):
    code = (SRC / name).read_text()
    if name == 'riva_hw.h':
        code = replace(code, '(hwinst).hwptr->FifoFree >> 2', 'RIVA_READ16((hwinst).hwptr->FifoFree) >> 2')
    if name == 'riva_hw.c':
        # Five token-pasted table loaders: the indexing/counters stay upstream's.
        code = re.sub(r'chip->dev\[(tbl##Table##dev[^\n;=]+)\] = ([^\n]+)',
                      r'RIVA_WRITE32(chip->dev[\1], \2)', code)
    # All direct volatile register arrays. Address-taking forms are pointers,
    # not accesses (CURSOR and FIFO object setup), so leave those alone.
    array = r'(?:chip->(?:PCRTC|PFB|PFIFO|PGRAPH|PEXTDEV|PTIMER|PMC|PRAMIN|FIFO|PRAMDAC)|pRiva->riva\.(?:PRAMDAC|CURSOR))\[[^\]\n]+\]'
    code = re.sub(r'(' + array + r')\s*=\s*([^;]+);', r'RIVA_WRITE32(\1, \2);', code)
    code = re.sub(r'(?<!&\()(?<!RIVA_WRITE32\()(' + array + r')', r'RIVA_READ32(\1)', code)
    # Typed FIFO object fields are 32 bits except the 16-bit free count.
    field = r'(?:chip->|pRiva->riva\.)(?:Rop|Clip|Patt|Pixmap|Blt|Bitmap|Line)->[A-Za-z0-9_]+(?:\[[^\]]+\])?(?:\.[A-Za-z0-9_]+)?'
    code = re.sub(r'(' + field + r')\s*=\s*([^;]+);', r'RIVA_WRITE32(\1, \2);', code)
    code = re.sub(r'(?<!RIVA_WRITE32\()(' + field + r')',
                  lambda m: ('RIVA_READ16(' if m[0].endswith('FifoFree') else 'RIVA_READ32(') + m[0] + ')'
                  if m[0].endswith('FifoFree') else m[0], code)
    if name == 'riva_xaa.c':
        code = re.sub(r'd\[(\d+)\]\s*=\s*([^;]+);', r'RIVA_WRITE32(d[\1], \2);', code)
        code = replace(code, '*(d++) = *(pbits++);', 'RIVA_WRITE32(*(d++), *(pbits++));')
    if name == 'riva_setup.c':
        code = replace(code, '    void *tmp; \\\n', '    void *tmp = NULL; \\\n')
        code = replace(code, '    pRiva->riva.ptr = tmp; \\\n',
                       '    pRiva->riva.ptr = tmp; \\\n    if (!tmp) return; \\\n')
        code = replace(code, '    RivaGetConfig(pRiva);',
                       '    if (ciuki_riva_fault()) return;\n'
                       '    vgaHWGetIOBase(pVga);\n    RivaGetConfig(pRiva);')
    if name == 'riva_cursor.c':
        code = replace(code, '    if(!(tmp = Xcalloc(dwords * 4))) return;',
                       '    if(!(tmp = Xcalloc(dwords * 4))) { ciuki_riva_fail("cursor_allocation_failed"); return; }')
    if name == 'riva_driver.c':
        code = replace(code, '\tRivaSave(pScrn);',
                       '\t/* A kept screen may not change a nonstandard DAC mask. */\n'
                       '\tif (ciuki_riva_keep() && hwp->readDacMask(hwp) != 0xff) return FALSE;\n'
                       '\tRivaSave(pScrn);\n\tif (ciuki_riva_fault()) return FALSE;')
        code = replace(code, '    if (pRiva->pEnt->location.type != BUS_PCI)',
                       '    if (!pRiva->pEnt || pRiva->pEnt->location.type != BUS_PCI)')
        code = replace(code, '    clockRanges = xnfcalloc(sizeof(ClockRange), 1);',
                       '    clockRanges = xnfcalloc(sizeof(ClockRange), 1);\n'
                       '    if (!clockRanges) return FALSE;')
        code = replace(code, '    pRiva->FbMapSize = pScrn->videoRam * 1024;',
                       '    if (!ciuki_riva_vram_ok((unsigned)pScrn->videoRam * 1024u)) return FALSE;\n'
                       '    pRiva->FbMapSize = pScrn->videoRam * 1024;')
        code = replace(code, '    pScrn->driverPrivate = xnfcalloc(sizeof(RivaRec), 1);',
                       '    pScrn->driverPrivate = xnfcalloc(sizeof(RivaRec), 1);\n'
                       '    if (!pScrn->driverPrivate) return FALSE;')
        code = replace(code, '    Riva3Setup(pScrn);\n',
                       '    Riva3Setup(pScrn);\n    if (ciuki_riva_fault()) return FALSE;\n')
        anchor = '    /*\n     * Map IO registers to virtual address space\n'
        code = replace(code, anchor, '    if (!pRiva->riva.PMC) {\n'
                       '        Riva3Setup(pScrn);\n        if (ciuki_riva_fault()) return FALSE;\n    }\n\n' + anchor)
        # RivaModeInit: kept boot screen uses the upstream engine loader only.
        anchor = '    /* Initialise the ModeReg values */\n'
        code = replace(code, anchor, '    if (!ciuki_riva_clock_ok(pScrn)) return FALSE;\n'
                       '    { int kept = ciuki_riva_attach_mode(pScrn, mode);\n'
                       '      if (kept) return kept > 0; }\n\n' + anchor)
        code = replace(code, '    if(!(*pRiva->ModeInit)(pScrn, mode))',
                       '    if(!(*pRiva->ModeInit)(pScrn, mode) || ciuki_riva_fault())')
        anchor = '    /* Only restore text mode fonts/text for the primary card */\n'
        code = replace(code, anchor, '    if (ciuki_riva_kept_restore(pScrn)) return;\n\n' + anchor)
        anchor = '    vgaHWProtect(pScrn, FALSE);\n}\n\nstatic void\nRivaDPMSSet'
        code = replace(code, anchor, '    vgaHWProtect(pScrn, FALSE);\n'
                       '    ciuki_riva_restore_done();\n}\n\nstatic void\nRivaDPMSSet')
        code = replace(code, '    startAddr = (((y*pLayout->displayWidth)+x)*(pLayout->bitsPerPixel/8));',
                       '    if (ciuki_riva_keep()) return;\n'
                       '    startAddr = (((y*pLayout->displayWidth)+x)*(pLayout->bitsPerPixel/8));')
        code = replace(code, '    RivaSaveScreen(pScreen, SCREEN_SAVER_ON);',
                       '    if (!ciuki_riva_keep()) RivaSaveScreen(pScreen, SCREEN_SAVER_ON);')
        # Cursor record is freed by the common server; do not double free it.
        code = replace(code, '        xf86DestroyCursorInfoRec(pRiva->CursorInfoRec);',
                       '        /* xf86Cursor server owns this record. */ (void)0;')
        code = replace(code, '    RivaUnmapMem(pScrn);\n    vgaHWUnmapMem(pScrn);',
                       '    if (ciuki_riva_fault()) return FALSE;\n'
                       '    RivaUnmapMem(pScrn);\n    vgaHWUnmapMem(pScrn);')
    if name == 'riva_hw.c':
        code = replace(code, '    chip->FifoEmptyCount = RIVA_READ16(chip->Rop->FifoFree);',
                       '    { U032 empty = RIVA_READ16(chip->Rop->FifoFree);\n'
                       '      if (!ciuki_riva_fault()) chip->FifoEmptyCount = empty; }')
        code = replace(code, '    LOAD_FIXED_STATE(nv3,PRAMIN);',
                       '    LOAD_FIXED_STATE(nv3,PRAMIN);\n'
                       '    RIVA_WRITE32(chip->PRAMIN[0x501], chip->RamAmountKBytes * 1024u - 1u);')
        code = replace(code, 'RIVA_WRITE32(chip->PRAMIN[0x00000502 + i], (i << 12) | 0x03);',
                       'RIVA_WRITE32(chip->PRAMIN[0x00000502 + i],\n'
                       '            i < chip->RamAmountKBytes / 4u ? (i << 12) | 0x03 : 0);')
        code = replace(code, '    CalcVClock(dotClock, &VClk, &m, &n, &p, chip);',
                       '    if (!CalcVClock(dotClock, &VClk, &m, &n, &p, chip) || !VClk) {\n'
                       '        ciuki_riva_fail("pixel_clock_invalid"); return;\n    }')
        # Kept scanout: avoid upstream all-unit reset/timer/display changes.
        code = replace(code, '    LOAD_FIXED_STATE(Riva,PMC);\n    LOAD_FIXED_STATE(Riva,PTIMER);',
                       '    if (!ciuki_riva_keep()) {\n    LOAD_FIXED_STATE(Riva,PMC);\n'
                       '    LOAD_FIXED_STATE(Riva,PTIMER);\n    }')
        code = replace(code, '    RIVA_WRITE32(chip->PFB[0x00000200/4], state->config);',
                       '    if (!ciuki_riva_keep()) RIVA_WRITE32(chip->PFB[0x00000200/4], state->config);')
        anchor = '    /*\n     * Load HW mode state.\n     */\n'
        code = replace(code, anchor, '    if (!ciuki_riva_keep()) {\n' + anchor)
        anchor = '    /*\n     * Set current state pointer.\n'
        code = replace(code, anchor, '    }\n' + anchor)
        # Cursor address is an engine-owned reservation even on a kept screen;
        # run these original lines in both paths.
        anchor = '    VGA_WR08(chip->PCIO, 0x03D4, 0x30);\n    VGA_WR08(chip->PCIO, 0x03D5, state->cursor0);'
        code = replace(code, anchor, '    }\n' + anchor)
        anchor = '    VGA_WR08(chip->PCIO, 0x03D4, 0x39);'
        # Occurs in UnloadStateExt too: patch the LoadStateExt instance only.
        at = code.index(anchor)
        code = code[:at] + '    if (!ciuki_riva_keep()) {\n' + code[at:]
    return ('/* Generated by ciuki/generate.py; see PATCHES.md. */\n'
            '#include "riva_access.h"\n' + code)

def main():
    names = [p.name for p in SRC.glob('riva_*.[ch]')]
    for name in sorted(names):
        code = render(name)
        dest = ROOT / 'ciuki/gen' / name
        if '--check' in sys.argv:
            if not dest.is_file() or dest.read_text() != code:
                raise SystemExit(f'stale view: {dest}')
        else:
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_text(code)
    if '--check' in sys.argv:
        for line in (ROOT / 'SHA256SUMS').read_text().splitlines():
            digest, path = line.split('  ', 1)
            if hashlib.sha256((ROOT / path).read_bytes()).hexdigest() != digest:
                raise SystemExit(f'upstream checksum mismatch: {path}')

if __name__ == '__main__':
    main()
