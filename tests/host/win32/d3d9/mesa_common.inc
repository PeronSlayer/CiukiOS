#ifndef D3D_TEXTURE_BYTES
#define D3D_TEXTURE_BYTES layout().texture_bytes
#endif
#ifndef D3D_PRESENT_WINDOW /* fx-d3dsav round 2: windowed swaps (Savage boundary) */
#define D3D_PRESENT_WINDOW NULL
#endif
#ifndef D3D_EXTRA_CLEANUP
#define D3D_EXTRA_CLEANUP
#endif
#ifndef D3D_COLOR_BITS
#define D3D_COLOR_BITS 32
#endif
#ifndef D3D_TRIANGLES
#define D3D_TRIANGLES model.gpu.triangles
#endif
/* fx-i740 round 7: the cost counters of the module serving the context
 * (opengl32 module.c: the classic core, or a GL module DLL such as
 * ciukigl-i740.dll), not the classic core's directly. */
void gl_module_get_cost(struct cm_context *,struct cm_cost *);
#define cm_get_cost gl_module_get_cost
/* fx-i740 round 7: the family's fixed-function texturing as WineD3D sees it.
 * D3D_TEXTURE_UNITS: GL_MAX_TEXTURE_UNITS; D3D_LEGACY_TEXENV: no
 * texture_env_combine, so WineD3D takes its legacy texture-environment path
 * (wined3d_ffp_legacy_texenv; Savage, SiS 300, Rage 128, i740);
 * D3D_TEXENV_ADD: GL_ARB/EXT_texture_env_add exported. */
#ifndef D3D_TEXTURE_UNITS
#define D3D_TEXTURE_UNITS 2u
#endif
#ifndef D3D_LEGACY_TEXENV
#define D3D_LEGACY_TEXENV (D3D_DRIVER_ID==1 || D3D_DRIVER_ID==3 || D3D_DRIVER_ID==6)
#endif
#ifndef D3D_TEXENV_ADD
#define D3D_TEXENV_ADD (D3D_DRIVER_ID!=3)
#endif
/* fx-d3d89: a boundary whose DRM open follows the current display mode
 * (d3d_mode_w/h) sets D3D_MODE_CHANGES and D3D_OPEN_SIZE (the last open's
 * size); the scene's mode-change Reset step runs only there. */
#ifndef D3D_MODE_CHANGES
#define D3D_MODE_CHANGES 0
#endif
int d3d_native_mode_changes(void) { return D3D_MODE_CHANGES; }
unsigned d3d_native_opens(void) { return model.opens; }
void d3d_native_open_size(unsigned *w,unsigned *h) {
#ifdef D3D_OPEN_SIZE
    D3D_OPEN_SIZE(w,h);
#else
    *w=*h=0;
#endif
}
/* fx-d3d89: GL_NV_blend_square exported (the same-colour blend factors
 * GL 1.2/1.3 accepts only with it; WineD3D's caps and ValidateDevice follow
 * it). Mesa 7.11.2: absent from the Savage, Mach64 and Matrox drivers'
 * extension lists, present in the Rage 128, SiS, Unichrome and i810 ones. */
#ifndef D3D_BLEND_SQUARE
#define D3D_BLEND_SQUARE 1
#endif
int d3d_native_blend_square(void) { return D3D_BLEND_SQUARE; }
/* fx-d3d89 round 2: a hardware constant blend colour below OpenGL 1.4 (W3
 * refined: the R200 renderer); none of the other DRI1 families has one. */
#ifndef D3D_BLEND_FACTOR
#define D3D_BLEND_FACTOR 0
#endif
int d3d_native_blend_factor(void) { return D3D_BLEND_FACTOR; }
unsigned d3d_native_texture_units(void) { return D3D_TEXTURE_UNITS; }
/* fx-d3dbeta round 2: the WineD3D shader model of the family's pixel
 * shaders: Wine 9 glsl_shader.c shader_glsl_get_caps gives ps_version 0
 * without ARB_fragment_shader and otherwise shader_glsl_get_shader_model (2
 * below GLSL 1.30 without texture LOD: Mesa 7.11.2 i915 on the E7221). d3d8
 * device.c reports any model as ps_1_4, d3d9 device.c as D3DPS_VERSION(n,0). */
#ifndef D3D_PIXEL_SHADER_MODEL
#define D3D_PIXEL_SHADER_MODEL 0u
#endif
unsigned d3d_native_pixel_shader_model(void) { return D3D_PIXEL_SHADER_MODEL; }
int d3d_native_legacy_texenv(void) { return D3D_LEGACY_TEXENV; }
int d3d_native_texenv_add(void) { return D3D_LEGACY_TEXENV ? D3D_TEXENV_ADD : 1; }
/* GL_ARB_multitexture exported (capability_guard). A GL 1.1 family without
 * it (the i740, as Intel's ICD) has its one unit and no active-unit state:
 * glGetIntegerv(GL_ACTIVE_TEXTURE_ARB) would be GL_INVALID_ENUM there. */
static int native_multitexture=1;
static GLint unit0_select(void) {
    GLint saved=GL_TEXTURE0_ARB;
    if(native_multitexture) { w32_glGetIntegerv(0x84e0 /* GL_ACTIVE_TEXTURE_ARB */,&saved);w32_glActiveTextureARB(GL_TEXTURE0_ARB); }
    return saved;
}
static void unit_restore(GLint saved) { if(native_multitexture) w32_glActiveTextureARB(saved); }
void d3d_native_lease(int available) { model.no_lease=!available; }
unsigned d3d_native_driver(void) { return D3D_DRIVER_ID; }
/* fx-d3d89 round 2: the kernel's display record of the fixture's board
 * (CIUKI_DISPLAY_QUERY), which opengl32's gl_adapter_query reads for
 * WineD3D's adapter and the authored DirectDraw's GetDeviceIdentifier. A
 * boundary names its board: D3D_PCI_VENDOR/D3D_PCI_DEVICE (the chip its mock
 * decodes), D3D_VRAM_BYTES (the board's memory, a fixture value) and
 * D3D_ADAPTER_NAME (the description CiukiOS gives that device,
 * sdk/win32/opengl32/adapter_names.inc, checked by scene.c). */
#ifndef D3D_PCI_VENDOR
#error "the boundary names its board: D3D_PCI_VENDOR, D3D_PCI_DEVICE, D3D_VRAM_BYTES, D3D_ADAPTER_NAME"
#endif
extern unsigned d3d_mode_w,d3d_mode_h;
static unsigned display_queries;
int gl_host_display_query(struct ciuki_display_info *info) {
    if(info->version!=CIUKI_DISPLAY_VERSION || info->size!=sizeof(*info)) return -22;
    memset(info,0,sizeof(*info));
    info->version=CIUKI_DISPLAY_VERSION;info->size=sizeof(*info);
    info->width=(uint16_t)d3d_mode_w;info->height=(uint16_t)d3d_mode_h;info->bpp=(uint16_t)D3D_COLOR_BITS;
    info->vram_bytes=D3D_VRAM_BYTES;info->pci_vendor=D3D_PCI_VENDOR;info->pci_device=D3D_PCI_DEVICE;
    info->pci_class=3;info->pci_subclass=0;
    display_queries++;
    return 0;
}
unsigned d3d_native_pci_vendor(void) { return D3D_PCI_VENDOR; }
unsigned d3d_native_pci_device(void) { return D3D_PCI_DEVICE; }
unsigned d3d_native_vram_bytes(void) { return D3D_VRAM_BYTES; }
const char *d3d_native_adapter_name(void) { return D3D_ADAPTER_NAME; }
#ifndef D3D_WINED3D_DESCRIPTION
#define D3D_WINED3D_DESCRIPTION D3D_ADAPTER_NAME
#endif
const char *d3d_native_wined3d_description(void) { return D3D_WINED3D_DESCRIPTION; }
/* The display driver file WineD3D names: its own (wined3d.dll) for a card its
 * table lacks, the table's for a card it knows (the i740's gfxdrv.drv). */
#ifndef D3D_WINED3D_DRIVER
#define D3D_WINED3D_DRIVER "wined3d.dll"
#endif
const char *d3d_native_wined3d_driver(void) { return D3D_WINED3D_DRIVER; }
unsigned d3d_native_display_queries(void) { return display_queries; }
/* fx-d3dsav: a DXTn input is sampled from a texture Mesa holds in its S3TC
 * format (Savage: the hardware TFT_S3TC4Bit/4A4Bit/4CA4Bit formats of
 * savagetex.c), never decompressed by WineD3D or Mesa. Read after the draw,
 * on unit 0, as the legacy check below reads the environments. */
int d3d_native_s3tc(void);
void d3d_native_check_compressed(void) {
    assert(d3d_native_s3tc());
    GLint saved=unit0_select();
    GLint compressed=0,internal=0;
    w32_glGetTexLevelParameteriv(GL_TEXTURE_2D,0,0x86a1 /* GL_TEXTURE_COMPRESSED_ARB */,&compressed);
    w32_glGetTexLevelParameteriv(GL_TEXTURE_2D,0,0x1003 /* GL_TEXTURE_INTERNAL_FORMAT */,&internal);
    unit_restore(saved);assert(!w32_glGetError());
    assert(compressed && internal>=0x83f0 && internal<=0x83f3); /* GL_COMPRESSED_RGB(A)_S3TC_DXT1/3/5_EXT */
    printf("PASS S3TC texture sampled compressed internal=%04x\n",(unsigned)internal);
}
void d3d_native_check_legacy(unsigned frame) {
    if(!D3D_LEGACY_TEXENV)return;
    GLint saved=unit0_select();
    unsigned enabled=frame==7?0:frame==6?2:(frame==1 || frame==2)?3:1;
    /* fx-i740 round 7: one unit; the scene runs no frame that samples a second one */
    if(D3D_TEXTURE_UNITS==1) { assert(frame!=1 && frame!=6);enabled&=1u; }
    unsigned mode=frame==3?GL_REPLACE:frame==4?GL_ADD:frame==5?GL_DECAL:GL_MODULATE;
    for(unsigned unit=0;unit<D3D_TEXTURE_UNITS;unit++) {
        if(native_multitexture) w32_glActiveTextureARB(GL_TEXTURE0_ARB+unit);
        if(!!w32_glIsEnabled(GL_TEXTURE_2D)!=!!(enabled&(1u<<unit)))
            fprintf(stderr,"legacy frame=%u unit=%u GL_TEXTURE_2D=%d expected=%d\n",frame,unit,
                (int)w32_glIsEnabled(GL_TEXTURE_2D),!!(enabled&(1u<<unit)));
        assert(!!w32_glIsEnabled(GL_TEXTURE_2D)==!!(enabled&(1u<<unit)));
        if(enabled&(1u<<unit)) {
            GLint actual=0;w32_glGetTexEnviv(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,&actual);
            assert((unsigned)actual==mode);
        }
    }
    unit_restore(saved);assert(!w32_glGetError());
    printf("PASS legacy GL environments frame=%u enabled=%x mode=%x\n",frame,enabled,mode);
}
/* fx-d3dbeta round 2: on a family with a render node (drm.h open_render) the
 * capability screens ran on render clients, each of which took a client
 * handle (drm.c render_open_excluded) and is closed again; no lease
 * holder's client opened. D3D_RENDER_OPENS/D3D_RENDER_LIVE: the boundary's
 * render clients opened so far and still open. */
#ifndef D3D_RENDER_OPENS
#define D3D_RENDER_OPENS 0u
#define D3D_RENDER_LIVE 0u
#endif
void d3d_native_caps_only(void) {
    assert(!model.opens && !model.service->drm && model.service->next_handle==D3D_RENDER_OPENS && !D3D_RENDER_LIVE);
}
/* fx-d3dbeta (lead decision 2 of 2026-12-19, --probe-cost): opengl32's
 * capability probes so far (mesa.c gl_mesa_caps_probes), and a new display
 * generation, as a mode change's new frame buffer starts one (the boundary's
 * family owner too, D3D_NEXT_GENERATION), with no GPU client open. */
#ifndef D3D_NEXT_GENERATION
#define D3D_NEXT_GENERATION ((void)0)
#endif
unsigned d3d_native_caps_probes(void) { extern unsigned gl_mesa_caps_probes; return gl_mesa_caps_probes; }
void d3d_native_next_generation(void) {
    assert(model.opens==model.closes && !model.service->drm);
    model.generation++;model.service->generation++;D3D_NEXT_GENERATION;
}
/* fx-d3dsav round 9: no GPU client is open (every opened one closed again). */
void d3d_native_no_gpu_client(void) { assert(model.opens==model.closes && !model.service->drm); }
/* fx-d3dsav round 10: no hardware work between begin and end. While the
 * swapchain is parked (no lease on the trial machine) DirectDraw's 2D runs
 * on WineD3D's CPU path: no command submission, draw, texture upload or
 * readback, software span, attachment transfer or present may come from it
 * (the counters of the parked context, which stays the thread's current GL
 * context, and of the fixture's DRM model). */
