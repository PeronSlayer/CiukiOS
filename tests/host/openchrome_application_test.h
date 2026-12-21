/* Complete copied frontend transaction against the actual master/module.
 * Shared by native-port and authenticated-file compositions. No decoder
 * pixel model: subpicture copy/clear pixels have independent oracles.
 * SPDX-License-Identifier: MIT */
typedef int (*application_exchange)(void *, struct ciuki_drm_xvmc *, void *, unsigned);
static void application_exercise(application_exchange call, void *ctx)
{
    uint8_t discovery[512]={0};
    struct ciuki_drm_xvmc query={.version=1,.operation=CIUKI_XVMC_QUERY_VERSION,.bytes=sizeof(discovery)};
    assert(!call(ctx,&query,discovery,sizeof(discovery)) && discovery[0]==1);
    query.operation=CIUKI_XVMC_LIST_SURFACES;
    assert(!call(ctx,&query,discovery,sizeof(discovery)) && query.count);
    query.operation=CIUKI_XVMC_LIST_SUBPICTURES;query.format=FOURCC_YV12;
    assert(!call(ctx,&query,discovery,sizeof(discovery)) && query.count==2);
    struct ciuki_drm_xvmc r={.version=CIUKI_XVMC_VERSION,.operation=CIUKI_XVMC_CREATE_CONTEXT,
        .width=64,.height=64,.format=FOURCC_YV12};
    assert(!call(ctx,&r,NULL,0));uint32_t parent=r.object;assert(parent && parent<=RESOURCE_ID_MASK);
    /* Native DRI uses resume/pause, never the select loop's DRI handlers. */
    assert(!xddx_current->event_handlers);
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_CREATE_SURFACE,.context=parent};
    assert(!call(ctx,&r,NULL,0));uint32_t surface=r.object;assert(surface && surface!=parent);
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_CREATE_SUBPICTURE,
        .context=parent,.width=64,.height=64,.format=FOURCC_IA44};
    assert(!call(ctx,&r,NULL,0));uint32_t sub=r.object;assert(sub && sub!=surface);
    uint8_t bytes[64];memset(bytes,0xa5,sizeof(bytes));
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_COPY,.object=sub,
        .format=1,.count=1,.bytes=sizeof(bytes)};
    assert(!call(ctx,&r,bytes,sizeof(bytes)));
    memset(bytes,0,sizeof(bytes));r.format=0;
    assert(!call(ctx,&r,bytes,sizeof(bytes)));
    for(unsigned i=0;i<sizeof(bytes);i++)assert(bytes[i]==0xa5);
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_CLEAR,.object=sub,
        .dst_width=64,.dst_height=1,.flags=0x5a};
    assert(!call(ctx,&r,NULL,0));
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_COPY,.object=sub,.count=1,.bytes=sizeof(bytes)};
    assert(!call(ctx,&r,bytes,sizeof(bytes)));
    for(unsigned i=0;i<sizeof(bytes);i++)assert(bytes[i]==0x5a);
    memset(bytes,0x39,sizeof(bytes));
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_COMPOSITE,.object=sub,
        .width=64,.height=1,.format=FOURCC_IA44,.flags=64,.src_width=64,.src_height=1,.bytes=sizeof(bytes)};
    assert(!call(ctx,&r,bytes,sizeof(bytes)));
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_COPY,.object=sub,.count=1,.bytes=sizeof(bytes)};
    memset(bytes,0,sizeof(bytes));assert(!call(ctx,&r,bytes,sizeof(bytes)));
    for(unsigned i=0;i<sizeof(bytes);i++)assert(bytes[i]==0x39);
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_PALETTE,.object=sub,.bytes=48};
    assert(!call(ctx,&r,bytes,48));
    struct ciuki_xvmc_matrix matrix={.load_non_intra=1};memset(matrix.non_intra,0x1f,64);
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_MATRIX,.context=parent,.bytes=sizeof(matrix)};
    assert(!call(ctx,&r,&matrix,sizeof(matrix)));
    struct { struct ciuki_xvmc_mpeg control; struct ciuki_xvmc_slice slice; uint8_t data[7]; } frame={
        .control={.picture_structure=XVMC_FRAME_PICTURE,.picture_coding_type=XVMC_I_PICTURE,
            .mpeg_coding=XVMC_MPEG_2,.flags=XVMC_PROGRESSIVE_SEQUENCE},
        .slice={.offset=48,.bytes=7,.code=0x18},.data={0x21,0x43,0x65,0x87,0x10,0x32,0x54}};
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_DECODE,.object=surface,
        .bytes=sizeof(frame),.count=1};
    unsigned commands=decoder_commands;assert(!call(ctx,&r,&frame,sizeof(frame)) && decoder_commands>commands);
    unsigned held=active_claims();commands=decoder_commands;
    frame.slice.offset=47;assert(call(ctx,&r,&frame,sizeof(frame))==-22);
    frame.slice.offset=48;frame.slice.bytes=100;assert(call(ctx,&r,&frame,sizeof(frame))==-22);
    frame.slice.bytes=7;frame.slice.code=257;assert(call(ctx,&r,&frame,sizeof(frame))==-22);
    frame.slice.code=0x18;r.past=RESOURCE_ID_MASK+1;assert(call(ctx,&r,&frame,sizeof(frame))==-22);
    r.past=0;r.count=UINT32_MAX;assert(call(ctx,&r,&frame,sizeof(frame))==-22);
    assert(decoder_commands==commands && active_claims()==held);
    struct ciuki_xvmc_attribute attrs[VIA_NUM_XVMC_ATTRIBUTES];memset(attrs,0xcc,sizeof(attrs));
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_ATTRIBUTES,.context=parent,.bytes=sizeof(attrs)};
    assert(!call(ctx,&r,attrs,sizeof(attrs)) && r.count && r.count<=VIA_NUM_XVMC_ATTRIBUTES);
    uint32_t atom=attrs[0].atom;assert(atom && memchr(attrs[0].name,0,sizeof(attrs[0].name)));
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_GET_ATTRIBUTE,.context=parent,.flags=atom};
    assert(!call(ctx,&r,NULL,0));int value=r.result;
    r.operation=CIUKI_XVMC_SET_ATTRIBUTE;assert(!call(ctx,&r,NULL,0));
    r.operation=CIUKI_XVMC_GET_ATTRIBUTE;r.result=0x1234;
    assert(!call(ctx,&r,NULL,0) && r.result==value);
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_BLEND,.object=surface,.past=sub,
        .src_width=64,.src_height=64,.dst_width=64,.dst_height=64};
    assert(!call(ctx,&r,NULL,0));
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_PRESENT,.object=surface,.past=sub,
        .src_width=64,.src_height=64,.dst_width=64,.dst_height=64,.flags=XVMC_FRAME_PICTURE};
    xvmc_hqv_status=9;assert(!call(ctx,&r,NULL,0));
    r.dst_x=-8;r.dst_y=-6;assert(!call(ctx,&r,NULL,0));
    r.dst_x=0;r.dst_y=0;assert(!call(ctx,&r,NULL,0));
    r.operation=CIUKI_XVMC_STATUS;r.format=0;r.result=-1;
    assert(!call(ctx,&r,NULL,0) && (r.result&XVMC_DISPLAYING));
    r.operation=CIUKI_XVMC_HIDE;assert(!call(ctx,&r,NULL,0));
    r.operation=CIUKI_XVMC_STATUS;assert(!call(ctx,&r,NULL,0) && !r.result);
    /* Review r1 finding 6: PRESENT, COPY, STATUS and CLEAR refusals with
     * exact codes; none reaches the decoder or changes a claim. */
    commands=decoder_commands;held=active_claims();
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_PRESENT,.object=surface,.past=sub,
        .src_width=64,.src_height=64,.dst_width=64,.dst_height=64,.flags=XVMC_FRAME_PICTURE};
    r.dst_x=40000;assert(call(ctx,&r,NULL,0)==-13);              /* outside the protocol's INT16 */
    r.dst_x=32767-32;assert(call(ctx,&r,NULL,0)==-22);           /* the destination leaves the X coordinate space */
    r.dst_x=0;r.dst_y=-40000;assert(call(ctx,&r,NULL,0)==-13);
    r.dst_y=0;assert(call(ctx,&r,bytes,sizeof(bytes))==-22);     /* PRESENT carries no data */
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_COPY,.object=sub,.format=2,.count=1,.bytes=sizeof(bytes)};
    assert(call(ctx,&r,bytes,sizeof(bytes))==-22);
    r.format=1;r.count=2;assert(call(ctx,&r,bytes,sizeof(bytes))==-22);
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_STATUS,.object=surface,.format=2};
    assert(call(ctx,&r,NULL,0)==-22);
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_CLEAR,.object=sub,.dst_x=40000,.dst_width=1,.dst_height=1};
    assert(call(ctx,&r,NULL,0)==-22);
    assert(decoder_commands==commands && active_claims()==held);
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_DESTROY_CONTEXT,.object=parent};
    assert(!call(ctx,&r,NULL,0));
    /* The original context survives its name while children hold references. */
    r.operation=CIUKI_XVMC_DESTROY_SURFACE;r.object=surface;assert(!call(ctx,&r,NULL,0));
    r.operation=CIUKI_XVMC_DESTROY_SUBPICTURE;r.object=sub;assert(!call(ctx,&r,NULL,0));
    assert(call(ctx,&r,NULL,0)<0);
    r.version=2;assert(call(ctx,&r,NULL,0)==-22);r.version=1;r.reserved=1;
    assert(call(ctx,&r,NULL,0)==-22);
    puts("Copied XvMC application: lifecycle, original MPEG/matrices, clear/composite pixels, palette/blend/present/hide/status/attributes/copies, malformed ranges and parent-held retirement PASS");
}
struct direct_application { struct chrome_application *session; struct chrome_application_clip clip; };
static int application_direct(void *ctx,struct ciuki_drm_xvmc *r,void *data,unsigned bytes)
{
    struct direct_application *a=ctx;
    return uc_ddx_xvmc(bound_engine,&a->session,77,r,data,bytes,&a->clip);
}
static unsigned application_drm_files(void)
{ unsigned n=0;for(int fd=32;fd<256;fd++)n+=xddx_drm_fd_valid(fd)?1u:0u;return n; }
static uint32_t application_module_contexts(void)
{ struct uc_via_stats s;uc_via_stats_get(bound_engine->drm,&s);return s.contexts; }
static void application_connection_cuts(struct direct_application *a,ScrnInfoPtr scrn)
{
    const struct xddx_services *services=xddx_current->sv;
    struct xddx_services failing=*services;failing.alloc=xvmc_allocate;
    /* Review r1 finding 4: the connection opens its own DRM file, the X
     * server authenticates it (GET_MAGIC/AUTH_MAGIC) and DRICreateContext adds
     * a module context; the DIX guard's DestroyContext completes after the
     * request, so the file and the context are gone afterwards. */
    unsigned files=application_drm_files();uint32_t contexts=application_module_contexts();
    xvmc_services=services;xvmc_cut=0;xvmc_allocations=0;xddx_current->sv=&failing;
    struct ciuki_drm_xvmc r={.version=1,.operation=CIUKI_XVMC_CREATE_CONTEXT,.format=FOURCC_YV12,.width=64,.height=64};
    assert(!application_direct(a,&r,NULL,0));unsigned allocations=xvmc_allocations;
    xddx_current->sv=services;
    assert(application_drm_files()==files+1 && application_module_contexts()==contexts+1);
    r.operation=CIUKI_XVMC_DESTROY_CONTEXT;assert(!application_direct(a,&r,NULL,0));
    assert(application_drm_files()==files && application_module_contexts()==contexts);
    assert(allocations>10);
    unsigned client_claims_before=active_claims(),client_memory_before=live;
    for(unsigned cut=1;cut<=allocations;cut++){
        r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_CREATE_CONTEXT,.format=FOURCC_YV12,.width=64,.height=64};
        xvmc_cut=cut;xvmc_allocations=0;xddx_current->sv=&failing;
        int error=application_direct(a,&r,NULL,0);
        xddx_current->sv=services;xvmc_cut=0;
        if(!error){r.operation=CIUKI_XVMC_DESTROY_CONTEXT;assert(!application_direct(a,&r,NULL,0));}
        assert(!VIAPTR(scrn)->xvmc.nContexts && !VIAPTR(scrn)->xvmc.nSurfaces &&
            !VIAPTR(scrn)->native_vt_failed && !xddx_current->fault && active_claims()==client_claims_before && live==client_memory_before);
        assert(application_drm_files()==files && application_module_contexts()==contexts);
    }
    puts("Original XvMC connection constructors: every observed allocation cut, original DRI transport/maps/low-level/hash reverse cleanup and actual BO leases balanced PASS");
}
/* Review r1 finding 1: a fresh file whose first context's original flush
 * (numContexts == 1: subpicture off, flushXvMCLowLevel) waits on an HQV
 * subpicture flip that never completes while the clock is frozen: the
 * in-kernel call budget poisons the endpoint after the server context was
 * created, CX_CREATE's follow-up refuses and destroys the client context
 * (closeXvMCLowLevel frees xl once and the stage records it), and the
 * file's close then retires the connection without touching xl again.
 * Runs under the default LeakSanitizer/ASan. */
