/* Copied application/file binding to the whole upstream XvMC functions.
 * No MPEG, overlay, allocation-layout or resource-lifetime algorithm here.
 * Included once by chrome_port.c; private to its existing server instance.
 * SPDX-License-Identifier: MIT */
struct chrome_application {
    ClientRec client;
    struct chrome_port *port;
    uint64_t generation;
    uint32_t pid, next;
    bool busy;
    /* Endpoints whose DDX context already retired during a failed creation
     * while DIX kept the name (review r1 finding 9b): no cPriv owns them. */
    struct chrome_xvmc_connection *orphans;
    bool orphans_pro;
    struct chrome_dri_release *dri_released;
    struct chrome_application *next_session;
};
bool chrome_port_application_busy(const struct chrome_port *p) { return p && p->applications; }
static int live(struct chrome_port *);
static int work_begin(struct chrome_port *);
static int work_end(struct chrome_port *, int);
static bool release_ready(ScrnInfoPtr);
static bool application_authorize(void *ctx, uint64_t generation, bool retirement)
{
    struct chrome_port *p = ctx;
    bool retirement_scope=retirement && p && p->retiring && p->server && p->server->recovering &&
        p->platform->lease_valid(p->platform->services.ctx,p->generation);
    if ((!retirement_scope && live(p)) || p->generation != generation || !p->server->current ||
        p->server->state == XDDX_BORROWED_3D || p->server->fault) return false;
    ScrnInfoPtr s = p->server->current->scrn;
    /* CloseScreen has already restored the firmware and cleared vtSema
     * when the shared server unbinds its empty resource provider. The same
     * generation/whole-owner stop proof still controls that retirement. */
    if(retirement)return release_ready(s);
    return p->server->state==XDDX_ACTIVE && s->vtSema && viaNativeScreenReady(s);
}
static int application_error(int status)
{
    return status == Success ? 0 : status == BadAlloc ? -12 :
        status == BadAccess ? -13 : -22;
}
static XID application_id(struct chrome_application *a, uint32_t name)
{
    return name && !(name & ~RESOURCE_ID_MASK) ?
        ((XID)a->client.index << CLIENTOFFSET) | name : 0;
}
static int application_protocol(struct chrome_application *a, void *request, unsigned bytes,
                                 void *reply, unsigned capacity, unsigned *written)
{
    unsigned char *header = request;
    ExtensionEntry *extension = CheckExtension(XvMCName);
    if (!extension) return -95;
    header[0] = extension->base;
    return application_error(xddx_extension_dispatch(&a->client, request, bytes, reply, capacity, written));
}
static int application_client_protocol(void *ctx,void *request,unsigned bytes,void *reply,unsigned capacity,unsigned *written)
{ return application_protocol(ctx,request,bytes,reply,capacity,written); }
/* XAllocID: names come from the session's one X11 resource range. */
static XID application_client_alloc_id(void *ctx)
{
    struct chrome_application *a=ctx;
    return a->next<=RESOURCE_ID_MASK ? application_id(a,a->next++) : 0;
}
static struct chrome_dri_release *application_client_reserve_dri(void *ctx,XID id)
{
    (void)ctx;
    struct chrome_dri_release *r=xalloc(sizeof(*r));
    if(r)*r=(struct chrome_dri_release){NULL,id};
    return r;
}
static bool application_client_release_dri(void *ctx,struct chrome_dri_release *r)
{
    struct chrome_application *a=ctx;
    r->next=a->dri_released;a->dri_released=r;
    return true;
}
/* X.Org processes the client's asynchronous XF86DRIDestroyContext after the
 * XvMC request that retired the context: complete the ones sent inside its
 * guard (ProcXF86DRIDestroyContext's DRIDestroyContext). FALSE while one is
 * still listed. */
