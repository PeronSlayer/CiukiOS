"""Whole matching 2003 DRI server on the shared native X server vocabulary.

Build copies only; retain every original definition and original notices.
No socket/X protocol dispatcher, second X server or templated DRM core.
"""
from pathlib import Path
import hashlib
import json
import re
import tarfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
VENDOR = ROOT / 'third_party/historical-dri1-ddx/trident'
DIRECTORY = 'xc/programs/Xserver/GL/dri/'


def creation_retention(source):
    """Native-only lifetime adaptations; original bytes stay in the vendor.

    Reserve DIX storage before GPU creation; allocate context privates first.
    Constructor rollbacks can fail after generation loss, so their private
    records stay on an intrusive screen list until a proved close drains it.
    No allocation is needed to retain or retry an unsuccessful rollback.
    """
    def replace(old, new):
        nonlocal source
        if source.count(old) != 1:
            raise ValueError(('historical creation view drift', old, source.count(old)))
        source = source.replace(old, new)

    start = source.index('DRIContextPrivPtr\nDRICreateContextPriv(')
    middle = source.index('DRIContextPrivPtr\nDRICreateContextPrivFromHandle(', start)
    end = source.index('Bool\nDRIDestroyContextPriv(', middle)
    init = source[middle:end]
    body = init[init.index('{'):]
    body = body[body.index('    pDRIContextPriv->pContextStore'):]
    tag_start = body.index('    if (drmAddContextTag(')
    tag_end = body.index('    pDRIContextPriv->hwContext', tag_start)
    body = body[:tag_start] + body[tag_end:]
    flags = body.index('    if (flags & DRI_CONTEXT_2DONLY)')
    body = body[:flags] + '''    if (drmAddContextTag(pDRIPriv->drmFD, hHWContext, pDRIContextPriv)) {
        DRIDestroyContextPriv(pDRIContextPriv);
        return NULL;
    }

''' + body[flags:]
    source = source[:start] + '''static DRIContextPrivPtr
gpuhist_InitContextPriv(ScreenPtr pScreen, drmContext hHWContext,
    DRIContextFlags flags, DRIContextPrivPtr pDRIContextPriv);

DRIContextPrivPtr
DRICreateContextPriv(ScreenPtr pScreen, drmContextPtr pHWContext, DRIContextFlags flags)
{
    DRIScreenPrivPtr pDRIPriv = DRI_SCREEN_PRIV(pScreen);
    DRIContextPrivPtr priv = xcalloc(1, sizeof(*priv) + pDRIPriv->pDriverInfo->contextSize);
    if (!priv) return NULL;
    if (drmCreateContext(pDRIPriv->drmFD, pHWContext)) { xfree(priv); return NULL; }
    return gpuhist_InitContextPriv(pScreen, *pHWContext, flags, priv);
}

DRIContextPrivPtr
DRICreateContextPrivFromHandle(ScreenPtr pScreen, drmContext hHWContext, DRIContextFlags flags)
{
    DRIScreenPrivPtr pDRIPriv = DRI_SCREEN_PRIV(pScreen);
    DRIContextPrivPtr priv = xcalloc(1, sizeof(*priv) + pDRIPriv->pDriverInfo->contextSize);
    return priv ? gpuhist_InitContextPriv(pScreen, hHWContext, flags, priv) : NULL;
}

static DRIContextPrivPtr
gpuhist_InitContextPriv(ScreenPtr pScreen, drmContext hHWContext,
    DRIContextFlags flags, DRIContextPrivPtr pDRIContextPriv)
{
    DRIScreenPrivPtr pDRIPriv = DRI_SCREEN_PRIV(pScreen);
''' + body + source[end:]
    replace('''	if (drmDestroyContext(pDRIPriv->drmFD, pDRIContextPriv->hwContext))
	    return FALSE;''', '''        if (drmDestroyContext(pDRIPriv->drmFD, pDRIContextPriv->hwContext)) {
            DRIContextPrivPtr c;
            for (c = pDRIPriv->nativeOrphans; c; c = c->nativeNext)
                if (c == pDRIContextPriv) return FALSE;
            pDRIContextPriv->nativeNext = pDRIPriv->nativeOrphans;
            pDRIPriv->nativeOrphans = pDRIContextPriv;
            return FALSE;
        }''')
    replace('''    drmDelContextTag(pDRIPriv->drmFD, pDRIContextPriv->hwContext);
    xfree(pDRIContextPriv);''', '''    DRIContextPrivPtr *link = &pDRIPriv->nativeOrphans;
    while (*link && *link != pDRIContextPriv) link = &(*link)->nativeNext;
    if (*link) *link = pDRIContextPriv->nativeNext;
    drmDelContextTag(pDRIPriv->drmFD, pDRIContextPriv->hwContext);
    /* Close may have safely destroyed this server context before the fd
     * refuses a remaining DIX client. Its next retry must see no owner. */
    if (pDRIPriv->myContextPriv == pDRIContextPriv) pDRIPriv->myContextPriv = NULL;
    if (pDRIPriv->dummyCtxPriv == pDRIContextPriv) pDRIPriv->dummyCtxPriv = NULL;
    xfree(pDRIContextPriv);''')
    replace('''        if (!gpuhist_dri_backend_preclose(pDRIPriv->drmFD)) return;''',
            '''        if (!gpuhist_dri_backend_preclose(pDRIPriv->drmFD)) return;
        while (pDRIPriv->nativeOrphans) {
            DRIContextPrivPtr c = pDRIPriv->nativeOrphans;
            Bool mine = pDRIPriv->myContextPriv == c, dummy = pDRIPriv->dummyCtxPriv == c;
            if (!DRIDestroyContextPriv(c)) return;
            if (mine) pDRIPriv->myContextPriv = NULL;
            if (dummy) pDRIPriv->dummyCtxPriv = NULL;
        }''')

    start = source.index('Bool\nDRICreateContext(ScreenPtr')
    end = source.index('Bool\nDRIDestroyContext(', start)
    body = source[start:end]
    body = body.replace('Bool\nDRICreateContext(', 'static Bool\ngpuhist_CreateContextReserved(', 1)
    body = body.replace('XID context, drmContextPtr pHWContext)',
                        'XID context, drmContextPtr pHWContext, pointer *reservation)', 1)
    registration = '    if (!AddResource(context, DRIContextPrivResType, (pointer)pDRIContextPriv)) return FALSE;'
    if body.count(registration) != 1:
        raise ValueError('historical context registration drift')
    body = body.replace(registration, '')
    body = body.replace('    contextStore = DRIGetContextStore(pDRIContextPriv);', '''    if (!xddx_resource_commit(*reservation, pDRIContextPriv)) {
        /* A reserved record cannot disappear during serialized creation. */
        gpuhist_dri_lock_fault();
        return FALSE;
    }
    *reservation = NULL; /* the ticket is consumed; callbacks may recycle storage */
    contextStore = DRIGetContextStore(pDRIContextPriv);''', 1)
    body = body.replace('DRIDestroyContextPriv(pDRIContextPriv);',
                        'FreeResourceByType(context, DRIContextPrivResType, FALSE);')
    body = body.replace('    /* track this in case the client dies before cleanup */',
                        '    pDRIContextPriv->nativeDriverContext = TRUE;')
    body += '''Bool
DRICreateContext(ScreenPtr pScreen, VisualPtr visual, XID context, drmContextPtr pHWContext)
{
    if (!pScreen || !visual || !pHWContext) return FALSE;
    *pHWContext = 0;
    pointer reservation = xddx_resource_reserve(context, DRIContextPrivResType);
    if (!reservation) return FALSE;
    Bool result = gpuhist_CreateContextReserved(pScreen, visual, context, pHWContext, &reservation);
    if (reservation) xddx_resource_cancel(reservation);
    if (!result) *pHWContext = 0;
    return result;
}

'''
    source = source[:start] + body + source[end:]
    start = source.index('Bool\nDRIContextPrivDelete(')
    end = source.index('/* This walks the drawable', start)
    body = source[start:end].replace('if (pDRIPriv->pDriverInfo->DestroyContext)',
        'if (pDRIContextPriv->nativeDriverContext && pDRIPriv->pDriverInfo->DestroyContext)')
    source = source[:start] + body + source[end:]

    start = source.index('Bool\nDRICreateDrawable(ScreenPtr')
    end = source.index('Bool\nDRIDestroyDrawable(', start)
    body = source[start:end].replace('Bool\nDRICreateDrawable(', 'static Bool\ngpuhist_CreateDrawableReserved(', 1)
    body = body.replace('DrawablePtr pDrawable, drmDrawablePtr hHWDrawable)',
                        'DrawablePtr pDrawable, drmDrawablePtr hHWDrawable, pointer *reservation)', 1)
    registration = '    if (!AddResource(id, DRIDrawablePrivResType, (pointer)pWin)) return FALSE;'
    if body.count(registration) != 1:
        raise ValueError('historical drawable registration drift')
    body = body.replace(registration, '')
    body = body.replace('\t    switch (++pDRIPriv->nrWindows)', '''            if (!xddx_resource_commit(*reservation, pWin)) {
                gpuhist_dri_lock_fault(); return FALSE;
            }
            *reservation = NULL;

	    switch (++pDRIPriv->nrWindows)''', 1)
    body += '''Bool
DRICreateDrawable(ScreenPtr pScreen, Drawable id, DrawablePtr pDrawable, drmDrawablePtr hHWDrawable)
{
    if (!pScreen || !pDrawable || pDrawable->pScreen != pScreen ||
        pDrawable->type != DRAWABLE_WINDOW || !hHWDrawable) return FALSE;
    *hHWDrawable = 0;
    pointer reservation = NULL;
    if (!DRI_DRAWABLE_PRIV_FROM_WINDOW((WindowPtr)pDrawable)) {
        reservation = xddx_resource_reserve(id, DRIDrawablePrivResType);
        if (!reservation) return FALSE;
    }
    Bool result = gpuhist_CreateDrawableReserved(pScreen, id, pDrawable, hHWDrawable, &reservation);
    if (reservation) xddx_resource_cancel(reservation);
    if (!result) *hHWDrawable = 0;
    return result;
}

'''
    source = source[:start] + body + source[end:]
    replace('''    AddResource(pDrawable->id, DRIFullScreenResType, (pointer)pWin);''',
            '''    pointer reservation = xddx_resource_reserve(pDrawable->id, DRIFullScreenResType);
    if (!reservation) return FALSE;
    if (!xddx_resource_commit(reservation, pWin)) {
        xddx_resource_cancel(reservation);
        return FALSE;
    }''')
    return source