static struct cm_cost quiet_cost;
static uint64_t quiet_read,quiet_write;
static unsigned quiet_uploads,quiet_reads,quiet_presents;
void d3d_native_quiet(int begin) {
    struct gl_context *c=gl_current();assert(c && gl_mesa_context(c));
    struct cm_cost cost;cm_get_cost(gl_mesa_context(c),&cost);
    if(begin) {
        quiet_cost=cost;quiet_read=attachment_read_bytes;quiet_write=attachment_write_bytes;
        quiet_uploads=model.uploaded;quiet_reads=model.reads;quiet_presents=model.presents;
        return;
    }
    printf("D3D quiet bracket: submissions=%llu draws=%llu upload_bytes=%llu spans=%llu attachment=%llu/%llu "
        "model_uploads=%u model_reads=%u presents=%u\n",
        (unsigned long long)(cost.submissions-quiet_cost.submissions),(unsigned long long)(cost.draws-quiet_cost.draws),
        (unsigned long long)(cost.upload_bytes-quiet_cost.upload_bytes),
        (unsigned long long)(cost.software_spans-quiet_cost.software_spans),
        (unsigned long long)(attachment_read_bytes-quiet_read),(unsigned long long)(attachment_write_bytes-quiet_write),
        model.uploaded-quiet_uploads,model.reads-quiet_reads,model.presents-quiet_presents);
    assert(!cost.error && cost.submissions==quiet_cost.submissions && cost.command_bytes==quiet_cost.command_bytes);
    assert(cost.draws==quiet_cost.draws && cost.upload_bytes==quiet_cost.upload_bytes);
    assert(cost.software_spans==quiet_cost.software_spans);
    assert(attachment_read_bytes==quiet_read && attachment_write_bytes==quiet_write);
    assert(model.uploaded==quiet_uploads && model.reads==quiet_reads && model.presents==quiet_presents);
}
/* fx-d3dsav round 10: attachment bytes so far (the device's draws after the
 * parked 2D must not reload its plane from system memory). */
unsigned long long d3d_native_attachment_total(void) {
    return (unsigned long long)(attachment_read_bytes+attachment_write_bytes);
}
/* fx-d3dsav round 12: level 0 of the texture bound on unit 0 (WineD3D's
 * stage 0 after a draw), as RGBA bytes. Mesa keeps texture images in its own
 * memory, so this is what WineD3D uploaded for the surface: its pixels kept
 * across a primary's creation, or an uninitialised texture where the unload
 * discarded them. Returns the GL name; no attachment access. */
unsigned d3d_native_unit0_texture(unsigned char *rgba,unsigned max_pixels,unsigned *width,unsigned *height) {
    GLint saved=0,name=0,w=0,h=0,pack[4]={0};
    static const GLenum pack_names[4]={0x0d02 /* GL_PACK_ROW_LENGTH */,0x0d03 /* GL_PACK_SKIP_ROWS */,
        0x0d04 /* GL_PACK_SKIP_PIXELS */,0x0d05 /* GL_PACK_ALIGNMENT */};
    saved=unit0_select();
    w32_glGetIntegerv(0x8069 /* GL_TEXTURE_BINDING_2D */,&name);
    w32_glGetTexLevelParameteriv(GL_TEXTURE_2D,0,0x1000 /* GL_TEXTURE_WIDTH */,&w);
    w32_glGetTexLevelParameteriv(GL_TEXTURE_2D,0,0x1001 /* GL_TEXTURE_HEIGHT */,&h);
    assert(name && w>0 && h>0 && (unsigned)w*(unsigned)h<=max_pixels);
    for(unsigned i=0;i<4;i++) { w32_glGetIntegerv(pack_names[i],&pack[i]);w32_glPixelStorei(pack_names[i],i==3?4:0); }
    w32_glGetTexImage(GL_TEXTURE_2D,0,0x1908 /* GL_RGBA */,0x1401 /* GL_UNSIGNED_BYTE */,rgba);
    for(unsigned i=0;i<4;i++) w32_glPixelStorei(pack_names[i],pack[i]);
    unit_restore(saved);assert(!w32_glGetError());
    *width=(unsigned)w;*height=(unsigned)h;
    return (unsigned)name;
}
/* fx-d3dsav round 14 (B2, Wine commit 769e0e2f): one level of the texture on
 * unit 0, as RGBA bytes (round 12's reader for any level). */
unsigned d3d_native_unit0_level(unsigned level,unsigned char *rgba,unsigned max_pixels,unsigned *width,unsigned *height) {
    GLint saved=0,name=0,w=0,h=0,pack[4]={0};
    static const GLenum pack_names[4]={0x0d02 /* GL_PACK_ROW_LENGTH */,0x0d03 /* GL_PACK_SKIP_ROWS */,
        0x0d04 /* GL_PACK_SKIP_PIXELS */,0x0d05 /* GL_PACK_ALIGNMENT */};
    saved=unit0_select();
    w32_glGetIntegerv(0x8069 /* GL_TEXTURE_BINDING_2D */,&name);
    w32_glGetTexLevelParameteriv(GL_TEXTURE_2D,(GLint)level,0x1000 /* GL_TEXTURE_WIDTH */,&w);
    w32_glGetTexLevelParameteriv(GL_TEXTURE_2D,(GLint)level,0x1001 /* GL_TEXTURE_HEIGHT */,&h);
    assert(name && w>0 && h>0 && (unsigned)w*(unsigned)h<=max_pixels);
    for(unsigned i=0;i<4;i++) { w32_glGetIntegerv(pack_names[i],&pack[i]);w32_glPixelStorei(pack_names[i],i==3?4:0); }
    w32_glGetTexImage(GL_TEXTURE_2D,(GLint)level,0x1908 /* GL_RGBA */,0x1401 /* GL_UNSIGNED_BYTE */,rgba);
    for(unsigned i=0;i<4;i++) w32_glPixelStorei(pack_names[i],pack[i]);
    unit_restore(saved);assert(!w32_glGetError());
    *width=(unsigned)w;*height=(unsigned)h;
    return (unsigned)name;
}
static unsigned scene_errors;
static int native_s3tc;
int d3d_native_s3tc(void) { return native_s3tc; }
static int has_extension(const char *list,const char *name) {
    size_t size=strlen(name);
    for(const char *p=list;(p=strstr(p,name));p+=size)
        if((p==list || p[-1]==' ') && (!p[size] || p[size]==' '))return 1;
    return 0;
}
void d3d_native_start_scene(void) { scene_errors=0; }
unsigned d3d_native_gl_errors(void) { return scene_errors; } /* fx-d3dhl: 2D scenes */
unsigned d3d_native_attachment_bytes(void) { return (unsigned)(attachment_read_bytes+attachment_write_bytes); }
static GLenum W32API d3d_scene_gl_error(void) { GLenum e=w32_glGetError();if(e)scene_errors++;return e; }
unsigned d3d_native_color_bits(void) { return D3D_COLOR_BITS; }
#ifndef D3D_WINDOW_PRESENTS
#define D3D_WINDOW_PRESENTS 0u
#endif
/* fx-d3dsav round 2: windowed swaps (the GPU window region) count as presents. */
unsigned d3d_native_presents(void) { return model.presents+D3D_WINDOW_PRESENTS; }
/* fx-d3dsav round 6: what WineD3D must report as windowed rendering
 * (CANRENDERWINDOWED): the family presents windows (its kernel DRM driver
 * has present_window). The production answer is opengl32's gl_caps_window.
 * fx-d3d89: on a 16 bpp desktop too since fx-gpuhist round 25 (lead decision
 * 8): gl_caps_window answers bits>=24 || (bits==16 &&
 * gl_mesa_window_16bit_family), and every family of this fixture is in
 * module.c gl_module_window16 (Savage since round 22: its 16 bpp mode is
 * always R5G6B5; the DRI1 owners since round 24; SiS 300, Unichrome round 25;
 * i740 fx-i740win). A boundary whose family does not render 16-bit windows
 * defines D3D_WINDOW16 0. */
#ifndef D3D_WINDOW_RENDERING
#define D3D_WINDOW_RENDERING 0
#endif
#ifndef D3D_WINDOW16
#define D3D_WINDOW16 1
#endif
#ifndef D3D_WINDOW_REQUESTS
#define D3D_WINDOW_REQUESTS 0u
#endif
int d3d_native_window_rendering(void) { return D3D_WINDOW_RENDERING && (D3D_COLOR_BITS>=24 || D3D_WINDOW16); }
unsigned d3d_native_window_requests(void) { return D3D_WINDOW_REQUESTS; }
extern HGLRC W32API w32_gl_caps_context(HDC);
extern BOOL W32API w32_gl_caps_format(HDC,int),w32_gl_screen_format(HDC,int); /* fx-d3d89 round 3 */
extern BOOL W32API w32_gl_present_source(HDC,unsigned);
extern unsigned d3d_host_window_create(void),d3d_host_window_dc(unsigned);
extern void d3d_host_window_destroy(unsigned);
#ifdef D3D_CAPS_REFUSED
int d3d_caps_screen_refused=1; /* platform.c: WineD3D calls the real gl_caps_context */
#endif
/* fx-d3dbeta round 2: the texture matrix stacks of the capability context
 * (Mesa 7.11.2 core patches 0005-0007, third_party/mesa-7.11.2/
 * CORE-PATCHES.md). glActiveTexture accepts every unit below the larger of
 * MAX_TEXTURE_COORDS and MAX_COMBINED_TEXTURE_IMAGE_UNITS (32 where a
 * classic driver keeps the core default, as the i830 context does), but a
 * context has a texture matrix stack only below MAX_TEXTURE_COORDS (Mesa:
 * MAX_TEXTURE_UNITS = 16 stacks). OpenGL 2.1 section 2.11.2: the commands on
 * the current matrix stack in TEXTURE mode raise INVALID_OPERATION at a
 * unit >= MAX_TEXTURE_COORDS; section 6.1.2: so do the queries of its
 * matrices. WineD3D leaves its last dummy-texture unit active and Mesa's
 * meta Clear restores it in TEXTURE mode, which took the release core past
 * TextureMatrixStack[15]. The highest accepted unit is probed (savage and
 * the other contexts without GL_ARB_vertex_shader accept more units than
 * they report); at it, every command must be refused without touching
 * another stack. MAX_TEXTURE_COORDS is queried where the context exports
 * it; otherwise MAX_TEXTURE_UNITS is the coordinate-unit count (Savage's
 * savage_xmesa.c:426 sets MaxTextureCoordUnits = MaxTextureUnits). */
static void texture_matrix_units(void) {
    if(!native_multitexture) { printf("PASS texture matrices: GL 1.1, one unit\n"); return; }
    int top=-1;
    for(int u=31;u>=0 && top<0;u--) {
        w32_glActiveTextureARB(GL_TEXTURE0_ARB+(unsigned)u);
        GLenum e=w32_glGetError();assert(e==GL_NO_ERROR || e==GL_INVALID_ENUM);
        if(e==GL_NO_ERROR) top=u;
    }
    w32_glActiveTextureARB(GL_TEXTURE0_ARB);assert(top>=0 && !w32_glGetError());
    GLint coords=-1;w32_glGetIntegerv(0x8871 /* GL_MAX_TEXTURE_COORDS */,&coords);
    GLenum coord_error=w32_glGetError();
    assert(coord_error==GL_NO_ERROR || coord_error==GL_INVALID_ENUM);
    if(coord_error==GL_INVALID_ENUM) {
        w32_glGetIntegerv(0x84e2 /* GL_MAX_TEXTURE_UNITS */,&coords);
        assert(!w32_glGetError());
    }
    assert(coords>0 && coords-1<=top);
    int units[]={coords-1,coords,top};
    GLfloat m[16];GLint depth=0;
    for(unsigned i=0;i<sizeof(units)/sizeof(units[0]);i++) {
        int unit=units[i],beyond=unit>=coords;
        /* Some module families accept only their coordinate units. In that
         * case coords itself is an invalid active unit, not a matrix stack. */
        if(unit>top) {
            w32_glActiveTextureARB(GL_TEXTURE0_ARB+(unsigned)unit);
            assert(w32_glGetError()==GL_INVALID_ENUM);
            printf("PASS texture matrix boundary: unit %d rejected (INVALID_ENUM), coords %d\n",unit,(int)coords);
            continue;
        }
        /* A scaled modelview: a refused command must leave it as it is. */
        w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();w32_glScalef(2.0f,2.0f,2.0f);
        w32_glMatrixMode(GL_TEXTURE);w32_glLoadIdentity();assert(!w32_glGetError());
        w32_glActiveTextureARB(GL_TEXTURE0_ARB+(unsigned)unit);assert(!w32_glGetError());
        GLenum want=beyond?GL_INVALID_OPERATION:GL_NO_ERROR;
        w32_glPushMatrix();assert(w32_glGetError()==want);
        w32_glLoadIdentity();assert(w32_glGetError()==want);
        w32_glRotatef(90.0f,0.0f,0.0f,1.0f);assert(w32_glGetError()==want);
        w32_glGetFloatv(GL_TEXTURE_MATRIX,m);assert(w32_glGetError()==want);
        w32_glGetIntegerv(GL_TEXTURE_STACK_DEPTH,&depth);assert(w32_glGetError()==want);
        /* glMatrixMode(TEXTURE) at that unit is no error (the release core's
         * glPopAttrib path); the commands after it are. */
        w32_glMatrixMode(GL_MODELVIEW);w32_glMatrixMode(GL_TEXTURE);assert(!w32_glGetError());
        w32_glLoadIdentity();assert(w32_glGetError()==want);
        w32_glPopMatrix();assert(w32_glGetError()==(beyond?GL_INVALID_OPERATION:GL_NO_ERROR));
        if(!beyond) { w32_glLoadIdentity();assert(!w32_glGetError()); }
        w32_glActiveTextureARB(GL_TEXTURE0_ARB);
        w32_glGetIntegerv(GL_TEXTURE_STACK_DEPTH,&depth);assert(!w32_glGetError() && depth==1);
        w32_glGetFloatv(GL_TEXTURE_MATRIX,m);assert(!w32_glGetError() && m[0]==1.0f && m[1]==0.0f && m[5]==1.0f);
        w32_glMatrixMode(GL_MODELVIEW);
        w32_glGetIntegerv(GL_MODELVIEW_STACK_DEPTH,&depth);w32_glGetFloatv(GL_MODELVIEW_MATRIX,m);
        assert(!w32_glGetError() && depth==1 && m[0]==2.0f && m[5]==2.0f && m[10]==2.0f);
        w32_glLoadIdentity();assert(!w32_glGetError());
        printf("PASS texture matrix boundary: unit %d, coords %d, commands/queries %s, no other stack touched\n",unit,(int)coords,
            beyond?"INVALID_OPERATION":"GL_NO_ERROR");
    }
    printf("PASS texture matrices: units 0-%d accepted, coordinate units %d (%s), boundary checks complete\n",top,(int)coords,
        coord_error==GL_INVALID_ENUM?"GL_MAX_TEXTURE_UNITS":"GL_MAX_TEXTURE_COORDS");
}
static void capability_guard(void) {
    unsigned window=d3d_host_window_create();HDC dc=d3d_host_window_dc(window);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=D3D_COLOR_BITS,.cDepthBits=16};
    int format=ChoosePixelFormat(dc,&pfd);assert(format && SetPixelFormat(dc,format,&pfd));
    model.no_lease=1;
