"""Generate private typed D3D slots from the prepared, pinned Wine 9 SDK header.

Run from any directory after scripts.win32.wine9_d3d.prepare(). This writes
only d3dslots.inc; it does not build or fetch sources.
SPDX-License-Identifier: LGPL-2.1-or-later
"""
from pathlib import Path
import re
ROOT = Path(__file__).resolve().parents[3]
h=(ROOT / 'build/win32/d3d9/source/include/d3d.h').read_text()
blocks=re.findall(r'DECLARE_INTERFACE_\((\w+),\w+\)\s*\{(.*?)\n\};',h,re.S)
classes=[n for n,b in blocks]
assert len(classes)==20
ids={n:i for i,n in enumerate(classes)}
# DD generations follow the authored surface catalogue (1, 2, 3, 4, 7).
ids.update({'IDirectDrawSurface':20,'IDirectDrawSurface2':21,'IDirectDrawSurface3':22,'IDirectDrawSurface4':23,'IDirectDrawSurface7':24})
out=['/* Typed slots derived from pinned Wine 9 include/d3d.h. LGPL-2.1-or-later. */']
methods={}
for index,(cls,b) in enumerate(blocks):
    ms=re.findall(r'STDMETHOD\((\w+)\)\(THIS(?:_\s*(.*?))?\)\s*PURE;',b,re.S)
    methods[index]=ms
    out += [f'/* {cls}: typed SDK slots. */']
    for slot,(name,args) in enumerate(ms,3):
        params=[]; kinds={}; outputs={}
        for arg in args.split(',') if args else []:
            arg=' '.join(arg.split())
            m=re.match(r'(.*?)\b(\w+)$',arg); assert m,arg
            typ,var=m.groups(); typ=typ.strip()
            it=re.search(r'\b(IDirect\w+)\b',typ)
            if it:
                which=ids[it.group(1)]
                if '**' in typ.replace(' ',''):
                    outputs[var]=which; mapped='void **'
                else: kinds[var]=which; mapped='DD *'
            elif typ=='IUnknown *': mapped='void *'
            elif typ in ('REFIID','REFCLSID'): mapped='const DDGUID *'
            elif typ=='GUID *': mapped='DDGUID *'
            elif typ.startswith('LPD3D'): mapped='void *'
            elif typ=='LPDWORD' or re.fullmatch(r'D3D\w*HANDLE \*',typ): mapped='DWORD *'
            elif typ=='D3DVALUE': mapped='float'
            elif typ=='D3DVALUE *': mapped='float *'
            elif '*' in typ:
                mapped=typ if typ.replace('const ','').split(' *')[0] in ('DWORD','WORD','BOOL','void','RECT','POINT') else 'void *'
            elif typ in ('WORD','DWORD','BOOL','LONG'): mapped=typ
            else: mapped='DWORD'
            params.append((mapped,var,typ))
        sig=', '.join(['DD *c']+[t+' '+n for t,n,_ in params])
        f=f'b{index}_{name}'
        out += [f'static DDRESULT API {f}({sig}) {{','  GUARD;']
        for n in outputs:
            out += [f'  if (!{n}) return DDERR_INVALIDPARAMS;',f'  *{n} = 0;']
        if name in ('GetBackgroundDepth','GetBackgroundDepth2'):
            out += [f'  return bridge_background(c->owner,{list(outputs.values())[0]},surface,valid);','}'];continue
        if any(n=='outer' for t,n,_ in params):out+=['  if (outer) return BRIDGE_NOAGGREGATION;']
        if index==0 and name=='Initialize':
            out+=['  (void)c; (void)riid; return DDERR(5);','}'];continue
        drawing=name in ('Execute','Clear','Clear2','End') or name.startswith('Draw')
        out+=['  struct dd_bridge_call call = {0};',f'  DDRESULT r = bridge_prepare(&call,c,{index},{int(drawing)});']
        if index<4:
            fallback_args=', '.join(['c']+[n for t,n,_ in params])
            types=', '.join(['DD *']+[t for t,n,_ in params])
            out += ['  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {',
                    '    bridge_finish(&call,r);',f'    return ((DDRESULT(API *)({types}))dd_direct3d_vt[{index}][{slot}])({fallback_args});','  }']
        out+=['  if (r < 0) return bridge_finish(&call,r);']
        if index<4 and name=='CreateDevice':out += ['  if ((r = bridge_activate(&call)) < 0) return bridge_finish(&call,r == DDERR_SURFACELOST ? DDERR_OUTOFMEMORY : r);']
        if name=='NextViewport':out += ['  if (!ref || (flags != 1 && flags != 2 && flags != 4)) return bridge_finish(&call,DDERR_INVALIDPARAMS);']
        if name=='GetHandle':out += ['  if (!device || !handle) return bridge_finish(&call,DDERR_INVALIDPARAMS);']
        if index<4 and name=='CreateDevice':out += ['  if (!surface || !rclsid) return bridge_finish(&call,DDERR_INVALIDPARAMS);']
        for n,k in kinds.items():
            out += [f'  void *p_{n} = 0;',f'  if ((r = bridge_import(&call,{n},{k},&p_{n})) < 0) return bridge_finish(&call,r);']
        for n in outputs:out += [f'  void *p_{n} = 0;']
        edge=None;del_edge=None
        if name in ('SetBackgroundDepth','SetBackgroundDepth2'):edge=(1,'0','surface')
        elif name=='AddLight':edge=(2,'(uintptr_t)light->owner','light')
        elif name=='AddViewport':edge=(3,'(uintptr_t)viewport->owner','viewport')
        elif name=='SetCurrentViewport':edge=(4,'0','viewport')
        elif name=='DeleteLight':del_edge=(2,'(uintptr_t)light->owner')
        elif name=='DeleteViewport':del_edge=(3,'(uintptr_t)viewport->owner')
        if edge:
            group,key,obj=edge
            if name.startswith('Add'):out += [f'  if (!{obj}) return bridge_finish(&call,DDERR_INVALIDPARAMS);']
            out += [f'  struct dd_bridge_edge *edge = bridge_edge_new({group},{key},{obj});',
                    '  if (!edge) return bridge_finish(&call,DDERR_OUTOFMEMORY);']
        if del_edge:out += [f'  if (!{list(kinds)[0]}) return bridge_finish(&call,DDERR_INVALIDPARAMS);']
        if index==17 and name in ('BeginStateBlock','CreateStateBlock'):
            out+=['  struct dd_bridge_block *block = dd_alloc(sizeof(*block));',
                  '  if (!block) return bridge_finish(&call,DDERR_OUTOFMEMORY);']
            if name=='CreateStateBlock':out+=['  bridge_snapshot(block,call.child->textures,d3dsbType == 1 ? 255u : 0);']
        if index==17 and name=='CaptureStateBlock':
            out+=['  struct dd_bridge_block *block = bridge_block(call.child,dwBlockHandle);',
                  '  struct dd_bridge_block replacement = {0};',
                  '  if (block) bridge_snapshot(&replacement,call.child->textures,block->mask);']
        if name=='GetHandle':
            out+=['  struct dd_bridge_handle *handle_view = dd_alloc(sizeof(*handle_view));',
                  '  if (!handle_view) return bridge_finish(&call,DDERR_OUTOFMEMORY);']
        out+=['  bridge_enter(&call);']
        types=['void *']; actual=['call.private']
        for t,n,_ in params:
            if n in kinds:types+=['void *'];actual+=['p_'+n]
            elif n in outputs:types+=['void **'];actual+=['&p_'+n]
            else:types+=[t];actual+=[n]
        if index==16 and name=='GetTexture':
            out += ['  r = call.root->provider_ops->bound_texture(call.private,3,stage,&p_texture);']
        else:
            out += [f'  r = ((DDRESULT(DD_WINE_API *)({", ".join(types)}))SLOT(call.private,{slot}))({", ".join(actual)});']
        out += ['  bridge_resume(&call);']
        if edge:out+=['  if (r >= 0) bridge_edge_commit(call.child,edge); else bridge_edge_free(edge);']
        if del_edge:out += [f'  if (r >= 0) bridge_edge_delete(call.child,{del_edge[0]},{del_edge[1]});']
        for n,k in outputs.items():
            out += [f'  if (r >= 0) r = {"bridge_export_borrowed" if name == "NextViewport" else "bridge_export"}(&call,p_{n},{k},{n});',f'  else bridge_private_release(call.root,p_{n});']
            if name=='CreateDevice':out += [f'  if (r >= 0 && *{n}) bridge_replace(&((struct dd_d3d_child *)((DD *)*{n})->owner)->target,surface);']
        if name=='SetRenderTarget':out+=['  if (r >= 0) bridge_replace(&call.child->target,surface);']
        if name=='SetTexture' and index==17:
            n='surface' if 'surface' in kinds else 'texture'
            out+=['  if (r >= 0 && stage < BRIDGE_STAGES) {',
                  f'    DD *effective = {n} && (((struct dd_surface *){n}->owner)->caps & DDSCAPS_TEXTURE) ? {n} : 0;',
                  '    struct dd_bridge_block *b = call.child->recording;',
                  '    if (b) { bridge_replace(&b->textures[stage],effective); b->mask |= 1u << stage; }',
                  '    else bridge_replace(&call.child->textures[stage],effective);','  }']
        if index==17 and name=='BeginStateBlock':out+=['  if (r >= 0) call.child->recording = block; else bridge_block_free(block);']
        if index==17 and name=='EndStateBlock':out+=['  struct dd_bridge_block *b = call.child->recording;',
                '  if (r >= 0 && b) { call.child->recording = 0; b->handle = *lpdwBlockHandle; b->next = call.child->blocks; call.child->blocks = b; }',
                '  else if (r == DDERR_OUTOFMEMORY) { call.child->recording = 0; bridge_block_free(b); }']
        if index==17 and name=='CreateStateBlock':out+=['  if (r >= 0) { block->handle = *lpdwBlockHandle; block->next = call.child->blocks; call.child->blocks = block; }',
                                                                   '  else bridge_block_free(block);']
        if index==17 and name=='CaptureStateBlock':out += ['  if (r >= 0 && block) {',
            '    for (DWORD i = 0; i < BRIDGE_STAGES; i++) { DD *old = block->textures[i]; block->textures[i] = replacement.textures[i]; replacement.textures[i] = old; }','  }',
            '  for (DWORD i = 0; i < BRIDGE_STAGES; i++) if (replacement.textures[i]) dd_release(replacement.textures[i]);']
        if index==17 and name=='ApplyStateBlock':out += ['  struct dd_bridge_block *b = bridge_block(call.child,dwBlockHandle);',
            '  if (r >= 0 && b) for (DWORD i = 0; i < BRIDGE_STAGES; i++) if (b->mask & (1u << i)) bridge_replace(&call.child->textures[i],b->textures[i]);']
        if index==17 and name=='DeleteStateBlock':out += ['  if (r >= 0) {',
            '    struct dd_bridge_block **p = &call.child->blocks; while (*p && (*p)->handle != dwBlockHandle) p = &(*p)->next;',
            '    struct dd_bridge_block *b = *p; if (b) { *p = b->next; bridge_block_free(b); }','  }']
        if name=='GetHandle':out+=['  if (r >= 0) {',
            '    struct dd_d3d_child *device_view = device->owner;',
            '    handle_view->handle = *handle; handle_view->object = c;',
            '    struct dd_bridge_handle **p = &device_view->handles;',
            '    while (*p && (*p)->handle != *handle) p = &(*p)->next;',
            '    struct dd_bridge_handle *old = *p; handle_view->next = old ? old->next : 0; *p = handle_view; dd_free(old);',
            '  } else dd_free(handle_view);']
        if name=='SetTexture' and index==16:out+=['  if (r >= 0 && stage < BRIDGE_STAGES) r = bridge_binding(&call,stage);']
        if name=='SetRenderState' and index in (15,16):out+=['  if (r >= 0 && dwRenderStateType == 1) r = bridge_binding(&call,0);']
        if name=='SwapTextureHandles':out+=['  if (r >= 0) for (struct dd_bridge_handle *h = call.child->handles; h; h = h->next) {',
            '    if (h->object->owner == tex1->owner) h->object = tex2;',
            '    else if (h->object->owner == tex2->owner) h->object = tex1;','  }']
        if name=='Execute':out+=['  if (r >= 0) r = bridge_binding(&call,0);']
        if drawing:out+=['  if (r >= 0) bridge_writes(call.render);']
        if name=='Load':
            if index in (8,9):out+=['  if (r >= 0) { dd_provider_written(c->owner); bridge_load_metadata(c->owner,texture ? texture->owner : 0,0); }']
            elif index==17:out+=['  if (r >= 0 && dst_surface) { dd_provider_written(dst_surface->owner); bridge_load_metadata(dst_surface->owner,src_surface ? src_surface->owner : 0,1); }']
        out+=['  return bridge_finish(&call,r);','}']
