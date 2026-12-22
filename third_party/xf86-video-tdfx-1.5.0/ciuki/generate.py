#!/usr/bin/env python3
"""Reproducible compilation view of xf86-video-tdfx 1.5.0 for CiukiOS.

upstream/ is the release archive byte for byte (SHA256SUMS). The kernel
compiles every upstream source of src/Makefile.am as it is except
tdfx_driver.c and tdfx_priv.c. The driver view only inserts the platform
branches listed below; the private FIFO view exposes the original reset
and replaces its two clock-only delay loops with bounded platform waits.
Every adaptation is documented in ../PATCHES.md. Never edits upstream/.
--check verifies the release inventory and that the view is current; it
never writes.
"""
from pathlib import Path
import hashlib
import sys

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / 'upstream/src'
# (file, old, new, PATCHES.md item): each old string must occur exactly once.
PATCHES = [
    # Item 12: expose the complete original ResetFifo to the owner. Its
    # two clock-only waits use a bounded platform delay (the hardware
    # reset bits, order and InstallFifo are unchanged).
    ('tdfx_priv.c',
     '  gettimeofday(&start, NULL);\n'
     '  do {\n'
     '    gettimeofday(&stop, NULL);\n'
     '  } while (stop.tv_sec - start.tv_sec < 2);\n'
     '  TDFXWriteLongMMIO(pTDFX, MISCINIT0, oldValue);',
     '  { extern int ciuki_tdfx_reset_wait(void);\n'
     '    if (ciuki_tdfx_reset_wait()) return; }\n'
     '  TDFXWriteLongMMIO(pTDFX, MISCINIT0, oldValue);',
     12),
    ('tdfx_priv.c',
     '  gettimeofday(&start, NULL);\n'
     '  do {\n'
     '    gettimeofday(&stop, NULL);\n'
     '  } while (stop.tv_sec - start.tv_sec < 2);\n'
     '  TDFXWriteLongMMIO(pTDFX, MISCINIT1, oldValue);',
     '  { extern int ciuki_tdfx_reset_wait(void);\n'
     '    if (ciuki_tdfx_reset_wait()) return; }\n'
     '  TDFXWriteLongMMIO(pTDFX, MISCINIT1, oldValue);',
     12),
    ('tdfx_priv.c',
     '  InstallFifo(pScrn);\n}\n\n/*\n  There are two steps',
     '  InstallFifo(pScrn);\n}\n'
     '\n/* CiukiOS authority adapter: retain the original reset routine. */\n'
     'void ciuki_tdfx_reset_fifo(ScrnInfoPtr pScrn) { TDFXResetFifo(pScrn); }\n'
     '\n/*\n  There are two steps',
     12),
    # Item 4: the CiukiOS video memory layout. The frame stays where the
    # firmware and the CiukiOS presenter have it (offset 0); the hardware
    # cursor image and the command FIFO move to the top of video memory;
    # the DRI-disabled branch of allocateMemory (texSize -1, backOffset at
    # the top of memory) applies because this port has no X DRI.
    ('tdfx_driver.c',
     '  allocateMemory(pScrn);\n',
     '  allocateMemory(pScrn);\n'
     '  /* CiukiOS view (PATCHES.md item 4): frame at offset 0, cursor and\n'
     '   * command FIFO at the top of video memory (ciuki/tdfx_port.c). */\n'
     '  {\n'
     '    extern Bool ciuki_tdfx_layout(ScrnInfoPtr);\n'
     '    if (!ciuki_tdfx_layout(pScrn)) return FALSE;\n'
     '  }\n',
     4),
    # Item 5: firmware scanout kept (lead rule fx-gap61 tdfxddx: at boot the
    # firmware mode stays untouched unless a mode change is requested).
    ('tdfx_driver.c',
     '  pTDFX->writeLong(pTDFX, VGAINIT0, pTDFX->ModeReg.vgainit0);\n'
     '#if 0\n'
     '  pTDFX->writeLong(pTDFX, VGAINIT1, pTDFX->ModeReg.vgainit1);\n'
     '#endif\n'
     '  vgaHWEnable(hwp);\n',
     '  /* CiukiOS view (PATCHES.md item 5): the firmware\'s VGA setup stays\n'
     '   * while its scanout is kept. */\n'
     '  {\n'
     '    extern int ciuki_tdfx_scanout_kept(void);\n'
     '    if (!ciuki_tdfx_scanout_kept())\n'
     '    {\n'
     '  pTDFX->writeLong(pTDFX, VGAINIT0, pTDFX->ModeReg.vgainit0);\n'
     '#if 0\n'
     '  pTDFX->writeLong(pTDFX, VGAINIT1, pTDFX->ModeReg.vgainit1);\n'
     '#endif\n'
     '  vgaHWEnable(hwp);\n'
     '    }\n'
     '  }\n',
     5),
    ('tdfx_driver.c',
     '  TDFXTRACE("TDFXDoRestore start\\n");\n'
     '  pTDFX = TDFXPTR(pScrn);\n'
     '  hwp = VGAHWPTR(pScrn);\n',
     '  TDFXTRACE("TDFXDoRestore start\\n");\n'
     '  pTDFX = TDFXPTR(pScrn);\n'
     '  hwp = VGAHWPTR(pScrn);\n'
     '\n'
     '  /* CiukiOS view (PATCHES.md item 5): while the firmware\'s scanout is\n'
     '   * kept, only the engine part of this restore runs (upstream\'s own\n'
     '   * lines below, in their order): no VGA, CRTC, PLL, DAC mode, screen\n'
     '   * size, stride, start address or palette register is written. */\n'
     '  {\n'
     '    extern int ciuki_tdfx_scanout_kept(void);\n'
     '    if (ciuki_tdfx_scanout_kept()) {\n'
     '      pTDFX->sync(pScrn);\n'
     '      pTDFX->writeLong(pTDFX, HWCURPATADDR, tdfxReg->cursloc);\n'
     '      TDFXWriteLongMMIO(pTDFX, SST_2D_CLIP0MIN, tdfxReg->clip0min);\n'
     '      TDFXWriteLongMMIO(pTDFX, SST_2D_CLIP0MAX, tdfxReg->clip0max);\n'
     '      TDFXWriteLongMMIO(pTDFX, SST_2D_CLIP1MIN, tdfxReg->clip1min);\n'
     '      TDFXWriteLongMMIO(pTDFX, SST_2D_CLIP1MAX, tdfxReg->clip1max);\n'
     '      pTDFX->writeLong(pTDFX, VIDPROCCFG, tdfxReg->vidcfg);\n'
     '      TDFXWriteLongMMIO(pTDFX, SST_2D_SRCBASEADDR, tdfxReg->srcbaseaddr);\n'
     '      TDFXWriteLongMMIO(pTDFX, SST_2D_DSTBASEADDR, tdfxReg->dstbaseaddr);\n'
     '      pTDFX->sync(pScrn);\n'
     '      return;\n'
     '    }\n'
     '  }\n',
     5),
    ('tdfx_driver.c',
     '  TDFXTRACE("TDFXModeInit start\\n");\n',
     '  TDFXTRACE("TDFXModeInit start\\n");\n'
     '  /* CiukiOS view (PATCHES.md item 5): the firmware\'s mode is kept:\n'
     '   * ModeReg takes the running display registers and only the engine\n'
     '   * part of DoRestore runs. A firmware frame that is not the screen\n'
     '   * PreInit validated fails the mode set. */\n'
     '  {\n'
     '    extern int ciuki_tdfx_keep_scanout(ScrnInfoPtr);\n'
     '    int kept = ciuki_tdfx_keep_scanout(pScrn);\n'
     '    if (kept < 0) return FALSE;\n'
     '    if (kept) {\n'
     '      pScrn->vtSema = TRUE;\n'
     '      DoRestore(pScrn, &hwp->ModeReg, &pTDFX->ModeReg, FALSE);\n'
     '      return TRUE;\n'
     '    }\n'
     '  }\n',
     5),
    ('tdfx_driver.c',
     '  TDFXTRACE("TDFXAdjustFrame to x=%d y=%d offset=%d\\n", x, y, tdfxReg->startaddr);\n'
     '  pTDFX->writeLong(pTDFX, VIDDESKTOPSTARTADDR, tdfxReg->startaddr);\n',
     '  TDFXTRACE("TDFXAdjustFrame to x=%d y=%d offset=%d\\n", x, y, tdfxReg->startaddr);\n'
     '  /* CiukiOS view (PATCHES.md item 5): the kept firmware scanout is not\n'
     '   * panned. */\n'
     '  {\n'
     '    extern int ciuki_tdfx_scanout_kept(void);\n'
     '    if (!ciuki_tdfx_scanout_kept())\n'
     '  pTDFX->writeLong(pTDFX, VIDDESKTOPSTARTADDR, tdfxReg->startaddr);\n'
     '  }\n',
     5),
]


