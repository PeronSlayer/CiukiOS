"""Whole 0.6.0 client decoder/HQV waits at the native copied-storage boundary.

No packet encoder or device predicate is reimplemented. The small private
record projects only fields these complete functions use; no Xlib ABI crosses
this kernel-only seam. Pristine sources are authenticated by generate.py.
"""
import re


def generate(tree):
    root = tree / 'upstream/src/xvmc'
    normal = (root / 'viaLowLevel.c').read_text(encoding='latin-1')
    pro = (root / 'viaLowLevelPro.c').read_text(encoding='latin-1')
    header = (root / 'viaLowLevel.h').read_text(encoding='latin-1')

    def function(text, name, count=1):
        found = re.findall(r'(?m)^static (?:void|int|CARD32)\n' + name + r'\([^;{]*\)\n\{.*?^\}', text, re.S)
        assert len(found) == count, (name, len(found))
        return found[-1]  # Pro's first syncVideo is under #if 0.

    # Both original libraries use precisely the same MPEG predicates.
    for name in ('viaMpegGetStatus', 'viaMpegIsBusy', 'syncMpeg'):
        assert function(normal, name) == function(pro, name), name
    selections = [(function(normal, 'viaMpegGetStatus'), None),
                  (function(normal, 'viaMpegIsBusy'), None),
                  (function(normal, 'syncVideo'), 'LL_VIDEO_TIMEDOUT'),
                  (function(pro, 'syncVideo', 2).replace('syncVideo(', 'syncVideoPro('), 'LL_VIDEO_TIMEDOUT'),
                  (function(normal, 'syncMpeg'), 'LL_DECODER_TIMEDOUT')]
    definitions = {}
    names = ('LL_MODE_DECODER_SLICE', 'LL_MODE_DECODER_IDLE', 'LL_VIDEO_TIMEDOUT',
             'LL_DECODER_TIMEDOUT', 'VIA_SLICEBUSYMASK', 'VIA_SLICEIDLEVAL',
             'VIA_BUSYMASK', 'VIA_IDLEVAL', 'HQV_CONTROL', 'REG_HQV1_INDEX',
             'HQV_SW_FLIP', 'HQV_SUBPIC_FLIP', 'VIA_SYNCWAITTIMEOUT', 'VIA_XVMC_DECODERTIMEOUT')
    for name in names:
        matches = re.findall(r'(?m)^#define\s+' + name + r'\s+([^\n]+)', header + '\n' + normal + '\n' + pro)
        assert matches and len(set(matches)) == 1, name
        definitions[name] = matches[0]
    result = ['/* Generated from complete pinned OpenChrome 0.6.0 functions. */']
    result += [f'#define NXS_{name} {value}' for name, value in definitions.items()]
    result += [r'''
typedef struct { VIAPtr via; unsigned errors; Bool dead; } NativeXvMCSync;
struct via_xvmc_wait { NativeXvMCSync *xl; uint64_t start, last; unsigned stalled; };
/* Upstream's time budget alone decides a timeout: the check returns FALSE
 * once timeDiff exceeds it, and the original recheck then reports only a
 * still-busy engine (an idle seen late is success, as upstream). Separate
 * from that budget, an unready owner, a frozen clock (NXS_STALLED_POLLS
 * reads without any clock progress, when no budget can be measured) or the
 * server's whole engine bound (XDDX_ENGINE_BUDGET_US, ten times upstream's)
 * is a fault: errors latch and later reads answer the value that ends the
 * original loop, as xddx poll_supervise does. Such an answer is never stop
 * proof, because errors are already set (review r1 finding 3). */
#define NXS_STALLED_POLLS 50000u
static Bool viaNativeXvMCWaitBegin(struct via_xvmc_wait *w, NativeXvMCSync *xl)
{
    if (!viaNativeVideoReady(xl->via)) return FALSE;
    w->xl=xl; w->start=w->last=xddx_current->sv->now_us(xddx_current->sv->ctx); w->stalled=0;
    xddx_wait_begin();
    return TRUE;
}
static Bool viaNativeXvMCWaitCheck(struct via_xvmc_wait *w, unsigned budget, unsigned error)
{
    const struct xddx_services *sv=xddx_current->sv;
    uint64_t now=sv->now_us(sv->ctx);
    if (now != w->last) { w->last=now; w->stalled=0; }
    if (!viaNativeVideoReady(w->xl->via) || ++w->stalled >= NXS_STALLED_POLLS ||
        now-w->start >= XDDX_ENGINE_BUDGET_US) {
        w->xl->errors |= error; w->xl->dead=TRUE;
        return FALSE;
    }
    return now-w->start <= budget;
}
#define NXS_MPEGIN(xl,reg) ((xl)->dead ? NXS_VIA_IDLEVAL : MMIO_IN32((xl)->via->MapBase, 0xc00 + (reg)))
#define NXS_VIDIN(xl,reg) ((xl)->dead ? 0u : MMIO_IN32((xl)->via->MapBase, (reg)))
''']
    for text, error in selections:
        if error:
            old = '    struct timeval now, then;\n    struct timezone here;\n    struct timespec sleep, rem;'
            assert text.count(old) == 1
            text = text.replace(old, '    struct via_xvmc_wait wait;')
            old = ('    sleep.tv_nsec = 1;\n    sleep.tv_sec = 0;\n'
                   '    here.tz_minuteswest = 0;\n    here.tz_dsttime = 0;\n'
                   '    gettimeofday(&then, &here);')
            assert text.count(old) == 1
            text = text.replace(old, '    (void)doSleep; /* synchronous checked native polling */\n'
                f'    if (!viaNativeXvMCWaitBegin(&wait, xl)) {{ xl->errors |= {error}; return; }}')
            assert text.count('\tgettimeofday(&now, &here);\n') == 1
            text = text.replace('\tgettimeofday(&now, &here);\n', '')
            text, count = re.subn(r'timeDiff\(&now, &then\) > (VIA_\w+TIMEOUT)',
                lambda m: f'!viaNativeXvMCWaitCheck(&wait, {m[1]}, {error})', text)
            assert count == 1
            old = '\tif (doSleep)\n\t    nanosleep(&sleep, &rem);'
            assert text.count(old) == 1
            text = text.replace(old, '')
        text = text.replace('XvMCLowLevel', 'NativeXvMCSync')
        for name in (*names, 'MPEGIN', 'VIDIN', 'viaMpegGetStatus', 'viaMpegIsBusy', 'syncVideo', 'syncVideoPro', 'syncMpeg'):
            text = re.sub(r'\b' + name + r'\b', 'NXS_' + name, text)
        result.append(text.expandtabs(8))
    result.append(r'''
static Bool viaNativeXvMCIdle(VIAPtr via)
{
    NativeXvMCSync sync={via,0,FALSE};
    NXS_syncMpeg(&sync,NXS_LL_MODE_DECODER_IDLE,0);
    if (!sync.errors && viaNativeVideoReady(via)) {
        if (via->ChipId == PCI_CHIP_VT3259 || via->ChipId == PCI_CHIP_VT3364)
            NXS_syncVideoPro(&sync,0);
        else NXS_syncVideo(&sync,0);
    }
    if (sync.errors || !viaNativeVideoReady(via)) {
        via->native_vt_failed=TRUE;
        return viaNativeVideoFail(via,"openchrome_xvmc_storage_busy");
    }
    return TRUE;
}
Bool viaNativeXvMCQuiesce(ScrnInfoPtr scrn)
{
    VIAPtr via=scrn ? VIAPTR(scrn) : NULL;
    if (!via || !viaNativeVideoReady(via)) return FALSE;
    /* No decoder context means no decoder workload. Live contexts retain
     * their original MPEG and normal/Pro HQV completion predicates. */
    return !via->xvmc.nContexts || viaNativeXvMCIdle(via);
}
''')
    result += ['#undef NXS_' + n for n in (*names, 'MPEGIN', 'VIDIN')]
    return '\n\n'.join(result) + '\n'