# Tables roots and textures exported, other tables private.
for ix,(cl,b) in enumerate(blocks):
    common='dd_query, dd_add, dd_release' if ix<4 or ix in (8,9) else 'bridge_query, dd_add, dd_release'
    entries=common+', '+', '.join(f'b{ix}_{n}' for n,a in methods[ix])
    if ix<4 or ix in (8,9): continue
    out += [f'static const void *const bridge_vt_{ix}[] = {{{entries}}};']
for table,indices,width in [('dd_bridge_root_vt',range(4),12),('dd_bridge_texture_vt',range(8,10),8)]:
    out += [f'const void *const {table}[{len(indices)}][{width}] = {{']
    for ix in indices:out+=['  {dd_query, dd_add, dd_release, '+', '.join(f'b{ix}_{n}' for n,a in methods[ix])+'},']
    out+=['};']
out+=['static const void *const *const bridge_tables[20] = {']
for ix in range(20):out += ['  '+(f'dd_bridge_root_vt[{ix}]' if ix<4 else f'dd_bridge_texture_vt[{ix-8}]' if ix in (8,9) else f'bridge_vt_{ix}')+',']
out+=['};','static const DDGUID bridge_iids[20] = {']
for cl in classes:
    parts=re.search(r'DEFINE_GUID\(IID_'+cl+r',\s*([^;]+)\);',h).group(1).split(',')
    parts=[p.strip() for p in parts];out+=['  {'+', '.join(parts[:3])+', {'+', '.join(parts[3:])+'}},']
out+=['};']
Path(__file__).with_name('d3dslots.inc').write_text('\n'.join(out)+'\n')
print(classes, sum(len(m) for m in methods.values()))
