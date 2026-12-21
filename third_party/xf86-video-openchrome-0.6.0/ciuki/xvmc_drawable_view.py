"""Whole pinned drawable/cache and libdrm hash definitions, private names only."""
import re
import hashlib
import json
import tarfile


def generate(tree):
    libdrm = tree.parent / 'libdrm-2.4.110'
    record=json.loads((libdrm/'UPSTREAM.json').read_text())
    archive=libdrm/'libdrm-2.4.110.tar.xz'
    assert hashlib.sha256(archive.read_bytes()).hexdigest()==record['archive_sha256']
    with tarfile.open(archive,'r:xz') as tar:
        for name,digest in record['openchrome_drawable_hash']['files'].items():
            data=(libdrm/name).read_bytes()
            assert hashlib.sha256(data).hexdigest()==digest,name
            assert data==tar.extractfile('libdrm-2.4.110/'+name).read(),name
    result = {}
    for name in ('xf86drmRandom.h', 'xf86drmRandom.c', 'xf86drmHash.h', 'xf86drmHash.c'):
        text = (libdrm / name).read_text()
        text = re.sub(r'^#include[^\n]*\n', '', text, flags=re.M)
        text = text.replace('drm_public ', '')
        if name == 'xf86drmHash.c':
            # HashFirst already supplies bucket zero in p1. Beginning p0
            # there too visits its contents twice (and double-frees DRI
            # clip records). Keep the original iterator, start its next
            # bucket cursor at one.
            assert text.count('table->p0 = 0;')==1
            text=text.replace('table->p0 = 0;','table->p0 = 1;')
            # Loading the last bucket advances p0 to HASH_SIZE. Its queued
            # entries still need visiting before iteration can terminate.
            old='while (table->p0 < HASH_SIZE)'
            assert text.count(old)==1
            text=text.replace(old,'while (table->p0 < HASH_SIZE || table->p1)')
            old = 'state = drmRandomCreate(37);'
            assert text.count(old) == 1
            text = text.replace(old, old + '\n\tif (!state) return HASH_SIZE;')
            old = 'unsigned long hash = HashHash(key);'
            assert text.count(old) == 1
            text = text.replace(old, old + '\n    if (hash >= HASH_SIZE) { if (h) *h = hash; return NULL; }')
            old = 'if (HashFind(table, key, &hash)) return 1; /* Already in table */'
            assert text.count(old) == 1
            text = text.replace(old, old + '\n    if (hash >= HASH_SIZE) return -1;')
        text = re.sub(r'\b(drm(?:Hash|Random)\w*)\b', r'NXD_\1', text)
        result['xvmc_' + name + '.inc'] = text
    source = (tree / 'upstream/src/xvmc/driDrawable.c').read_text(encoding='latin-1')
    header = (tree / 'upstream/src/xvmc/driDrawable.h').read_text(encoding='latin-1')
    source = re.sub(r'^#include[^\n]*\n', '', source, flags=re.M)
    source = source.replace('drawInfo = (drawableInfo *) malloc(infoSize);',
        'drawInfo = (drawableInfo *) calloc(1, infoSize);')
    source = source.replace('if (!drawInfo)\n\t    return 1;', '''if (!drawInfo) {
            uniDRIDestroyDrawable(display, screen, draw); return 1;
        }''')
    source = source.replace('drmHashInsert(drawHash, (unsigned long)draw, drawInfo);', '''if (drmHashInsert(drawHash, (unsigned long)draw, drawInfo)) {
            free(drawInfo); uniDRIDestroyDrawable(display, screen, draw); return 1;
        }''')
    source = source.replace('    int ret;', '    int ret; unsigned attempts = 0;')
    source = source.replace('    drawInfo->touched = FALSE;', '''    drawInfo->touched = FALSE;
    if (drawInfo->index >= SAREA_MAX_DRAWABLES) return 1;''')
    source = source.replace('\tdrawInfo->touched = TRUE;', '''        if (++attempts > 50000 || !NXD_ready(display)) return 1;
        drawInfo->touched = TRUE;''')
    # The original failed refresh removes the record. Retire its previous
    # owned arrays too, before releasing the record and hash membership.
    old = '''\t    if (!ret) {
\t\tfree(drawInfo);'''
    assert source.count(old) == 1
    source = source.replace(old, '''            if (!ret) {
                if (drawInfo->clipFront && drawInfo->clipFront != (void *)~0UL) XFree(drawInfo->clipFront);
                if (drawInfo->clipBack) XFree(drawInfo->clipBack);
                free(drawInfo);''')
    source = source.replace('    *info = drawInfo;', '    if (!NXD_ready(display)) return 1;\n    *info = drawInfo;')
    source = source.replace('if (drawInfo->clipFront)', 'if (drawInfo->clipFront && drawInfo->clipFront != (void *)~0UL)')
    # Original updateInfo=False can intentionally cache a sentinel. Only the
    # kernel-owned table index is accepted before its original stamp read.
    source = source.replace('    return pSarea->drawableTable[index].stamp;',
        '    return index >= 0 && index < SAREA_MAX_DRAWABLES ? pSarea->drawableTable[index].stamp : 0;')
    names = ('Display', 'Drawable', 'drawableInfo', '_drawableInfo', 'drawStamp',
             'getDRIDrawableInfoLocked', 'driDestroyHashContents', 'uniDRICreateDrawable',
             'uniDRIDestroyDrawable', 'uniDRIGetDrawableInfo')
    text = header + '\n' + source
    for name in names:
        text = re.sub(r'\b' + name + r'\b', 'NXD_' + name, text)
    text = re.sub(r'\b(drmHash\w*)\b', r'NXD_\1', text)
    result['via_xvmc_drawable.c.inc'] = text.expandtabs(8)
    return result