#ifdef D3D_CAPS_REFUSED
    extern int d3d_gl_refused;
    assert(d3d_gl_refused); /* build.py: such a family runs --gl-refused only */
    /* fx-d3dbeta round 2: a buffer-object family whose kernel driver has no
     * render minor (NV04-NV2x on a tree without fx-nvops) opens no probe
     * screen: opengl32 creates the capability context, wglMakeCurrent cannot
     * make its screen (no device behind the probe) and no kernel client is
     * left behind. WineD3D fails its adapter there (adapter_gl.c: "Failed to
     * make caps GL context current", the fail label a GL provider without
     * the gl_caps_context export reaches too); --gl-refused then runs d3d8,
     * d3d9 and the authored DirectDraw fallback on the real gl_caps_context
     * (platform.c d3d_caps_screen_refused). */
    { HGLRC refused=w32_gl_caps_context(dc);
      assert(!refused || !wglMakeCurrent(dc,refused));
      assert(!model.opens && !model.service->drm && !D3D_RENDER_LIVE);
      if(refused) assert(wglDeleteContext(refused));
      d3d_host_window_destroy(window);model.no_lease=0;
      printf("PASS capability screen refused: %s\n",D3D_CAPS_REFUSED);
      return; }
#endif
    HGLRC caps=w32_gl_caps_context(dc);assert(caps && wglMakeCurrent(dc,caps));
    assert(gl_current()->mesa_private && !model.opens && !model.service->drm);
    assert(!w32_gl_present_source(dc,GL_BACK) && !model.opens);
    const char *extensions=(const char *)w32_glGetString(GL_EXTENSIONS);
    assert(extensions);
    int combine=has_extension(extensions,"GL_ARB_texture_env_combine") ||
        has_extension(extensions,"GL_EXT_texture_env_combine") || has_extension(extensions,"GL_NV_texture_env_combine4");
    int add=has_extension(extensions,"GL_ARB_texture_env_add") || has_extension(extensions,"GL_EXT_texture_env_add");
    native_multitexture=has_extension(extensions,"GL_ARB_multitexture");
    GLint units=1; /* GL 1.1: one unit without GL_ARB_multitexture */
    if(native_multitexture) w32_glGetIntegerv(0x84e2 /* GL_MAX_TEXTURE_UNITS_ARB */,&units);
    assert(native_multitexture || D3D_TEXTURE_UNITS==1);
    printf("D3D_MESA renderer=%s version=%s units=%d combine=%d add=%d\n",
        w32_glGetString(GL_RENDERER),w32_glGetString(GL_VERSION),units,combine,add);
    if(D3D_LEGACY_TEXENV) assert(!combine && units==(GLint)D3D_TEXTURE_UNITS && add==D3D_TEXENV_ADD);
    else assert(combine && units==(GLint)D3D_TEXTURE_UNITS); /* fx-d3d89 round 2: Radeon R100 three, R200 six */
    native_s3tc=has_extension(extensions,"GL_EXT_texture_compression_s3tc") ||
        has_extension(extensions,"GL_S3_s3tc");
    printf("D3D_MESA native_S3TC=%d\n",native_s3tc);
    w32_glClear(GL_COLOR_BUFFER_BIT);assert(w32_glGetError()==GL_INVALID_OPERATION);
    w32_glRectf(-1,-1,1,1);assert(w32_glGetError()==GL_INVALID_OPERATION);
    /* An extension entry point: refused like the core where the GL exports
     * it; not returned at all where it does not (fx-i740 round 7: Mesa 6.5.3
     * predates GL_ARB_draw_elements_base_vertex, and the classic SiS context
     * does not export it either). */
    void (W32API *draw)(unsigned,int,unsigned,const void *,int)=wglGetProcAddress("glDrawElementsBaseVertex");
    assert(!!draw==has_extension(extensions,"GL_ARB_draw_elements_base_vertex"));
    if(draw) {
        draw(GL_TRIANGLES,3,GL_UNSIGNED_SHORT,NULL,0);
        assert(w32_glGetError()==GL_INVALID_OPERATION && !model.opens && !model.service->drm);
    }
    void (W32API *range)(unsigned,unsigned,unsigned,int,unsigned,const void *)=wglGetProcAddress("glDrawRangeElements");
    assert(range);range(GL_TRIANGLES,0,2,3,GL_UNSIGNED_SHORT,NULL);
    assert(w32_glGetError()==GL_INVALID_OPERATION && !model.opens && !model.service->drm);
    texture_matrix_units();
    /* fx-d3d89 round 3 (item 4): the drawable formats WineD3D may select
     * (gl_screen_format, Wine 9 patch W11) are the family's admitted formats
     * (gl_caps_format, read-only DRM QUERYs) at the screen's colour depth,
     * and the family renders at that depth. */
    unsigned admitted=0,screen=0;
    for(int n=1;n<=DescribePixelFormat(dc,1,0,NULL);n++) {
        PIXELFORMATDESCRIPTOR p;assert(DescribePixelFormat(dc,n,sizeof(p),&p));
        BOOL family=w32_gl_caps_format(dc,n),selected=w32_gl_screen_format(dc,n);
        /* R7 finding 5: Wine's i915 path uses D24S8 for D24X8. The
         * stencil-less QUERY must never advertise a D24S0 drawable. */
        if(p.cDepthBits==24 && !p.cStencilBits) assert(!family);
        assert(selected==(family && p.cColorBits==D3D_COLOR_BITS));
        admitted+=family;screen+=selected;
    }
    assert(screen && !model.opens && !model.service->drm);
    printf("D3D_MESA drawable formats: family=%u at the screen's %u bpp=%u\n",admitted,(unsigned)D3D_COLOR_BITS,screen);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(caps));d3d_host_window_destroy(window);
    model.no_lease=0;
    puts("PASS capability enumeration without lease/client; core and extension rendering refused");
}
extern unsigned d3d_mode_w,d3d_mode_h; /* fx-d3dhl: platform.c --mode */
static uint32_t *pixels;
static unsigned selected_presents, selected_plane;
static int fail_selected_present;
/* fx-i740 round 7: a family whose kernel presents the back plane with its own
 * copy (the i740 owner's 2D packet) does it here. */
#ifndef D3D_PRESENT_PLANE
#define D3D_PRESENT_PLANE(p,fb,plane) present(p,fb)
#endif
/* fx-d3d89 round 3: the family presents a selected plane (its owner reports
 * abi.h CIUKI_DRM_INFO_PRESENT_PLANE, or its GL module presents planes
 * itself: module.h gl_module_presents_planes). A boundary of a family without
 * defines it 0: its table has no present_plane, opengl32 refuses the
 * selection and WineD3D's probe, and each Direct3D 7 Flip is Wine's copy of
 * the new front surface into the back buffer and the swap. */
#ifndef D3D_SELECTED_PLANES
#define D3D_SELECTED_PLANES 1
#endif
static int present_plane(void *p,const struct fb_device *fb,uint32_t plane) {
    assert(D3D_SELECTED_PLANES && (plane==CIUKI_DRM_FRONT || plane==CIUKI_DRM_BACK));
    if(fail_selected_present) return -5;
    selected_presents++;selected_plane=plane;
    return D3D_PRESENT_PLANE(p,fb,plane);
}
unsigned d3d_native_selected_presents(void) { return selected_presents; }
unsigned d3d_native_present_plane(void) { return selected_plane; }
/* fx-d3d89 round 3: without selected planes the failure is the frame's
 * ordinary present (the swap of Wine's blit route), wrapped around the
 * family's own entry (d3d_native_surface_open). */
static int (*family_present)(void *,const struct fb_device *);
const char *d3d_native_diag_records(void); /* platform.c */
static int failing_present(void *p,const struct fb_device *fb) {
    if(fail_selected_present) return -5;
    return family_present(p,fb);
}
void d3d_native_fail_present(int fail) {
    if(!fail) assert(!gl_current()->mesa_present_source);
    fail_selected_present=fail;
}
void d3d_native_swap_guard(void) {
    struct gl_context *c=gl_current();unsigned before=model.presents;
    assert(c && gl_mesa_present_planes(c)==D3D_SELECTED_PLANES);
#if !D3D_SELECTED_PLANES
    /* fx-d3d89 round 3: nothing is selected, WineD3D's probe included. */
    assert(!w32_gl_present_source(c->dc,GL_BACK) && !c->mesa_present_source);
    assert(!w32_gl_present_source(c->dc,GL_FRONT) && !w32_gl_present_source(c->dc,0) && !c->mesa_present_source);
    assert(model.presents==before);
    puts("PASS no selected plane on this family: WGL refuses the selection and WineD3D's flip-chain probe");
    return;
#endif
    assert(c && w32_gl_present_source(c->dc,GL_BACK));
    assert(!w32_gl_swap(0) && !c->mesa_present_source && model.presents==before);
    assert(!w32_gl_present_source(c->dc,0xffffffffu) && !c->mesa_present_source);
}
/* fx-d3dsav round 3: the windowed D3D7 frame's Blt of its offscreen render
 * target to the window (DX7 SDK ShowFrame). In WineD3D's backbuffer
 * offscreen mode (these DRI1 families have no FBOs) an offscreen target is
 * drawn in the window drawable's back buffer; when the Blt makes the
 * window's front buffer the target, wined3d_context_gl_setup_target reads
 * the old target into its texture (texture2d_load_fb_texture:
 * glCopyTexSubImage2D, a swrast ReadPixels in Mesa 7.11) and draws that
 * texture to the front buffer.
 * Round 4 (lead decision 1 on round 3): the target is bound to the window
 * drawable's back buffer (wined3d_swapchain_bind_window_target) and the
 * full-window Blt is the drawable's swap: mode 1 requires exactly that, the
 * DRI1 EXA copy of the back plane to the front plane and one window present
 * of the front plane (the plane the kernel repaints exposures from), with no
 * attachment access at all; mode 3 the same after a render-target switch
 * whose reads (the other target saved, upstream) happen inside this Blt;
 * mode 2 the upstream route (round 3: reads allowed, recorded, no swap).
 * 0 ends the bracket. */
#ifndef D3D_WINDOW_PLANE
#define D3D_WINDOW_PLANE 0u
#endif
#ifndef D3D_SWAPS
#define D3D_SWAPS 0u
#endif
#ifndef D3D_SWAP_PLANES
#define D3D_SWAP_PLANES(destination,source) (*(destination)=0,*(source)=0)
#endif
static unsigned window_blts,window_mode;
/* fx-d3dsav round 11: attachment bytes moved inside the windowed-Blt and
 * render-target-switch brackets, which a later Flip does not count as its own
 * (round 11 flips after both in one run). */