static bool application_dri_complete(struct chrome_application *a)
{
    ScreenPtr screen=a->port->server->current ? a->port->server->current->scrn->pScreen : NULL;
    for(struct chrome_dri_release **link=&a->dri_released;*link;){
        struct chrome_dri_release *r=*link;
        if(screen)DRIDestroyContext(screen,r->id);
        if(xddx_dri1_context_listed(r->id)){link=&r->next;continue;}
        *link=r->next;xfree(r);
    }
    return !a->dri_released;
}
static bool application_client_ready(void *ctx)
{
    struct chrome_application *a=ctx;
    /* fx-recland: inside chrome_port_application_retire (fx-chromerec
     * Part 4: clients destroyable after a failure) the server is
     * recovering, so live() refuses. The fx-chromefin Part 8 endpoint's own
     * retirement then takes application_authorize's retirement scope (the
     * port retiring, the server recovering, the lease valid) and its
     * gpu_quiesce proof (release_ready). Outside that scope nothing changes. */
    bool retiring=a && a->port && a->port->retiring;
    return a && (retiring || !live(a->port)) && a->generation==a->port->generation &&
        (xddx_client_active(&a->client) || xddx_client_closing(&a->client)) &&
        application_authorize(a->port,a->generation,retiring);
}
static int application_client_child(struct chrome_application *a,ScrnInfoPtr scrn,
                                    XID id,XID parent,const struct ciuki_drm_xvmc *r)
{
    VIAPtr via=VIAPTR(scrn);ViaXvMCContextPriv *p=NULL;
    for(unsigned i=0;i<VIA_XVMC_MAX_CONTEXTS;i++)if(via->xvmc.contexts[i]==parent)p=via->xvmc.cPrivs[i];
    if(!p || !p->native_connection || !application_client_ready(a))return -13;
    void *child=NULL;bool sub=r->operation==CIUKI_XVMC_CREATE_SUBPICTURE;
    int e=(p->native_client_pro?chrome_xvmc_pro_child:chrome_xvmc_normal_child)
        (p->native_connection,id,sub,r->width,r->height,r->format,&child);
    if(e)return e;
    for(unsigned i=0;i<VIA_XVMC_MAX_SURFACES;i++)if(via->xvmc.surfaces[i]==id && via->xvmc.sPrivs[i]){
        via->xvmc.sPrivs[i]->native_client_child=child;
        via->xvmc.sPrivs[i]->native_child_pro=p->native_client_pro;
        return 0;
    }
    return -13;
}
static int application_open(struct chrome_port *p, uint32_t pid, struct chrome_application **out)
{
    ScrnInfoPtr scrn = p->server->current->scrn;
    struct xddx_screen *screen = p->server->current;
    VIAPtr via = VIAPTR(scrn);
    if (!pid || via->directRenderingType != DRI_1 || !via->native_dri_borrowed) return -13;
    struct chrome_application *a = xcalloc(1, sizeof(*a));
    if (!a) return -12;
    if (!screen->xvmc) {
        int e = xddx_xvmc_bind(scrn->pScreen, p->generation, application_authorize, p);
        if (e) { xfree(a); return e; }
    }
    if (!via->XvMCEnabled) ViaInitXVMC(scrn->pScreen);
    if (!via->XvMCEnabled) { xfree(a); return -95; }
    for (unsigned index = 1; index < 256; index++) {
        a->client.index = index;
        if (InitClientResources(&a->client)) {
            a->port = p; a->generation = p->generation; a->pid = pid; a->next = 1;
            *out = a;
            a->next_session=p->clients;p->clients=a;
            p->applications++;
            return 0;
        }
    }
    xfree(a);
    return -12;
}
/* Names are never reused in a file lifetime. Allocation exhaustion is the
 * original X11 21-bit namespace, not a feature-specific resource cap. */
