"""Whole 0.2.903 cursor with private BO/record and checked transport glue."""
import hashlib

SHA256 = '4e6fa757745d4684037806a079814f023683d540ff2f953f0dd4f2ae02395508'


def generate(tree):
    raw = (tree / 'supplemental/0.2.903/via_cursor.c').read_bytes()
    if hashlib.sha256(raw).hexdigest() != SHA256:
        raise SystemExit('0.2.903 mono cursor integrity failure')
    text = raw.decode()

    def replace(old, new, count=1):
        nonlocal text
        if text.count(old) != count:
            raise SystemExit('0.2.903 mono cursor anchor changed: ' + old)
        text = text.replace(old, new)

    replace('#include "via.h"\n#include "via_driver.h"', '''#include "via_driver.h"
#include "via_cursor.h"
#include "via_screen.h"
#include "xddx.h"
void viaMonoShowCursor(ScrnInfoPtr);
void viaMonoHideCursor(ScrnInfoPtr);''')
    # Keep every complete function and its original device sequence.
    for old, new in (
        ('VIAHWCursorInit', 'viaMonoCursorInit'), ('VIAShowCursor', 'viaMonoShowCursor'),
        ('VIAHideCursor', 'viaMonoHideCursor'), ('VIALoadCursorImage', 'viaMonoLoadCursorImage'),
        ('VIASetCursorPosition', 'viaMonoSetCursorPosition'), ('VIASetCursorColors', 'viaMonoSetCursorColors'),
        ('ViaCursorStore', 'viaMonoCursorStore'), ('ViaCursorRestore', 'viaMonoCursorRestore')):
        text = text.replace(old, new)
    for field in ('CursorInfoRec', 'CursorStart', 'CursorImage', 'CursorFG', 'CursorBG', 'CursorMC'):
        text = text.replace('pVia->' + field, 'pVia->native_mono->' + field)
    # The caller provisions the BO; offset zero is a valid allocation.
    replace('''    if (!pVia->native_mono->CursorStart) {
        pVia->native_mono->CursorStart = pVia->FBFreeEnd - VIA_CURSOR_SIZE;
        pVia->FBFreeEnd -= VIA_CURSOR_SIZE;
    }
''', '')
    replace('    return xf86InitCursor(pScreen, infoPtr);', '''    if (!viaMonoReady(pScrn)) return FALSE;
    return xf86InitCursor(pScreen, infoPtr);''')
    replace('    VIABIOSInfoPtr pBIOSInfo = pVia->pBIOSInfo;', '''    struct via_mono_panel *pBIOSInfo = &pVia->native_mono->panel;
    if (x < -32768 || x > 32767 || y < -32768 || y > 32767 ||
        !viaMonoPreparePanel(pScrn)) return;''')
    replace('    viaAccelSync(pScrn);', '''    if (!src || !viaMonoReady(pScrn)) return;
    viaAccelSync(pScrn);
    if (!viaMonoReady(pScrn)) return;''')
    replace('''    if (pVia->native_mono->CursorImage) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "viaMonoCursorStore: stale image left.\\n");
        xfree(pVia->native_mono->CursorImage);
    }

    pVia->native_mono->CursorImage = xcalloc(1, 0x1000);''', '''    if (pVia->native_mono->CursorImage) {
        pVia->native_vt_failed = TRUE;
        xddx_current->fault = "openchrome_mono_saved_image_retained";
        return;
    }
    pVia->native_mono->image_valid = FALSE;
    pVia->native_mono->CursorImage = xcalloc(1, 0x1000);
    if (!pVia->native_mono->CursorImage) {
        pVia->native_vt_failed = TRUE;
        xddx_current->fault = "openchrome_mono_save_allocation";
        return;
    }''')
    replace('    pVia->native_mono->CursorMC = (CARD32) VIAGETREG(VIA_REG_CURSOR_MODE);', '''    pVia->native_mono->CursorMC = (CARD32) VIAGETREG(VIA_REG_CURSOR_MODE);
    pVia->native_mono->image_valid = viaMonoReady(pScrn);''')
    replace('''    if (pVia->native_mono->CursorImage) {
        memcpy''', '''    if (pVia->native_mono->CursorImage && pVia->native_mono->image_valid) {
        memcpy''')
    replace('        xfree(pVia->native_mono->CursorImage);', '''        if (!viaMonoReady(pScrn)) return;
        xfree(pVia->native_mono->CursorImage);
        pVia->native_mono->image_valid = FALSE;''')
    replace('''    } else
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "viaMonoCursorRestore: No cursor image stored.\\n");''', '''    } else {
        pVia->native_vt_failed = TRUE;
        xddx_current->fault = "openchrome_mono_save_invalid";
    }''')
    # A transport fault stops the next access and survives fault clearing.
    # The init routine has a Bool return; the remaining callbacks are void.
    start = text.index('void\nviaMonoShowCursor(')
    before, body = text[:start], text[start:]
    body = body.replace('    VIAPtr pVia = VIAPTR(pScrn);',
                        '    VIAPtr pVia = VIAPTR(pScrn);\n    if (!viaMonoReady(pScrn)) return;')
    # All register accesses in this file are standalone statements.
    lines = body.splitlines()
    result = []
    for line in lines:
        result.append(line)
        if ('VIASETREG(' in line or 'VIAGETREG(' in line) and line.rstrip().endswith(';'):
            indent = line[:len(line) - len(line.lstrip())]
            result.append(indent + 'if (!viaMonoReady(pScrn)) { pVia->native_vt_failed = TRUE; return; }')
    return before + '\n'.join(result) + '\n'
