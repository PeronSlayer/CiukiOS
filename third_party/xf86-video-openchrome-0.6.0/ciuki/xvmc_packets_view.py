"""Complete release MPEG packet encoders, with checked copied-batch storage.

This is not a decoder owner or an Xlib frontend. No register algorithm is
recreated: both grammars and every encoder body come from the release.
"""
import re


def definition(text, name):
    matches = re.findall(r'(?m)^(?:static )?(?:void|unsigned)\n' + name +
                         r'\([^;{]*\)\n\{.*?^\}', text, re.S)
    assert len(matches) == 1, (name, len(matches))
    return matches[0]


def generate(tree):
    root = tree / 'upstream/src/xvmc'
    control = (root / 'vldXvMC.h').read_text(encoding='latin-1')
    def license_notice(text):
        notice = re.match(r'/\*.*?\*/', text, re.S)
        assert notice and 'Permission is hereby granted' in notice[0]
        return notice[0]
    # Keep the original flags and complete native records. Xlib declarations
    # do not enter this private packet interface.
    flags = re.findall(r'(?m)^#define XVMC_\w+[^\n]*', control)
    records = re.findall(r'typedef struct _XvMC(?:MpegControl|QMatrix)\n\{.*?^\} \w+;',
                         control, re.M | re.S)
    assert len(records) == 2
    types = [license_notice(control), '/* Generated from OpenChrome 0.6.0 vldXvMC.h. */',
             '#ifndef CHROME_XVMC_VLD_TYPES_H', '#define CHROME_XVMC_VLD_TYPES_H',
             '#include <X11/extensions/XvMC.h>', *flags, *records, '#endif']
    result = {'via_xvmc_vld_types.h': '\n\n'.join(types).expandtabs(8) + '\n'}
    frontend = (root / 'viaXvMC.c').read_text(encoding='latin-1')
    defaults = definition(frontend, 'defaultQMatrices')
    for pro, filename, prefix in ((False, 'viaLowLevel.c', 'NXN_'),
                                   (True, 'viaLowLevelPro.c', 'NXP_')):
        source = (root / filename).read_text(encoding='latin-1')
        funcs = ['viaMpegSetSurfaceStride', 'viaMpegSetFB', 'viaMpegBeginPicture',
                 'viaMpegReset', 'viaMpegWriteSlice', 'viaBlit']
        header = (root / 'viaLowLevel.h').read_text(encoding='latin-1')
        constants = []
        for name in ('LL_AGP_CMDBUF_SIZE', 'LL_MODE_DECODER_IDLE', 'LL_DECODER_TIMEDOUT',
                     'LL_IDCT_FIFO_ERROR', 'LL_SLICE_FIFO_ERROR', 'LL_SLICE_FAULT'):
            found = re.findall(r'(?m)^#define\s+' + name + r'\s+([^\n]+)', header)
            assert len(found) == 1, name
            constants.append(f'#define {name} {found[0]}')
        # Both complete low-level libraries supply the client's subpicture
        # clear blit. Import every original constant its body references.
        private_header = (root / 'viaXvMCPriv.h').read_text(encoding='latin-1')
        blit = definition(source, 'viaBlit')
        for name in sorted(set(re.findall(r'\b(?:VIA_|VIABLIT_|LL_MODE_)\w+', blit))):
            found = re.findall(r'(?m)^#define\s+' + name + r'\s+([^\n]+)',
                               source + '\n' + header + '\n' + private_header)
            assert found and len(set(found)) == 1, (filename, name)
            constants.append(f'#define {name} {found[0]}')
        begin = source.index('#define H1_ADDR(')
        end = source.index('#define HQV_SHADOW_BASE', begin) if pro else source.index('#define LL_HW_LOCK', begin)
        macros = source[begin:end]
        # A refused copied batch must not overrun storage when the upstream
        # caller continues after the void flush. A poisoned encoder cannot
        # publish another batch or be reset back into use.
        if pro:
            # Insert checks in every begin macro, preserving all framing.
            macros = re.sub(r'(do\s*\{)', r'\1 if ((xl)->errors) return;', macros)
            # OUT_RING macros have no xl parameter, so use their parent.
            start = macros.index('#define OUT_RING_AGP')
            stop = macros.index('#define BEGIN_HEADER5_AGP')
            output = macros[start:stop].replace('(xl)->errors', '(cb)->owner->errors')
            output = output.replace('(cb)->buf[(cb)->pos++] = (val);',
                'if ((cb)->pos >= (cb)->bufSize) { (cb)->owner->errors = 1; return; } (cb)->buf[(cb)->pos++] = (val);')
            output = output.replace('(cb)->buf[(cb)->pos++] = (val1);',
                'if ((cb)->pos > (cb)->bufSize - 2) { (cb)->owner->errors = 1; return; } (cb)->buf[(cb)->pos++] = (val1);')
            macros = macros[:start] + output + macros[stop:]
            # A failed flush must be checked before opening a new header.
            macros = macros.replace('cb->flushFunc(cb, xl);',
                                    'cb->flushFunc(cb, xl); if ((xl)->errors) return;')
            macros = macros.replace('(cb)->flushFunc(cb, xl);',
                                    '(cb)->flushFunc(cb, xl); if ((xl)->errors) return;')
            constants += ['#define VIA_AGP_HEADER5 0xFE040000', '#define VIA_AGP_HEADER6 0xFE050000']
            record = '''struct _XvMCLowLevel;
typedef struct _ViaCommandBuffer {
    CARD32 *buf; CARD32 waitFlags; unsigned pos, bufSize;
    unsigned mode; int header_start, rindex;
    void (*flushFunc)(struct _ViaCommandBuffer *, struct _XvMCLowLevel *);
    struct _XvMCLowLevel *owner;
} ViaCommandBuffer;
typedef struct _XvMCLowLevel {
    ViaCommandBuffer agpBuf; unsigned errors;
    struct chrome_xvmc_packets *transport;
} XvMCLowLevel;
static void agpFlush(ViaCommandBuffer *, XvMCLowLevel *);
'''
        else:
            macros = macros.replace('LL_AGP_CMDBUF_SIZE-(size)', 'LL_AGP_CMDBUF_SIZE-(unsigned)(size)')
            macros = macros.replace('    do {', '    do { if ((xl)->errors) return;')
            macros = macros.replace('    (xl)->agp_buffer[(xl)->agp_pos++] = (val)',
                '    do { if ((xl)->errors) return; if ((xl)->agp_pos >= LL_AGP_CMDBUF_SIZE) { (xl)->errors = 1; return; } (xl)->agp_buffer[(xl)->agp_pos++] = (val); } while (0)')
            macros = macros.replace('agpFlush(xl);', 'agpFlush(xl); if ((xl)->errors) return;')
            macros = macros.replace('(xl)->agp_buffer[(xl)->agp_pos++] = (val1);',
                'if ((xl)->agp_pos > LL_AGP_CMDBUF_SIZE - 2) { (xl)->errors = 1; return; } (xl)->agp_buffer[(xl)->agp_pos++] = (val1);')
            record = '''typedef struct {
    CARD32 agp_buffer[LL_AGP_CMDBUF_SIZE]; unsigned agp_pos, curWaitFlags, errors;
    struct chrome_xvmc_packets *transport;
} XvMCLowLevel;
static void agpFlush(XvMCLowLevel *);
'''
        bodies = [definition(source, name) for name in funcs]
        # Unsigned quantizer bytes must not be promoted to signed int when
        # the high byte is shifted into bit 31.
        bodies = [re.sub(r'(ctx->\w+_matrix\[j \+ 3\]) << 24', r'((CARD32)\1) << 24', b)
                  for b in bodies]
        slice_index = funcs.index('viaMpegWriteSlice')
        slice_body = bodies[slice_index]
        for old, new in (('CARD32 *buf;', 'const unsigned char *buf;'),
                         ('buf = (CARD32 *) slice;', 'buf = slice;'),
                         ('*buf++', 'packet_take_word(&buf)'),
                         ('*buf & ((1 << (r << 3)) - 1)', 'packet_tail_word(buf, r)')):
            assert slice_body.count(old) == 1, (filename, old)
            slice_body = slice_body.replace(old, new)
        bodies[slice_index] = slice_body
        bodies = [b.replace('(VIA_BLIT_FILL << 24)', '((CARD32)VIA_BLIT_FILL << 24)')
                   .replace('(VIA_BLIT_COPY << 24)', '((CARD32)VIA_BLIT_COPY << 24)') for b in bodies]
        # No external exports from selected functions; the private wrapper
        # below is the sole entry, including both normal and Pro libraries.
        bodies = ['static ' + b if not b.startswith('static ') else b for b in bodies]
        if pro:
            bodies.insert(0, definition(source, 'finish_header_agp'))
        names = set(funcs + ['defaultQMatrices', 'XvMCLowLevel', '_XvMCLowLevel',
                            'ViaCommandBuffer', '_ViaCommandBuffer', 'ViaXvMCContext',
                            'agpFlush', 'finish_header_agp'])
        names.update(re.findall(r'(?m)^#define\s+(\w+)', '\n'.join(constants) + '\n' + macros))
        context = '''typedef struct {
    unsigned yStride;
    unsigned char intra_quantiser_matrix[64], non_intra_quantiser_matrix[64];
    unsigned char chroma_intra_quantiser_matrix[64], chroma_non_intra_quantiser_matrix[64];
    int intraLoaded, nonIntraLoaded, chromaIntraLoaded, chromaNonIntraLoaded;
} ViaXvMCContext;
'''
        text = '\n\n'.join([license_notice(source), '/* Generated whole 0.6.0 definitions. */',
                              *constants, context, record, macros, defaults, *bodies])
        for name in sorted(names, key=len, reverse=True):
            text = re.sub(r'\b' + name + r'\b', prefix + name, text)
        text += '\n' + '\n'.join('#undef ' + prefix + name for name in
            sorted(names) if name in re.findall(r'(?m)^#define\s+(\w+)', '\n'.join(constants) + '\n' + macros))
        result['via_xvmc_packets_' + ('pro' if pro else 'normal') + '.h'] = text.expandtabs(8) + '\n'
    # Keep the actual client picture/slice/flush/sync control flow too. Its
    # CPU mutex is replaced by the enclosing native presenter/resource guard;
    # low-level functions below are real packet/fence/owner adapters.
    selections = []
    for name in ('yOffs', 'vOffs', 'uOffs'):
        selections.append(definition(frontend, name))
    for name in ('XvMCBeginSurface', 'XvMCPutSlice', 'XvMCPutSlice2', 'XvMCFlushSurface', 'XvMCSyncSurface'):
        found = re.findall(r'(?m)^_X_EXPORT Status\n' + name + r'\([^;{]*\)\n\{.*?^\}', frontend, re.S)
        assert len(found) == 1, name
        text = found[0].replace('_X_EXPORT Status', 'static int')
        text = text.replace('fprintf(stderr,', 'xf86Msg(X_WARNING,')
        if name == 'XvMCBeginSurface':
            # Native clients never name unowned VRAM, even in an unused
            # reference slot. I pictures need no reference image; bind its
            # dormant registers to the validated target instead of FB zero.
            for index in (1, 2):
                old = f'viaMpegSetFB(pViaXvMC->xl, {index}, 0, 0, 0);'
                assert text.count(old) == 1
                text = text.replace(old, f'viaMpegSetFB(pViaXvMC->xl, {index}, yOffs(targS), uOffs(targS), vOffs(targS));')
        selections.append(text)
    frame = '\n\n'.join(selections)
    names = ('yOffs', 'vOffs', 'uOffs', 'XvMCBeginSurface', 'XvMCPutSlice', 'XvMCPutSlice2',
             'XvMCFlushSurface', 'XvMCSyncSurface', 'ViaXvMCContext', 'ViaXvMCSurface',
             'XvMCContext', 'XvMCSurface', 'Display', 'Status', 'error_base',
             'grabDecoder', 'releaseDecoder', 'viaDMATimeStampLowLevel', 'setAGPSyncLowLevel',
             'viaMpegReset', 'viaMpegSetSurfaceStride', 'viaMpegSetFB', 'viaMpegBeginPicture',
             'viaMpegWriteSlice', 'flushXvMCLowLevel', 'flushPCIXvMCLowLevel',
             'syncXvMCLowLevel', 'hwlLock', 'hwlUnlock', 'ppthread_mutex_lock', 'ppthread_mutex_unlock')
    for name in sorted(names, key=len, reverse=True):
        frame = re.sub(r'\b' + name + r'\b', 'NXF_' + name, frame)
    # The source shifts a possibly negative signed slice code into bit 31.
    frame = frame.replace('(sliceCode & 0xFF) << 24', '((CARD32)sliceCode & 0xFF) << 24')
    result['via_xvmc_frame.h'] = license_notice(frontend) + '\n/* Whole 0.6.0 client definitions; native transport only. */\n' + frame.expandtabs(8) + '\n'
    return result
