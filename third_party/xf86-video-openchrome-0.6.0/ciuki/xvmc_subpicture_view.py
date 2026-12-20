"""Whole pinned client subpicture composition, on owned native storage."""
import re


def generate(tree):
    source = (tree / 'upstream/src/xvmc/viaXvMC.c').read_text(encoding='latin-1')
    notice = re.match(r'/\*.*?\*/', source, re.S)[0]
    bodies = []
    for name, prefix in (('yOffs', 'static unsigned'), ('vOffs', 'static unsigned'),
                         ('uOffs', 'static unsigned'), ('findOverlap', 'static int'),
                         ('XvMCClearSubpicture', '_X_EXPORT Status'),
                         ('XvMCCompositeSubpicture', '_X_EXPORT Status'),
                         ('XvMCSetSubpicturePalette', '_X_EXPORT Status'),
                         ('XvMCSyncSurface', '_X_EXPORT Status'),
                         ('XvMCBlendSubpicture', '_X_EXPORT Status'),
                         ('XvMCBlendSubpicture2', '_X_EXPORT Status'),
                         ('XvMCSyncSubpicture', '_X_EXPORT Status'),
                         ('XvMCFlushSubpicture', '_X_EXPORT Status'),
                         ('XvMCGetSubpictureStatus', '_X_EXPORT Status'),
                         ('XvMCGetSurfaceStatus', '_X_EXPORT Status')):
        found = re.findall(r'(?m)^' + prefix + r'\n' + name + r'\([^;{]*\)\n\{.*?^\}',
                           source, re.S)
        assert len(found) == 1, name
        body = found[0].replace('_X_EXPORT Status', 'static int')
        body = re.sub(r'\bStatus\b', 'int', body)
        body = body.replace('fprintf(stderr,', 'xf86Msg(X_WARNING,')
        # Protocol coordinates are signed shorts. Clipped intermediates can
        # exceed that range; do not narrow them back before the second clip.
        body = body.replace('unsigned short', 'unsigned').replace('short', 'int')
        if name == 'XvMCClearSubpicture':
            assert body.count('int dummyX, dummyY;') == 1
            body = body.replace('int dummyX, dummyY;', 'int dummyX = 0, dummyY = 0;')
        if name == 'findOverlap':
            old = '(*dstX >= width) || (*dstY >= height)'
            assert body.count(old) == 1
            body = body.replace(old, '(*dstX >= 0 && (unsigned)*dstX >= width) || '
                                    '(*dstY >= 0 && (unsigned)*dstY >= height)')
        if name == 'XvMCBlendSubpicture2':
            old = 'height != pViaSSurface->height'
            assert body.count(old) == 1
            body = body.replace(old, 'height != pViaSurface->height')
        if name == 'XvMCSetSubpicturePalette':
            body = body.replace('*palette++ <<', '(CARD32)*palette++ <<')
        bodies.append(body)
    text = '\n\n'.join(bodies)
    names = ('yOffs', 'vOffs', 'uOffs', 'findOverlap', 'XvMCCompositeSubpicture', 'XvMCClearSubpicture', 'Display', 'XvMCSubpicture',
             'XvMCSetSubpicturePalette', 'XvMCBlendSubpicture', 'XvMCBlendSubpicture2',
             'XvMCSyncSubpicture', 'XvMCFlushSubpicture', 'XvMCGetSubpictureStatus',
             'XvMCGetSurfaceStatus', 'XvMCSyncSurface', 'ViaXvMCSurface', 'XvMCSurface',
             'XvImage', 'ViaXvMCContext', 'ViaXvMCSubPicture', 'error_base',
             'ppthread_mutex_lock', 'ppthread_mutex_unlock', 'syncXvMCLowLevel',
             'viaBlit', 'viaDMATimeStampLowLevel', 'flushXvMCLowLevel', 'flushPCIXvMCLowLevel',
             'SAREAPTR', 'hwlLock', 'hwlUnlock', 'setLowLevelLocking', 'viaVideoSubPictureLocked')
    for name in sorted(names, key=len, reverse=True):
        text = re.sub(r'\b' + name + r'\b', 'NXC_' + name, text)
    return notice + '\n/* Whole OpenChrome 0.6.0 client definitions, native bounds/lifetime only. */\n' + text.expandtabs(8) + '\n'