static int application_create(struct chrome_application *a, ScrnInfoPtr scrn,
                               struct ciuki_drm_xvmc *r)
{
    if (a->next > RESOURCE_ID_MASK || r->object) return -22;
    uint32_t name = a->next++;
    XID id = application_id(a, name), parent = application_id(a, r->context);
    unsigned char reply[32 + sizeof(ViaXvMCCreateContextRec)]; unsigned written = 0;
    int e;
    if (r->operation == CIUKI_XVMC_CREATE_CONTEXT) {
        if (!r->width || !r->height || r->width > 65520 || r->height > 65520 || r->src_x<0 || r->src_y<0) return -22;
        xvmcCreateContextReq q = {.length=sizeof(q)/4, .xvmcReqType=xvmc_CreateContext,
            .context_id=id, .port=xddx_xvmc_port(scrn->pScreen, r->src_x, r->src_y), .surface_type_id=r->format,
            .width=(r->width+15)&~15u, .height=(r->height+15)&~15u, .flags=r->flags};
        if (!q.port) return -95;
        struct chrome_xvmc_client_transport t={scrn,&a->client,a,application_client_protocol,application_client_ready,
            application_client_alloc_id,application_client_reserve_dri,application_client_release_dri};
        struct chrome_xvmc_connection *connection=NULL;
        VIAPtr via=VIAPTR(scrn);
        bool pro=via->ChipId==PCI_CHIP_VT3259 || via->ChipId==PCI_CHIP_VT3364;
        e=pro ? chrome_xvmc_pro_create(&t,id,q.port,r->format,r->width,r->height,r->flags,&connection) :
                chrome_xvmc_normal_create(&t,id,q.port,r->format,r->width,r->height,r->flags,&connection);
        bool attached=false;
        for(unsigned i=0;i<VIA_XVMC_MAX_CONTEXTS;i++)if(via->xvmc.contexts[i]==id && via->xvmc.cPrivs[i]){
            via->xvmc.cPrivs[i]->native_connection=connection;
            via->xvmc.cPrivs[i]->native_client_pro=pro;
            attached=true;
        }
        if(connection && !attached) {
            *(pro?chrome_xvmc_pro_link:chrome_xvmc_normal_link)(connection)=a->orphans;
            a->orphans=connection;a->orphans_pro=pro;
        }
    } else if (r->operation == CIUKI_XVMC_CREATE_SURFACE) {
        if (!parent) return -22;
        xvmcCreateSurfaceReq q = {.length=sizeof(q)/4, .xvmcReqType=xvmc_CreateSurface,
            .surface_id=id, .context_id=parent};
        e = application_client_child(a,scrn,id,parent,r);
    } else {
        if (!parent || !r->width || !r->height || r->width > 65535 || r->height > 65535) return -22;
        xvmcCreateSubpictureReq q = {.length=sizeof(q)/4, .xvmcReqType=xvmc_CreateSubpicture,
            .subpicture_id=id, .context_id=parent, .xvimage_id=r->format, .width=r->width, .height=r->height};
        e = application_client_child(a,scrn,id,parent,r);
    }
    /* The complete original protocol handlers own rollback and checked
     * retirement. Private replies (addresses/BO offsets) stay in the kernel. */
    if (!e) r->object = name;
    return e;
}
static int application_destroy(struct chrome_application *a, struct ciuki_drm_xvmc *r)
{
    XID id = application_id(a, r->object);
    if (!id) return -22;
    /* All three pinned destroy requests have the same header/name layout. */
    xvmcDestroyContextReq q = {.length=sizeof(q)/4, .context_id=id,
        .xvmcReqType=r->operation==CIUKI_XVMC_DESTROY_CONTEXT ? xvmc_DestroyContext :
            r->operation==CIUKI_XVMC_DESTROY_SURFACE ? xvmc_DestroySurface : xvmc_DestroySubpicture};
    unsigned used = 0;
    int e = application_protocol(a, &q, sizeof(q), NULL, 0, &used);
    if (!application_dri_complete(a) && !e) e = -16;
    return e;
}
static bool application_coordinates(const struct ciuki_drm_xvmc *r)
{
    return r->src_x >= -32768 && r->src_x <= 32767 && r->src_y >= -32768 && r->src_y <= 32767 &&
        r->dst_x >= -32768 && r->dst_x <= 32767 && r->dst_y >= -32768 && r->dst_y <= 32767 &&
        r->src_width <= 65535 && r->src_height <= 65535 && r->dst_width <= 65535 && r->dst_height <= 65535;
}
static int application_query(struct chrome_application *a, ScrnInfoPtr scrn,
                              struct ciuki_drm_xvmc *r, void *data, unsigned bytes)
{
    if(bytes<32 || r->src_x<0 || r->src_y<0)return -22;
    unsigned used=0;int error;
    if(r->operation==CIUKI_XVMC_QUERY_VERSION) {
        xvmcQueryVersionReq q={.length=sizeof(q)/4,.xvmcReqType=xvmc_QueryVersion};
        error=application_protocol(a,&q,sizeof(q),data,bytes,&used);
    } else {
        XID port=xddx_xvmc_port(scrn->pScreen,r->src_x,r->src_y);
        if(!port)return -22;
        if(r->operation==CIUKI_XVMC_LIST_SURFACES) {
            xvmcListSurfaceTypesReq q={.length=sizeof(q)/4,.xvmcReqType=xvmc_ListSurfaceTypes,.port=port};
            error=application_protocol(a,&q,sizeof(q),data,bytes,&used);
        } else {
            xvmcListSubpictureTypesReq q={.length=sizeof(q)/4,.xvmcReqType=xvmc_ListSubpictureTypes,
                .port=port,.surface_type_id=r->format};
            error=application_protocol(a,&q,sizeof(q),data,bytes,&used);
        }
        if(!error && used>=32)memcpy(&r->count,(char *)data+8,sizeof(r->count));
    }
    return error;
}
static int application_decode(struct chrome_application *a, ScrnInfoPtr scrn,
                               const struct ciuki_drm_xvmc *r, const void *payload, unsigned bytes)
{
    if (!r->count || bytes < sizeof(struct ciuki_xvmc_mpeg) ||
        r->count > (bytes-sizeof(struct ciuki_xvmc_mpeg))/sizeof(struct ciuki_xvmc_slice)) return -22;
    size_t prefix = sizeof(struct ciuki_xvmc_mpeg) + r->count*sizeof(struct ciuki_xvmc_slice);
    struct via_native_xvmc_slice *slices = xcalloc(r->count, sizeof(*slices));
    if (!slices) return -12;
    XvMCMpegControl control;
    _Static_assert(sizeof(control)==sizeof(struct ciuki_xvmc_mpeg), "MPEG wire layout");
    memcpy(&control, payload, sizeof(control));
    int error = -22;
    for (unsigned i=0; i<r->count; i++) {
        struct ciuki_xvmc_slice s;
        memcpy(&s, (const char *)payload+sizeof(control)+i*sizeof(s), sizeof(s));
        if (s.offset < prefix || s.offset > bytes || !s.bytes || s.bytes > bytes-s.offset || s.code > 256) goto done;
        slices[i] = (struct via_native_xvmc_slice){(const char *)payload+s.offset, s.bytes, s.code!=0, s.code-1};
    }
    error = viaNativeXvMCDecode(scrn, &a->client, application_id(a,r->object), application_id(a,r->past),
        application_id(a,r->future), &control, NULL, slices, r->count);
done:
    xfree(slices); return error;
}
static int application_present(struct chrome_application *a, ScrnInfoPtr scrn,
                                const struct ciuki_drm_xvmc *r, const struct chrome_application_clip *clip)
{
    if (!clip || (clip->count && !clip->boxes) || !application_coordinates(r)) return -13;
    ScreenPtr screen = scrn->pScreen;
    PixmapPtr root = screen->GetScreenPixmap ? screen->GetScreenPixmap(screen) : NULL;
    if (!root || clip->width > 32767 || clip->height > 32767) return -22;
    int64_t x=(int64_t)clip->x+r->dst_x, y=(int64_t)clip->y+r->dst_y;
    if (x<-32768 || y<-32768 || x+(int64_t)r->dst_width>32767 || y+(int64_t)r->dst_height>32767) return -22;
    RegionRec region; REGION_NULL(screen, &region);
    int error = -22;
    for (unsigned i=0; i<clip->count; i++) {
        const int32_t *b=clip->boxes[i];
        if (b[0]<0 || b[1]<0 || b[2]<=b[0] || b[3]<=b[1] ||
            b[2]>root->drawable.width || b[3]>root->drawable.height ||
            b[0]<clip->x || b[1]<clip->y || (int64_t)b[2]>clip->x+(int64_t)clip->width ||
            (int64_t)b[3]>clip->y+(int64_t)clip->height) goto done;
        BoxRec box={b[0],b[1],b[2],b[3]}; RegionRec piece; REGION_INIT(screen,&piece,&box,1);
        Bool ok=REGION_UNION(screen,&region,&region,&piece); REGION_UNINIT(screen,&piece);
        if (!ok || REGION_NAR(&region)) { error=-12; goto done; }
    }
    struct via_native_xvmc_present p={r->src_x,r->src_y,x,y,r->src_width,r->src_height,
        r->dst_width,r->dst_height,r->flags};
    error=viaNativeXvMCPresent(scrn,&a->client,application_id(a,r->object),application_id(a,r->past),root,&region,&p);
done:
    REGION_UNINIT(screen,&region); return error;
}
static int application_call(struct chrome_application *a, struct ciuki_drm_xvmc *r,
                            void *data, unsigned bytes, const struct chrome_application_clip *clip)
{
    ScrnInfoPtr scrn=a->port->server->current->scrn;
    XID id=application_id(a,r->object), parent=application_id(a,r->context);
    int value=0, error;
    switch (r->operation) {
    case CIUKI_XVMC_QUERY_VERSION: case CIUKI_XVMC_LIST_SURFACES: case CIUKI_XVMC_LIST_SUBPICTURES:
        return application_query(a,scrn,r,data,bytes);
    case CIUKI_XVMC_CREATE_CONTEXT: case CIUKI_XVMC_CREATE_SURFACE: case CIUKI_XVMC_CREATE_SUBPICTURE:
        return bytes ? -22 : application_create(a,scrn,r);
    case CIUKI_XVMC_DESTROY_CONTEXT: case CIUKI_XVMC_DESTROY_SURFACE: case CIUKI_XVMC_DESTROY_SUBPICTURE:
        return bytes ? -22 : application_destroy(a,r);
    case CIUKI_XVMC_DECODE: return application_decode(a,scrn,r,data,bytes);
    case CIUKI_XVMC_MATRIX: {
        XvMCQMatrix matrix;
        _Static_assert(sizeof(matrix)==sizeof(struct ciuki_xvmc_matrix), "matrix wire layout");
        if (bytes!=sizeof(matrix)) return -22;
        memcpy(&matrix,data,sizeof(matrix));
        return viaNativeXvMCLoadQMatrix(scrn,&a->client,parent,&matrix);
    }
    case CIUKI_XVMC_CLEAR:
        return bytes || !application_coordinates(r) ? -22 : viaNativeXvMCClear(scrn,&a->client,id,
            r->dst_x,r->dst_y,r->dst_width,r->dst_height,r->flags);
    case CIUKI_XVMC_COMPOSITE: {
        if (!application_coordinates(r)) return -22;
        struct via_native_xvmc_image image={data,bytes,0,r->flags,r->width,r->height,r->format};
        return viaNativeXvMCComposite(scrn,&a->client,id,&image,r->src_x,r->src_y,
            r->src_width,r->src_height,r->dst_x,r->dst_y);
    }
    case CIUKI_XVMC_PALETTE: return viaNativeXvMCPalette(scrn,&a->client,id,data,bytes);
    case CIUKI_XVMC_BLEND: {
        if (bytes || !application_coordinates(r)) return -22;
        struct via_native_xvmc_blend b={r->src_x,r->src_y,r->dst_x,r->dst_y,
            r->src_width,r->src_height,r->dst_width,r->dst_height};
        return viaNativeXvMCBlend(scrn,&a->client,application_id(a,r->future),id,application_id(a,r->past),&b);
    }
    case CIUKI_XVMC_PRESENT: return bytes ? -22 : application_present(a,scrn,r,clip);
    case CIUKI_XVMC_HIDE: return bytes ? -22 : viaNativeXvMCHide(scrn,&a->client,id,application_id(a,r->past));
    case CIUKI_XVMC_STATUS:
        if (bytes || r->format>1) return -22;
        error=viaNativeXvMCStatus(scrn,&a->client,id,r->format,&value);
        if (!error) r->result=value;
        return error;
    case CIUKI_XVMC_ATTRIBUTES: {
        struct via_native_xvmc_attribute attributes[VIA_NUM_XVMC_ATTRIBUTES]; unsigned count=0;
        if (bytes<VIA_NUM_XVMC_ATTRIBUTES*sizeof(struct ciuki_xvmc_attribute)) return -22;
        error=viaNativeXvMCAttributes(scrn,&a->client,parent,attributes,VIA_NUM_XVMC_ATTRIBUTES,&count);
        if (!error) {
            for (unsigned i=0;i<count;i++) {
                struct ciuki_xvmc_attribute attr={attributes[i].atom,attributes[i].flags,attributes[i].minimum,attributes[i].maximum,{0}};
                memcpy(attr.name,attributes[i].name,sizeof(attr.name));
                memcpy((char *)data+i*sizeof(attr),&attr,sizeof(attr));
            }
            r->count=count;
        }
        return error;
    }
    case CIUKI_XVMC_SET_ATTRIBUTE:
        return bytes ? -22 : viaNativeXvMCSetAttribute(scrn,&a->client,parent,r->flags,r->result);
    case CIUKI_XVMC_GET_ATTRIBUTE:
        if (bytes) return -22;
        error=viaNativeXvMCGetAttribute(scrn,&a->client,parent,r->flags,&value);
        if (!error) r->result=value;
        return error;
    case CIUKI_XVMC_COPY:
        if (r->format>1 || r->count>1) return -22;
        return viaNativeXvMCCopy(scrn,&a->client,id,r->count,r->flags,data,bytes,r->format);
    default: return -95;
    }
}
int chrome_port_application(struct chrome_port *p, struct chrome_application **session, uint32_t pid,
                            struct ciuki_drm_xvmc *r, void *data, unsigned bytes,
                            const struct chrome_application_clip *clip)
{
    if (!session || !pid || !r || r->version!=CIUKI_XVMC_VERSION || r->reserved ||
        bytes!=r->bytes || (bytes && !data) ||
        ((r->object|r->context|r->past|r->future)&~RESOURCE_ID_MASK)) return -22;
    int e=live(p); if (e) return e;
    struct chrome_application *a=*session;
    if (a && (a->port!=p || a->pid!=pid || a->generation!=p->generation ||
        a->busy || !xddx_client_active(&a->client))) return -13;
    e=work_begin(p); if (e) return e;
    if (!a) {
        e=application_open(p,pid,&a);
        if (e) return work_end(p,e);
        *session=a;
    }
    a->busy=true;
    struct ciuki_drm_xvmc staged=*r;
    e=application_call(a,&staged,data,bytes,clip);
    if(!e && r->operation==CIUKI_XVMC_PRESENT)p->application_video=true;
    a->busy=false;
    e=work_end(p,e);
    if (!e && !live(p)) *r=staged;
    else if (!e) e=-116;
    return e;
}
static int application_close_core(struct chrome_port *p, struct chrome_application *a, uint32_t pid)
{
    if (!a) return 0;
    int e=p && p->retiring && p->platform->lease_valid(p->platform->services.ctx,p->generation) ? 0 : live(p);
    if (e) return e;
    if (a->port!=p || a->pid!=pid || a->generation!=p->generation || a->busy) return -13;
    e=p->retiring ? 0 : work_begin(p); if (e) return e;
    /* Unattached endpoints retire first, while the client still authorizes
     * their transport; a refused one keeps the session for a retry. */
    while(a->orphans) {
        struct chrome_xvmc_connection *c=a->orphans,
            *next=*(a->orphans_pro?chrome_xvmc_pro_link:chrome_xvmc_normal_link)(c);
        if((a->orphans_pro?chrome_xvmc_pro_destroy:chrome_xvmc_normal_destroy)(c))
            return p->retiring ? -16 : work_end(p,-16); /* fx-recland: a retirement scope took no work_begin */
        a->orphans=next;
    }
    FreeClientResources(&a->client);
    bool retained=!application_dri_complete(a) ||
        xddx_client_active(&a->client) || xddx_client_closing(&a->client);
    if(!retained && p->applications==1 && p->application_video) {
        /* Return the original overlay cache too, so a later Mesa OPEN can
         * claim its original heap. StopVideo(TRUE) owns the actual hide,
         * decoder/HQV waits and complete upstream surface destruction. */
        ScrnInfoPtr scrn=p->server->current->scrn;
        VIAPtr via=VIAPTR(scrn);
        if(via->xvmc.nContexts || via->xvmc.nSurfaces) retained=true;
        else {
            struct xddx_screen *screen=p->server->current;
            for(int i=0;i<screen->adaptor_count && !retained;i++)
                for(int port=0;port<screen->adaptors[i]->nPorts && !retained;port++)
                    retained=xddx_xv_stop(scrn->pScreen,i,port)!=0;
            if(!retained && viaNativeVideoReady(via))p->application_video=false;
            else retained=true;
        }
    }
    e=p->retiring ? (retained ? -16 : 0) : work_end(p,retained?-16:0);
    if (!e) {
        struct chrome_application **at=&p->clients;
        while (*at && *at!=a) at=&(*at)->next_session;
        if (*at) *at=a->next_session;
        p->applications--; xfree(a);
    }
    return e;
}
int chrome_port_application_close(struct chrome_port *p, struct chrome_application *a, uint32_t pid)
{
    if (!a) return 0;
    if (!p || !p->server || !p->server->recovery_failed) return application_close_core(p,a,pid);
    return chrome_port_application_retire(p,a,pid);
}
int chrome_port_application_retire(struct chrome_port *p, struct chrome_application *a, uint32_t pid)
{
    if (!a) return 0;
    if (!p || !p->server) return -22;
    struct xddx *server=p->server;
    if (server->recovering || p->retiring || !server->current ||
        !p->platform->services.gpu_quiesce || p->platform->services.gpu_quiesce(p->platform->services.ctx)) return -16;
    int e=xddx_dri1_recover_lock(server);
    if (e) return e;
    const char *fault=server->fault;
    enum xddx_state state=server->state;
    server->fault=NULL;server->recovering=server->retiring_failed=true;
    server->state=XDDX_ACTIVE;p->retiring=true;
    e=application_close_core(p,a,pid);
    p->retiring=false;server->recovering=server->retiring_failed=false;
    server->state=state;
    if (!server->fault) server->fault=fault;
    return e;
}