def generate(out, native_backend=False):
    view = out / 'historical-dri-server'
    view.mkdir(exist_ok=True)
    archive = ROOT / 'third_party/mesa-6.5.3-historical/MesaLib-6.5.3.tar.gz'
    if hashlib.sha256(archive.read_bytes()).hexdigest() != '4818e4bad10155dcf0507c5290aec38e21aa029a260fd272754baddf23a06caf':
        raise ValueError('historical DRI protocol archive drift')
    with tarfile.open(archive) as mesa:
        for name in ('xf86dristr.h', 'xf86dri.h'):
            source = mesa.extractfile('Mesa-6.5.3/src/glx/x11/' + name).read().decode()
            source = re.sub(r'^#include[^\n]*\n', '', source, flags=re.M)
            (view / name).write_text(source)
    manifest = json.loads((VENDOR / 'UPSTREAM.json').read_text())
    for name in ('dri.c', 'dri.h', 'dristruct.h', 'sarea.h', 'xf86dri.c', 'drimodule.c'):
        entry, = (e for e in manifest['files'] if e['path'] == DIRECTORY + name)
        data = (VENDOR / 'upstream' / DIRECTORY / name).read_bytes()
        if hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest() != entry['git_blob']:
            raise ValueError(('historical DRI original drift', name))
        source = data.decode()
        def replace(old, new, count=1):
            nonlocal source
            if source.count(old) != count:
                raise ValueError(('historical DRI view drift', name, old, source.count(old), count))
            source = source.replace(old, new)

        if name == 'dri.h':
            # Identical on i386; preserve callback context-store pointers on
            # the 64-bit host oracle instead of truncating them to int.
            replace('typedef int DRIContextType;', 'typedef intptr_t DRIContextType;')
        if native_backend and name == 'dristruct.h':
            replace('struct _DRIContextPrivRec\n{', '''struct _DRIContextPrivRec
{
    struct _DRIContextPrivRec *nativeNext;
    Bool nativeDriverContext;''')
            replace('typedef struct _DRIScreenPrivRec\n{', '''typedef struct _DRIScreenPrivRec
{
    DRIContextPrivPtr nativeOrphans;''')
        if name == 'dri.c':
            source += '''
Bool gpuhist_dri_screens_ready(void)
{
    if (DRIGeneration != serverGeneration || DRIScreenPrivIndex < 0) return FALSE;
    for (int i = 0; i < screenInfo.numScreens; ++i) {
        ScreenPtr screen = screenInfo.screens[i];
        DRIScreenPrivPtr p = screen ? DRI_SCREEN_PRIV(screen) : NULL;
        if (p && p->directRenderingSupport) return TRUE;
    }
    return FALSE;
}
'''
            replace('static int lockRefCount=0;',
                    'static int lockRefCount=0;\nstatic Bool DRIExtensionReady = FALSE;')
            replace('    if (DRIGeneration != serverGeneration) {',
                    '''    if (!pScreen || !pDRIInfo || !pDRMFD ||
        pScreen->myNum < 0 || pScreen->myNum >= MAXSCREENS ||
        !pDRIInfo->drmDriverName || !pDRIInfo->busIdString ||
        pDRIInfo->SAREASize < sizeof(XF86DRISAREARec) ||
        pDRIInfo->SAREASize > 8192 || pDRIInfo->frameBufferSize <= 0 ||
        pDRIInfo->contextSize < 0 || pDRIInfo->contextSize > 65536 ||
        pDRIInfo->maxDrawableTableEntry <= 0 ||
        pDRIInfo->maxDrawableTableEntry > SAREA_MAX_DRAWABLES)
        return FALSE;
    if (DRIGeneration != serverGeneration) {
        DRIWindowPrivIndex = -1;
        DRIDrawablePrivResType = DRIContextPrivResType = DRIFullScreenResType = 0;
        lockRefCount = 0;
        DRIDrawableValidationStamp = 0;''')
            replace('''        DRIDrawableValidationStamp = 0;''',
                    '''        DRIDrawableValidationStamp = 0;
        DRIExtensionReady = FALSE;''')
            replace('''    if (!pDRIPriv) {
        pScreen->devPrivates[DRIScreenPrivIndex].ptr = NULL;
        return FALSE;
    }''', '''    if (!pDRIPriv) {
        pScreen->devPrivates[DRIScreenPrivIndex].ptr = NULL;
        drmClose(fd);
        return FALSE;
    }''')
            if native_backend:
                # Reserve the discoverable native record before an open
                # can need fallible retirement. A scope may refuse close.
                allocation = '''    pDRIPriv = (DRIScreenPrivPtr) xcalloc(1, sizeof(DRIScreenPrivRec));
    if (!pDRIPriv) {
        pScreen->devPrivates[DRIScreenPrivIndex].ptr = NULL;
        drmClose(fd);
        return FALSE;
    }
'''
                replace(allocation, '')
                replace('''    drmWasAvailable = drmAvailable();''', '''    pDRIPriv = (DRIScreenPrivPtr) xcalloc(1, sizeof(DRIScreenPrivRec));
    if (!pDRIPriv) return FALSE;
    drmWasAvailable = drmAvailable();''')
                replace('''        /* failed to open DRM */''', '''        /* No device ownership was acquired; the reserved private is unused. */
        xfree(pDRIPriv);
        /* failed to open DRM */''')
            # Native failures keep ownership through a refused CloseScreen.
            # The nonnative host personality closes/unmaps synchronously.
            start = source.index('Bool\nDRIScreenInit(')
            end = source.index('Bool\nDRIFinishScreenInit(', start)
            body = source[start:end]
            owned = body.index('    pDRIPriv->drmFD = fd;')
            before, after = body[:owned], body[owned:]
            if after.count('return FALSE;') != 4:
                raise ValueError('historical DRI early cleanup drift')
            if native_backend:
                # The original record stays attached if native close
                # refuses a scope/idle/revoke. All four failures return
                # through the same original destructor, including a
                # failure before publishing the family output fd.
                ownership_clear = '''	pDRIPriv->directRenderingSupport = FALSE;
	pScreen->devPrivates[DRIScreenPrivIndex].ptr = NULL;
'''
                if after.count(ownership_clear) != 4:
                    raise ValueError('historical native early ownership drift')
                after = after.replace(ownership_clear, '')
                after = after.replace('''	drmUnmap(pDRIPriv->pSAREA, pDRIPriv->pDriverInfo->SAREASize);
''', '')
                if after.count('drmClose(pDRIPriv->drmFD);') != 4:
                    raise ValueError('historical native early close drift')
                after = after.replace('''	drmClose(pDRIPriv->drmFD);
''', '')
                body = before + after.replace('return FALSE;', 'DRICloseScreen(pScreen);\n        return FALSE;')
            else:
                body = before + after.replace('return FALSE;', 'xfree(pDRIPriv);\n        return FALSE;')
            body = body.replace('    *pDRMFD = pDRIPriv->drmFD;\n', '')
            body = body.replace('    return TRUE;', '    *pDRMFD = pDRIPriv->drmFD;\n    return TRUE;')
            source = source[:start] + body + source[end:]
            replace('''    if (!(pDRIContextPriv = xcalloc(1, contextPrivSize))) {
	return NULL;
    }''', '''    if (!(pDRIContextPriv = xcalloc(1, contextPrivSize))) {
        if (!(flags & DRI_CONTEXT_RESERVED)) drmDestroyContext(pDRIPriv->drmFD, hHWContext);
	return NULL;
    }''')
            replace('''    if (DRIInfo->busIdString) xfree(DRIInfo->busIdString);''',
                    '''    if (!DRIInfo) return;
    if (DRIInfo->busIdString) xfree(DRIInfo->busIdString);''')
            replace('''    AddResource(context, DRIContextPrivResType, (pointer)pDRIContextPriv);''',
                    '''    if (!AddResource(context, DRIContextPrivResType, (pointer)pDRIContextPriv)) return FALSE;''')
            replace('''    FreeResourceByType(context, DRIContextPrivResType, FALSE);''',
                    '''    DRIContextPrivPtr contextPriv = LookupIDByType(context, DRIContextPrivResType);
    if (!contextPriv || contextPriv->pScreen != pScreen) return FALSE;
    FreeResourceByType(context, DRIContextPrivResType, FALSE);''')
            start = source.index('void\nDRIReset(void)')
            end = source.index('\nBool\nDRIQueryDirectRenderingCapable', start)
            source = source[:start] + '''void
DRIReset(void)
{
    RemoveBlockAndWakeupHandlers(DRIBlockHandler, DRIWakeupHandler, NULL);
    DRIExtensionReady = FALSE;
    /* Screens close after extensions: keep the current screen-private index
     * until their original CloseScreen callbacks have completed. The next
     * DRIScreenInit generation resets the extension indexes above. */
}
''' + source[end:]
            replace('''    AddResource(id, DRIDrawablePrivResType, (pointer)pWin);''',
                    '''    if (!AddResource(id, DRIDrawablePrivResType, (pointer)pWin)) return FALSE;''')
            replace('''\t    pDRIDrawablePriv->refCount++;''',
                    '''            if (pDRIDrawablePriv->refCount >= 4096) return FALSE;
            *hHWDrawable = pDRIDrawablePriv->hwDrawable;
\t    pDRIDrawablePriv->refCount++;''')
            replace('''    if ((DRIWindowPrivIndex = AllocateWindowPrivateIndex()) < 0)''',
                    '''    if (DRIExtensionReady) return TRUE;
    if (DRIWindowPrivIndex < 0 && (DRIWindowPrivIndex = AllocateWindowPrivateIndex()) < 0)''')
            for resource, destructor in (('DRIDrawablePrivResType', 'DRIDrawablePrivDelete'),
                                         ('DRIContextPrivResType', 'DRIContextPrivDelete'),
                                         ('DRIFullScreenResType', '_DRICloseFullScreen')):
                replace(f'    {resource} = CreateNewResourceType({destructor});',
                        f'    if (!{resource}) {resource} = CreateNewResourceType({destructor});')
            replace('''    for (i = 0; i < screenInfo.numScreens; i++)
    {''', '''    if (!DRIDrawablePrivResType || !DRIContextPrivResType || !DRIFullScreenResType) return FALSE;
    for (i = 0; i < screenInfo.numScreens; i++)
    {''')
            replace('''    RegisterBlockAndWakeupHandlers(DRIBlockHandler, DRIWakeupHandler, NULL);''',
                    '''    if (!RegisterBlockAndWakeupHandlers(DRIBlockHandler, DRIWakeupHandler, NULL)) return FALSE;
    DRIExtensionReady = TRUE;''')
            # Never index -1 before GetDrawableInfo assigned a table slot.
            replace('''    if ((pDRIDrawablePriv = DRI_DRAWABLE_PRIV_FROM_WINDOW(pWin))) {

#ifndef DRI_BROKEN''', '''    if ((pDRIDrawablePriv = DRI_DRAWABLE_PRIV_FROM_WINDOW(pWin)) &&
        pDRIDrawablePriv->drawableIndex >= 0) {

#ifndef DRI_BROKEN''')
            # A NULL literal through REGION_INIT expands an unreachable null
            # dereference on Clang. The original NULL-region semantics stay.
            replace('REGION_INIT(pScreen, &reg, NullBox, 0);',
                    'BoxPtr empty_box = NULL;\n       REGION_INIT(pScreen, &reg, empty_box, 0);')
            # Original DRM_LOCK hides a libdrm failure and the drawable spin
            # helper forcibly steals a client's lock. Neither is admissible.
            start = source.index('static void\nDRISpinLockTimeout(')
            end = source.index('\nstatic void\nDRILockTree(', start)
            source = source[:start] + '''static Bool
DRISpinLockTimeout(drmLock *lock, int val, unsigned long timeout)
{
    return gpuhist_dri_try_lock(&lock->lock, (unsigned)val, timeout);
}
''' + source[end:]
            replace('static void\nDRILockTree(', 'static Bool\nDRILockTree(')
            start = source.index('static Bool\nDRILockTree(')
            end = source.index('/* It appears that somebody', start)
            body = source[start:end]
            body = body.replace('if(!pDRIPriv) return;', 'if(!pDRIPriv || xddx_current->fault) return FALSE;')
            body = body.replace('    DRIUnlock(pScreen);', '    DRIUnlock(pScreen);\n    if (xddx_current->fault) return FALSE;')
            body = body.replace('    DRISpinLockTimeout(&pDRIPriv->pSAREA->drawable_lock, 1, 10000); /*10 secs*/',
                '''    if (!DRISpinLockTimeout(&pDRIPriv->pSAREA->drawable_lock, 1, 500)) {
        gpuhist_dri_lock_fault(); return FALSE;
    }''')
            body = body.replace('    DRILock(pScreen, DRM_LOCK_QUIESCENT|DRM_LOCK_FLUSH_ALL);',
                '''    DRILock(pScreen, DRM_LOCK_QUIESCENT|DRM_LOCK_FLUSH_ALL);
    if (xddx_current->fault) {
        gpuhist_dri_unlock(&pDRIPriv->pSAREA->drawable_lock.lock, 1);
        return FALSE;
    }''')
            body = body.rstrip()
            if not body.endswith('}'):
                raise ValueError('historical lock-tree body drift')
            body = body[:-1] + '    return TRUE;\n}\n\n'
            source = source[:start] + body + source[end:]
            replace('\n        DRILockTree(pScreen);', '\n        if (!DRILockTree(pScreen)) return 0;')
            replace('\n            DRILockTree(pScreen);', '\n            if (!DRILockTree(pScreen)) return;')
            replace('''\tDRM_SPINUNLOCK(&pDRIPriv->pSAREA->drawable_lock, 1);''',
                    '''        if (!gpuhist_dri_unlock(&pDRIPriv->pSAREA->drawable_lock.lock, 1)) gpuhist_dri_lock_fault();''')
            start = source.index('void\nDRILock(ScreenPtr pScreen, int flags)')
            end = source.index('\nvoid *\nDRIGetSAREAPrivate', start)
            source = source[:start] + '''void
DRILock(ScreenPtr pScreen, int flags)
{
    DRIScreenPrivPtr pDRIPriv = DRI_SCREEN_PRIV(pScreen);
    if (!pDRIPriv || xddx_current->fault) return;
    if (lockRefCount >= 4096 || ((!lockRefCount || flags) &&
        drmGetLock(pDRIPriv->drmFD, pDRIPriv->myContext, flags))) {
        gpuhist_dri_lock_fault(); return;
    }
    lockRefCount++;
}

void
DRIUnlock(ScreenPtr pScreen)
{
    DRIScreenPrivPtr pDRIPriv = DRI_SCREEN_PRIV(pScreen);
    if (!pDRIPriv) return;
    if (lockRefCount <= 0) { gpuhist_dri_lock_fault(); return; }
    if (lockRefCount == 1 && drmUnlock(pDRIPriv->drmFD, pDRIPriv->myContext)) {
        gpuhist_dri_lock_fault(); return;
    }
    lockRefCount--;
}
''' + source[end:]
            replace('''    DRILock(pScreen, 0);
    pDRIPriv->grabbedDRILock = TRUE;''', '''    DRILock(pScreen, 0);
    if (xddx_current->fault) return FALSE;
    pDRIPriv->grabbedDRILock = TRUE;''')
            replace('printf("maxDrawableTableEntry = %d\\n", pDRIPriv->pDriverInfo->maxDrawableTableEntry);',
                    '/* No unconditional server debug output. */')
            replace('''    int visNum;

    visual = pScreen->visuals;''', '''    int visNum;

    if (pGLXScreen->generation != serverGeneration || pGLXScreen->numVisuals <= 0 ||
        !pGLXVis || !pVisualConfigPriv) return FALSE;
    visual = pScreen->visuals;''')
            replace('''    int visNum;

    if (pDRIPriv->createDummyCtx''', '''    int visNum;

    if (pGLXScreen->generation != serverGeneration || pGLXScreen->numVisuals <= 0 ||
        !pGLXVis || !pVisualConfigPriv ||
        LookupIDByType(context, DRIContextPrivResType)) return FALSE;
    if (pDRIPriv->createDummyCtx''')
        if name == 'xf86dri.c':
            # Never expose uninitialized reply padding or a foreign client's
            # resource. The protocol isn't a resource-authority boundary.
            source, count = re.subn(r'(xXF86DRI\w+Reply\s+rep)\s*;', r'\1 = {0};', source)
            if count != 11:
                raise ValueError(('historical protocol reply drift', count))
            replace('''    pScreen = screenInfo.screens[stuff->screen];
    visual = pScreen->visuals;''', '''    if (!LegalNewID(stuff->context, client)) return BadIDChoice;
    pScreen = screenInfo.screens[stuff->screen];
    visual = pScreen->visuals;''')
            replace('''    if (!DRIDestroyContext( screenInfo.screens[stuff->screen],''',
                    '''    if (CLIENT_ID(stuff->context) != (unsigned)client->index) return BadAccess;
    if (!DRIDestroyContext( screenInfo.screens[stuff->screen],''')
            replace('''    if (!LocalClient(client))
\treturn DRIErrorBase + XF86DRIClientNotLocal;

    switch (stuff->data)''', '''    if (!LocalClient(client))
\treturn DRIErrorBase + XF86DRIClientNotLocal;

    /* Every non-query request starts with the screen at wire offset 4.
     * Never enter an original callback with no initialized DRI screen. */
    if (stuff->data > X_XF86DRICloseFullScreen) return BadRequest;
    if (client->req_len < 2) return BadLength;
    CARD32 screen = ((CARD32 *)client->requestBuffer)[1];
    Bool capable = FALSE;
    if (screen >= (unsigned)screenInfo.numScreens || !screenInfo.screens[screen] ||
        !DRIQueryDirectRenderingCapable(screenInfo.screens[screen], &capable) || !capable)
        return BadValue;

    switch (stuff->data)''')
            for call in ('DRICreateDrawable', 'DRIDestroyDrawable', 'DRIGetDrawableInfo',
                         'DRIOpenFullScreen', 'DRICloseFullScreen'):
                # All five calls consume the drawable from the native lookup.
                pattern = r'^(    )(if \(!' + call + r'\(|rep.isFullScreen = ' + call + r'\(|' + call + r'\()'
                source, count = re.subn(pattern,
                    r'\1if (pDrawable->pScreen != screenInfo.screens[stuff->screen]) return BadMatch;\n\1\2',
                    source, flags=re.M)
                if count != 1:
                    raise ValueError(('historical drawable screen-check drift', call, count))
            replace('''    WriteToClient(client, sizeof(xXF86DRIQueryVersionReply), (char *)&rep);''',
                    '''    if (client->swapped) {
        swaps(&rep.majorVersion, n); swaps(&rep.minorVersion, n); swapl(&rep.patchVersion, n);
    }
    WriteToClient(client, sizeof(xXF86DRIQueryVersionReply), (char *)&rep);''')
        if name == 'drimodule.c':
            replace('''    static Bool setupDone = FALSE;''', '''    Bool setupDone = gpuhist_dri_loader_loaded();''')
            replace('''\tsetupDone = TRUE;''', '''        /* Publish loaded only after transport imports and extension succeed. */''')
            replace('''\t    LoadExtension(&XF86DRIExt, FALSE);''',
                    '''            if (!gpuhist_dri_loader_imports(drmSymbols) ||
                !gpuhist_dri_load_extension(&XF86DRIExt)) {
                if (errmaj) *errmaj = LDR_NOSUBENT;
                return NULL;
            }
            gpuhist_dri_loader_mark();''')
            replace('''\t    LoaderReqSymLists(drmSymbols, NULL);''',
                    '''            if (!gpuhist_dri_loader_imports(drmSymbols)) {
                if (errmaj) *errmaj = LDR_NOSUBENT;
                return NULL;
            }''')
            replace('''\t    LoaderRefSymbols("noPanoramiXExtension", NULL);''',
                    '''            if (!gpuhist_dri_loader_symbol("noPanoramiXExtension")) return NULL;''')
            source = source.replace('driModuleData', 'gpuhist_driModuleData')
            source = source.replace('XF86DRIExt', 'gpuhist_XF86DRIExt')
        if native_backend and name.endswith('.c'):
            # Native provider imports are namespaced, never interposed on
            # another DDX/libdrm library. All 22 resolve to real services
            # of the ONE shared DRI1 DMA device.
            if name == 'xf86dri.c':
                replace('''        return BadValue;

    switch (stuff->data)''', '''        return BadValue;
    /* All allocations/resources of this authenticated request belong to
     * its validated screen. The outer dispatcher restores this scope. */
    xddx_current->alloc_owner = screen + 1;

    switch (stuff->data)''')
            if name == 'dri.c':
                replace('    if (DRIGeneration != serverGeneration) {',
                    '''    if (!gpuhist_dri_backend_sarea_layout(sizeof(XF86DRISAREARec))) return FALSE;
    if (DRIGeneration != serverGeneration) {''')
                replace('xfree(pDRIPriv->hiddenContextStore);',
                        'xfree(pDRIPriv->hiddenContextStore); pDRIPriv->hiddenContextStore = NULL;', 2)
                replace('xfree(pDRIPriv->partial3DContextStore);',
                        'xfree(pDRIPriv->partial3DContextStore); pDRIPriv->partial3DContextStore = NULL;')
                start = source.index('Bool\nDRIFinishScreenInit(')
                end = source.index('void\nDRICloseScreen(', start)
                finish = source[start:end]
                if finish.count('DRIDestroyContextPriv(pDRIContextPriv);') != 3:
                    raise ValueError('historical native FinishScreenInit cleanup drift')
                finish = finish.replace('DRIDestroyContextPriv(pDRIContextPriv);',
                    'DRIDestroyContextPriv(pDRIContextPriv); pDRIPriv->myContextPriv = NULL;')
                source = source[:start] + finish + source[end:]
                # Native resource deletion must be able to refuse before
                # DIX unlinks the handle or calls the original DDX callback.
                insertion = source.index('Bool\nDRIExtensionInit(void)')
                source = source[:insertion] + '''static Bool
gpuhist_ContextGuard(pointer value, XID id)
{
    DRIContextPrivPtr c = value;
    DRIScreenPrivPtr p = DRI_SCREEN_PRIV(c->pScreen);
    (void)id;
    return p && gpuhist_dri_backend_resource_begin(p->drmFD, c->hwContext, 0);
}
static Bool
gpuhist_DrawableGuard(pointer value, XID id)
{
    DrawablePtr d = value;
    if (!d || d->type != DRAWABLE_WINDOW) return FALSE;
    DRIScreenPrivPtr p = DRI_SCREEN_PRIV(d->pScreen);
    DRIDrawablePrivPtr drawable = DRI_DRAWABLE_PRIV_FROM_WINDOW((WindowPtr)d);
    (void)id;
    return p && gpuhist_dri_backend_resource_begin(p->drmFD, 0,
        drawable ? drawable->hwDrawable : 0);
}
''' + source[insertion:]
                replace('''    if (!DRIDrawablePrivResType || !DRIContextPrivResType || !DRIFullScreenResType) return FALSE;''',
                    '''    if (!DRIDrawablePrivResType || !DRIContextPrivResType || !DRIFullScreenResType) return FALSE;
    if (!xddx_resource_guard_scope(DRIContextPrivResType, gpuhist_ContextGuard, gpuhist_dri_backend_resource_end) ||
        !xddx_resource_guard_scope(DRIDrawablePrivResType, gpuhist_DrawableGuard, gpuhist_dri_backend_resource_end) ||
        !xddx_resource_guard_scope(DRIFullScreenResType, gpuhist_DrawableGuard, gpuhist_dri_backend_resource_end)) return FALSE;''')
                # Refusal must preserve refCount as well as the DIX handle.
                # Only the last reference actually destroys the drawable.
                replace('''	pDRIDrawablePriv->refCount--;
	if (pDRIDrawablePriv->refCount <= 0) {
	    /* This calls back DRIDrawablePrivDelete which frees private area */
	    FreeResourceByType(id, DRIDrawablePrivResType, FALSE);
	}''', '''        if (!pDRIDrawablePriv || pDRIDrawablePriv->pScreen != pScreen ||
            LookupIDByType(id, DRIDrawablePrivResType) != pWin ||
            pDRIDrawablePriv->refCount <= 0) return FALSE;
        if (pDRIDrawablePriv->refCount > 1) --pDRIDrawablePriv->refCount;
        else {
            FreeResourceByType(id, DRIDrawablePrivResType, FALSE);
            return LookupIDByType(id, DRIDrawablePrivResType) == NULL;
        }''')
                replace('''    FreeResourceByType(pDrawable->id, DRIFullScreenResType, FALSE);
    return TRUE;''', '''    if (!pDrawable || pDrawable->pScreen != pScreen) return FALSE;
    FreeResourceByType(pDrawable->id, DRIFullScreenResType, FALSE);
    return LookupIDByType(pDrawable->id, DRIFullScreenResType) == NULL;''')
                replace('''    if (pDRIPriv && pDRIPriv->directRenderingSupport) {''',
                    '''    if (pDRIPriv && pDRIPriv->directRenderingSupport) {
        if (!gpuhist_dri_backend_preclose(pDRIPriv->drmFD)) return;''')
                # The native reserved list uses pinned record storage, so
                # cleanup never needs a fresh allocation. After idle/revoke
                # all three stores must still be explicitly released.
                replace('''\tdrmClose(pDRIPriv->drmFD);

\txfree(pDRIPriv);''', '''        if (drmClose(pDRIPriv->drmFD)) return;
        xfree(pDRIPriv->hiddenContextStore);
        xfree(pDRIPriv->partial3DContextStore);
\txfree(pDRIPriv);''')
                replace('''	    drmAddContextTag(pDRIPriv->drmFD, reserved[i], tag);''',
                    '''            if (!tag) {
                drmFreeReservedContextList(reserved);
                DRICloseScreen(pScreen);
                return FALSE;
            }''')
                replace('''    drmAddContextTag(pDRIPriv->drmFD, hHWContext, pDRIContextPriv);''',
                    '''    if (drmAddContextTag(pDRIPriv->drmFD, hHWContext, pDRIContextPriv)) {
        if (!(flags & DRI_CONTEXT_RESERVED)) drmDestroyContext(pDRIPriv->drmFD, hHWContext);
        xfree(pDRIContextPriv);
        return NULL;
    }''')
                replace('''    FreeResourceByType(context, DRIContextPrivResType, FALSE);

    return TRUE;''', '''    FreeResourceByType(context, DRIContextPrivResType, FALSE);
    return LookupIDByType(context, DRIContextPrivResType) == NULL;''')
            if name == 'dri.c':
                source = creation_retention(source)
            source = re.sub(r'\bdrm[A-Z]\w*(?=\s*\()', lambda m: 'gpuhist_' + m[0], source)
        # Native vocabulary/OS services replace the old monolithic includes.
        # All definitions, including fullscreen, tree wrappers and buffer
        # callbacks, remain. Nothing is discarded to obtain link closure.
        source = re.sub(r'^#include[^\n]*\n', '', source, flags=re.M)
        source = re.sub(r'\bDRI\w*', lambda m: 'gpuhist_' + m[0], source)
        source = source.replace('->devPrivates[', '->legacyPrivates[')
        source = source.replace(', strerror(-err)', ', "native DRM refusal"')
        source = source.replace('XFree86DRIExtensionInit', 'gpuhist_XFree86DRIExtensionInit')
        if name in ('dri.c', 'xf86dri.c'):
            source = '#include "dri_native.h"\n#include "dri.h"\n#include "sarea.h"\n#include "dristruct.h"\n' + source
        if name == 'xf86dri.c':
            source = '#define _XF86DRI_SERVER_\n#include "dri_protocol.h"\n' + source
        if name == 'drimodule.c':
            source = '#define _XF86DRI_SERVER_\n#include "dri_protocol.h"\n' + source
        if native_backend and name.endswith('.c'):
            source = '#include "dri_backend.h"\n' + source
        (view / name).write_text(source)
    return view


