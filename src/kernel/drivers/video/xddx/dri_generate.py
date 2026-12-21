"""Whole X.Org 1.7.7 DRI1 functions, native ownership/failure adaptations.

Pristine input and license stay in the shared server inventory. No device
register algorithm is implemented by this view.
"""
from pathlib import Path
import hashlib
import re

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
SOURCE = ROOT / 'third_party/xorg-server-headers/src/dri.c'
SHA = '056cd4b3afa28638c7887588f58476ec1630b4d567c6559ffab7da514e3b66c7'


def view():
    raw = SOURCE.read_bytes()
    if hashlib.sha256(raw).hexdigest() != SHA:
        raise ValueError('DRI1 source changed')
    text = raw.decode()
    # The Linux SIGIO/file-discovery and configuration entry points are not
    # native platform services. Screen/context/drawable/tree functions remain
    # whole; their event boundary refuses an absent platform provider.
    start = text.index('#define PCI_BUS_NO_DOMAIN')
    end = text.index('static void drmSIGIOHandler')
    text = text[start:end]
    text = text.replace('drmServerInfo DRIDRMServerInfo;', '')
    a = text.index('#define DRM_MSG_VERBOSITY')
    b = text.index('Bool\nDRIExtensionInit', a)
    text = text[:a] + text[b:]
    def patch(old, new, count=1):
        nonlocal text
        if text.count(old) != count:
            raise ValueError('DRI1 adaptation anchor changed: ' + old[:80])
        text = text.replace(old, new)
    patch('    if (noXFree86DRIExtension) {',
          '    if (!dri_native_authorized(pScreen) || pDRIInfo->driverSwapMethod != DRI_KERNEL_SWAP) return FALSE;\n'
          '    if (DRI_SCREEN_PRIV(pScreen)) return FALSE;\n'
          '    if (noXFree86DRIExtension) {')
    patch('#ifdef PANORAMIX', '/* Both native compile profiles share the real Xinerama enable flag. */')
    patch('#endif\n\n    if (!DRIOpenDRMMaster', '\n    if (!DRIOpenDRMMaster')
    patch('    memset(tmp.pLSAREA, 0, sAreaSize);',
          '    /* The existing master owns and initialized this live SAREA. */\n'
          '    tmp.sAreaSize = sAreaSize;')
    patch('    DRIScreenPrivPtr  pDRIPriv = DRI_SCREEN_PRIV(pScreen);\n    DRIInfoPtr        pDRIInfo = pDRIPriv->pDriverInfo;',
          '    DRIScreenPrivPtr  pDRIPriv = DRI_SCREEN_PRIV(pScreen);\n'
          '    if (!pDRIPriv || !dri_native_authorized(pScreen)) { dri_native_fault("dri1_screen_absent"); return FALSE; }\n'
          '    DRIInfoPtr        pDRIInfo = pDRIPriv->pDriverInfo;')
    patch('    if (!*pDRIPriv->pLockRefCount) {\n        DRM_LOCK(pDRIPriv->drmFD, pDRIPriv->pLSAREA, pDRIPriv->myContext, flags);',
          '    if (!dri_native_authorized(pScreen)) { dri_native_fault("dri1_lock_authority"); return; }\n'
          '    if (!*pDRIPriv->pLockRefCount) {\n'
          '        if (drmGetLock(pDRIPriv->drmFD, pDRIPriv->myContext, flags)) { dri_native_fault("dri1_lock_failed"); return; }')
    patch('    if (! *pDRIPriv->pLockRefCount)\n        DRM_UNLOCK(pDRIPriv->drmFD, pDRIPriv->pLSAREA, pDRIPriv->myContext);',
          '    if (! *pDRIPriv->pLockRefCount && drmUnlock(pDRIPriv->drmFD, pDRIPriv->myContext)) {\n'
          '        ++*pDRIPriv->pLockRefCount; dri_native_fault("dri1_unlock_failed");\n'
          '    }')
    patch('    if (*pDRIPriv->pLockRefCount > 0) {',
          '    if (!dri_native_authorized(pScreen)) { dri_native_fault("dri1_unlock_authority"); return; }\n'
          '    if (*pDRIPriv->pLockRefCount > 0) {')
    patch('pScreen->SetCursorPosition(inputInfo.pointer, pScreen, px, py, TRUE);',
          '    if (pScreen->SetCursorPosition) pScreen->SetCursorPosition(pScreen, px, py, TRUE);')
    patch('    if (pDRIPriv) {\n\n        pDRIInfo = pDRIPriv->pDriverInfo;',
          '    if (pDRIPriv) {\n'
          '        if (!dri_native_authorized(pScreen) || xddx_screen(xf86Screens[pScreen->myNum])->dri1_quarantined) { dri_native_fault("dri1_close_authority"); return; }\n'
          '        pDRIInfo = pDRIPriv->pDriverInfo;')
    patch('\tpDRIEntPriv->drmFD = 0;', '\tpDRIEntPriv->drmFD = -1;')
    patch('    if (pDRIPriv->DestroyWindow) {', '    {')
    patch('\tdrmUnlock(pDRIPriv->drmFD, pDRIPriv->myContext);',
          '        if (*pDRIPriv->pLockRefCount > 0 && drmUnlock(pDRIPriv->drmFD, pDRIPriv->myContext)) { dri_native_fault("dri1_close_unlock"); return; }\n'
          '        *pDRIPriv->pLockRefCount = 0;')
    patch('\t\t      "failed to destroy server context\\n");\n\t}',
          '\t\t      "failed to destroy server context\\n");\n            dri_native_fault("dri1_close_context"); return;\n\t}')
    patch('\t\t  pDRIPriv->pSAREA);\n\t    }\n\t} else {',
          '\t\t  pDRIPriv->pSAREA);\n                dri_native_fault("dri1_close_unmap"); return;\n\t    }\n\t} else {')
    patch('\t    drmClose(pDRIPriv->drmFD);\n\t    if (pDRIEntPriv->drmFD',
          '            if (drmClose(pDRIPriv->drmFD)) { dri_native_fault("dri1_close_file"); return; }\n\t    if (pDRIEntPriv->drmFD')
    patch('\txfree(pDRIPriv);\n\tdixSetPrivate(&pScreen->devPrivates, DRIScreenPrivKey, NULL);',
          '\txfree(pDRIPriv);\n\tdixSetPrivate(&pScreen->devPrivates, DRIScreenPrivKey, NULL);\n'
          '        xddx_current->screens[pScreen->myNum].dri1_live=false;')
    # Native allocation and teardown are fallible. Retain everything after a
    # failed release. Init rollback is handled by the scoped native entry.
    patch('    DRILock(pScreen, 0);\n    pDRIPriv->grabbedDRILock = TRUE;',
          '    DRILock(pScreen, 0);\n    if (xddx_current->fault) return FALSE;\n    pDRIPriv->grabbedDRILock = TRUE;')
    patch('    if (!pDRIEntPriv)\n\tpDRIEntPriv = xnfcalloc(sizeof(*pDRIEntPriv), 1);',
          '    if (!pDRIEntPriv)\n\tpDRIEntPriv = xcalloc(sizeof(*pDRIEntPriv), 1);')
    patch('    if (!pDRIPriv) {\n\tdixSetPrivate(&pScreen->devPrivates, DRIScreenPrivKey, NULL);\n        return FALSE;',
          '    if (!pDRIPriv) {\n        DRIOpenDRMCleanup(pDRIEntPriv);\n        return FALSE;')
    patch('    dixSetPrivate(&pScreen->devPrivates, DRIScreenPrivKey, pDRIPriv);',
          '    dixSetPrivate(&pScreen->devPrivates, DRIScreenPrivKey, pDRIPriv);\n'
          '    if (DRI_SCREEN_PRIV(pScreen) != pDRIPriv) { xfree(pDRIPriv); DRIOpenDRMCleanup(pDRIEntPriv); return FALSE; }')
    patch('    contextPrivSize = sizeof(DRIContextPrivRec) +',
          '    if (pDRIPriv->pDriverInfo->contextSize < 0 ||\n'
          '        pDRIPriv->pDriverInfo->contextSize > (long)(INT_MAX - sizeof(DRIContextPrivRec))) return NULL;\n'
          '    contextPrivSize = sizeof(DRIContextPrivRec) +')
    patch('    if (drmCreateContext(pDRIPriv->drmFD, pHWContext)) {',
          '    if (!dri_native_authorized(pScreen)) return NULL;\n'
          '    if (drmCreateContext(pDRIPriv->drmFD, pHWContext)) {')
    patch('    return DRICreateContextPrivFromHandle(pScreen, *pHWContext, flags);',
          '    DRIContextPrivPtr record = DRICreateContextPrivFromHandle(pScreen, *pHWContext, flags);\n'
          '    if (!record) drmDestroyContext(pDRIPriv->drmFD, *pHWContext);\n    return record;')
    patch('    drmAddContextTag(pDRIPriv->drmFD, hHWContext, pDRIContextPriv);',
          '    if (drmAddContextTag(pDRIPriv->drmFD, hHWContext, pDRIContextPriv)) { xfree(pDRIContextPriv); return NULL; }')
    # 1.7.7 ignores AddResource's result although its allocation failure
    # already ran the delete function (a dead context returned as live).
    # Reserve the name first, so a refusal runs DRIContextPrivDelete exactly
    # once (driver DestroyContext, then drmDestroyContext) and fails.
    patch('    AddResource(context, DRIContextPrivResType, (pointer)pDRIContextPriv);',
          '    pointer ticket = xddx_resource_reserve(context, DRIContextPrivResType);\n'
          '    if (!ticket || !xddx_resource_commit(ticket, (pointer)pDRIContextPriv)) {\n'
          '        if (ticket) xddx_resource_cancel(ticket);\n'
          '        DRIContextPrivDelete((pointer)pDRIContextPriv, context);\n'
          '        return FALSE;\n'
          '    }')
    # The drawable lock keeps upstream's clock budget, shortened from 10 s to
    # the server's engine bound (XDDX_ENGINE_BUDGET_US), and faults instead
    # of stealing the lock. The attempt count only detects a frozen clock: it
    # restarts whenever the millisecond clock advances (fx-chromefin part 9,
    # as the XvMC waits), so it never ends a running budget early.
    patch('    long prev  = 0;', '    long prev  = 0;\n    long last = 0;\n    unsigned attempts = 0;')
    patch('\tif (msecs - prev < 250) count *= 2; /* Not more than 0.5S */',
          '        if (msecs != last) { last = msecs; attempts = 0; }\n'
          '        if (++attempts >= 256 || msecs >= (long)(XDDX_ENGINE_BUDGET_US / 1000u)) { dri_native_fault("dri1_drawable_lock_timeout"); return; }\n'
          '        if (msecs - prev < 250 && count < (1 << 20)) count *= 2;')
    patch('    DRM_SPINLOCK_TAKE(lock, val);', '    dri_native_fault("dri1_drawable_lock_timeout");')
    patch('    DRISpinLockTimeout(&pDRIPriv->pSAREA->drawable_lock, 1, 10000); /*10 secs*/',
          '    DRISpinLockTimeout(&pDRIPriv->pSAREA->drawable_lock, 1, 10000);\n    if (xddx_current->fault) return;')
    patch('            DRILockTree(pScreen);',
          '            DRILockTree(pScreen);\n            if (xddx_current->fault) return;')
    patch('    if (DRIInfo->busIdString)', '    if (!DRIInfo) return;\n    if (DRIInfo->busIdString)')
    # Native optional close/lock calls may have no screen/private. Validate
    # before the upstream accessor or xf86Screens indexing, retaining its
    # no-private no-op and the existing active-private authority checks.
    bounds = '!pScreen || pScreen->myNum < 0 || pScreen->myNum >= (int)XDDX_MAX_SCREENS'
    patch('DRICloseScreen(ScreenPtr pScreen)\n{\n    DRIScreenPrivPtr pDRIPriv = DRI_SCREEN_PRIV(pScreen);',
          'DRICloseScreen(ScreenPtr pScreen)\n{\n    if (' + bounds + ') return;\n'
          '    DRIScreenPrivPtr pDRIPriv = DRI_SCREEN_PRIV(pScreen);\n'
          '    if (!pDRIPriv) return;\n'
          '    if (!dri_native_authorized(pScreen) || !xf86Screens[pScreen->myNum] ||\n'
          '        !xddx_screen(xf86Screens[pScreen->myNum])) { dri_native_fault("dri1_close_authority"); return; }')
    patch('DRIFinishScreenInit(ScreenPtr pScreen)\n{',
          'DRIFinishScreenInit(ScreenPtr pScreen)\n{\n'
          '    if (' + bounds + ') { dri_native_fault("dri1_screen_absent"); return FALSE; }')
    patch('                 void** pDevPrivate)\n{\n    DRIScreenPrivPtr pDRIPriv = DRI_SCREEN_PRIV(pScreen);',
          '                 void** pDevPrivate)\n{\n'
          '    if (' + bounds + ') { dri_native_fault("dri1_screen_absent"); return FALSE; }\n'
          '    DRIScreenPrivPtr pDRIPriv = DRI_SCREEN_PRIV(pScreen);\n'
          '    if (!pDRIPriv || !dri_native_authorized(pScreen) || !pDRIPriv->pDriverInfo ||\n'
          '        !hFrameBuffer || !fbOrigin || !fbSize || !fbStride || !devPrivateSize || !pDevPrivate) {\n'
          '        dri_native_fault("dri1_screen_absent"); return FALSE;\n    }')
    for name, result in [('DRIGetSAREAPrivate','NULL'), ('DRIGetContext','0')]:
        patch(name + '(ScreenPtr pScreen)\n{',
              name + '(ScreenPtr pScreen)\n{\n    if (!pScreen || !dri_native_authorized(pScreen)) return ' + result + ';')
    for name,args in [('DRILock','ScreenPtr pScreen, int flags'),('DRIUnlock','ScreenPtr pScreen')]:
        patch(name + '(' + args + ')\n{',
              name + '(' + args + ')\n{\n    if (' + bounds + ') return;')
    # XIDs/DRM handles are 32-bit on both native profiles, but the host
    # pointer is 64-bit. Preserve the original value through uintptr_t.
    patch('(drm_handle_t)pDRIPriv->pDriverInfo->frameBufferPhysicalAddress',
          '(drm_handle_t)(uintptr_t)pDRIPriv->pDriverInfo->frameBufferPhysicalAddress')
    patch('(pointer)pDrawable->id', '(pointer)(uintptr_t)pDrawable->id', 2)
    patch('(XID)pResource', '(XID)(uintptr_t)pResource')
    patch('} while (msecs < timeout);',
          '} while (msecs >= 0 && (unsigned long)msecs < timeout);')
    patch('*pDRIPriv->pLockingContext != pDRIPriv->myContext',
          '(drm_context_t)*pDRIPriv->pLockingContext != pDRIPriv->myContext')
    patch('pDRIPriv->myContext != *pDRIPriv->pLockingContext',
          'pDRIPriv->myContext != (drm_context_t)*pDRIPriv->pLockingContext')
    # Generate all functions, not a local screen state-machine substitute.
    return (raw.decode()[:raw.decode().index('*/')+2] + '\n'
            '/* Generated by dri_generate.py; X.Org 1.7.7, DRI-N1. */\n'
            '#line 75 "xorg-server-1.7.7/hw/xfree86/dri/dri.c"\n' + text)


def write(check=False):
    path = HERE / 'gen/dri_native.c.inc'
    data = view()
    if check:
        if not path.exists() or path.read_text() != data:
            raise ValueError('stale DRI1 native view')
    else:
        path.write_text(data)

if __name__ == '__main__':
    import sys
    write('--check' in sys.argv)
