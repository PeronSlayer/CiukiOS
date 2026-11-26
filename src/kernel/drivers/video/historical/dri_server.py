"""Whole matching 2003 DRI server on the shared native X server vocabulary.

Build copies only; retain every original definition and original notices.
No socket/X protocol dispatcher, second X server or templated DRM core.
"""
from pathlib import Path
import hashlib
import json
import re

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
VENDOR = ROOT / 'third_party/historical-dri1-ddx/trident'
DIRECTORY = 'xc/programs/Xserver/GL/dri/'


def generate(out):
    view = out / 'historical-dri-server'
    view.mkdir()
    manifest = json.loads((VENDOR / 'UPSTREAM.json').read_text())
    for name in ('dri.c', 'dri.h', 'dristruct.h', 'sarea.h'):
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
        if name == 'dri.c':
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
    if (DRIGeneration != serverGeneration) {''')
            replace('''    if (!pDRIPriv) {
        pScreen->devPrivates[DRIScreenPrivIndex].ptr = NULL;
        return FALSE;
    }''', '''    if (!pDRIPriv) {
        pScreen->devPrivates[DRIScreenPrivIndex].ptr = NULL;
        drmClose(fd);
        return FALSE;
    }''')
            # All four early screen failures have already closed/unmapped
            # their DRM ownership; also free the native private allocation.
            start = source.index('Bool\nDRIScreenInit(')
            end = source.index('Bool\nDRIFinishScreenInit(', start)
            body = source[start:end]
            owned = body.index('    pDRIPriv->drmFD = fd;')
            before, after = body[:owned], body[owned:]
            if after.count('return FALSE;') != 4:
                raise ValueError('historical DRI early cleanup drift')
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
            replace('''    AddResource(id, DRIDrawablePrivResType, (pointer)pWin);''',
                    '''    if (!AddResource(id, DRIDrawablePrivResType, (pointer)pWin)) return FALSE;''')
            replace('''    if ((DRIWindowPrivIndex = AllocateWindowPrivateIndex()) < 0)''',
                    '''    if (DRIWindowPrivIndex >= 0) return FALSE;
    if ((DRIWindowPrivIndex = AllocateWindowPrivateIndex()) < 0)''')
            replace('''    for (i = 0; i < screenInfo.numScreens; i++)
    {''', '''    if (!DRIDrawablePrivResType || !DRIContextPrivResType || !DRIFullScreenResType) return FALSE;
    for (i = 0; i < screenInfo.numScreens; i++)
    {''')
            replace('''    RegisterBlockAndWakeupHandlers(DRIBlockHandler, DRIWakeupHandler, NULL);''',
                    '''    if (!RegisterBlockAndWakeupHandlers(DRIBlockHandler, DRIWakeupHandler, NULL)) return FALSE;''')
            # Never index -1 before GetDrawableInfo assigned a table slot.
            replace('''    if ((pDRIDrawablePriv = DRI_DRAWABLE_PRIV_FROM_WINDOW(pWin))) {

#ifndef DRI_BROKEN''', '''    if ((pDRIDrawablePriv = DRI_DRAWABLE_PRIV_FROM_WINDOW(pWin)) &&
        pDRIDrawablePriv->drawableIndex >= 0) {

#ifndef DRI_BROKEN''')
            # A NULL literal through REGION_INIT expands an unreachable null
            # dereference on Clang. The original NULL-region semantics stay.
            replace('REGION_INIT(pScreen, &reg, NullBox, 0);',
                    'BoxPtr empty_box = NULL;\n       REGION_INIT(pScreen, &reg, empty_box, 0);')
            replace('printf("maxDrawableTableEntry = %d\\n", pDRIPriv->pDriverInfo->maxDrawableTableEntry);',
                    '/* No unconditional server debug output. */')
        # Native vocabulary/OS services replace the old monolithic includes.
        # All definitions, including fullscreen, tree wrappers and buffer
        # callbacks, remain. Nothing is discarded to obtain link closure.
        source = re.sub(r'^#include[^\n]*\n', '', source, flags=re.M)
        source = re.sub(r'\bDRI\w*', lambda m: 'gpuhist_' + m[0], source)
        source = source.replace('->devPrivates[', '->legacyPrivates[')
        source = source.replace(', strerror(-err)', ', "native DRM refusal"')
        if name == 'dri.c':
            source = '#include "dri_native.h"\n#include "dri.h"\n#include "sarea.h"\n#include "dristruct.h"\n' + source
        (view / name).write_text(source)
    return view