def generate_trident(view):
    """Whole original family DRI DDX, alongside the matching whole server.

    No rendering definitions are replaced or discarded. Private adapter
    state is distinct from the native 1.4.0 driver's TridentRec.
    """
    directory = 'xc/programs/Xserver/hw/xfree86/drivers/trident/'
    manifest = json.loads((VENDOR / 'UPSTREAM.json').read_text())
    for name in ('trident_dri.c', 'trident_dri.h', 'trident_dripriv.h'):
        entry, = (e for e in manifest['files'] if e['path'] == directory + name)
        data = (VENDOR / 'upstream' / directory / name).read_bytes()
        if hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest() != entry['git_blob']:
            raise ValueError(('historical Trident DDX original drift', name))
        source = data.decode()
        def replace(old, new, count=1):
            nonlocal source
            if source.count(old) != count:
                raise ValueError(('historical Trident DDX view drift', name, old))
            source = source.replace(old, new)
        if name.endswith('.c'):
            # CiukiOS additions: repair the original 32-bpp template's
            # copied 16-bit size and honour its existing depth loop. The
            # original archive/source and all eight variants stay intact.
            replace('''    pConfigs[i].bufferSize = 16;
	    pConfigs[i].depthSize = 24;
	    pConfigs[i].stencilSize = 8;''', '''    pConfigs[i].bufferSize = pScrn->bitsPerPixel;
	    pConfigs[i].depthSize = depth ? 24 : 0;
	    pConfigs[i].stencilSize = stencil ? 8 : 0;''')
            # The original declares these callbacks but defines different,
            # disabled TDFX callbacks. Native additions prove quiescence.
            source += '''
static void TRIDENTDRITransitionTo2d(ScreenPtr screen)
{
    TRIDENTPtr t = TRIDENTPTR(xf86Screens[screen->myNum]);
    if (!gpuhist_dri_backend_quiescent(t->drmSubFD)) gpuhist_dri_lock_fault();
}
static void TRIDENTDRITransitionTo3d(ScreenPtr screen)
{
    TRIDENTDRITransitionTo2d(screen);
}
'''
            replace('Bool TRIDENTDRIScreenInit(ScreenPtr pScreen)\n{',
                    '''Bool TRIDENTDRIScreenInit(ScreenPtr pScreen)
{
  if (!gpuhist_trident_ddx_ready(pScreen) || TRIDENTPTR(xf86Screens[pScreen->myNum])->pDRIInfo) return FALSE;''')
            replace('''  pDRIInfo->busIdString = xalloc(64);
  sprintf''', '''  pDRIInfo->busIdString = xalloc(64);
  if (!pDRIInfo->busIdString) {
    DRIDestroyInfoRec(pDRIInfo); pTrident->pDRIInfo = NULL; return FALSE;
  }
  sprintf''')
            replace('''     if (version) {''', '''     if (!version) { TRIDENTDRICloseScreen(pScreen); return FALSE; }
     if (version) {''')
            replace('''    xfree(pDRIInfo->devPrivate);
    pDRIInfo->devPrivate=0;
    DRIDestroyInfoRec(pTrident->pDRIInfo);
    pTrident->pDRIInfo=0;''', '''    /* Native ScreenInit may have retained its screen private on a
     * scope/idle/revoke refusal. It still borrows this info/devPrivate. */
    TRIDENTDRICloseScreen(pScreen);''')
            replace('''  GlxSetVisualConfigs(numConfigs, pConfigs, (void**)pTRIDENTConfigPtrs);
  return TRUE;''', '''  pTrident->visual_ptrs = (void **)pTRIDENTConfigPtrs;
  GlxSetVisualConfigs(numConfigs, pConfigs, (void**)pTRIDENTConfigPtrs);
  return gpuhist_trident_ddx_visuals_valid(pTrident);''')
            replace('''TRIDENTDRICloseScreen(ScreenPtr pScreen)
{''',
                    '''TRIDENTDRICloseScreen(ScreenPtr pScreen)
{
  if (!pScreen || pScreen->myNum < 0 || pScreen->myNum >= (int)XDDX_MAX_SCREENS ||
      !TRIDENTPTR(xf86Screens[pScreen->myNum])) return;''')
            replace('''  DRICloseScreen(pScreen);

  if (pTrident->pDRIInfo)''', '''  if (pTrident->backend->server->open &&
      !gpuhist_dri_backend_preclose((int)pTrident->backend->server->fd)) return;
  DRICloseScreen(pScreen);
  if (pTrident->backend->server->open) return;
  gpuhist_trident_ddx_visuals_release(pTrident);

  if (pTrident->pDRIInfo)''')
            # A repeated close is safe even after its DRIInfoRec was freed.
            replace('''  pTrident->pDRIInfo->driverSwapMethod = DRI_HIDE_X_CONTEXT;''',
                    '''  if (!gpuhist_trident_ddx_ready(pScreen) || !pTrident->pDRIInfo || pTrident->finished) return FALSE;
  pTrident->pDRIInfo->driverSwapMethod = DRI_HIDE_X_CONTEXT;''')
            replace('  return DRIFinishScreenInit(pScreen);',
                    '  pTrident->finished = DRIFinishScreenInit(pScreen);\n  return pTrident->finished;')
            source = source.replace('xf86LoaderCheckSymbol(', 'gpuhist_trident_ddx_symbol(')
            source = re.sub(r'\bdrm[A-Z]\w*(?=\s*\()', lambda m: 'gpuhist_' + m[0], source)
            for function in ('ScreenInit', 'CloseScreen', 'FinishScreenInit'):
                source = source.replace('TRIDENTDRI' + function, 'gpuhist_TRIDENTDRI' + function)
        source = re.sub(r'^#include[^\n]*\n', '', source, flags=re.M)
        source = re.sub(r'\bDRI\w*', lambda m: 'gpuhist_' + m[0], source)
        for symbol in ('DRIScreenInit', 'DRIQueryVersion'):
            source = source.replace('"gpuhist_' + symbol + '"', '"' + symbol + '"')
        if name.endswith('.c'):
            source = '#include "trident_ddx.h"\n#include "GL/glxtokens.h"\n' + source
        (view / name).write_text(source)
    return view / 'trident_dri.c'