static uint64_t bracketed_transfer_bytes;
static uint64_t blt_read_before, blt_write_before, blt_spans_before;
static unsigned blt_presents_before,blt_swaps_before;
static unsigned long long hardware_window_blts,upstream_window_blts,upstream_window_bytes;
void d3d_native_window_blt(int mode) {
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
    assert(!cost.error && !scene_errors);
    if(mode) {
        assert(mode>=1 && mode<=3 && !window_mode);
        assert(!attachment_access && cost.software_spans==application_read_spans);
        window_mode=(unsigned)mode;
        attachment_access=mode!=1;blt_read_before=attachment_read_bytes;blt_write_before=attachment_write_bytes;
        blt_spans_before=cost.software_spans;blt_presents_before=D3D_WINDOW_PRESENTS;blt_swaps_before=D3D_SWAPS;
        return;
    }
    assert(window_mode);
    unsigned begun=window_mode;window_mode=0;attachment_access=0;
    uint64_t spans=cost.software_spans-blt_spans_before,bytes=attachment_read_bytes-blt_read_before;
    bracketed_transfer_bytes+=bytes+(attachment_write_bytes-blt_write_before);
    unsigned swaps=D3D_SWAPS-blt_swaps_before,presents=D3D_WINDOW_PRESENTS-blt_presents_before;
    application_read_spans+=spans;window_blts++;
    if(begun==2) {
        upstream_window_blts++;upstream_window_bytes+=bytes;
        printf("D3D7 windowed Blt %u: upstream route render-target readback bytes=%llu spans=%llu window_presents=%u swaps=%u\n",
            window_blts,(unsigned long long)bytes,(unsigned long long)spans,presents,swaps);
        assert(presents && !swaps);
        return;
    }
    uint32_t destination=0,source=0;D3D_SWAP_PLANES(&destination,&source);
    hardware_window_blts++;
    printf("D3D7 windowed Blt %u: hardware window present readback bytes=%llu spans=%llu swaps=%u window_presents=%u plane=%s swap=%x->%x\n",
        window_blts,(unsigned long long)bytes,(unsigned long long)spans,swaps,presents,
        D3D_WINDOW_PLANE==CIUKI_DRM_FRONT?"front":"back",(unsigned)source,(unsigned)destination);
    /* One DRI1 swap of the back plane into the front plane, one window
     * present of the front plane. */
    assert(swaps==1 && presents==1 && D3D_WINDOW_PLANE==CIUKI_DRM_FRONT);
#ifdef D3D_PLANE_OFFSET
    {
        int back=1; /* D3D_PLANE_OFFSET's parameter name is also its field name */
        unsigned back_plane=D3D_PLANE_OFFSET(back);
        back=0;
        assert(source==back_plane && destination==D3D_PLANE_OFFSET(back));
    }
#elif defined(D3D_SWAP_LAYOUT)
    /* fx-d3d89 round 2: the family's private planes (layout()). */
    assert(source==layout().back && destination==layout().front);
#endif
    if(begun==1) assert(!bytes && !spans && attachment_write_bytes==blt_write_before);
}
/* fx-d3dsav round 4: windowed Blts per route, for the scene's summary. */
void d3d_native_window_routes(unsigned long long *hardware,unsigned long long *upstream,unsigned long long *upstream_bytes) {
    *hardware=hardware_window_blts;*upstream=upstream_window_blts;*upstream_bytes=upstream_window_bytes;
}
/* fx-d3dsav round 4: a render-target switch in backbuffer offscreen mode.
 * The window target shares GL_BACK with every offscreen target, so WineD3D
 * reads it into system memory before another target draws there (and the
 * upstream code reads an offscreen target when it is left): those reads are
 * allowed inside this bracket only, and required (a switch that read
 * nothing would have drawn over the bound target). */
static uint64_t switch_read_before,switch_write_before,switch_spans_before,switch_submissions_before;
/* fx-d3dbeta round 2: a family whose driver makes that copy on the GPU
 * (Mesa 7.11.2 i915: intel_tex_copy.c intel_copy_texsubimage, the blitter's
 * intelEmitCopyBlit from the drawable's region into the texture) reads no
 * attachment byte on the CPU; its boundary measures the GPU's reads of the
 * attachment inside the bracket instead (D3D_RT_SWITCH_GPU_BEGIN/_READ). */
#ifndef D3D_RT_SWITCH_GPU_BEGIN
#define D3D_RT_SWITCH_GPU_BEGIN() ((void)0)
#define D3D_RT_SWITCH_GPU_READ() 0ull
#endif
/* fx-d3dbeta round 2: a family whose CPU reads of the attachments go through
 * GTT maps the GL module never sees (Mesa 7.11.2 i915: tiled renderbuffers
 * through drm_intel_gem_bo_map_gtt; i915.c counts a software span only when
 * it refetches its own CPU copy of a named buffer) has the boundary's
 * attachment bytes, counted where the CPU loads the pages, as that evidence. */
#ifndef D3D_ATTACHMENT_READS_UNSPANNED
#define D3D_ATTACHMENT_READS_UNSPANNED 0
#endif
unsigned long long d3d_native_rt_switch(int begin) {
    struct cm_cost cost;w32_glFinish();cm_get_cost(gl_mesa_context(gl_current()),&cost);
    assert(!cost.error && !scene_errors);
    if(begin) {
        assert(!attachment_access && !window_mode && cost.software_spans==application_read_spans);
        attachment_access=1;switch_read_before=attachment_read_bytes;switch_spans_before=cost.software_spans;
        switch_write_before=attachment_write_bytes;switch_submissions_before=cost.submissions;
        D3D_RT_SWITCH_GPU_BEGIN();
        return 0;
    }
    assert(attachment_access==1 && !window_mode);attachment_access=0;
    uint64_t bytes=attachment_read_bytes-switch_read_before,spans;
    /* fx-d3dsav round 11: a level change inside the bracket replaces the GL
     * context (its cost counters start again; the old context's spans went
     * with it): the new context's spans all fall inside the bracket, and the
     * readback bytes are the evidence. */
    int replaced=cost.software_spans<switch_spans_before || cost.submissions<switch_submissions_before;
    if(replaced) { spans=cost.software_spans;application_read_spans=spans; }
    else { spans=cost.software_spans-switch_spans_before;application_read_spans+=spans; }
    bracketed_transfer_bytes+=bytes+(attachment_write_bytes-switch_write_before);
    unsigned long long gpu=D3D_RT_SWITCH_GPU_READ();
    /* The readback line keeps its format (test_d3dsav.py matches it); a
     * GPU copy is its own line. */
    printf("D3D7 render-target switch readback bytes=%llu spans=%llu\n",(unsigned long long)bytes,(unsigned long long)spans);
    if(gpu) printf("D3D7 render-target switch GPU copy bytes=%llu\n",gpu);
    assert((bytes && (spans || replaced || D3D_ATTACHMENT_READS_UNSPANNED)) || (gpu && !bytes && !spans));
    return bytes?bytes:gpu;
}
/* fx-d3dsav round 4: whether the last draw rendered onscreen. WineD3D flips
 * offscreen targets (get_projection_matrix: y_scale 2/h offscreen, -2/h
 * onscreen for transformed vertices; the flip matrix multiplies the
 * application's projection offscreen); the window target bound to the back
 * buffer renders onscreen, as the window shows it. */
int d3d_native_onscreen(int xyz) {
    GLfloat m[16]={0};w32_glGetFloatv(GL_PROJECTION_MATRIX,m);assert(!w32_glGetError());
    /* fx-d3dbeta round 2: a driver exposing GL_ARB_vertex_shader (Mesa 7.11.2
     * i915's i830 too: intel_extensions.c, software vertex shaders) gets
     * Wine 9's GLSL vertex pipe (adapter_gl.c select_vertex_implementation):
     * the same get_projection_matrix result is then the bound program's
     * ffp_projection_matrix uniform (glsl_shader.c shader_glsl_load_constants,
     * WINED3D_SHADER_CONST_FFP_PROJ) and GL_PROJECTION stays the identity. */
    unsigned (W32API *bound)(unsigned)=wglGetProcAddress("glGetHandleARB");
    unsigned program=bound?bound(0x8B40u /* GL_PROGRAM_OBJECT_ARB */):0;
    if(program) {
        int (W32API *where)(unsigned,const char *)=wglGetProcAddress("glGetUniformLocationARB");
        void (W32API *read)(unsigned,int,GLfloat *)=wglGetProcAddress("glGetUniformfvARB");
        assert(where && read);
        int at=where(program,"ffp_projection_matrix");
        if(at>=0) read(program,at,m);
        assert(!w32_glGetError());
    }
    assert(m[5]!=0.0f);
    return xyz ? m[5]>0.0f : m[5]<0.0f;
}
/* fx-d3dsav round 4 (--no-window-present): opengl32 on a family whose kernel
 * driver presents no windows answers every gl_present_source call of a
 * window drawable 0 (context.c), WineD3D's window-target probe included.
 * Round 5: on such a family the kernel now refuses the window drawable's
 * OPEN (display_drawable.c), so a Mesa window context, and this probe, no
 * longer exist there; the flag keeps exercising WineD3D's refused-probe
 * route (round 3's upstream Blt), which any other refusal still takes. */
extern int d3d_no_window_present;
static BOOL W32API fixture_present_source(HDC dc,unsigned source) {
    struct gl_context *c=gl_current();
    if(d3d_no_window_present && c && c->mesa_window) { c->mesa_present_source=0; return 0; }
    return w32_gl_present_source(dc,source);
}
/* fx-d3d89 round 3: the scene's Flip (scene.c flip_scoped). Without selected
 * planes Wine presents it with its blit into the back buffer, whose source,
 * the render target in the drawable's back buffer (ORM_BACKBUFFER), Mesa
 * 7.11's DRI1 drivers read back for glCopyTexSubImage2D (meta/software):
 * the scope admits those attachment reads, counts them, and reports them per
 * Flip (D3D_MESA flip_blit). On a family with selected planes it is empty. */
static uint64_t flip_read_before,flip_write_before,flip_spans_before;
static unsigned long long flip_blits,flip_blit_bytes,flip_blit_spans;
static int flip_scope;
/* The spans are the context's own (cm_get_cost): a level change replaces the
 * context and its counters start again, so they are kept for the context
 * that counted them (its submissions only grow), not added to the
 * application's reads. */
static void *flip_context;
static uint64_t flip_context_spans,flip_context_submissions;
static uint64_t flip_spans_of(void *context,const struct cm_cost *cost) {
    return context && context==flip_context && cost->submissions>=flip_context_submissions ? flip_context_spans : 0;
}
int d3d_native_planes(void) { return D3D_SELECTED_PLANES; }
void d3d_native_flip_scope(int open) {
#if D3D_SELECTED_PLANES
    (void)open;
#else
    /* A parked swapchain's or lost device's Flip may have no GL context. */
    struct gl_context *c=gl_current();
    struct cm_cost cost={0};if(c && gl_mesa_context(c)) cm_get_cost(gl_mesa_context(c),&cost);
    if(open) {
        assert(!flip_scope && !attachment_access && !window_mode);
        flip_scope=1;attachment_flip_blit=1;
        flip_read_before=attachment_read_bytes;flip_write_before=attachment_write_bytes;flip_spans_before=cost.software_spans;
        return;
    }
    assert(flip_scope);flip_scope=0;attachment_flip_blit=0;
    uint64_t bytes=(attachment_read_bytes-flip_read_before)+(attachment_write_bytes-flip_write_before);
    uint64_t spans=cost.software_spans>=flip_spans_before?cost.software_spans-flip_spans_before:0;
    bracketed_transfer_bytes+=bytes;
    void *context=c?gl_mesa_context(c):NULL;
    if(context!=flip_context || cost.submissions<flip_context_submissions) { flip_context=context;flip_context_spans=0; }
    flip_context_spans+=spans;flip_context_submissions=cost.submissions;
    flip_blits++;flip_blit_bytes+=bytes;flip_blit_spans+=spans;
    printf("D3D_MESA flip_blit %llu: attachment bytes=%llu (read %llu) spans=%llu\n",flip_blits,
        (unsigned long long)bytes,(unsigned long long)(attachment_read_bytes-flip_read_before),(unsigned long long)spans);
#endif
}
void d3d_native_check_flip(unsigned before,int back) {
#if !D3D_SELECTED_PLANES
    /* fx-d3d89 round 3: Wine's Flip without page flipping (ddraw
     * ddraw_surface_update_frontbuffer): the caller counted the one present. */
    (void)back;
    assert(selected_presents==before && !selected_plane && !gl_current()->mesa_present_source);
    assert(strstr(d3d_native_diag_records(),"direct3d:flip-blit;"));
    assert(attachment_read_bytes+attachment_write_bytes==bracketed_transfer_bytes);
    puts("PASS WGL Flip by Wine's blit into the back buffer and the swap (no selected plane on this family)");
    return;
#endif
    assert(selected_presents==before+1);
    assert(selected_plane==(back?CIUKI_DRM_BACK:CIUKI_DRM_FRONT));
    assert(attachment_read_bytes+attachment_write_bytes==bracketed_transfer_bytes);
    printf("PASS WGL selected-plane Flip %s, no attachment transfers\n",back?"back":"front");
}
void d3d_native_check_draw(int back) {
#if !D3D_SELECTED_PLANES
    back=1; /* fx-d3d89 round 3: the unbound target renders in the drawable's back buffer (ORM_BACKBUFFER) */
#endif
#ifdef D3D_DRAW_OFFSET
#ifdef D3D_PLANE_OFFSET
    unsigned expected=D3D_PLANE_OFFSET(back);
#else
    unsigned expected=back?layout().back:layout().front;
#endif
    if(D3D_DRAW_OFFSET()!=expected) {
        GLint buffer=0;w32_glGetIntegerv(GL_DRAW_BUFFER,&buffer);
        fprintf(stderr,"draw plane offset=%x expected=%x GL_DRAW_BUFFER=%x\n",D3D_DRAW_OFFSET(),expected,buffer);
    }
    assert(D3D_DRAW_OFFSET()==expected);
#else
    (void)back;assert(!"drawable source is not qualified on this family");
#endif
}
unsigned int d3d_native_surface_dc(void) { return model.dc; }
/* fx-d3dsav round 9: a pixel of window 7's surface (where GDI draws into the
 * window), in the desktop's depth (RGB565 or XRGB8888 without X). */
