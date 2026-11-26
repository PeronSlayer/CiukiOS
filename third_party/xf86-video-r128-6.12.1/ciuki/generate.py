#!/usr/bin/env python3
"""Reproducible compilation views; pristine release remains in upstream/."""
from pathlib import Path
import sys
HERE=Path(__file__).resolve().parent
SRC=HERE.parent/'upstream/src'
def emit(name, edits):
    s=(SRC/name).read_text()
    for old,new in edits:
        assert s.count(old)==1,(name,old,s.count(old))
        s=s.replace(old,new)
    if name in ('r128_driver.c','r128_output.c'):
        s=s.replace('#include "r128.h"','#include "r128.h"\n#include "bios.h"',1)
    target=HERE/'gen'/name
    if '--check' in sys.argv:
        assert target.read_text()==s, str(target)+' is stale'
    else:
        target.write_text(s)
emit('r128_probe.c', [
    ('            pR128Ent = pPriv->ptr;', '            if (!pPriv->ptr) return FALSE;\n            pR128Ent = pPriv->ptr;'),('if (gR128EntityIndex < 0) {\n        gR128EntityIndex = xf86AllocateEntityPrivateIndex();',
'''{ /* A private entity belongs to each xddx screen configuration. */
        if (gR128EntityIndex < 0) gR128EntityIndex = xf86AllocateEntityPrivateIndex();''')])
emit('r128_driver.c', [
    ('    pScrn->driverPrivate = xnfcalloc(sizeof(R128InfoRec), 1);\n    return TRUE;',
     '    pScrn->driverPrivate = xnfcalloc(sizeof(R128InfoRec), 1);\n    return pScrn->driverPrivate != NULL;'),
    ('    if (info->pEnt->location.type != BUS_PCI) goto fail;',
     '    if (!info->pEnt || info->pEnt->location.type != BUS_PCI) goto fail;'),
    ('    xf86CrtcConfigInit(pScrn, &R128CRTCResizeFuncs);',
     '    xf86CrtcConfigInit(pScrn, &R128CRTCResizeFuncs);\n    if (!XF86_CRTC_CONFIG_PTR(pScrn)) goto fail;'),
    ('    pScrn->displayWidth = (pScrn->virtualX + 63) & ~63;',
     '    pScrn->displayWidth = ciuki_r128_pitch(pScrn); /* retained platform stride, 8-pixel units */'),
    ('    R128LegacyMS(pScrn);','    if (!R128LegacyMS(pScrn)) goto fail;'),
    ('    return TRUE;\n}\n\n/* This is called by R128PreInit to set up the default visual. */',
     '    return !xddx_fault(xddx_current) && pll->reference_freq > 0 && pll->reference_div > 0 && pll->min_pll_freq > 0 && pll->max_pll_freq >= pll->min_pll_freq && pll->max_pll_freq < 1000000 && pll->xclk > 0;\n}\n\n/* This is called by R128PreInit to set up the default visual. */'),
    ('    } else\n\treturn FALSE;\n#endif\n}\n\n/* This is called by R128PreInit to initialize gamma correction. */',
     '    } else\n\treturn TRUE; /* GPIO DDC2 remains usable without the VBE module. */\n#endif\n}\n\n/* This is called by R128PreInit to initialize gamma correction. */'),
    ('    R128Save(pScrn);','    R128Save(pScrn);\n    if (ciuki_r128_kept()) { info->ModeReg = info->SavedReg; ciuki_r128_keep_controllers(pScrn); }'),
    ('    MemBox.y2 = scanlines;','    MemBox.y2 = scanlines;\n    ciuki_r128_memory(pScrn, &MemBox);'),
    ('Bool R128SaveScreen(ScreenPtr pScreen, int mode)\n{',
     'Bool R128SaveScreen(ScreenPtr pScreen, int mode)\n{\n    if (ciuki_r128_loading()) return TRUE;'),
])
# Xorg 1.7.7 allocates cursor storage in the offscreen manager; select the
# leased tail, rather than giving that manager the private Mesa heap.
emit('r128_cursor.c', [('fbarea = xf86AllocateOffscreenArea(pScreen, width, height,',
                       'fbarea = ciuki_r128_cursor_area(pScreen, width, height,')])
emit('r128_output.c', [('        otypes[0] = OUTPUT_VGA;\n    }', '        otypes[0] = OUTPUT_VGA;\n        return; /* Upstream non-x86 fallback must not read a NULL VBIOS. */\n    }')])