def generate_s3v(view):
    """Whole original ViRGE DDX; checked ownership/OOM build-copy changes."""
    vendor = ROOT / 'third_party/historical-dri1-ddx/s3v'
    directory = 'xc/programs/Xserver/hw/xfree86/drivers/s3virge/'
    manifest = json.loads((vendor / 'UPSTREAM.json').read_text())
    for name in ('s3v_dri.c', 's3v_dri.h', 's3v_common.h'):
        entry, = (e for e in manifest['files'] if e['path'] == directory + name)
        data = (vendor / 'upstream' / directory / name).read_bytes()
        if hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest() != entry['git_blob']:
            raise ValueError(('historical ViRGE DDX original drift', name))
        source = data.decode()

        def replace(old, new, count=1):
            nonlocal source
            if source.count(old) != count:
                raise ValueError(('historical ViRGE DDX view drift', name, old, source.count(old)))
            source = source.replace(old, new)

        if name.endswith('.c'):
            replace('int S3VDRIScreenInit(ScreenPtr pScreen)\n{', '''int S3VDRIScreenInit(ScreenPtr pScreen)
{
   if (!gpuhist_s3v_ddx_ready(pScreen) || S3VPTR(xf86Screens[pScreen->myNum])->pDRIInfo) return FALSE;''')
            replace('''   pDRIInfo->busIdString = xalloc(64);''', '''   pDRIInfo->busIdString = xalloc(64);
   if (!pDRIInfo->busIdString) {
      DRIDestroyInfoRec(pDRIInfo); ps3v->pDRIInfo = NULL; return FALSE;
   }''')
            replace('''      if (version) {''', '''      if (!version) { S3VDRICloseScreen(pScreen); return FALSE; }
      if (version) {''')
            replace('''      xfree(pDRIInfo->devPrivate);
      pDRIInfo->devPrivate=0;
      DRIDestroyInfoRec(ps3v->pDRIInfo);
      ps3v->pDRIInfo=0;''', '''      /* The retained native screen private still borrows this info. */
      S3VDRICloseScreen(pScreen);''')
            replace('''      assert(i == numConfigs);''', '''      if (i != numConfigs) {
         xfree(ps3vConfigPtrs); xfree(ps3vConfigs); xfree(pConfigs); return FALSE;
      }''')
            replace('''#if 1
   bufs = drmAddBufs''', '''   if (bufs != S3V_DMA_BUF_NR) return FALSE;
#if 1
   bufs = drmAddBufs''')
            replace('''   info->buffers = drmMapBufs(info->drmFD);''', '''   info->buffers = drmMapBufs(info->drmFD);
   if (!info->buffers) return FALSE;''')
            replace('''         DRICloseScreen(pScreen);\n         return FALSE;''',
                    '''         return FALSE;''')
            replace('''      DRICloseScreen(pScreen);\n      return FALSE;''',
                    '''      S3VDRICloseScreen(pScreen);\n      return FALSE;''', 3)
            replace('      return FALSE;\n   }\n   \n   pDRIInfo->SAREASize',
                    '      S3VDRICloseScreen(pScreen); return FALSE;\n   }\n   \n   pDRIInfo->SAREASize')
            replace('''   if (ps3v->pVisualConfigs) xfree(ps3v->pVisualConfigs);
   if (ps3v->pVisualConfigsPriv) xfree(ps3v->pVisualConfigsPriv);''',
                    '''   gpuhist_s3v_ddx_visuals_release(ps3v);''')
            replace('''void S3VDRICloseScreen(ScreenPtr pScreen)
{''', '''void S3VDRICloseScreen(ScreenPtr pScreen)
{
   if (!pScreen || pScreen->myNum < 0 || pScreen->myNum >= (int)XDDX_MAX_SCREENS ||
       !S3VPTR(xf86Screens[pScreen->myNum])) return;''')
            replace('''   S3VCleanupDma(pScrn);''', '''   if (ps3v->backend->server->open && !gpuhist_dri_backend_preclose((int)ps3v->backend->server->fd)) return;
   if (ps3v->dma_initialized && S3VCleanupDma(pScrn)) return;
   ps3v->dma_initialized = FALSE;''')
            replace('''      drmUnmapBufs(ps3v->buffers);''', '''      if (drmUnmapBufs(ps3v->buffers)) return;''')
            replace('''   DRICloseScreen(pScreen);

   if (ps3v->pDRIInfo)''', '''   DRICloseScreen(pScreen);
   if (ps3v->backend->server->open) return;

   if (ps3v->pDRIInfo)''')
            replace('''S3VDRIFinishScreenInit(ScreenPtr pScreen)
{''', '''S3VDRIFinishScreenInit(ScreenPtr pScreen)
{
   if (!gpuhist_s3v_ddx_ready(pScreen) || !S3VPTR(xf86Screens[pScreen->myNum])->pDRIInfo ||
       S3VPTR(xf86Screens[pScreen->myNum])->finished) return FALSE;''')
            replace('''   memset( sPriv, 0, sizeof(sPriv) );''', '''   if (!sPriv) return FALSE;
   memset( sPriv, 0, sizeof(*sPriv) );''')
            replace('''   info.front_pitch = ps3v->frontPitch;''', '''   info.front_pitch = ps3v->frontPitch;
   info.back_width = info.depth_width = info.front_width;
   info.back_height = info.depth_height = info.front_height;
   info.back_pitch = info.depth_pitch = info.front_pitch;
   info.texture_offset = ps3v->texOffset;''')
            replace('''   if (!S3VDRIBufInit(ps3v, pScreen))''', '''   ps3v->dma_initialized = TRUE;
   if (!S3VDRIBufInit(ps3v, pScreen))''')
            replace('''   return TRUE;
}

void
S3VDRISwapContext''', '''   ps3v->finished = TRUE;
   return TRUE;
}

void
S3VDRISwapContext''')
            replace('''\t\txf86EnablePciBusMaster(info->PciInfo, TRUE);''',
                    '''        if (!gpuhist_s3v_ddx_bus_master(info)) return FALSE;''')
            replace('''   GlxSetVisualConfigs(numConfigs, pConfigs, (void**)ps3vConfigPtrs);
   return TRUE;''', '''   ps3v->visual_ptrs = (void **)ps3vConfigPtrs;
   GlxSetVisualConfigs(numConfigs, pConfigs, (void**)ps3vConfigPtrs);
   return gpuhist_s3v_ddx_visuals_valid(ps3v);''')
            source = source.replace('pciConfigPtr', 'struct gpuhist_s3v_pci_config *')
            source = source.replace('xf86LoaderCheckSymbol(', 'gpuhist_s3v_ddx_symbol(')
            source = re.sub(r'\bdrm[A-Z]\w*(?=\s*\()', lambda m: 'gpuhist_' + m[0], source)
            for function in ('DRIScreenInit', 'DRICloseScreen', 'DRIFinishScreenInit',
                             'InitDma', 'CleanupDma', 'DRISwapContext'):
                source = re.sub(r'\bS3V' + function + r'\b', 'gpuhist_S3V' + function, source)
        source = re.sub(r'^#include[^\n]*\n', '', source, flags=re.M)
        source = re.sub(r'\bDRI\w*', lambda m: 'gpuhist_' + m[0], source)
        for symbol in ('DRIScreenInit', 'DRIQueryVersion'):
            source = source.replace('"gpuhist_' + symbol + '"', '"' + symbol + '"')
        if name.endswith('.c'):
            source = '#include "s3v_ddx.h"\n' + source
        (view / name).write_text(source)
    return view / 's3v_dri.c'
