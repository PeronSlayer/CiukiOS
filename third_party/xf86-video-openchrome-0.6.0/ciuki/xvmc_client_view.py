"""Complete original normal/Pro application and low-level compilation views."""
import re


def generate(tree):
    root = tree / 'upstream/src/xvmc'
    def read(name):
        return (root/name).read_text(encoding='latin-1')
    def strip(text):
        return re.sub(r'^#include[^\n]*\n', '', text, flags=re.M)
    records = strip(read('viaXvMCPriv.h'))
    # Native calls already hold presenter and authenticated file exclusion;
    # these private records never cross that boundary.
    records = re.sub(r'extern Status _xvmc_[^;]+;', '', records, flags=re.S)
    records = records.replace('pthread_mutex_t', 'unsigned').replace('pthread_cond_t', 'unsigned')
    records = records.replace('XVisualInfo', 'CX_VisualInfo').replace('XvAttribute', 'XF86AttributeRec')
    records = re.sub(r'\bDisplay\b', 'CX_Display', records)
    records = re.sub(r'\bGC\b', 'CX_GC', records)
    records = records.replace('XvImage', 'CX_Image')
    records = re.sub(r'\bDrawable\b', 'CX_Drawable', records)
    # The private prototypes use the whole videoproto records already in
    # the shared server, with native Display as their transport endpoint.
    drawable_header=strip(read('driDrawable.h')).replace('Display','CX_Display').replace('Drawable draw','CX_Drawable draw')
    records += '\n'+drawable_header
    result={'xvmc_client_records.h': records}
    protocol=strip(read('xf86dristr.h'))
    constants='\n'.join(re.findall(r'(?m)^#define X_XF86DRI\w+[^\n]*',read('xf86dri.h')))
    result['xvmc_client_dri_protocol.h']=constants+'\n'+protocol
    dri=strip(read('xf86dri.c'))
    start=dri.index('static XExtensionInfo _xf86dri_info_data;')
    end=dri.index('#if 0',start)
    dri=dri[:start]+dri[end:]
    # Xext display discovery is the native endpoint, not a second socket.
    dri=dri.replace('Visual *visual','VisualRec *visual').replace('visual->visualid','visual->vid')
    dri=dri.replace('req->drawable = drawable;', 'req->drawable = CX_draw_token(dpy,drawable);')
    # These reply arrays are already bounded by the native snapshot. Preserve
    # the complete original copy logic, but refuse partial OOM replies.
    old='    UnlockDisplay(dpy);\n    SyncHandle();\n    TRACE("GetDrawableInfo... return True");'
    assert dri.count(old)==1
    dri=dri.replace(old,'''    if ((*numClipRects && !*pClipRects) || (*numBackClipRects && !*pBackClipRects)) {
        XFree(*pClipRects); XFree(*pBackClipRects);
        *pClipRects=*pBackClipRects=NULL;
        UnlockDisplay(dpy); SyncHandle(); return False;
    }
'''+old)
    dri=dri.replace('if (*busIdString == NULL) {','if (*busIdString == NULL) {\n            CX_wire_cancel_open(dpy);')
    dri=dri.replace('*pClipRects = NULL;', '*pClipRects = (drm_clip_rect_t *)Xcalloc(1,sizeof(drm_clip_rect_t));')
    dri=dri.replace('if ((*numClipRects && !*pClipRects)', 'if ((!*pClipRects)')
    dri=dri.replace('Display','CX_Display').replace('Drawable drawable','CX_Drawable drawable')
    names=set(re.findall(r'\buniDRI\w+\b',dri))
    # The check macro is native glue; every actual public definition stays.
    names.discard('uniDRICheckExtension')
    aliases='\n'.join('#define '+n+' CX_PREFIX('+n+')' for n in sorted(names))
    dri=dri.replace('XExtCX_DisplayInfo','XExtDisplayInfo')
    dri=dri.replace('LockCX_Display','LockDisplay').replace('UnlockCX_Display','UnlockDisplay')
    result['xvmc_client_dri.c.inc']=aliases+'\n'+dri
    frontend = strip(read('viaXvMC.c'))
    # Original process-global connection caches become private to the
    # authenticated endpoint; the native owner still lends the same master.
    frontend=frontend.replace('static unsigned numContexts = 0;', '#define numContexts (CX_current->context_count)')
    frontend=frontend.replace('static int globalFD;', '#define globalFD (CX_current->global_fd)')
    for name in ('sAreaAddress','fbAddress','mmioAddress'):
        frontend=re.sub(r'(?<!->)(?<!\.)\b'+name+r'\b','global_'+name,frontend)
        frontend=frontend.replace('static drmAddress global_'+name+';', '#define global_'+name+' (CX_current->'+name+')')
    # Correct original dangling/indeterminate failure state and leaked
    # per-context visual/image/attribute resources, without a new algorithm.
    frontend = frontend.replace('(void *)malloc(sizeof(ViaXvMCContext))', '(void *)calloc(1,sizeof(ViaXvMCContext))')
    frontend = frontend.replace('free(pViaXvMC);\n\tXUnlockDisplay(display);',
        'free(pViaXvMC); context->privData=NULL;\n\tXUnlockDisplay(display);')
    frontend = frontend.replace('pViaXvMC->resources = context_none;',
        'pViaXvMC->resources = context_none; pViaXvMC->fd=-1;')
    frontend = frontend.replace('    pViaXvMC->resources = context_context;', '')
    old='    tmpComm = (ViaXvMCCreateContextRec *) priv_data;'
    assert frontend.count(old)==1
    frontend=frontend.replace(old,'    pViaXvMC->resources = context_context;\n'+old)
    frontend=frontend.replace('    setupAttribDesc(display, port, &pViaXvMC->attrib, pViaXvMC->attribDesc);',
        '    setupAttribDesc(display, port, &pViaXvMC->attrib, pViaXvMC->attribDesc);\n    if(CX_current->allocation_failed)return releaseContextResources(display,context,1,BadAlloc);')
    frontend=frontend.replace('free(pViaSurface);','free(pViaSurface); surface->privData=NULL;')
    frontend=frontend.replace('free(pViaSubPic);','free(pViaSubPic); subpicture->privData=NULL;')
    result['xvmc_client_records.h']=records
    frontend=frontend.replace('    default:\n\tfree(pViaXvMC);', '''    default:
        if (pViaXvMC->haveXv) { XFree(pViaXvMC->xvImage); XFree(pViaXvMC->gc); }
        releaseAttribDesc(pViaXvMC->attrib.numAttr, pViaXvMC->attribDesc);
        free(pViaXvMC);''',1)
    frontend=frontend.replace('    releaseAttribDesc(pViaXvMC->attrib.numAttr, pViaXvMC->attribDesc);\n    releaseDecoder', '    releaseDecoder')
    # Guard all fallthrough releases so a refused native backing retirement
    # retains the private state and its unfinished original stage for retry.
    frontend=frontend.replace('\tcloseXvMCLowLevel(pViaXvMC->xl);',
        '\tcloseXvMCLowLevel(pViaXvMC->xl); if (CX_ll_retained()) return BadAccess; pViaXvMC->xl=NULL; '
        'pViaXvMC->resources=context_mutex; if (CX_failed()) return BadAccess;')
    frontend=frontend.replace('\t_xvmc_destroy_context(display, context);',
        '\tif (_xvmc_destroy_context(display, context)) { XUnlockDisplay(display); return BadAccess; }')
    frontend=frontend.replace('\tpthread_mutex_destroy(&pViaXvMC->ctxMutex);',
        '\tpthread_mutex_destroy(&pViaXvMC->ctxMutex); pViaXvMC->resources=context_drmContext;')
    frontend=frontend.replace('drmHashDestroy(pViaXvMC->drawHash);',
        'drmHashDestroy(pViaXvMC->drawHash); pViaXvMC->drawHash=NULL; pViaXvMC->resources=context_lowLevel;')
    # Native DRI destruction/file close may refuse. Remember every completed
    # original stage, including the single numContexts decrement, so a retry
    # never repeats a release or loses the still-owned connection (r2 #2).
    start=frontend.index('    case context_drmContext:')
    end=frontend.index('    case context_context:',start)
    release=frontend[start:end]
    steps=(
        ('\tXUnlockDisplay(display);\n    case context_sAreaMap:',
         '\tXUnlockDisplay(display);\n'
         '        if (CX_current->dri_context) return BadAccess;\n'
         '        pViaXvMC->resources=context_sAreaMap;\n    case context_sAreaMap:'),
        ('    case context_fbMap:', '        pViaXvMC->resources=context_fbMap;\n    case context_fbMap:'),
        ('    case context_mmioMap:', '        pViaXvMC->resources=context_mmioMap;\n    case context_mmioMap:'),
        ('    case context_fd:', '        pViaXvMC->resources=context_fd;\n    case context_fd:'),
        ('\tpViaXvMC->fd = -1;',
         '        if (CX_current->fd_refs) return BadAccess;\n'
         '\tpViaXvMC->fd = -1;\n        pViaXvMC->resources=context_driConnection;'),
    )
    for old,new in steps:
        assert release.count(old)==1,old
        release=release.replace(old,new)
    release+='        if (CX_current->connection_refs) return BadAccess;\n        pViaXvMC->resources=context_context;\n'
    frontend=frontend[:start]+release+frontend[end:]
    for pro, filename, prefix in ((False,'viaLowLevel.c','CXN_'),(True,'viaLowLevelPro.c','CXP_')):
        low=strip(read(filename))
        low=low.replace('exit(-1);','CX_fail(); return;')
        low=re.sub(r'\b_?ViaCommandBuffer\b', lambda m:'CX_'+m[0], low)
        # All original waits keep their predicates/timeouts. Native time
        # advances from a checked monotonic service, with a second iteration
        # ceiling. Direct register lvalues become checked reads.
        low,read_count=re.subn(r'#define (MPEGIN|VIDIN|REGIN)\([^\n]*\n[^\n]*',
            lambda m:'#define '+m[1]+'(xl, reg) CX_read((xl), '+('0xc00+' if m[1]=='MPEGIN' else '')+'(reg))', low)
        assert read_count==3
        low=low.replace('malloc(sizeof(XvMCLowLevel))','calloc(1,sizeof(XvMCLowLevel))')
        low=low.replace('*xl->tsP = 0;','*xl->tsP = 0; __sync_synchronize();')
        low=low.replace('    xl->use_agp = useAgp;', '    xl->fbStride=fbStride; xl->fbDepth=fbDepth; xl->width=width; xl->height=height; xl->chipId=chipId;\n    xl->use_agp = useAgp;',1) if not pro else low
        # The original unbounded EAGAIN resubmission keeps its predicate and
        # gains the checked native retry (owner readiness, clock progress
        # and the client call budget; see CX_retry).
        low=low.replace('} while (-EAGAIN == ret);','} while (-EAGAIN == ret && CX_retry());')
        # A refused flush poisons this endpoint. Keep original packet
        # framing, but never let a void flush lead to a buffer overrun or a
        # later submission. These macros appear only in void encoders.
        if pro:
            low=low.replace('cb->flushFunc(cb, xl);','cb->flushFunc(cb, xl); if(CX_failed())return;')
            low=low.replace('(cb)->flushFunc(cb, xl);','(cb)->flushFunc(cb, xl); if(CX_failed())return;')
            # A refused CMDBUFFER keeps the original diagnostic dump, bounded
            # to its first eight register pairs instead of the payload size
            # (up to 4096 lines; review r1 finding 9e).
            old='\t    for (i = 0; i < cb->pos; i += 2) {'
            assert low.count(old)==1
            low=low.replace(old,'\t    for (i = 0; i < cb->pos && i < 16; i += 2) {')
            low=low.replace('(cb)->buf[(cb)->pos++] = (val);',
                'if(CX_failed() || (cb)->pos >= (cb)->bufSize){CX_fail();return;} (cb)->buf[(cb)->pos++] = (val);')
            low=low.replace('(cb)->buf[(cb)->pos++] = (val1);',
                'if(CX_failed() || (cb)->pos > (cb)->bufSize-2){CX_fail();return;} (cb)->buf[(cb)->pos++] = (val1);')
        else:
            low=low.replace('agpFlush(xl);','agpFlush(xl); if(CX_failed())return;')
            # The public flush returns an unsigned error word.
            low=low.replace('if (xl->agp_pos)\n\tagpFlush(xl); if(CX_failed())return;',
                            'if (xl->agp_pos)\n\tagpFlush(xl); if(CX_failed())return LL_AGP_COMMAND_ERR;')
            low=low.replace('(xl)->agp_buffer[(xl)->agp_pos++] = (val)',
                'do{if(CX_failed() || (xl)->agp_pos>=LL_AGP_CMDBUF_SIZE){CX_fail();return;} (xl)->agp_buffer[(xl)->agp_pos++] = (val);}while(0)')
            low=low.replace('(xl)->agp_buffer[(xl)->agp_pos++] = (val1);',
                'if(CX_failed() || (xl)->agp_pos>LL_AGP_CMDBUF_SIZE-2){CX_fail();return;} (xl)->agp_buffer[(xl)->agp_pos++] = (val1);')
            low=low.replace('    if (flags)\n\txl->curWaitFlags |= flags;',
                '    if(CX_failed() || xl->pci_pos>LL_PCI_CMDBUF_SIZE-2){CX_fail();return;}\n    if (flags)\n\txl->curWaitFlags |= flags;')
        low=low.replace('gettimeofday(&then, &here);','gettimeofday(&then, &here); CX_wait_begin();')
        low=low.replace('gettimeofday(&now, &here);','gettimeofday(&now, &here); if (!CX_retry()) { xl->errors|=LL_DMA_TIMEDOUT; break; }')
        # The low-level close reports whether it actually retained xl. Its
        # caller advances the context stage only on an actual release, so a
        # freed record is never revisited (review r1 finding 1).
        low=low.replace('    viaDMACleanupTimeStamp(xl);\n    free(xl);',
            '    if (viaDMACleanupTimeStamp(xl)) { CX_ll_retain(1); CX_fail(); return; }\n    CX_ll_retain(0); free(xl);')
        if pro:
            old='    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;\n\n    releaseXvMCLowLevel(xl);\n}'
            assert low.count(old)==1
            low=low.replace(old,'    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;\n\n    CX_ll_retain(releaseXvMCLowLevel(xl) != NULL);\n}')
        low=low.replace('\tviaDMACleanupTimeStamp(xl);',
            '\tif (viaDMACleanupTimeStamp(xl)) { CX_fail(); return xl; }')
        low=low.replace('\tcleanupLowLevelBuf(xl, &xl->scale);', '\tcleanupLowLevelBuf(xl, &xl->scale); if(CX_failed())return xl; xl->state=ll_timeStamp;')
        if pro:
            old='\t    mem->size = 0;\n\t    return -1;'
            assert low.count(old)==1
            low=low.replace(old,'\t    if (CX_failed()) return -1;\n\t    mem->size = 0;\n\t    return -1;')
            old='\tdrmCommandWrite(xl->fd, DRM_VIA_FREEMEM, mem, sizeof(*mem));\n    mem->size = 0;'
            assert low.count(old)==1
            low=low.replace(old,'\tdrmCommandWrite(xl->fd, DRM_VIA_FREEMEM, mem, sizeof(*mem));\n    if (CX_failed()) return;\n    mem->size = 0;')
        # Original packet UB/tail fixes match the existing complete packet
        # port, without a change to grammar or register order.
        low=re.sub(r'(ctx->\w+_matrix\[j \+ 3\]) << 24',r'((CARD32)\1) << 24',low)
        low=low.replace('(VIA_BLIT_COPY << 24)','((CARD32)VIA_BLIT_COPY << 24)').replace('(VIA_BLIT_FILL << 24)','((CARD32)VIA_BLIT_FILL << 24)')
        low=low.replace('(19 << 27)','((CARD32)19 << 27)').replace('(0x0C << 28)','((CARD32)0x0C << 28)')
        m=re.search(r'(?m)^void\nviaMpegWriteSlice\([^;{]+\)\n\{.*?^\}',low,re.S)
        assert m
        body=m[0].replace('CARD32 *buf;','const unsigned char *buf;').replace('buf = (CARD32 *) slice;','buf = slice;')
        body=body.replace('*buf++','CX_take_word(&buf)').replace('*buf & ((1 << (r << 3)) - 1)','CX_tail_word(buf,r)')
        low=low[:m.start()]+body+low[m.end():]
        header=strip(read('viaLowLevel.h'))
        # Include complete original definitions; only public names differ
        # between the two libraries. Static helpers remain private to a TU.
        import runpy
        full=runpy.run_path(str(tree/'ciuki/xvmc_drawable_view.py'))['generate'](tree)['via_xvmc_drawable.c.inc']
        drawable=full.split('#endif',1)[1]
        for name in ('getDRIDrawableInfoLocked','driDestroyHashContents','uniDRICreateDrawable','uniDRIDestroyDrawable','uniDRIGetDrawableInfo','drawableInfo','_drawableInfo','drawStamp'):
            drawable=drawable.replace('NXD_'+name,name)
        drawable=drawable.replace('NXD_Display','CX_Display').replace('NXD_Drawable','CX_Drawable').replace('NXD_ready','CX_draw_ready')
        exports=set(re.findall(r'(?m)^([a-zA-Z_]\w*)\([^;{]*\)\s*\{', low+frontend))
        exports|=set(re.findall(r'extern\s+(?:void|unsigned|CARD32)\s*\*?\s*(\w+)\(',header))
        exports|={'XvMCRenderSurface','XvMCCreateBlocks','XvMCCreateMacroBlocks'}
        aliases='\n'.join('#define '+n+' '+prefix+n for n in sorted(exports))
        prototypes=[]
        for match in re.finditer(r'(?m)^_X_EXPORT ([^{;]+)\{',frontend):
            prototypes.append(match[1].strip()+';')
        text=aliases+'\n'+header+'\n'+'\n'.join(prototypes)+'\n'+frontend+'\n'+drawable+'\n'+low
        text=re.sub(r'\buint\b','unsigned',text)
        text=re.sub(r'\bDisplay\b','CX_Display',text)
        text=text.replace('XvAttribute','XF86AttributeRec').replace('XVisualInfo','CX_VisualInfo').replace('XvImage','CX_Image')
        text=re.sub(r'\bDrawable\b','CX_Drawable',text)
        text=re.sub(r'\bGC\b','CX_GC',text)
        result['xvmc_client_'+('pro' if pro else 'normal')+'.c.inc']=text.expandtabs(8)
    return result