unsigned d3d_native_window_pixel(unsigned x,unsigned y) {
    assert(pixels && x<d3d_mode_w && y<d3d_mode_h);
    if(D3D_COLOR_BITS==16) return ((const uint16_t *)pixels)[(size_t)y*d3d_mode_w+x];
    return pixels[(size_t)y*d3d_mode_w+x]&0xffffffu;
}
void d3d_native_surface_open(int hardware) {
    assert(hardware);model.token=11;model.generation=12;model.qualified=1;
#ifdef D3D_DRM_DRIVER
    /* fx-d3d89 round 2: the family owner's own drm_driver, completed by the
     * boundary (D3D_SURFACE_SETUP) with its modelled entries. */
    static const struct render3d_backend backend={.drm=D3D_DRM_DRIVER,.qualified=qualified};
#else
    static struct drm_driver driver={.id=D3D_DRIVER_ID,.open=open_device,.close=close_device,
        .control=command,.transfer=transfer,.present=present,.present_plane=D3D_SELECTED_PLANES?present_plane:NULL,
        .present_window=D3D_PRESENT_WINDOW};
    static const struct render3d_backend backend={.drm=&driver,.qualified=qualified};
#endif
    model.service=calloc(1,sizeof(*model.service));assert(model.service);
    model.service->backend=&backend;model.service->admission=true;model.service->generation=12;
    model.service->host=(struct render3d_host){.ctx=&model.gpu,.alloc=allocate,.free=deallocate};
    model.texture=calloc(1,D3D_TEXTURE_BYTES);assert(model.texture);
#ifdef D3D_SURFACE_SETUP
    D3D_SURFACE_SETUP; /* fx-i740 round 7: the family's own memory */
#endif
#if !D3D_SELECTED_PLANES
    { struct drm_driver *d=(struct drm_driver *)backend.drm; assert(!d->present_plane);
      if(d->present!=failing_present) { family_present=d->present;d->present=failing_present; } }
#endif
    pixels=calloc((size_t)d3d_mode_w*d3d_mode_h,4);assert(pixels);
    struct w32_dib dib=test_dib(pixels,d3d_mode_w,d3d_mode_h,D3D_COLOR_BITS,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    /* fx-d3dsav round 2: USER publishes the desktop surface to GDI at start
     * (production); display DCs (CreateDC "DISPLAY" or \\.\DISPLAY1, as
     * WineD3D's gamma calls open) need it. */
    assert(w32_gdi_set_desktop(&dib));
    capability_guard();
}
void d3d_scene_cost(void) {
    w32_glFinish();
    struct gl_context *c=gl_current();assert(c && c->mesa_private);
    GLint limit=0;w32_glGetIntegerv(GL_MAX_TEXTURE_SIZE,&limit);printf("GL max_texture=%d ",limit);
    struct cm_cost cost;cm_get_cost(gl_mesa_context(c),&cost);
    printf("D3D_MESA draws=%llu fallback=%x software_spans=%llu submissions=%llu triangles=%u rejected=%u uploads=%u transfer=%u error=%x\n",
        (unsigned long long)cost.draws,cost.fallback_mask,(unsigned long long)cost.software_spans,
        (unsigned long long)cost.submissions,D3D_TRIANGLES,D3D_REJECTED,
        D3D_TEXTURE_UPLOADS,model.uploaded,cost.error);
    printf("D3D_MESA GL_errors=%u\n",scene_errors);
    printf("D3D_MESA application_read_spans=%llu\n",(unsigned long long)application_read_spans);
    uint64_t flip_spans=flip_spans_of(gl_mesa_context(c),&cost); /* fx-d3d89 round 3 */
    if(flip_blits) printf("D3D_MESA flip_blits=%llu attachment_bytes=%llu spans=%llu (context %llu)\n",flip_blits,flip_blit_bytes,flip_blit_spans,(unsigned long long)flip_spans);
    assert(!attachment_access && !scene_errors && D3D_TEXTURE_UPLOADS && cost.draws && !cost.error && !cost.fallback_mask && cost.software_spans==application_read_spans+flip_spans && D3D_TRIANGLES && !D3D_REJECTED);
}
void d3d_native_application_readback(int begin) {
    static uint64_t before_spans,before_bytes;
    w32_glFinish();
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
    assert(!cost.error && !cost.fallback_mask && !scene_errors);
    if(begin) {
        assert(!attachment_access && cost.software_spans==application_read_spans);
        attachment_access=1;before_spans=cost.software_spans;before_bytes=attachment_read_bytes;
    } else {
        assert(attachment_access==1 && attachment_read_bytes>before_bytes && cost.software_spans>before_spans);
        attachment_access=0;application_read_spans+=cost.software_spans-before_spans;
        printf("PASS application Lock readback spans=%llu bytes=%llu paired_upload_bytes=%llu\n",
            (unsigned long long)(cost.software_spans-before_spans),
            (unsigned long long)(attachment_read_bytes-before_bytes),(unsigned long long)attachment_write_bytes);
    }
}
/* Last-device release preserves the window target before its drawable dies.
 * This scope measures that single lifecycle transfer after all per-frame
 * zero-transfer gates; it cannot permit attachment access during a frame. */
void d3d_native_public_teardown(int begin) {
    static uint64_t before_read,before_write;
    if (begin) {
        assert(!attachment_access && !attachment_front_update);
        attachment_access=1; before_read=attachment_read_bytes; before_write=attachment_write_bytes;
    } else {
        assert(attachment_access==1); attachment_access=0;
        uint64_t read=attachment_read_bytes-before_read,write=attachment_write_bytes-before_write;
        assert(read && read <= (uint64_t)d3d_mode_w*d3d_mode_h*4*4);
        assert(write <= (uint64_t)d3d_mode_w*d3d_mode_h*4*4);
        printf("PASS public window drawable teardown: read=%llu write=%llu bytes, outside per-frame cost gate\n",
            (unsigned long long)read,(unsigned long long)write);
    }
}
void d3d_native_surface_close(int hardware) {
    extern int d3d_formats_only, d3d_gl_refused, d3d_windowed, d3d_ddraw_first, d3d_backport_mode, d3d_provider_resources;
    /* fx-d3dsav: with the GL provider refused no GPU client may ever open.
     * Round 6: nor with a windowed device on a family without windowed
     * rendering (refused before any context). */
    int windowed_refused=d3d_windowed && !d3d_native_window_rendering();
    assert(!d3d_gl_refused || !model.opens);
    assert(!windowed_refused || !model.opens);
    assert(!d3d_provider_resources || !model.opens);
    /* Round 14: a DirectDraw-first caps run may open none (Wine's DirectDraw
     * opens a GPU client at the normal level only where windows render), nor
     * a backport regression run without a 3D device. */
    assert(hardware && (model.opens || d3d_formats_only || d3d_gl_refused || windowed_refused || d3d_ddraw_first ||
                        d3d_backport_mode || d3d_provider_resources) &&
           model.opens==model.closes && !model.service->drm);
    assert(DeleteDC(model.dc));model.dc=0;
    printf("D3D_MESA teardown opens=%u closes=%u presents=%u uploads=%u\n",model.opens,model.closes,model.presents,model.uploads);
    D3D_EXTRA_CLEANUP
    free(model.texture);free(model.service);free(pixels);pixels=0;test_reset();gl_mesa_shutdown();
}
extern HGLRC W32API w32_gl_caps_context(HDC);
extern BOOL W32API w32_gl_caps_format(HDC,int),w32_gl_screen_format(HDC,int);
#ifndef D3D_HARDWARE_GAMMA
#define D3D_HARDWARE_GAMMA(last) ((void)(last),0u)
#endif
unsigned d3d_native_hardware_gamma(unsigned short *last) { return D3D_HARDWARE_GAMMA(last); }
/* fx-d3dsav round 14: counters of the current GL context for the upstream
 * backport regressions (backport.c): GPU submissions (B3: a GPU clear
 * submits or queues commands, a CPU fill does not), hardware draws (B6, B7) and the GL
 * projection and modelview matrices WineD3D's FFP loaded (B5). */
unsigned long long d3d_native_submissions(void) {
    w32_glFinish(); /* the family counts its work when the batch is flushed */
    struct gl_context *c=gl_current();assert(c && gl_mesa_context(c));
    struct cm_cost cost;cm_get_cost(gl_mesa_context(c),&cost);return cost.submissions;
}
/* B8 (98d1f8bb): open or close the front-buffer update scope (attachments.inc);
 * returns the attachment bytes written so far. */
unsigned long long d3d_native_front_update(int open) {
    attachment_front_update=open?1u:0u;
    return (unsigned long long)attachment_write_bytes;
}
unsigned long long d3d_native_command_bytes(void) {
    w32_glFinish(); /* the family counts its work when the batch is flushed */
    struct gl_context *c=gl_current();assert(c && gl_mesa_context(c));
    struct cm_cost cost;cm_get_cost(gl_mesa_context(c),&cost);return cost.command_bytes;
}
unsigned long long d3d_native_draws(void) {
    w32_glFinish(); /* the family counts its work when the batch is flushed */
    struct gl_context *c=gl_current();assert(c && gl_mesa_context(c));
    struct cm_cost cost;cm_get_cost(gl_mesa_context(c),&cost);return cost.draws;
}
void d3d_native_gl_matrices(float *projection,float *modelview) {
    GLint mode=0;w32_glGetIntegerv(0x0ba0 /* GL_MATRIX_MODE */,&mode);
    w32_glGetFloatv(0x0ba7 /* GL_PROJECTION_MATRIX */,projection);
    w32_glGetFloatv(0x0ba6 /* GL_MODELVIEW_MATRIX */,modelview);
    assert(!w32_glGetError());(void)mode;
}
/* fx-d3dsav round 14 (B1, Wine commit 5b4237d2): the next wglMakeCurrent on
 * window W's DC fails once, as a lost window DC does, so WineD3D's context
 * falls back to its backup window. The link wraps wglMakeCurrent (build.py). */
static unsigned fail_make_current_window,make_current_failures;
void d3d_native_fail_make_current(unsigned window) { fail_make_current_window=window; }
unsigned d3d_native_make_current_failures(void) { return make_current_failures; }
extern BOOL W32API __real_wglMakeCurrent(HDC,HGLRC);
BOOL W32API __wrap_wglMakeCurrent(HDC dc,HGLRC rc) {
    if(fail_make_current_window && dc && dc==d3d_host_window_dc(fail_make_current_window)) {
        fail_make_current_window=0;make_current_failures++;return FALSE;
    }
    return __real_wglMakeCurrent(dc,rc);
}
/* fx-gtad3d (--caps-mode-change, platform.c): another program changes the
 * display mode from 1024x768 to 640x480 while WineD3D creates its adapter, as
 * Half-Life did on the T23 trial (boot 187: GTA III's capability window was
 * created at 1024x768, Half-Life set 640x480x16, then GTA III's
 * gl_caps_format QUERYs ran). "context": right after the capability context
 * is created, before WineD3D makes it current (its capability probe);
 * "formats": when WineD3D reads the board (gl_adapter_query), after the
 * capability context is current and before its pixel-format enumeration
 * (wined3d_adapter_init_fb_cfgs, gl_caps_format), the trial's order. The
 * kernel's admission at the new mode is ready (the trial's mode_ready
 * probes answered 0); the change is the mode's extent. Once per run. */
extern int d3d_caps_mode_change;
static unsigned caps_mode_changes;
unsigned d3d_native_caps_mode_changes(void) { return caps_mode_changes; }
static void caps_mode_change_now(void) {
    if(caps_mode_changes) return;
    assert(d3d_mode_w==1024 && d3d_mode_h==768);
    d3d_mode_w=640;d3d_mode_h=480;caps_mode_changes++;
}
static HGLRC W32API caps_context_then_mode_change(HDC dc) {
    HGLRC h=w32_gl_caps_context(dc);
    if(d3d_caps_mode_change==1) caps_mode_change_now();
    return h;
}
static BOOL W32API adapter_query_then_mode_change(DWORD *out,char *name,DWORD bytes) {
    extern BOOL W32API w32_gl_adapter_query(DWORD *,char *,DWORD);
    if(d3d_caps_mode_change==2) caps_mode_change_now();
    return w32_gl_adapter_query(out,name,bytes);
}
void *d3d_mesa_proc(const char *name) {
#ifdef D3D_RW_PROCS
    if(d3d_rwframe && !strcmp(name,"glBegin")) return (void *)rw_gl_begin;
    if(d3d_rwframe && !strcmp(name,"glDrawElements")) return (void *)rw_gl_elements;
#endif
    extern BOOL W32API w32_gl_present_source(HDC,unsigned);
    extern BOOL W32API w32_gl_caps_gamma(HDC);
    extern BOOL W32API w32_gl_caps_window(HDC);
    extern BOOL W32API w32_gl_adapter_query(DWORD *,char *,DWORD);
    extern BOOL W32API w32_gl_caps_generation(DWORD *);
    extern int W32API w32_gl_caps_recorded_window(DWORD);
    extern DWORD W32API w32_gl_caps_probes(DWORD *);
    if(d3d_caps_mode_change && !strcmp(name,"gl_adapter_query")) return (void *)adapter_query_then_mode_change;
    if(d3d_caps_mode_change && !strcmp(name,"gl_caps_context")) return (void *)caps_context_then_mode_change;
    if(!strcmp(name,"gl_adapter_query")) return (void *)w32_gl_adapter_query; /* fx-d3d89 round 2 */
    if(!strcmp(name,"gl_caps_gamma")) return (void *)w32_gl_caps_gamma; /* fx-d3dsav round 2 */
    if(!strcmp(name,"gl_caps_window")) return (void *)w32_gl_caps_window; /* fx-d3dsav round 6 */
    if(!strcmp(name,"gl_present_source")) return (void *)fixture_present_source; /* fx-d3dsav round 4 */
    if(!strcmp(name,"gl_caps_format")) return (void *)w32_gl_caps_format;
    if(!strcmp(name,"gl_screen_format")) return (void *)w32_gl_screen_format;
    if(!strcmp(name,"gl_caps_context")) return (void *)w32_gl_caps_context;
    /* fx-d3dbeta (lead decision 2): the probe-cost entries, WineD3D's adapter
     * cache key and the authored DirectDraw's kept answer. */
    if(!strcmp(name,"gl_caps_generation")) return (void *)w32_gl_caps_generation;
    if(!strcmp(name,"gl_caps_recorded_window")) return (void *)w32_gl_caps_recorded_window;
    if(!strcmp(name,"gl_caps_probes")) return (void *)w32_gl_caps_probes;
    if(!strcmp(name,"glAccum"))return (void *)w32_glAccum;
    if(!strcmp(name,"glAlphaFunc"))return (void *)w32_glAlphaFunc;
    if(!strcmp(name,"glAreTexturesResident"))return (void *)w32_glAreTexturesResident;
    if(!strcmp(name,"glArrayElement"))return (void *)w32_glArrayElement;
    if(!strcmp(name,"glBegin"))return (void *)w32_glBegin;
    if(!strcmp(name,"glBindTexture"))return (void *)w32_glBindTexture;
    if(!strcmp(name,"glBitmap"))return (void *)w32_glBitmap;
    if(!strcmp(name,"glBlendFunc"))return (void *)w32_glBlendFunc;
    if(!strcmp(name,"glCallList"))return (void *)w32_glCallList;
    if(!strcmp(name,"glCallLists"))return (void *)w32_glCallLists;
    if(!strcmp(name,"glClear"))return (void *)w32_glClear;
    if(!strcmp(name,"glClearAccum"))return (void *)w32_glClearAccum;
    if(!strcmp(name,"glClearColor"))return (void *)w32_glClearColor;
    if(!strcmp(name,"glClearDepth"))return (void *)w32_glClearDepth;
    if(!strcmp(name,"glClearIndex"))return (void *)w32_glClearIndex;
    if(!strcmp(name,"glClearStencil"))return (void *)w32_glClearStencil;
    if(!strcmp(name,"glClipPlane"))return (void *)w32_glClipPlane;
    if(!strcmp(name,"glColor3b"))return (void *)w32_glColor3b;
    if(!strcmp(name,"glColor3bv"))return (void *)w32_glColor3bv;
    if(!strcmp(name,"glColor3d"))return (void *)w32_glColor3d;
    if(!strcmp(name,"glColor3dv"))return (void *)w32_glColor3dv;
    if(!strcmp(name,"glColor3f"))return (void *)w32_glColor3f;
    if(!strcmp(name,"glColor3fv"))return (void *)w32_glColor3fv;
    if(!strcmp(name,"glColor3i"))return (void *)w32_glColor3i;
    if(!strcmp(name,"glColor3iv"))return (void *)w32_glColor3iv;
    if(!strcmp(name,"glColor3s"))return (void *)w32_glColor3s;
    if(!strcmp(name,"glColor3sv"))return (void *)w32_glColor3sv;
    if(!strcmp(name,"glColor3ub"))return (void *)w32_glColor3ub;
    if(!strcmp(name,"glColor3ubv"))return (void *)w32_glColor3ubv;
    if(!strcmp(name,"glColor3ui"))return (void *)w32_glColor3ui;
    if(!strcmp(name,"glColor3uiv"))return (void *)w32_glColor3uiv;
    if(!strcmp(name,"glColor3us"))return (void *)w32_glColor3us;
    if(!strcmp(name,"glColor3usv"))return (void *)w32_glColor3usv;
    if(!strcmp(name,"glColor4b"))return (void *)w32_glColor4b;
    if(!strcmp(name,"glColor4bv"))return (void *)w32_glColor4bv;
    if(!strcmp(name,"glColor4d"))return (void *)w32_glColor4d;
    if(!strcmp(name,"glColor4dv"))return (void *)w32_glColor4dv;
    if(!strcmp(name,"glColor4f"))return (void *)w32_glColor4f;
    if(!strcmp(name,"glColor4fv"))return (void *)w32_glColor4fv;
    if(!strcmp(name,"glColor4i"))return (void *)w32_glColor4i;
    if(!strcmp(name,"glColor4iv"))return (void *)w32_glColor4iv;
    if(!strcmp(name,"glColor4s"))return (void *)w32_glColor4s;
    if(!strcmp(name,"glColor4sv"))return (void *)w32_glColor4sv;
    if(!strcmp(name,"glColor4ub"))return (void *)w32_glColor4ub;
    if(!strcmp(name,"glColor4ubv"))return (void *)w32_glColor4ubv;
    if(!strcmp(name,"glColor4ui"))return (void *)w32_glColor4ui;
    if(!strcmp(name,"glColor4uiv"))return (void *)w32_glColor4uiv;
    if(!strcmp(name,"glColor4us"))return (void *)w32_glColor4us;
    if(!strcmp(name,"glColor4usv"))return (void *)w32_glColor4usv;
    if(!strcmp(name,"glColorMask"))return (void *)w32_glColorMask;
    if(!strcmp(name,"glColorMaterial"))return (void *)w32_glColorMaterial;
    if(!strcmp(name,"glColorPointer"))return (void *)w32_glColorPointer;
    if(!strcmp(name,"glCopyPixels"))return (void *)w32_glCopyPixels;
    if(!strcmp(name,"glCopyTexImage1D"))return (void *)w32_glCopyTexImage1D;
    if(!strcmp(name,"glCopyTexImage2D"))return (void *)w32_glCopyTexImage2D;
    if(!strcmp(name,"glCopyTexSubImage1D"))return (void *)w32_glCopyTexSubImage1D;
    if(!strcmp(name,"glCopyTexSubImage2D"))return (void *)w32_glCopyTexSubImage2D;
    if(!strcmp(name,"glCullFace"))return (void *)w32_glCullFace;
    if(!strcmp(name,"glDeleteLists"))return (void *)w32_glDeleteLists;
    if(!strcmp(name,"glDeleteTextures"))return (void *)w32_glDeleteTextures;
    if(!strcmp(name,"glDepthFunc"))return (void *)w32_glDepthFunc;
    if(!strcmp(name,"glDepthMask"))return (void *)w32_glDepthMask;
    if(!strcmp(name,"glDepthRange"))return (void *)w32_glDepthRange;
    if(!strcmp(name,"glDisable"))return (void *)w32_glDisable;
    if(!strcmp(name,"glDisableClientState"))return (void *)w32_glDisableClientState;
    if(!strcmp(name,"glDrawArrays"))return (void *)w32_glDrawArrays;
    if(!strcmp(name,"glDrawBuffer"))return (void *)w32_glDrawBuffer;
    if(!strcmp(name,"glDrawElements"))return (void *)w32_glDrawElements;
    if(!strcmp(name,"glDrawPixels"))return (void *)w32_glDrawPixels;
    if(!strcmp(name,"glEdgeFlag"))return (void *)w32_glEdgeFlag;
    if(!strcmp(name,"glEdgeFlagPointer"))return (void *)w32_glEdgeFlagPointer;
    if(!strcmp(name,"glEdgeFlagv"))return (void *)w32_glEdgeFlagv;
    if(!strcmp(name,"glEnable"))return (void *)w32_glEnable;
    if(!strcmp(name,"glEnableClientState"))return (void *)w32_glEnableClientState;
    if(!strcmp(name,"glEnd"))return (void *)w32_glEnd;
    if(!strcmp(name,"glEndList"))return (void *)w32_glEndList;
    if(!strcmp(name,"glEvalCoord1d"))return (void *)w32_glEvalCoord1d;
    if(!strcmp(name,"glEvalCoord1dv"))return (void *)w32_glEvalCoord1dv;
    if(!strcmp(name,"glEvalCoord1f"))return (void *)w32_glEvalCoord1f;
    if(!strcmp(name,"glEvalCoord1fv"))return (void *)w32_glEvalCoord1fv;
    if(!strcmp(name,"glEvalCoord2d"))return (void *)w32_glEvalCoord2d;
    if(!strcmp(name,"glEvalCoord2dv"))return (void *)w32_glEvalCoord2dv;
    if(!strcmp(name,"glEvalCoord2f"))return (void *)w32_glEvalCoord2f;
    if(!strcmp(name,"glEvalCoord2fv"))return (void *)w32_glEvalCoord2fv;
    if(!strcmp(name,"glEvalMesh1"))return (void *)w32_glEvalMesh1;
    if(!strcmp(name,"glEvalMesh2"))return (void *)w32_glEvalMesh2;
    if(!strcmp(name,"glEvalPoint1"))return (void *)w32_glEvalPoint1;
    if(!strcmp(name,"glEvalPoint2"))return (void *)w32_glEvalPoint2;
    if(!strcmp(name,"glFeedbackBuffer"))return (void *)w32_glFeedbackBuffer;
    if(!strcmp(name,"glFinish"))return (void *)w32_glFinish;
    if(!strcmp(name,"glFlush"))return (void *)w32_glFlush;
    if(!strcmp(name,"glFogf"))return (void *)w32_glFogf;
    if(!strcmp(name,"glFogfv"))return (void *)w32_glFogfv;
    if(!strcmp(name,"glFogi"))return (void *)w32_glFogi;
    if(!strcmp(name,"glFogiv"))return (void *)w32_glFogiv;
    if(!strcmp(name,"glFrontFace"))return (void *)w32_glFrontFace;
    if(!strcmp(name,"glFrustum"))return (void *)w32_glFrustum;
    if(!strcmp(name,"glGenLists"))return (void *)w32_glGenLists;
    if(!strcmp(name,"glGenTextures"))return (void *)w32_glGenTextures;
    if(!strcmp(name,"glGetBooleanv"))return (void *)w32_glGetBooleanv;
    if(!strcmp(name,"glGetClipPlane"))return (void *)w32_glGetClipPlane;
    if(!strcmp(name,"glGetDoublev"))return (void *)w32_glGetDoublev;
    if(!strcmp(name,"glGetError"))return (void *)d3d_scene_gl_error;
    if(!strcmp(name,"glGetFloatv"))return (void *)w32_glGetFloatv;
    if(!strcmp(name,"glGetIntegerv"))return (void *)w32_glGetIntegerv;
    if(!strcmp(name,"glGetLightfv"))return (void *)w32_glGetLightfv;
    if(!strcmp(name,"glGetLightiv"))return (void *)w32_glGetLightiv;
    if(!strcmp(name,"glGetMapdv"))return (void *)w32_glGetMapdv;
    if(!strcmp(name,"glGetMapfv"))return (void *)w32_glGetMapfv;
    if(!strcmp(name,"glGetMapiv"))return (void *)w32_glGetMapiv;
    if(!strcmp(name,"glGetMaterialfv"))return (void *)w32_glGetMaterialfv;
    if(!strcmp(name,"glGetMaterialiv"))return (void *)w32_glGetMaterialiv;
    if(!strcmp(name,"glGetPixelMapfv"))return (void *)w32_glGetPixelMapfv;
    if(!strcmp(name,"glGetPixelMapuiv"))return (void *)w32_glGetPixelMapuiv;
    if(!strcmp(name,"glGetPixelMapusv"))return (void *)w32_glGetPixelMapusv;
    if(!strcmp(name,"glGetPointerv"))return (void *)w32_glGetPointerv;
    if(!strcmp(name,"glGetPolygonStipple"))return (void *)w32_glGetPolygonStipple;
    if(!strcmp(name,"glGetString"))return (void *)w32_glGetString;
    if(!strcmp(name,"glGetTexEnvfv"))return (void *)w32_glGetTexEnvfv;
    if(!strcmp(name,"glGetTexEnviv"))return (void *)w32_glGetTexEnviv;
    if(!strcmp(name,"glGetTexGendv"))return (void *)w32_glGetTexGendv;
    if(!strcmp(name,"glGetTexGenfv"))return (void *)w32_glGetTexGenfv;
    if(!strcmp(name,"glGetTexGeniv"))return (void *)w32_glGetTexGeniv;
    if(!strcmp(name,"glGetTexImage"))return (void *)w32_glGetTexImage;
    if(!strcmp(name,"glGetTexLevelParameterfv"))return (void *)w32_glGetTexLevelParameterfv;
    if(!strcmp(name,"glGetTexLevelParameteriv"))return (void *)w32_glGetTexLevelParameteriv;
    if(!strcmp(name,"glGetTexParameterfv"))return (void *)w32_glGetTexParameterfv;
    if(!strcmp(name,"glGetTexParameteriv"))return (void *)w32_glGetTexParameteriv;
    if(!strcmp(name,"glHint"))return (void *)w32_glHint;
    if(!strcmp(name,"glIndexMask"))return (void *)w32_glIndexMask;
    if(!strcmp(name,"glIndexPointer"))return (void *)w32_glIndexPointer;
    if(!strcmp(name,"glIndexd"))return (void *)w32_glIndexd;
    if(!strcmp(name,"glIndexdv"))return (void *)w32_glIndexdv;
    if(!strcmp(name,"glIndexf"))return (void *)w32_glIndexf;
    if(!strcmp(name,"glIndexfv"))return (void *)w32_glIndexfv;
    if(!strcmp(name,"glIndexi"))return (void *)w32_glIndexi;
    if(!strcmp(name,"glIndexiv"))return (void *)w32_glIndexiv;
    if(!strcmp(name,"glIndexs"))return (void *)w32_glIndexs;
    if(!strcmp(name,"glIndexsv"))return (void *)w32_glIndexsv;
    if(!strcmp(name,"glIndexub"))return (void *)w32_glIndexub;
    if(!strcmp(name,"glIndexubv"))return (void *)w32_glIndexubv;
    if(!strcmp(name,"glInitNames"))return (void *)w32_glInitNames;
    if(!strcmp(name,"glInterleavedArrays"))return (void *)w32_glInterleavedArrays;
    if(!strcmp(name,"glIsEnabled"))return (void *)w32_glIsEnabled;
    if(!strcmp(name,"glIsList"))return (void *)w32_glIsList;
    if(!strcmp(name,"glIsTexture"))return (void *)w32_glIsTexture;
    if(!strcmp(name,"glLightModelf"))return (void *)w32_glLightModelf;
    if(!strcmp(name,"glLightModelfv"))return (void *)w32_glLightModelfv;
    if(!strcmp(name,"glLightModeli"))return (void *)w32_glLightModeli;
    if(!strcmp(name,"glLightModeliv"))return (void *)w32_glLightModeliv;
    if(!strcmp(name,"glLightf"))return (void *)w32_glLightf;
    if(!strcmp(name,"glLightfv"))return (void *)w32_glLightfv;
    if(!strcmp(name,"glLighti"))return (void *)w32_glLighti;
    if(!strcmp(name,"glLightiv"))return (void *)w32_glLightiv;
    if(!strcmp(name,"glLineStipple"))return (void *)w32_glLineStipple;
    if(!strcmp(name,"glLineWidth"))return (void *)w32_glLineWidth;
    if(!strcmp(name,"glListBase"))return (void *)w32_glListBase;
    if(!strcmp(name,"glLoadIdentity"))return (void *)w32_glLoadIdentity;
    if(!strcmp(name,"glLoadMatrixd"))return (void *)w32_glLoadMatrixd;
    if(!strcmp(name,"glLoadMatrixf"))return (void *)w32_glLoadMatrixf;
    if(!strcmp(name,"glLoadName"))return (void *)w32_glLoadName;
    if(!strcmp(name,"glLogicOp"))return (void *)w32_glLogicOp;
    if(!strcmp(name,"glMap1d"))return (void *)w32_glMap1d;
    if(!strcmp(name,"glMap1f"))return (void *)w32_glMap1f;
    if(!strcmp(name,"glMap2d"))return (void *)w32_glMap2d;
    if(!strcmp(name,"glMap2f"))return (void *)w32_glMap2f;
    if(!strcmp(name,"glMapGrid1d"))return (void *)w32_glMapGrid1d;
    if(!strcmp(name,"glMapGrid1f"))return (void *)w32_glMapGrid1f;
    if(!strcmp(name,"glMapGrid2d"))return (void *)w32_glMapGrid2d;
    if(!strcmp(name,"glMapGrid2f"))return (void *)w32_glMapGrid2f;
    if(!strcmp(name,"glMaterialf"))return (void *)w32_glMaterialf;
    if(!strcmp(name,"glMaterialfv"))return (void *)w32_glMaterialfv;
    if(!strcmp(name,"glMateriali"))return (void *)w32_glMateriali;
    if(!strcmp(name,"glMaterialiv"))return (void *)w32_glMaterialiv;
    if(!strcmp(name,"glMatrixMode"))return (void *)w32_glMatrixMode;
    if(!strcmp(name,"glMultMatrixd"))return (void *)w32_glMultMatrixd;
    if(!strcmp(name,"glMultMatrixf"))return (void *)w32_glMultMatrixf;
    if(!strcmp(name,"glNewList"))return (void *)w32_glNewList;
    if(!strcmp(name,"glNormal3b"))return (void *)w32_glNormal3b;
    if(!strcmp(name,"glNormal3bv"))return (void *)w32_glNormal3bv;
    if(!strcmp(name,"glNormal3d"))return (void *)w32_glNormal3d;
    if(!strcmp(name,"glNormal3dv"))return (void *)w32_glNormal3dv;
    if(!strcmp(name,"glNormal3f"))return (void *)w32_glNormal3f;
    if(!strcmp(name,"glNormal3fv"))return (void *)w32_glNormal3fv;
    if(!strcmp(name,"glNormal3i"))return (void *)w32_glNormal3i;
    if(!strcmp(name,"glNormal3iv"))return (void *)w32_glNormal3iv;
    if(!strcmp(name,"glNormal3s"))return (void *)w32_glNormal3s;
    if(!strcmp(name,"glNormal3sv"))return (void *)w32_glNormal3sv;
    if(!strcmp(name,"glNormalPointer"))return (void *)w32_glNormalPointer;
    if(!strcmp(name,"glOrtho"))return (void *)w32_glOrtho;
    if(!strcmp(name,"glPassThrough"))return (void *)w32_glPassThrough;
    if(!strcmp(name,"glPixelMapfv"))return (void *)w32_glPixelMapfv;
    if(!strcmp(name,"glPixelMapuiv"))return (void *)w32_glPixelMapuiv;
    if(!strcmp(name,"glPixelMapusv"))return (void *)w32_glPixelMapusv;
    if(!strcmp(name,"glPixelStoref"))return (void *)w32_glPixelStoref;
    if(!strcmp(name,"glPixelStorei"))return (void *)w32_glPixelStorei;
    if(!strcmp(name,"glPixelTransferf"))return (void *)w32_glPixelTransferf;
    if(!strcmp(name,"glPixelTransferi"))return (void *)w32_glPixelTransferi;
    if(!strcmp(name,"glPixelZoom"))return (void *)w32_glPixelZoom;
    if(!strcmp(name,"glPointSize"))return (void *)w32_glPointSize;
    if(!strcmp(name,"glPolygonMode"))return (void *)w32_glPolygonMode;
    if(!strcmp(name,"glPolygonOffset"))return (void *)w32_glPolygonOffset;
    if(!strcmp(name,"glPolygonStipple"))return (void *)w32_glPolygonStipple;
    if(!strcmp(name,"glPopAttrib"))return (void *)w32_glPopAttrib;
    if(!strcmp(name,"glPopClientAttrib"))return (void *)w32_glPopClientAttrib;
    if(!strcmp(name,"glPopMatrix"))return (void *)w32_glPopMatrix;
    if(!strcmp(name,"glPopName"))return (void *)w32_glPopName;
    if(!strcmp(name,"glPrioritizeTextures"))return (void *)w32_glPrioritizeTextures;
    if(!strcmp(name,"glPushAttrib"))return (void *)w32_glPushAttrib;
    if(!strcmp(name,"glPushClientAttrib"))return (void *)w32_glPushClientAttrib;
    if(!strcmp(name,"glPushMatrix"))return (void *)w32_glPushMatrix;
    if(!strcmp(name,"glPushName"))return (void *)w32_glPushName;
    if(!strcmp(name,"glRasterPos2d"))return (void *)w32_glRasterPos2d;
    if(!strcmp(name,"glRasterPos2dv"))return (void *)w32_glRasterPos2dv;
    if(!strcmp(name,"glRasterPos2f"))return (void *)w32_glRasterPos2f;
    if(!strcmp(name,"glRasterPos2fv"))return (void *)w32_glRasterPos2fv;
    if(!strcmp(name,"glRasterPos2i"))return (void *)w32_glRasterPos2i;
    if(!strcmp(name,"glRasterPos2iv"))return (void *)w32_glRasterPos2iv;
    if(!strcmp(name,"glRasterPos2s"))return (void *)w32_glRasterPos2s;
    if(!strcmp(name,"glRasterPos2sv"))return (void *)w32_glRasterPos2sv;
    if(!strcmp(name,"glRasterPos3d"))return (void *)w32_glRasterPos3d;
    if(!strcmp(name,"glRasterPos3dv"))return (void *)w32_glRasterPos3dv;
    if(!strcmp(name,"glRasterPos3f"))return (void *)w32_glRasterPos3f;
    if(!strcmp(name,"glRasterPos3fv"))return (void *)w32_glRasterPos3fv;
    if(!strcmp(name,"glRasterPos3i"))return (void *)w32_glRasterPos3i;
    if(!strcmp(name,"glRasterPos3iv"))return (void *)w32_glRasterPos3iv;
    if(!strcmp(name,"glRasterPos3s"))return (void *)w32_glRasterPos3s;
    if(!strcmp(name,"glRasterPos3sv"))return (void *)w32_glRasterPos3sv;
    if(!strcmp(name,"glRasterPos4d"))return (void *)w32_glRasterPos4d;
    if(!strcmp(name,"glRasterPos4dv"))return (void *)w32_glRasterPos4dv;
    if(!strcmp(name,"glRasterPos4f"))return (void *)w32_glRasterPos4f;
    if(!strcmp(name,"glRasterPos4fv"))return (void *)w32_glRasterPos4fv;
    if(!strcmp(name,"glRasterPos4i"))return (void *)w32_glRasterPos4i;
    if(!strcmp(name,"glRasterPos4iv"))return (void *)w32_glRasterPos4iv;
    if(!strcmp(name,"glRasterPos4s"))return (void *)w32_glRasterPos4s;
    if(!strcmp(name,"glRasterPos4sv"))return (void *)w32_glRasterPos4sv;
    if(!strcmp(name,"glReadBuffer"))return (void *)w32_glReadBuffer;
    if(!strcmp(name,"glReadPixels"))return (void *)w32_glReadPixels;
    if(!strcmp(name,"glRectd"))return (void *)w32_glRectd;
    if(!strcmp(name,"glRectdv"))return (void *)w32_glRectdv;
    if(!strcmp(name,"glRectf"))return (void *)w32_glRectf;
    if(!strcmp(name,"glRectfv"))return (void *)w32_glRectfv;
    if(!strcmp(name,"glRecti"))return (void *)w32_glRecti;
    if(!strcmp(name,"glRectiv"))return (void *)w32_glRectiv;
    if(!strcmp(name,"glRects"))return (void *)w32_glRects;
    if(!strcmp(name,"glRectsv"))return (void *)w32_glRectsv;
    if(!strcmp(name,"glRenderMode"))return (void *)w32_glRenderMode;
    if(!strcmp(name,"glRotated"))return (void *)w32_glRotated;
    if(!strcmp(name,"glRotatef"))return (void *)w32_glRotatef;
    if(!strcmp(name,"glScaled"))return (void *)w32_glScaled;
    if(!strcmp(name,"glScalef"))return (void *)w32_glScalef;
    if(!strcmp(name,"glScissor"))return (void *)w32_glScissor;
    if(!strcmp(name,"glSelectBuffer"))return (void *)w32_glSelectBuffer;
    if(!strcmp(name,"glShadeModel"))return (void *)w32_glShadeModel;
    if(!strcmp(name,"glStencilFunc"))return (void *)w32_glStencilFunc;
    if(!strcmp(name,"glStencilMask"))return (void *)w32_glStencilMask;
    if(!strcmp(name,"glStencilOp"))return (void *)w32_glStencilOp;
    if(!strcmp(name,"glTexCoord1d"))return (void *)w32_glTexCoord1d;
    if(!strcmp(name,"glTexCoord1dv"))return (void *)w32_glTexCoord1dv;
    if(!strcmp(name,"glTexCoord1f"))return (void *)w32_glTexCoord1f;
    if(!strcmp(name,"glTexCoord1fv"))return (void *)w32_glTexCoord1fv;
    if(!strcmp(name,"glTexCoord1i"))return (void *)w32_glTexCoord1i;
    if(!strcmp(name,"glTexCoord1iv"))return (void *)w32_glTexCoord1iv;
    if(!strcmp(name,"glTexCoord1s"))return (void *)w32_glTexCoord1s;
    if(!strcmp(name,"glTexCoord1sv"))return (void *)w32_glTexCoord1sv;
    if(!strcmp(name,"glTexCoord2d"))return (void *)w32_glTexCoord2d;
    if(!strcmp(name,"glTexCoord2dv"))return (void *)w32_glTexCoord2dv;
    if(!strcmp(name,"glTexCoord2f"))return (void *)w32_glTexCoord2f;
    if(!strcmp(name,"glTexCoord2fv"))return (void *)w32_glTexCoord2fv;
    if(!strcmp(name,"glTexCoord2i"))return (void *)w32_glTexCoord2i;
    if(!strcmp(name,"glTexCoord2iv"))return (void *)w32_glTexCoord2iv;
    if(!strcmp(name,"glTexCoord2s"))return (void *)w32_glTexCoord2s;
    if(!strcmp(name,"glTexCoord2sv"))return (void *)w32_glTexCoord2sv;
    if(!strcmp(name,"glTexCoord3d"))return (void *)w32_glTexCoord3d;
    if(!strcmp(name,"glTexCoord3dv"))return (void *)w32_glTexCoord3dv;
    if(!strcmp(name,"glTexCoord3f"))return (void *)w32_glTexCoord3f;
    if(!strcmp(name,"glTexCoord3fv"))return (void *)w32_glTexCoord3fv;
    if(!strcmp(name,"glTexCoord3i"))return (void *)w32_glTexCoord3i;
    if(!strcmp(name,"glTexCoord3iv"))return (void *)w32_glTexCoord3iv;
    if(!strcmp(name,"glTexCoord3s"))return (void *)w32_glTexCoord3s;
    if(!strcmp(name,"glTexCoord3sv"))return (void *)w32_glTexCoord3sv;
    if(!strcmp(name,"glTexCoord4d"))return (void *)w32_glTexCoord4d;
    if(!strcmp(name,"glTexCoord4dv"))return (void *)w32_glTexCoord4dv;
    if(!strcmp(name,"glTexCoord4f"))return (void *)w32_glTexCoord4f;
    if(!strcmp(name,"glTexCoord4fv"))return (void *)w32_glTexCoord4fv;
    if(!strcmp(name,"glTexCoord4i"))return (void *)w32_glTexCoord4i;
    if(!strcmp(name,"glTexCoord4iv"))return (void *)w32_glTexCoord4iv;
    if(!strcmp(name,"glTexCoord4s"))return (void *)w32_glTexCoord4s;
    if(!strcmp(name,"glTexCoord4sv"))return (void *)w32_glTexCoord4sv;
    if(!strcmp(name,"glTexCoordPointer"))return (void *)w32_glTexCoordPointer;
    if(!strcmp(name,"glTexEnvf"))return (void *)w32_glTexEnvf;
    if(!strcmp(name,"glTexEnvfv"))return (void *)w32_glTexEnvfv;
    if(!strcmp(name,"glTexEnvi"))return (void *)w32_glTexEnvi;
    if(!strcmp(name,"glTexEnviv"))return (void *)w32_glTexEnviv;
    if(!strcmp(name,"glTexGend"))return (void *)w32_glTexGend;
    if(!strcmp(name,"glTexGendv"))return (void *)w32_glTexGendv;
    if(!strcmp(name,"glTexGenf"))return (void *)w32_glTexGenf;
    if(!strcmp(name,"glTexGenfv"))return (void *)w32_glTexGenfv;
    if(!strcmp(name,"glTexGeni"))return (void *)w32_glTexGeni;
    if(!strcmp(name,"glTexGeniv"))return (void *)w32_glTexGeniv;
    if(!strcmp(name,"glTexImage1D"))return (void *)w32_glTexImage1D;
    if(!strcmp(name,"glTexImage2D"))return (void *)w32_glTexImage2D;
    if(!strcmp(name,"glTexParameterf"))return (void *)w32_glTexParameterf;
    if(!strcmp(name,"glTexParameterfv"))return (void *)w32_glTexParameterfv;
    if(!strcmp(name,"glTexParameteri"))return (void *)w32_glTexParameteri;
    if(!strcmp(name,"glTexParameteriv"))return (void *)w32_glTexParameteriv;
    if(!strcmp(name,"glTexSubImage1D"))return (void *)w32_glTexSubImage1D;
    if(!strcmp(name,"glTexSubImage2D"))return (void *)w32_glTexSubImage2D;
    if(!strcmp(name,"glTranslated"))return (void *)w32_glTranslated;
    if(!strcmp(name,"glTranslatef"))return (void *)w32_glTranslatef;
    if(!strcmp(name,"glVertex2d"))return (void *)w32_glVertex2d;
    if(!strcmp(name,"glVertex2dv"))return (void *)w32_glVertex2dv;
    if(!strcmp(name,"glVertex2f"))return (void *)w32_glVertex2f;
    if(!strcmp(name,"glVertex2fv"))return (void *)w32_glVertex2fv;
    if(!strcmp(name,"glVertex2i"))return (void *)w32_glVertex2i;
    if(!strcmp(name,"glVertex2iv"))return (void *)w32_glVertex2iv;
    if(!strcmp(name,"glVertex2s"))return (void *)w32_glVertex2s;
    if(!strcmp(name,"glVertex2sv"))return (void *)w32_glVertex2sv;
    if(!strcmp(name,"glVertex3d"))return (void *)w32_glVertex3d;
    if(!strcmp(name,"glVertex3dv"))return (void *)w32_glVertex3dv;
    if(!strcmp(name,"glVertex3f"))return (void *)w32_glVertex3f;
    if(!strcmp(name,"glVertex3fv"))return (void *)w32_glVertex3fv;
    if(!strcmp(name,"glVertex3i"))return (void *)w32_glVertex3i;
    if(!strcmp(name,"glVertex3iv"))return (void *)w32_glVertex3iv;
    if(!strcmp(name,"glVertex3s"))return (void *)w32_glVertex3s;
    if(!strcmp(name,"glVertex3sv"))return (void *)w32_glVertex3sv;
    if(!strcmp(name,"glVertex4d"))return (void *)w32_glVertex4d;
    if(!strcmp(name,"glVertex4dv"))return (void *)w32_glVertex4dv;
    if(!strcmp(name,"glVertex4f"))return (void *)w32_glVertex4f;
    if(!strcmp(name,"glVertex4fv"))return (void *)w32_glVertex4fv;
    if(!strcmp(name,"glVertex4i"))return (void *)w32_glVertex4i;
    if(!strcmp(name,"glVertex4iv"))return (void *)w32_glVertex4iv;
    if(!strcmp(name,"glVertex4s"))return (void *)w32_glVertex4s;
    if(!strcmp(name,"glVertex4sv"))return (void *)w32_glVertex4sv;
    if(!strcmp(name,"glVertexPointer"))return (void *)w32_glVertexPointer;
    if(!strcmp(name,"glViewport"))return (void *)w32_glViewport;
    if(!strcmp(name,"wglCreateContext"))return (void *)wglCreateContext;
    if(!strcmp(name,"wglDeleteContext"))return (void *)wglDeleteContext;
    if(!strcmp(name,"wglMakeCurrent"))return (void *)wglMakeCurrent;
    if(!strcmp(name,"wglGetCurrentContext"))return (void *)wglGetCurrentContext;
    if(!strcmp(name,"wglGetCurrentDC"))return (void *)wglGetCurrentDC;
    if(!strcmp(name,"wglShareLists"))return (void *)wglShareLists;
    if(!strcmp(name,"wglGetProcAddress"))return (void *)wglGetProcAddress;
    if(!strcmp(name,"wglSwapBuffers"))return (void *)w32_gl_swap;
    if(!strcmp(name,"wglGetPixelFormat"))return (void *)GetPixelFormat;
    return wglGetProcAddress(name);
}
/* fx-d3dsav round 14 (lead decision 1 on round 13): the authored DirectDraw's
 * GetCaps question (sdk/win32/ddraw/glcaps.c) over this family's production
 * opengl32 (its capability context and gl_caps_window, through
 * d3d_mesa_proc) and the fixture's USER window and GDI pixel-format
 * boundary, as a DirectDraw-first program asks it before any Direct3D
 * request. Counts the capability window's lifetime; no GPU client opens. */
extern void *(*dd_gl_proc)(const char *, const char *);
extern void *(*dd_gl_load)(const char *, BOOL *);
extern BOOL (W32API *dd_gl_free)(void *);
extern BOOL dd_gl_window_rendering(DWORD);
extern uintptr_t d3d_native_CreateWindowExA(DWORD, const char *, const char *, DWORD, int, int, int, int,
                                            uintptr_t, uintptr_t, uintptr_t, void *);
extern BOOL d3d_native_DestroyWindow(uintptr_t);
extern uintptr_t d3d_native_GetDC(uintptr_t);
extern int d3d_native_ReleaseDC(uintptr_t, uintptr_t);
extern uint16_t d3d_native_RegisterClassA(const void *);
extern intptr_t d3d_native_DefWindowProcA(uintptr_t, unsigned, uintptr_t, intptr_t);
extern int GetSystemMetrics(int);
static struct { unsigned windows, destroyed, dcs, released; } authored_caps;
static uintptr_t W32API authored_create_window(DWORD ex, const char *cls, const char *title, DWORD style, int x,
        int y, int w, int h, uintptr_t parent, uintptr_t menu, uintptr_t instance, void *param) {
    assert(!(style & 0x10000000u) && !(style & 0x80000000u)); /* never visible, never a popup */
    assert(w == (int)d3d_mode_w && h == (int)d3d_mode_h);
    authored_caps.windows++;
    return d3d_native_CreateWindowExA(ex, cls, title, style, x, y, w, h, parent, menu, instance, param);
}
static BOOL W32API authored_destroy_window(uintptr_t w) { authored_caps.destroyed++; return d3d_native_DestroyWindow(w); }
static uintptr_t W32API authored_get_dc(uintptr_t w) { authored_caps.dcs++; return d3d_native_GetDC(w); }
static int W32API authored_release_dc(uintptr_t w, uintptr_t dc) { authored_caps.released++; return d3d_native_ReleaseDC(w, dc); }
static void *authored_proc(const char *module, const char *name) {
    if (!strcmp(module, "opengl32.dll")) return d3d_mesa_proc(name);
    if (!strcmp(name, "RegisterClassA")) return (void *)d3d_native_RegisterClassA;
    if (!strcmp(name, "CreateWindowExA")) return (void *)authored_create_window;
    if (!strcmp(name, "DestroyWindow")) return (void *)authored_destroy_window;
    if (!strcmp(name, "GetDC")) return (void *)authored_get_dc;
    if (!strcmp(name, "ReleaseDC")) return (void *)authored_release_dc;
    if (!strcmp(name, "GetSystemMetrics")) return (void *)GetSystemMetrics;
    if (!strcmp(name, "DefWindowProcA")) return (void *)d3d_native_DefWindowProcA;
    if (!strcmp(name, "ChoosePixelFormat")) return (void *)ChoosePixelFormat;
    if (!strcmp(name, "DescribePixelFormat")) return (void *)DescribePixelFormat;
    if (!strcmp(name, "SetPixelFormat")) return (void *)SetPixelFormat;
    fprintf(stderr, "authored DirectDraw asked for %s!%s\n", module, name);
    abort();
}
static void *authored_load(const char *module, BOOL *loaded) { assert(!strcmp(module, "opengl32.dll")); *loaded = 0; return (void *)1; }
static BOOL W32API authored_free(void *module) { (void)module; abort(); }
void *W32API GetModuleHandleA(const char *name) { (void)name; return 0; } /* glcaps.c's default resolver */
/* fx-d3dbeta: EXPECTED capability windows (0 when the process already has
 * this generation's answer, lead decision 2). */
int d3d_authored_window_caps_windows(unsigned expected) {
    void *(*proc)(const char *, const char *) = dd_gl_proc;
    void *(*load)(const char *, BOOL *) = dd_gl_load;
    BOOL (W32API *unload)(void *) = dd_gl_free;
    dd_gl_proc = authored_proc; dd_gl_load = authored_load; dd_gl_free = authored_free;
    memset(&authored_caps, 0, sizeof(authored_caps));
    assert(!wglGetCurrentContext());
    BOOL windowed = dd_gl_window_rendering(D3D_COLOR_BITS);
    dd_gl_proc = proc; dd_gl_load = load; dd_gl_free = unload;
    assert(authored_caps.windows == expected && authored_caps.destroyed == expected && authored_caps.dcs == expected &&
           authored_caps.released == expected);
    assert(!wglGetCurrentContext());
    assert(!model.service->drm); /* the read-only capability context only */
    return windowed ? 1 : 0;
}
int d3d_authored_window_caps(void) {
    assert(!model.opens);
    return d3d_authored_window_caps_windows(1);
}

unsigned d3d_host_window_create(void) {
    for(unsigned i=0;i<16;i++)if(!extra_dc[i]) {
        extra_pixels[i]=calloc((size_t)d3d_mode_w*d3d_mode_h,4);assert(extra_pixels[i]);
        struct w32_dib dib=test_dib(extra_pixels[i],d3d_mode_w,d3d_mode_h,D3D_COLOR_BITS,0,1);
        extra_dc[i]=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(extra_dc[i]);return i+8;
    }
    abort();
}
unsigned d3d_host_window_dc(unsigned w) { return w<8?model.dc:w<24?extra_dc[w-8]:0; }
void d3d_host_window_destroy(unsigned w) {
    assert(w>=8 && w<24 && extra_dc[w-8]);assert(DeleteDC(extra_dc[w-8]));extra_dc[w-8]=0;
    free(extra_pixels[w-8]);extra_pixels[w-8]=0;
}