def render():
    views = {}
    for name in sorted({p[0] for p in PATCHES}):
        code = (SRC / name).read_text()
        for file, old, new, _ in PATCHES:
            if file != name:
                continue
            if code.count(old) != 1:
                raise ValueError(f'{name}: patch anchor not found exactly once: {old!r}')
            code = code.replace(old, new)
        header = (f'/* GENERATED by ciuki/generate.py from upstream/src/{name} of xf86-video-tdfx 1.5.0.\n'
                  ' * Do not edit: change generate.py and ../PATCHES.md. */\n'
                  f'#line 1 "xf86-video-tdfx-1.5.0/src/{name}"\n')
        views[name] = header + code
    return views


def verify():
    listed = set()
    for row in (ROOT / 'SHA256SUMS').read_text().splitlines():
        digest, name = row.split('  ', 1)
        listed.add(name)
        if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest:
            raise ValueError('upstream file changed: ' + name)
    actual = {str(p.relative_to(ROOT)) for p in (ROOT / 'upstream').rglob('*') if p.is_file()}
    if actual != listed:
        raise ValueError('upstream file inventory changed: ' + repr(sorted(actual ^ listed)))
    return len(listed)


def main():
    if '--sums' in sys.argv:
        rows = []
        for p in sorted((ROOT / 'upstream').rglob('*')):
            if p.is_file():
                rows.append(f'{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.relative_to(ROOT)}')
        (ROOT / 'SHA256SUMS').write_text('\n'.join(rows) + '\n')
    count = verify()
    check = '--check' in sys.argv
    for name, content in render().items():
        path = ROOT / 'ciuki/gen' / name
        if check:
            if not path.is_file() or path.read_text() != content:
                raise ValueError('stale generated view: ' + name)
        else:
            path.parent.mkdir(exist_ok=True)
            path.write_text(content)
    print(f'tdfx DDX: {count} pristine release files and the generated compilation view PASS')


if __name__ == '__main__':
    main()
