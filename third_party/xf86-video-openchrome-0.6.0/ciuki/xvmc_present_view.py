"""Whole original presentation/attribute functions; native service adapters only."""
import re


def generate(tree):
    source = (tree / 'upstream/src/xvmc/viaXvMC.c').read_text(encoding='latin-1')
    notice = re.match(r'/\*.*?\*/', source, re.S)[0]
    bodies = []
    names = ['updateXVOverlay', 'XvMCPutSurface', 'XvMCHideSurface',
             'XvMCQueryAttributes', 'XvMCSetAttribute', 'XvMCGetAttribute',
             'setupAttribDesc', 'releaseAttribDesc']
    for name in names:
        found = re.findall(r'(?m)^(?:static Status|static void|_X_EXPORT Status|_X_EXPORT XvAttribute \*)\n' +
                           name + r'\([^;{]*\)\n\{.*?^\}', source, re.S)
        assert len(found) == 1, name
        body = found[0].replace('_X_EXPORT Status', 'static int').replace('static Status', 'static int')
        body = body.replace('_X_EXPORT XvAttribute *', 'static XvAttribute *')
        body = re.sub(r'\bStatus\b', 'int', body).replace('fprintf(stderr,', 'xf86Msg(X_WARNING,')
        body = body.replace('ViaXvMCCommandBuffer buf;', 'ViaXvMCCommandBuffer buf = {0};')
        if name == 'XvMCQueryAttributes':
            body = body.replace('ppthread_mutex_lock', 'query_lock').replace('ppthread_mutex_unlock', 'query_unlock')
        if name == 'updateXVOverlay':
            old = 'pViaXvMC->gc = XCreateGC(display, draw, 0, 0);'
            assert body.count(old) == 1
            body = body.replace(old, old + '\n        if (!pViaXvMC->xvImage || !pViaXvMC->gc) return BadAlloc;')
            # The original unused subpicture slot zero is not a resource ID.
            old = 'buf.subPicNo = ((NULL == pViaSubPic) ? 0 : pViaSubPic->srfNo)\n\t| VIA_XVMC_VALID;'
            assert body.count(old) == 1
            body = body.replace(old, 'buf.subPicNo = (NULL == pViaSubPic) ? 0 : (pViaSubPic->srfNo | VIA_XVMC_VALID);')
        bodies.append(body)
    header = (tree / 'upstream/src/xvmc/viaLowLevel.h').read_text(encoding='latin-1')
    macros = header[header.index('#define setRegion'):header.index('extern void', header.index('#define setRegion'))]
    text = '\n\n'.join([macros, *bodies])
    names += ['ViaXvMCContext', 'ViaXvMCSurface', 'ViaXvMCSubPicture', 'XvMCSurface', 'XvMCContext',
              'Display', 'Drawable', 'XvImage', 'XvAttribute', 'XvMCRegion', 'drawableInfo', 'error_base',
              'ppthread_mutex_lock', 'ppthread_mutex_unlock', 'SAREAPTR', 'hwlLock', 'hwlUnlock',
              'setLowLevelLocking', 'getDRIDrawableInfoLocked', 'setRegion', 'regionEqual',
              'viaVideoSetSWFLipLocked', 'viaVideoSWFlipLocked', 'viaVideoSubPictureLocked',
              'viaVideoSubPictureOffLocked', 'flushXvMCLowLevel', 'flushPCIXvMCLowLevel',
              'XLockDisplay', 'XUnlockDisplay', 'XSync', 'XvCreateImage', 'XCreateGC', 'XvPutImage',
              'yOffs', 'vOffs', 'uOffs', 'XvPortID', 'XvQueryPortAttributes', 'XInternAtom', 'XFree', 'strdup']
    names += ['query_lock', 'query_unlock']
    for name in sorted(names, key=len, reverse=True):
        text = re.sub(r'\b' + name + r'\b', 'NXC_' + name, text)
    result = notice + '\n/* Whole OpenChrome 0.6.0 definitions; checked native binding. */\n' + text.expandtabs(8)
    return '\n'.join(line.rstrip() for line in result.splitlines()) + '\n'
