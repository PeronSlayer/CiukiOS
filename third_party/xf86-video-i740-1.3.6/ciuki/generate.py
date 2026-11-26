#!/usr/bin/env python3
"""Reproducible i740 compilation views; never modifies upstream/."""
from pathlib import Path
import hashlib
import json
import re
import sys

ROOT = Path(__file__).resolve().parent.parent


def replace(code, old, new):
    if code.count(old) != 1:
        raise ValueError(f'expected one anchor, got {code.count(old)}: {old!r}')
    return code.replace(old, new)


def render(name):
    code = (ROOT / 'upstream/src' / name).read_text()
    if name.endswith('.c'):
        # Match allocations from both the server and the driver in the same
        # arena in native host builds as well as freestanding target builds.
        code = re.sub(r'\b(malloc|calloc|realloc|free)\s*\(',
                      lambda m: {'malloc': 'xalloc', 'calloc': 'xcalloc',
                                 'realloc': 'xrealloc', 'free': 'xfree'}[m[1]] + '(', code)
    if name == 'i740.h':
        code = replace(code, '  XF86VideoAdaptorPtr adaptor;',
                       '  XF86VideoAdaptorPtr adaptor;\n  XF86OffscreenImagePtr offscreenImages;')
        code = replace(code, '  unsigned char *MMIOBase;', '''  unsigned char *MMIOBase;
  /* I10: VT-owned cursor state, independent of per-generation X records. */
  unsigned char savedCursorRegs[7], savedCursorPalette[6], savedDacMask;
  unsigned char savedStart[2], savedDPMS;
  unsigned char savedOverlay[8];
  unsigned char savedCursorBits[1024];
  unsigned savedCursorOffset;
  Bool cursorStateSaved, cursorBitsSaved;''')
        for width, suffix, ctype in ((8, '8', 'CARD8 '), (16, '16', 'CARD16'), (32, '', 'CARD32')):
            # I1: use the server's checked mapping/I/O boundary, preserving
            # widths, offsets, values and register ordering.
            code = replace(code,
                f'#define INREG{suffix}(addr){" " * (9 - len(suffix))}*(volatile {ctype} *)(pI740->MMIOBase + (addr))',
                f'#define INREG{suffix}(addr) MMIO_IN{width}(pI740->MMIOBase, (addr))')
            code = replace(code,
                f'#define OUTREG{suffix}(addr, val){" " * (3 - len(suffix))}*(volatile {ctype} *)(pI740->MMIOBase + (addr)) = (val)',
                f'#define OUTREG{suffix}(addr, val) MMIO_OUT{width}(pI740->MMIOBase, (addr), (val))')
    if name == 'i740_macros.h':
        for macro, kind, parameter in (
            ('WAIT_ENGINE_IDLE_PIO', 0, ''), ('WAIT_ENGINE_IDLE_MMIO', 0, ''),
            ('WAIT_BLT_IDLE', 1, ''), ('WAIT_LP_FIFO', 2, 'n'), ('WAIT_HP_FIFO', 3, 'n')
        ):
            pattern = rf'#define\s+{macro}\({parameter}\) \{{.*?\n\s*\}}'
            new = f'#define {macro}({parameter}) do {{ (void)ciuki_i740_wait(I740PTR(pScrn), {kind}, {parameter or 0}); }} while (0)'
            code, count = re.subn(pattern, lambda _: new, code, flags=re.S)
            if count != 1:
                raise ValueError(f'{macro}: expected one macro, got {count}')
    if name == 'i740_driver.c':
        code = replace(code, 'I740Probe(DriverPtr drv, int flags) {',
                       'I740Probe(DriverPtr drv, int flags) {\n  if (flags & PROBE_DETECT) return ciuki_i740_probe();')
        code = replace(code, '  /* Look for Real3D based chips */',
                       '  xfree(usedChips); usedChips = NULL;\n  /* Look for Real3D based chips */')
        code = replace(code, '  return TRUE;\n}\n\nstatic void\nI740FreeRec',
                       '  return pScrn->driverPrivate != NULL;\n}\n\nstatic void\nI740FreeRec')
        code = replace(code, '  if (pI740->pEnt->location.type != BUS_PCI)',
                       '  if (!pI740->pEnt || pI740->pEnt->location.type != BUS_PCI)')
        code = replace(code, '  clockRanges = xnfcalloc(sizeof(ClockRange), 1);',
                       '  clockRanges = xnfcalloc(sizeof(ClockRange), 1);\n  if (!clockRanges) return FALSE;')
        code = replace(code, '  I740Save(pScrn);',
                       '  I740Save(pScrn);\n  if (ciuki_i740_fault()) return FALSE;')
        code = replace(code, '  DoSave(pScrn, &hwp->SavedReg, &pI740->SavedReg, TRUE);',
                       '  pI740->savedDacMask = hwp->readDacMask(hwp);\n'
                       '  DoSave(pScrn, &hwp->SavedReg, &pI740->SavedReg, TRUE);\n'
                       '  if (!ciuki_i740_fault()) ciuki_i740_save_cursor(pScrn);')
        code = replace(code, '  DoRestore(pScrn, &hwp->SavedReg, &pI740->SavedReg, TRUE);',
                       '  if (!ciuki_i740_restore_cursor(pScrn)) return;\n'
                       '  DoRestore(pScrn, &hwp->SavedReg, &pI740->SavedReg, TRUE);\n'
                       '  ciuki_i740_restore_check(pScrn);')
        code = replace(code, '  if (!I740ModeInit(pScrn, pScrn->currentMode)) return FALSE;\n  I740AdjustFrame(ADJUST_FRAME_ARGS(pScrn, pScrn->frameX0, pScrn->frameY0));\n  return TRUE;',
                       '  I740Save(pScrn);\n  if (ciuki_i740_fault()) return FALSE;\n'
                       '  if (!I740ModeInit(pScrn, pScrn->currentMode)) return FALSE;\n'
                       '  I740AdjustFrame(ADJUST_FRAME_ARGS(pScrn, pScrn->frameX0, pScrn->frameY0));\n  return !ciuki_i740_fault();')
        code = replace(code, '  I740Restore(pScrn);\n  vgaHWLock(hwp);',
                       '  I740Restore(pScrn);\n  if (ciuki_i740_fault()) return;\n  vgaHWLock(hwp);')
        code = replace(code, '      I740Restore(pScrn);\n      vgaHWLock(hwp);',
                       '      I740Restore(pScrn);\n      if (ciuki_i740_fault()) return FALSE;\n      vgaHWLock(hwp);')
        code = replace(code, '  hwp = VGAHWPTR(pScrn);\n  pI740 = I740PTR(pScrn);\n\n  vgaHWUnlock(hwp);',
                       '  hwp = VGAHWPTR(pScrn);\n  pI740 = I740PTR(pScrn);\n'
                       '  if (ciuki_i740_keep()) {\n'
                       '    if (!ciuki_i740_attach(pScrn)) return FALSE;\n'
                       '    pScrn->vtSema = TRUE; return TRUE;\n  }\n\n'
                       '  pScrn->vtSema = TRUE; /* even failed programming must restore */\n  vgaHWUnlock(hwp);')
        code = replace(code, '  I740SaveScreen(pScreen, SCREEN_SAVER_ON);',
                       '  if (!ciuki_i740_keep()) I740SaveScreen(pScreen, SCREEN_SAVER_ON);')
        code = replace(code, 'I740AdjustFrame(ADJUST_FRAME_ARGS_DECL) {',
                       'I740AdjustFrame(ADJUST_FRAME_ARGS_DECL) {\n  if (ciuki_i740_keep()) return;')
        # Save the colormap with the mode. Upstream's flags omit it, which
        # cannot restore a firmware/DOS palette changed by the native UI.
        code = code.replace('VGA_SR_MODE|VGA_SR_FONTS', 'VGA_SR_MODE|VGA_SR_FONTS|VGA_SR_CMAP')
        code = code.replace('VGA_SR_FONTS|VGA_SR_MODE', 'VGA_SR_FONTS|VGA_SR_MODE|VGA_SR_CMAP')
        code = replace(code, '    while (--visual >= pScreen->visuals) {',
                       '    while (visual > pScreen->visuals) {\n      --visual;')
    if name == 'i740_cursor.c':
        code = replace(code, '  if (pI740->CursorStart>4*1024*1024) {',
                       '  if (pI740->CursorStart>=4*1024*1024) {')
        code = replace(code, '  pcurs = (CARD8 *)(pI740->FbBase + pI740->CursorStart);',
                       '  if (!ciuki_i740_save_cursor_bits(pScrn)) return;\n'
                       '  pcurs = (CARD8 *)(pI740->FbBase + pI740->CursorStart);')
    if name == 'i740_video.c':
        code = replace(code, '  I740ResetVideo(pScrn);\n\n  return adapt;',
                       '  if (!ciuki_i740_keep()) I740ResetVideo(pScrn);\n\n  return adapt;')
        code = replace(code, 'static void I740InitOffscreenImages(ScreenPtr pScreen)\n{',
                       'static void I740InitOffscreenImages(ScreenPtr pScreen)\n{\n  I740Ptr pI740 = I740PTR(xf86ScreenToScrn(pScreen));')
        code = replace(code, '  xf86XVRegisterOffscreenImages(pScreen, offscreenImages, 1);',
                       '  if (xf86XVRegisterOffscreenImages(pScreen, offscreenImages, 1)) pI740->offscreenImages = offscreenImages;\n'
                       '  else xfree(offscreenImages);')
        code = replace(code, '  fprintf(stderr, "fprintf - I740QueryBestSize entered %d %d %d %d\\n", (int) vid_w, (int) vid_h, (int) drw_w, (int) drw_h);  /* ### */',
                       '  xf86DrvMsg(pScrn->scrnIndex, X_INFO, "I740QueryBestSize entered %d %d %d %d\\n", (int) vid_w, (int) vid_h, (int) drw_w, (int) drw_h);')
        # Both DOV0STA polling loops are upstream #if 0 code; retain them.
        code += '''
/* I8: end-of-generation CPU allocations, before the shared fbman cleanup. */
void ciuki_i740_video_fini(void *opaque)
{
  ScrnInfoPtr pScrn = opaque;
  I740Ptr pI740 = I740PTR(pScrn);
  if (pI740->adaptor) {
    I740PortPrivPtr priv = pI740->adaptor->pPortPrivates[0].ptr;
    REGION_UNINIT(pScrn->pScreen, &priv->clip);
    if (priv->linear) xf86FreeOffscreenLinear(priv->linear);
    pScrn->pScreen->BlockHandler = pI740->BlockHandler;
    xfree(pI740->adaptor); pI740->adaptor = NULL;
  }
  xfree(pI740->offscreenImages); pI740->offscreenImages = NULL;
}
'''
    if name == 'i740_i2c.c':
        code = replace(code, '  if (!xf86I2CBusInit(I2CPtr))\n    return FALSE;',
                       '  if (!xf86I2CBusInit(I2CPtr)) {\n'
                       '    xf86DestroyI2CBusRec(I2CPtr, TRUE, TRUE);\n'
                       '    pI740->rc_i2c = NULL; return FALSE;\n  }')
    return '/* Generated by ciuki/generate.py; see PATCHES.md. */\n' + code


def main():
    check = sys.argv[1:] == ['--check']
    if sys.argv[1:] and not check:
        raise SystemExit('usage: generate.py [--check]')
    record = json.loads((ROOT / 'UPSTREAM.json').read_text())
    for name, digest in record['files'].items():
        data = (ROOT / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            raise SystemExit(f'pristine SHA-256 mismatch: {name}')
        path = name.removeprefix('upstream/')
        if path in record['git_blobs']:
            actual = hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest()
            if actual != record['git_blobs'][path]:
                raise SystemExit(f'Git blob mismatch: {path}')
    # All headers must be present beside generated headers: quoted includes
    # would otherwise reach the pristine i740.h in upstream/src first.
    for source in sorted((ROOT / 'upstream/src').glob('*')):
        if source.suffix not in ('.c', '.h'):
            continue
        target = ROOT / 'ciuki/gen' / source.name
        content = render(source.name)
        if check:
            if not target.is_file() or target.read_text() != content:
                raise SystemExit(f'stale view: {target}')
        else:
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(content)
    print(f'i740: {len(record["files"])} authenticated release-tag files; generated views current')


if __name__ == '__main__':
    main()