static void application_flush_timeout(ScrnInfoPtr scrn)
{
    VIAPtr via=VIAPTR(scrn);
    int32_t boxes[1][4]={{0,0,640,480}};
    struct direct_application b={.clip={0,0,640,480,1,boxes}};
    unsigned claims_before=active_claims(),memory=live,files=application_drm_files();
    uint32_t contexts=application_module_contexts();
    const struct xddx_services *services=xddx_current->sv;
    struct xddx_services frozen=*services;frozen.now_us=storage_frozen_now;
    unsigned reads=xvmc_hqv_reads,mpeg=xvmc_mpeg_reads;uint32_t hqv=xvmc_hqv_status;
    xvmc_hqv_status=HQV_SUBPIC_FLIP;xddx_current->sv=&frozen;
    struct ciuki_drm_xvmc r={.version=1,.operation=CIUKI_XVMC_CREATE_CONTEXT,.format=FOURCC_YV12,.width=64,.height=64};
    int error=application_direct(&b,&r,NULL,0);
    xddx_current->sv=services;xvmc_hqv_status=hqv;
    /* The normal client's syncVideo polls HQV_CONTROL until CX_STALLED_POLLS
     * (50000) reads without clock progress poison the call; the Pro client
     * (VT3259, interrupt-driven syncVideo) reads it once and then waits on
     * DRM_VIA_WAIT_IRQ. Either way the DRI follow-up fails (CX_CREATE:
     * BadAlloc) after the server context was created, so the session keeps
     * the connection for the file's close. */
    assert(error==-12 && b.session && via->xvmc.nContexts==1 && xvmc_mpeg_reads==mpeg);
    assert(xvmc_hqv_reads-reads==(via->ChipId==0x3118?1u:50000u));
    assert(!xddx_current->fault && !via->native_vt_failed);
    assert(!uc_ddx_xvmc_close(bound_engine,b.session,77));
    assert(!via->xvmc.nContexts && active_claims()==claims_before && live==memory);
    assert(application_drm_files()==files && application_module_contexts()==contexts);
    puts("Original first-context flush timeout on a fresh file: poisoned call, single low-level free, file close retires the connection to its baseline PASS");
}
/* Private original client units expose these host-only inspectors through
 * openchrome_xvmc_release_test.h. Each case refuses once; the second actual
 * CX_DESTROY must finish (its final guard requires zero BOs/maps/fd/DRI/
 * connection references) and the whole session returns to its baseline. */
