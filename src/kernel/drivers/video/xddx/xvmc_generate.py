"""Whole X.Org 1.7.7 XvMC views; native lifetime/validation patches.

No device algorithms live here. Every replacement is checked by generate.py.
"""


def configure(sources, select, patches, headers):
    select.pop('xf86xvmc.c')
    sources['xvmc.c'] = (headers / 'src/xvmc.c', 'xorg-server-1.7.7/Xext/xvmc.c')
    sources['xvdix.h'] = (headers / 'reference/xvdix.h', 'xorg-server-1.7.7/Xext/xvdix.h')

    def patch(file, old, new, count=1, ident=None):
        ident = ident or {'xvdix.h': 'MC1', 'xf86xvmc.c': 'MC2', 'xvmc.c': 'MC3'}[file]
        patches.append((ident, file, old, new, count))

    # Give the native forward declarations the exact complete upstream records.
    patch('xvdix.h', 'typedef struct {\n  int numerator;\n  int denominator;\n} XvRationalRec, *XvRationalPtr;',
          'typedef XvRationalRec *XvRationalPtr; /* record already in native DIX */')
    patch('xvdix.h', 'typedef struct {\n  int id;\n  int type;',
          'typedef struct _XvImage {\n  int id;\n  int type;')
    patch('xvdix.h', 'typedef struct {\n  unsigned long base_id;',
          'typedef struct _XvAdaptor {\n  unsigned long base_id;')
    for record in ('Image', 'Adaptor', 'Port'):
        patch('xvdix.h', f'}} Xv{record}Rec, *Xv{record}Ptr;', f'}} Xv{record}Rec;')

    patch('xf86xvmc.c', 'XvMCScreenInitProcPtr XvMCScreenInitProc = NULL;',
          '/* Native owner-gated caller invokes the actual XvMCScreenInit. */')
    patch('xf86xvmc.c', 'Bool xf86XvMCScreenInit(', 'static Bool xf86XvMCScreenInitCore(')
    patch('xf86xvmc.c', 'XvMCScreenInitProc', 'XvMCScreenInit', 2)
    patch('xf86xvmc.c', '   if(!XvMCScreenInit) return FALSE;',
          '   if(!pxvs) return FALSE;')
    patch('xf86xvmc.c', '   dixSetPrivate(&pScreen->devPrivates, XF86XvMCScreenKey, pScreenPriv);',
          '   if (!dixSetPrivate(&pScreen->devPrivates, XF86XvMCScreenKey, pScreenPriv)) {\n'
          '       xfree(pAdapt); xfree(pScreenPriv); return FALSE;\n   }')
    patch('xf86xvmc.c', '    xfree(pScreenPriv->dixinfo);',
          '    if (!native_retire_ready(pScreen) || native_live(pScreen)) return FALSE;\n'
          '    dixSetPrivate(&pScreen->devPrivates, XF86XvMCScreenKey, NULL);\n'
          '    xfree(pScreenPriv->dixinfo);')
    patch('xf86xvmc.c', '    pScreen->CloseScreen = pScreenPriv->CloseScreen;\n\n'
          '    if (!native_retire_ready',
          '    if (!native_retire_ready')
    patch('xf86xvmc.c', '    dixSetPrivate(&pScreen->devPrivates, XF86XvMCScreenKey, NULL);',
          '    pScreen->CloseScreen = pScreenPriv->CloseScreen;\n'
          '    dixSetPrivate(&pScreen->devPrivates, XF86XvMCScreenKey, NULL);')
    patch('xf86xvmc.c', '    xfree(pScreenPriv);\n\n    return (*pScreen->CloseScreen)',
          '    xfree(pScreenPriv);\n    native_drop_ports(pScreen);\n\n    return (*pScreen->CloseScreen)')
    patch('xf86xvmc.c', '\t    xfree(pAdapt);\n\t    return FALSE;',
          '\t    pScreen->CloseScreen = pScreenPriv->CloseScreen;\n'
          '            dixSetPrivate(&pScreen->devPrivates, XF86XvMCScreenKey, NULL);\n'
          '            xfree(pScreenPriv); xfree(pAdapt); return FALSE;')
    patch('xf86xvmc.c', '   if(Success != (*XvMCScreenInit)(pScreen, num_adaptors, pAdapt))\n\treturn FALSE;',
          '   if(Success != XvMCScreenInit(pScreen, num_adaptors, pAdapt)) {\n'
          '       pScreen->CloseScreen = pScreenPriv->CloseScreen;\n'
          '       dixSetPrivate(&pScreen->devPrivates, XF86XvMCScreenKey, NULL);\n'
          '       xfree(pScreenPriv); xfree(pAdapt); return FALSE;\n   }')

    patch('xvmc.c', 'unsigned long XvMCGeneration = 0;\n\nint XvMCReqCode;\nint XvMCEventBase;\nint XvMCErrorBase;\n\nunsigned long XvMCRTContext;\nunsigned long XvMCRTSurface;\nunsigned long XvMCRTSubpicture;',
          '/* Request/error/resource types belong to this native server. */')
    for kind in ('Context', 'Surface', 'Subpicture'):
        patch('xvmc.c', f'if(!(XvMCRT{kind} = CreateNewResourceType(XvMCDestroy{kind}Res)))',
              f'if(!XvMCRT{kind} && !(XvMCRT{kind} = CreateNewResourceType(XvMCDestroy{kind}Res)))')
        field = kind.lower() + '_id'
        patch('xvmc.c', f'    FreeResource(stuff->{field}, RT_NONE);' + (' ' if kind == 'Context' else '') +
              '\n\n    return Success;',
              f'    FreeResource(stuff->{field}, RT_NONE);\n'
              f'    return LookupIDByType(stuff->{field}, XvMCRT{kind}) ? BadAccess : Success;')
    patch('xvmc.c', '   extEntry = AddExtension(XvMCName,',
          '   extEntry = CheckExtension(XvMCName);\n   if (!extEntry) extEntry = AddExtension(XvMCName,')
    patch('xvmc.c', '   if(XvMCScreenKey == NULL) /* nobody supports it */',
          '   if (!xddx_current || !xddx_current->xvmc) return;\n'
          '   if(XvMCScreenKey == NULL) /* nobody supports it */')
    patch('xvmc.c', '   XvMCScreenKey = &XvMCScreenKeyIndex;',
          '   if (!native_ready(pScreen, FALSE) || num <= 0 || !pAdapt) return BadAccess;\n'
          '   XvMCScreenKey = &XvMCScreenKeyIndex;')
    patch('xvmc.c', '    REQUEST(xReq);\n    \n    if(stuff->data < xvmcNumRequest)',
          '    REQUEST(xReq);\n    if (!native_dispatch_ready(client)) return BadAccess;\n'
          '    if(stuff->data < xvmcNumRequest)')
    # Never return uninitialized padding or bytes from a previous DR-info name.
    for rec in ('xvmcQueryVersionReply', 'xvmcListSurfaceTypesReply', 'xvmcCreateContextReply',
                'xvmcCreateSurfaceReply', 'xvmcCreateSubpictureReply',
                'xvmcListSubpictureTypesReply', 'xvmcGetDRInfoReply'):
        patch('xvmc.c', f'{rec} rep;', f'{rec} rep = {{0}};')
    patch('xvmc.c', 'xvmcSurfaceInfo info;', 'xvmcSurfaceInfo info = {0};')
    patch('xvmc.c', 'xvImageFormatInfo info;', 'xvImageFormatInfo info = {0};')
    # Match the original implicit CARD32 conversions explicitly in strict
    # C99 legacy compositions, preserving all 32 bits of format/type IDs.
    patch('xvmc.c', 'i < rep.num;', '(CARD32)i < rep.num;', 2)
    patch('xvmc.c', 'adaptor->surfaces[i]->surface_type_id == stuff->surface_type_id',
          '(CARD32)adaptor->surfaces[i]->surface_type_id == stuff->surface_type_id', 2)
    patch('xvmc.c', 'surface->compatible_subpictures->xvimage_ids[i] == stuff->xvimage_id',
          '(CARD32)surface->compatible_subpictures->xvimage_ids[i] == stuff->xvimage_id')
    patch('xvmc.c', 'adaptor->subpictures[i]->id == id', '(CARD32)adaptor->subpictures[i]->id == id')
    patch('xvmc.c', '   if(!(pScreenPriv = xalloc(sizeof(XvMCScreenRec))))',
          '   if(!(pScreenPriv = xcalloc(1, sizeof(XvMCScreenRec))))')
    patch('xvmc.c', '   dixSetPrivate(&pScreen->devPrivates, XvMCScreenKey, pScreenPriv);',
          '   if (!dixSetPrivate(&pScreen->devPrivates, XvMCScreenKey, pScreenPriv)) {\n'
          '       xfree(pScreenPriv); return BadAlloc;\n   }')
    patch('xvmc.c', '   pScreenPriv->patchLevel = 0;\n\n   return Success;',
          '   pScreenPriv->patchLevel = 0;\n'
          '   if (!native_extension_init()) {\n'
          '       pScreen->CloseScreen = pScreenPriv->CloseScreen;\n'
          '       dixSetPrivate(&pScreen->devPrivates, XvMCScreenKey, NULL);\n'
          '       xfree(pScreenPriv); return BadAlloc;\n   }\n\n   return Success;')
    patch('xvmc.c', '    pScreen->CloseScreen = pScreenPriv->CloseScreen;\n\n    xfree(pScreenPriv);',
          '    if (!native_retire_ready(pScreen) || native_live(pScreen)) return FALSE;\n'
          '    pScreen->CloseScreen = pScreenPriv->CloseScreen;\n'
          '    dixSetPrivate(&pScreen->devPrivates, XvMCScreenKey, NULL);\n'
          '    xfree(pScreenPriv);')
    patch('xvmc.c', '    XvMCScreenPtr pScreenPriv = XVMC_GET_PRIVATE(pScreen);\n    strncpy(',
          '    XvMCScreenPtr pScreenPriv = XVMC_GET_PRIVATE(pScreen);\n'
          '    if (!pScreenPriv || !name || !busID || !native_ready(pScreen, FALSE)) return BadAccess;\n'
          '    strncpy(')
    # Reserve native resource storage BEFORE executing a driver allocation.
    for kind, var, req, screen in (
            ('Context', 'pContext', 'context_id', 'pScreen'),
            ('Surface', 'pSurface', 'surface_id', 'pContext->pScreen'),
            ('Subpicture', 'pSubpicture', 'subpicture_id', 'pContext->pScreen')):
        alloc = f'if(!({var} = xalloc(sizeof(XvMC{kind}Rec))))'
        patch('xvmc.c', alloc,
              f'if (!LegalNewID(stuff->{req}, client)) return BadIDChoice;\n'
              f'    pointer ticket = native_reserve(client, stuff->{req}, XvMCRT{kind}, {screen});\n'
              f'    if (!ticket) return BadAlloc;\n    {alloc}')
        # Upstream has three different spellings for allocation refusal.
        if kind == 'Context':
            patch('xvmc.c', '\treturn BadAlloc;\n    }\n\n\n    pContext->pScreen',
                  '\txddx_resource_cancel(ticket); return BadAlloc;\n    }\n\n\n    pContext->pScreen')
        elif kind == 'Surface':
            patch('xvmc.c', alloc + ' \n        return BadAlloc;', alloc +
                  ' { xddx_resource_cancel(ticket); return BadAlloc; }')
    # Subpicture's allocation has no trailing space in upstream.
    patch('xvmc.c', 'if(!(pSubpicture = xalloc(sizeof(XvMCSubpictureRec))))\n        return BadAlloc;',
          'if(!(pSubpicture = xalloc(sizeof(XvMCSubpictureRec)))) {\n'
          '        xddx_resource_cancel(ticket); return BadAlloc;\n    }')
    for var in ('pContext', 'pSurface', 'pSubpicture'):
        patch('xvmc.c', f'        xfree({var});\n        return result;' if var != 'pContext' else
              f'\txfree({var});\n\treturn result;',
              f'        xddx_resource_cancel(ticket); xfree({var});\n        return result;')
    for kind, var, idfield in (('Context', 'pContext', 'context_id'),
                              ('Surface', 'pSurface', 'surface_id'),
                              ('Subpicture', 'pSubpicture', 'subpicture_id')):
        add = f'    AddResource({var}->{idfield}, XvMCRT{kind}, {var});'
        patch('xvmc.c', add, '')
        start = '    rep.type = X_Reply;\n    rep.sequenceNumber = client->sequence;\n'
        unique = start + {'Context':'    rep.width_actual', 'Surface':'    rep.length = dwords;',
                          'Subpicture':'    rep.width_actual'}[kind]
        # Context and subpicture differ at the following expression.
        if kind in ('Context', 'Subpicture'):
            unique += ' = ' + var + '->width;'
            if kind == 'Context': unique += ' '
        commit = (f'    if (!native_commit(ticket, {var}, {"pScreen" if kind == "Context" else "pContext->pScreen"})) return BadAccess;\n'
                  + ('' if kind == 'Context' else '    pContext->refcnt++;\n'))
        patch('xvmc.c', unique, commit + unique)
        old = f'    WriteToClient(client, sizeof(xvmcCreate{kind}Reply), (char*)&rep);\n    if(dwords)\n'
        old += ('      WriteToClient(client, dwords << 2, (char*)data); ' if kind == 'Context' else
                '      WriteToClient(client, dwords << 2, (char*)data);')
        patch('xvmc.c', old,
              f'    Bool delivered = native_reply(client, &rep, sizeof(rep), dwords, data, {var}->{idfield});')
    patch('xvmc.c', '    pContext->refcnt++;\n\n    return Success;',
          '    return delivered ? Success : BadAlloc;', 2)
    patch('xvmc.c', '\txfree(data);\n\n    return Success;',
          '\txfree(data);\n\n    return delivered ? Success : BadAlloc;')
    patch('xvmc.c', '\txfree(pContext);\n   }',
          '         native_retired(pContext->pScreen, pContext);\n\txfree(pContext);\n   }')
    patch('xvmc.c', '   xfree(pSurface);', '   native_retired(pContext->pScreen, pSurface);\n   xfree(pSurface);')
    patch('xvmc.c', '   xfree(pSubpict);', '   native_retired(pContext->pScreen, pSubpict);\n   xfree(pSubpict);')
    # MC4: the native resource guard invokes the original void device
    # destructor before unlinking the DIX name. Only committed reference
    # decrements and record frees remain in these complete functions.
    for kind, var in (('Context', 'pContext'), ('Surface', 'pSurface'), ('Subpicture', 'pSubpict')):
        call = (f'(*pScreenPriv->adaptors[pContext->adapt_num].Destroy{kind})({var});')
        if kind == 'Subpicture': call += ' '
        patch('xvmc.c', call, '(void)pScreenPriv; /* Device destruction completed in native resource guard. */', ident='MC4')
    # Allocation and reservation rollback also releases the private retirement
    # bookkeeping. No allocation is attempted during destruction.
    patch('xvmc.c', 'xddx_resource_cancel(ticket)', 'native_cancel(ticket)', 6, ident='MC4')
    # Reject degenerate geometry and refcount overflow before driver entry.
    patch('xvmc.c', '    if((stuff->width > surface->max_width)',
          '    if(!stuff->width || !stuff->height || (stuff->width > surface->max_width)')
    patch('xvmc.c', '    if((stuff->width > surface->subpicture_max_width)',
          '    if(!stuff->width || !stuff->height || (stuff->width > surface->subpicture_max_width)')
    patch('xvmc.c', '    pScreenPriv = XVMC_GET_PRIVATE(pContext->pScreen);',
          '    if (pContext->refcnt == 0x7fffffff) return BadAlloc;\n'
          '    pScreenPriv = XVMC_GET_PRIVATE(pContext->pScreen);', 2)