void CXN_test_refuse_dri_once(struct chrome_xvmc_connection *);
void CXP_test_refuse_dri_once(struct chrome_xvmc_connection *);
void CXN_test_release_pending(struct chrome_xvmc_connection *,bool);
void CXP_test_release_pending(struct chrome_xvmc_connection *,bool);
static void application_release_retry(struct direct_application *a,ScrnInfoPtr scrn)
{
    VIAPtr via=VIAPTR(scrn);bool pro=via->ChipId==0x3118;
    for(unsigned dri=0;dri<2;dri++) {
        unsigned held_claims=active_claims(),memory=live,files=application_drm_files();
        uint32_t contexts=application_module_contexts();
        struct ciuki_drm_xvmc r={.version=1,.operation=CIUKI_XVMC_CREATE_CONTEXT,
            .format=FOURCC_YV12,.width=64,.height=64};
        assert(!application_direct(a,&r,NULL,0));
        ViaXvMCContextPriv *p=NULL;
        for(unsigned i=0;i<VIA_XVMC_MAX_CONTEXTS;i++)if(via->xvmc.cPrivs[i])p=via->xvmc.cPrivs[i];
        assert(p && p->native_connection && via->xvmc.nContexts==1);
        struct chrome_xvmc_connection *connection=p->native_connection;
        unsigned closes=refused_client_closes;
        if(dri)(pro?CXP_test_refuse_dri_once:CXN_test_refuse_dri_once)(connection);
        else refuse_client_close=true;
        r.operation=CIUKI_XVMC_DESTROY_CONTEXT;
        assert(application_direct(a,&r,NULL,0)<0 && xddx_current->fault &&
            !strcmp(xddx_current->fault,"openchrome_xvmc_client_retained"));
        (pro?CXP_test_release_pending:CXN_test_release_pending)(connection,dri!=0);
        assert(!refuse_client_close && refused_client_closes==closes+(dri?0:1));
        assert(via->xvmc.nContexts==1 && application_drm_files()==files+1);
        assert(application_module_contexts()==contexts+(dri?1:0));
        /* Fixture-only independent stop authorizes retirement retry. */
        assert(!module_quiesce(bound_engine));xddx_fault_clear(xddx_current);
        via->native_vt_failed=FALSE;via->xv_surface_quarantined=FALSE;xddx_current->engine_timeouts=0;
        assert(!application_direct(a,&r,NULL,0));
        assert(!via->xvmc.nContexts && active_claims()==held_claims && live==memory);
        assert(application_drm_files()==files && application_module_contexts()==contexts);
    }
    puts("Original normal/Pro teardown: deferred DRI release and transport close each fail once, completed stages retained, second CX_DESTROY releases every BO/map/file/connection/context PASS");
}
static void application_native(ScrnInfoPtr scrn)
{
    int32_t boxes[1][4]={{0,0,640,480}};
    struct direct_application a={.clip={0,0,640,480,1,boxes}};
    xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    application_exercise(application_direct,&a);
    application_connection_cuts(&a,scrn);
    application_flush_timeout(scrn);
    application_release_retry(&a,scrn);
    if(VIAPTR(scrn)->ChipId==0x3118){
        unsigned client_claims_before=active_claims(),client_memory_before=live;
        struct ciuki_drm_xvmc q={.version=1,.operation=CIUKI_XVMC_CREATE_CONTEXT,.format=FOURCC_YV12,.width=64,.height=64};
        assert(!application_direct(&a,&q,NULL,0));
        unsigned held=active_claims();assert(held>client_claims_before);
        q.operation=CIUKI_XVMC_DESTROY_CONTEXT;refuse_allocator_free=true;
        assert(application_direct(&a,&q,NULL,0)<0 && VIAPTR(scrn)->xvmc.nContexts==1 && active_claims()==held);
        xddx_fault_clear(xddx_current);assert(application_direct(&a,&q,NULL,0)<0 && active_claims()==held);
        /* Fixture-only independent stop, not production hang recovery. */
        refuse_allocator_free=false;assert(!module_quiesce(bound_engine));
        xddx_fault_clear(xddx_current);VIAPTR(scrn)->native_vt_failed=FALSE;
        VIAPTR(scrn)->xv_surface_quarantined=FALSE;xddx_current->engine_timeouts=0;
        assert(!application_direct(&a,&q,NULL,0) && !VIAPTR(scrn)->xvmc.nContexts && active_claims()==client_claims_before && live==client_memory_before);
        puts("Original Pro low-level BO close: failed allocator retains context/maps/leases, generic fault clear refuses, proven-stop fixture disposal retries unfinished stages PASS");
    }
    unsigned held=active_claims(),aliases=live_aliases;
    assert(uc_ddx_stop(bound_engine)==-EBUSY && held==active_claims() && aliases==live_aliases);
    assert(uc_ddx_xvmc_close(bound_engine,a.session,78)==-13);
    stale=true;assert(uc_ddx_xvmc_close(bound_engine,a.session,77)<0);stale=false;
    struct ciuki_drm_xvmc r={.version=1,.operation=CIUKI_XVMC_CREATE_CONTEXT,.format=FOURCC_YV12,.width=64,.height=64};
    assert(!application_direct(&a,&r,NULL,0));uint32_t parent=r.object;
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_CREATE_SURFACE,.context=parent};
    assert(!application_direct(&a,&r,NULL,0));
    held=active_claims();refuse_allocator_free=true;
    assert(uc_ddx_xvmc_close(bound_engine,a.session,77)<0 && VIAPTR(scrn)->native_vt_failed);
    assert(active_claims()==held && VIAPTR(scrn)->xvmc.nSurfaces==1);
    xddx_fault_clear(xddx_current);
    assert(uc_ddx_xvmc_close(bound_engine,a.session,77)<0 && active_claims()==held);
    /* Fixture disposal only, after the independent actual module stop. */
    refuse_allocator_free=false;assert(!module_quiesce(bound_engine));
    xddx_fault_clear(xddx_current);VIAPTR(scrn)->native_vt_failed=FALSE;
    xddx_current->engine_timeouts=0;
    assert(!uc_ddx_xvmc_close(bound_engine,a.session,77));
    assert(!VIAPTR(scrn)->xvmc.nContexts && !VIAPTR(scrn)->xvmc.nSurfaces);
}
