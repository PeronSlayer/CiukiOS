/* Complete upstream COM -> WineD3D -> production WGL/Mesa scene.
 * The DRM mock verifies packets, not rasterized pixels. SPDX-License-Identifier: MIT */
#define COBJMACROS
#include <windows.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#if D3D_VERSION == 7
#include <ddraw.h>
#include <d3d.h>
extern HRESULT WINAPI ddraw_native_DirectDrawCreateEx(GUID *,void **,REFIID,IUnknown *);
#define CALL(method,...) IDirect3DDevice7_##method(device,##__VA_ARGS__)
#define STATE(name) D3DRENDERSTATE_##name
#define TRANSFORM(name) D3DTRANSFORMSTATE_##name
typedef IDirect3DDevice7 SceneDevice;
#else
#if D3D_VERSION == 8
#include <d3d8.h>
#define SUFFIX 8
extern IDirect3D8 *WINAPI d3d8_native_Direct3DCreate8(UINT);
#define FACTORY d3d8_native_Direct3DCreate8
#else
#include <d3d9.h>
#define SUFFIX 9
extern IDirect3D9 *WINAPI d3d9_native_Direct3DCreate9(UINT);
#define FACTORY d3d9_native_Direct3DCreate9
#endif
#define JOIN_(a,b) a##b
#define JOIN(a,b) JOIN_(a,b)
#define TYPE(a) JOIN(a,SUFFIX)
#define DX_(a,b,c) IDirect3D##a##b##_##c
#define DX_I(a,b,c) DX_(a,b,c)
#define DX(a,c) DX_I(a,SUFFIX,c)
#define CALL(method,...) DX(Device,method)(device,##__VA_ARGS__)
#define STATE(name) D3DRS_##name
#define TRANSFORM(name) D3DTS_##name
typedef TYPE(IDirect3DDevice) SceneDevice;
#endif
#define CHECK(x) do { HRESULT result=(x); if(FAILED(result)) { fprintf(stderr,"D3D%d %s failed: %08x at %d\n",D3D_VERSION,#x,(unsigned)result,__LINE__); assert(SUCCEEDED(result)); } } while(0)
extern void d3d_scene_cost(void);
extern int d3d_expected_rejection, d3d_draw_only;
extern int d3d_formats_only;
extern int d3d_selected_scene;
extern int d3d_xyz;
extern int d3d_readback;
extern int d3d_unbound_flip;
extern unsigned d3d_texture_format, d3d_depth_format;
extern unsigned d3d_native_color_bits(void);
extern unsigned d3d_native_presents(void);
extern unsigned d3d_native_selected_presents(void);
extern void d3d_native_check_flip(unsigned,int);
extern void d3d_native_check_draw(int);
extern void d3d_native_check_legacy(unsigned);
extern void d3d_native_check_compressed(void);
extern void d3d_native_fail_present(int),d3d_native_swap_guard(void);
extern void d3d_native_flip_scope(int); /* fx-d3d89 round 3 */
extern int d3d_native_planes(void); /* fx-d3d89 round 3: the family presents a selected plane */
extern void d3d_native_lease(int),d3d_native_caps_only(void),d3d_native_start_scene(void);
extern void d3d_native_focus(int);
extern void d3d_native_window_blt(int); /* fx-d3dsav round 3: windowed D3D7 Blt bracket (round 4: route modes) */
/* fx-d3dsav round 4: render-target switch bracket, onscreen check, routes, records. */
extern unsigned long long d3d_native_rt_switch(int);
extern int d3d_native_onscreen(int xyz);
extern void d3d_native_window_routes(unsigned long long *,unsigned long long *,unsigned long long *);
extern const char *d3d_native_diag_records(void);
extern const char *d3d_native_texenv_records(void); /* fx-gtatexenv: wined3d's d3d-texenv words */
extern int d3d_no_window_present;
extern int d3d_native_s3tc(void);
extern void d3d_native_application_readback(int);
extern unsigned d3d_native_driver(void);
extern unsigned d3d_native_pci_vendor(void),d3d_native_pci_device(void),d3d_native_vram_bytes(void),
    d3d_native_display_queries(void); /* fx-d3d89 round 2: the board (mesa_common.inc) */
extern const char *d3d_native_adapter_name(void),*d3d_native_wined3d_description(void),*d3d_native_wined3d_driver(void);
extern int d3d_windowed; /* fx-d3dsav round 2: D3D8/9 windowed swapchain; round 3: D3D7 DDSCL_NORMAL + clipper */
/* fx-d3dsav round 6: the family renders windowed (Savage at 32 bpp), and the
 * window regions USER was asked for (none where it does not). */
extern int d3d_native_window_rendering(void);
extern unsigned d3d_native_pixel_shader_model(void); /* fx-d3dbeta round 2 (mesa_common.inc) */
extern unsigned d3d_native_window_requests(void);
/* fx-d3dsav round 2: hardware ramps the kernel took (W32_DISPLAY_GAMMA_HARDWARE). */
extern unsigned d3d_native_hardware_gamma(unsigned short *last);
/* fx-d3dsav round 9: window 7's pixels (GDI's destination) and no open GPU client. */
extern unsigned d3d_native_window_pixel(unsigned x,unsigned y);
extern void d3d_native_no_gpu_client(void);
/* fx-d3dsav round 10: no hardware work inside the bracket; attachment bytes so far. */
extern void d3d_native_quiet(int begin);
extern unsigned long long d3d_native_attachment_total(void);
/* fx-d3dsav round 12: the texture on unit 0 (RGBA level 0) and its GL name. */
extern unsigned d3d_native_unit0_texture(unsigned char *,unsigned,unsigned *,unsigned *);
extern unsigned d3d_mode_w,d3d_mode_h; /* platform.c */
/* fx-d3d89: the mode-change Reset step (platform.c: the facade's display
 * mode follows ChangeDisplaySettingsExW while tracked; mesa_common.inc: the
 * boundary's DRM open follows the display mode, its last open size). */
extern void d3d_native_track_display_mode(int);
extern int d3d_native_mode_changes(void);
extern unsigned d3d_native_opens(void);
extern void d3d_native_open_size(unsigned *,unsigned *);
extern unsigned d3d_display_changes;
struct vertex { float x,y,z,rhw; DWORD color; float u,v,s,t; };
static const struct vertex quad[]={
    {0,0,.25,1,0x80ffffff,0,0,0,0},{320,0,.25,1,0x80ffffff,1,0,1,0},
    {0,240,.25,1,0x80ffffff,0,1,0,1},{320,240,.25,1,0x80ffffff,1,1,1,1}};
struct xyz_vertex { float x,y,z;DWORD color;float u,v,s,t; };
static const struct xyz_vertex xyz_quad[]={
    {-1,1,.25,0x80ffffff,0,0,0,0},{1,1,.25,0x80ffffff,1,0,1,0},
    {-1,-1,.25,0x80ffffff,0,1,0,1},{1,-1,.25,0x80ffffff,1,1,1,1}};
static DWORD vertex_format(void) { return (d3d_xyz?D3DFVF_XYZ:D3DFVF_XYZRHW)|D3DFVF_DIFFUSE|D3DFVF_TEX2; }
static const void *vertices(void) { return d3d_xyz?(const void *)xyz_quad:(const void *)quad; }
static unsigned vertex_stride(void) { return d3d_xyz?sizeof(*xyz_quad):sizeof(*quad); }
static void vertex_state(SceneDevice *device) {
#if D3D_VERSION == 8
    CHECK(CALL(SetVertexShader,vertex_format()));
#elif D3D_VERSION == 9
    CHECK(CALL(SetFVF,vertex_format()));
#endif
    if(d3d_xyz) {
        D3DMATRIX identity={._11=1,._22=1,._33=1,._44=1};
        CHECK(CALL(SetTransform,TRANSFORM(WORLD),&identity));
        CHECK(CALL(SetTransform,TRANSFORM(VIEW),&identity));
        CHECK(CALL(SetTransform,TRANSFORM(PROJECTION),&identity));
    }
}
#include "formats.inc"
#include "limited_caps.inc"
/* fx-gtatexenv: frame 8's draw sent wined3d's deduplicated rejection record
 * (legacy_rejection: stage, colour op/args, alpha op/args, D3DFORMAT,
 * has_alpha, key, blend, test, rt_alpha, hr) with the GL environment the
 * draw applied: GL_MODULATE (0x2100), not 0 (texture disabled). */
static void check_texenv_record(unsigned frame) {
    if(frame!=8)return;
    const char *records=d3d_native_texenv_records();
    char head[128];
    snprintf(head,sizeof(head),"00000000:00000004:00000002:00000000:00000002:00000002:00000000:%08x:%08x:00000000:00000001:00000001:",
        d3d_texture_format,(unsigned)alpha_texture());
    printf("D3D%d texenv records=%s\n",D3D_VERSION,records);
    const char *at=strstr(records,head);
    assert(at && !strncmp(at+strlen(head)+9,"8876081b:00002100;",18));
    printf("PASS D3D%d alpha-sprite stage drawn textured with GL_MODULATE, rejection recorded with applied=2100\n",D3D_VERSION);
}

#if D3D_VERSION == 7
static void application_readback(IDirectDrawSurface7 *target) {
    /* Independently specified transport bytes test Wine's Lock mapping,
     * not the rasterized scene's pixels. Never run before the Flip gate. */
    d3d_native_application_readback(1);
    DDSURFACEDESC2 lock={.dwSize=sizeof(lock)};
    CHECK(IDirectDrawSurface7_Lock(target,NULL,&lock,DDLOCK_READONLY|DDLOCK_WAIT,NULL));
    unsigned pixel_bytes=d3d_native_color_bits()/8;
    DWORD expected=pixel_bytes==2?0x5a3c:0x0013579b;
    assert(lock.lpSurface && lock.lPitch>=(int)(320*pixel_bytes));
    for(unsigned y=0;y<240;y++)for(unsigned x=0;x<320;x++) {
        DWORD actual=0;memcpy(&actual,(BYTE *)lock.lpSurface+y*lock.lPitch+x*pixel_bytes,pixel_bytes);
        if(actual!=expected)fprintf(stderr,"Lock pixel %u,%u actual=%08x expected=%08x\n",x,y,(unsigned)actual,(unsigned)expected);
        assert(actual==expected);
    }
    CHECK(IDirectDrawSurface7_Unlock(target,NULL));
    d3d_native_application_readback(0);
    d3d_scene_cost();
}
#endif

#if D3D_VERSION == 7
/* fx-d3dsav round 4: one frame into a 64x64 render-target texture (a
 * minimap or a reflection rendered to texture), then the window target set
 * again. In backbuffer offscreen mode both live in the drawable's GL_BACK. */
static void render_to_texture(IDirect3DDevice7 *device,IDirectDrawSurface7 *rtt,IDirectDrawSurface7 *target,
    const D3DVIEWPORT7 *full) {
    D3DVIEWPORT7 texture_viewport={0,0,64,64,0,1};
    CHECK(CALL(SetRenderTarget,rtt,0));CHECK(CALL(SetViewport,&texture_viewport));
    CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET,0xff204060,1,0));
    CHECK(CALL(BeginScene));
    CHECK(CALL(DrawPrimitive,D3DPT_TRIANGLESTRIP,vertex_format(),(void *)vertices(),4,0));
    CHECK(CALL(EndScene));
    CHECK(CALL(SetRenderTarget,target,0));CHECK(CALL(SetViewport,(D3DVIEWPORT7 *)full));
}
#endif

#if D3D_VERSION == 7
/* fx-d3dsav round 9 (lead decision 1 on round 8): DirectDraw 2D at the normal
 * level without a Direct3D device on a family without windowed rendering, as
 * on Windows (Lock, Blt, stretching, colour fill, GetDC, the primary through
 * its clipper's window, Restore of the primary, SetDisplayMode). Wine's
 * DirectDraw gets WineD3D's no3d swapchain on the GL adapter: system-memory
 * surfaces, CPU blits, the front buffer through GDI into the window's DC; no
 * GPU client, present or window region. */
static unsigned pattern2d(unsigned x,unsigned y) {
    unsigned r=(x*4)&0xff,g=(y*4)&0xff,b=0x5a;
    return d3d_native_color_bits()==16 ? ((r>>3)<<11)|((g>>2)<<5)|(b>>3) : (r<<16)|(g<<8)|b;
}
static unsigned surface_pixel(const DDSURFACEDESC2 *d,unsigned x,unsigned y) {
    const BYTE *row=(const BYTE *)d->lpSurface+(size_t)y*d->lPitch;
    return d3d_native_color_bits()==16 ? ((const WORD *)row)[x] : ((const DWORD *)row)[x]&0xffffffu;
}
static void check_surface(IDirectDrawSurface7 *s,unsigned (*expect)(unsigned,unsigned,void *),void *c,const char *what) {
    DDSURFACEDESC2 d={.dwSize=sizeof(d)};
    CHECK(IDirectDrawSurface7_Lock(s,NULL,&d,DDLOCK_WAIT|DDLOCK_READONLY,NULL));
    for(unsigned y=0;y<d.dwHeight;y++)for(unsigned x=0;x<d.dwWidth;x++) {
        unsigned want=expect(x,y,c),have=surface_pixel(&d,x,y);
        if(want!=have) { fprintf(stderr,"%s: pixel %u,%u %06x expected %06x\n",what,x,y,have,want);assert(want==have); }
    }
    CHECK(IDirectDrawSurface7_Unlock(s,NULL));
}
static unsigned expect_pattern(unsigned x,unsigned y,void *c) { (void)c;return pattern2d(x,y); }
static unsigned expect_stretched(unsigned x,unsigned y,void *c) {
    unsigned fill=*(unsigned *)c;
    if(x>=8 && x<24 && y>=8 && y<24) return fill;           /* the colour fill */
    return x<32 && y<32 ? pattern2d(x*2,y*2) : pattern2d(x,y); /* 64x64 -> 32x32 point-sampled */
}
/* Two 64x64 video-memory surfaces: a pattern written with Lock and read
 * back, a Blt, a stretched Blt, a colour fill, GetDC. */
static void offscreen_2d7(IDirectDraw7 *dd,IDirectDrawSurface7 **out_a,IDirectDrawSurface7 **out_b,unsigned *out_fill) {
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT,.dwWidth=64,.dwHeight=64,
        .ddsCaps={.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_VIDEOMEMORY}};
    IDirectDrawSurface7 *a,*b;
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&a,NULL));CHECK(IDirectDraw7_CreateSurface(dd,&desc,&b,NULL));
    DDSURFACEDESC2 lock={.dwSize=sizeof(lock)};
    CHECK(IDirectDrawSurface7_Lock(a,NULL,&lock,DDLOCK_WAIT|DDLOCK_WRITEONLY,NULL));
    assert(lock.dwWidth==64 && lock.dwHeight==64 && lock.ddpfPixelFormat.dwRGBBitCount==d3d_native_color_bits());
    for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++) {
        BYTE *row=(BYTE *)lock.lpSurface+(size_t)y*lock.lPitch;
        if(d3d_native_color_bits()==16)((WORD *)row)[x]=(WORD)pattern2d(x,y);else ((DWORD *)row)[x]=pattern2d(x,y);
    }
    CHECK(IDirectDrawSurface7_Unlock(a,NULL));
    check_surface(a,expect_pattern,NULL,"Lock");
    CHECK(IDirectDrawSurface7_Blt(b,NULL,a,NULL,DDBLT_WAIT,NULL));check_surface(b,expect_pattern,NULL,"Blt");
    RECT half={0,0,32,32},fill_rect={8,8,24,24};
    CHECK(IDirectDrawSurface7_Blt(b,&half,a,NULL,DDBLT_WAIT,NULL));
    unsigned fill=d3d_native_color_bits()==16?0x8410:0x123456;
    DDBLTFX fx={.dwSize=sizeof(fx),.dwFillColor=fill};
    CHECK(IDirectDrawSurface7_Blt(b,&fill_rect,NULL,NULL,DDBLT_COLORFILL|DDBLT_WAIT,&fx));
    check_surface(b,expect_stretched,&fill,"stretch and colour fill");
    HDC dc=NULL;CHECK(IDirectDrawSurface7_GetDC(b,&dc));assert(dc);CHECK(IDirectDrawSurface7_ReleaseDC(b,dc));
    if(out_a)*out_a=a;else IDirectDrawSurface7_Release(a);
    if(out_b)*out_b=b;else IDirectDrawSurface7_Release(b);
    if(out_fill)*out_fill=fill;
}
static IDirectDrawSurface7 *cpu_2d7(IDirectDraw7 *dd) {
    const char *records=d3d_native_diag_records();
    printf("D3D7 normal level without a device: records=%s\n",records);
    assert(strstr(records,"load wineddraw.dll direct3d:normal-level-cpu-2d;"));
    unsigned presented=d3d_native_presents(),requests=d3d_native_window_requests(),fill=0;
    IDirectDrawSurface7 *a,*b,*primary;
    offscreen_2d7(dd,&a,&b,&fill);
    puts("PASS D3D7 normal level without a device: Lock, Blt, stretched Blt, colour fill and GetDC on the CPU path");
    HDC dc=NULL;
    DDSURFACEDESC2 desc;
    /* The primary through the window's clipper: into the front buffer, then GDI into window 7's DC. */
    desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS,.ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&primary,NULL));
    IDirectDrawClipper *clipper;CHECK(IDirectDraw7_CreateClipper(dd,0,&clipper,NULL));
    CHECK(IDirectDrawClipper_SetHWnd(clipper,0,(HWND)7));CHECK(IDirectDrawSurface7_SetClipper(primary,clipper));
    IDirectDrawClipper_Release(clipper);
    RECT on_screen={16,16,80,80};
    CHECK(IDirectDrawSurface7_Blt(primary,&on_screen,a,NULL,DDBLT_WAIT,NULL));
    for(unsigned y=0;y<64;y+=7)for(unsigned x=0;x<64;x+=5)assert(d3d_native_window_pixel(16+x,16+y)==pattern2d(x,y));
    CHECK(IDirectDrawSurface7_Restore(primary));CHECK(IDirectDrawSurface7_IsLost(primary));
    /* SetDisplayMode at the normal level (Windows 2000 and Wine accept it): the
     * swapchain follows the primary; the same mode keeps the primary valid. */
    CHECK(IDirectDraw7_SetDisplayMode(dd,d3d_mode_w,d3d_mode_h,d3d_native_color_bits(),0,0));
    CHECK(IDirectDrawSurface7_Restore(primary));CHECK(IDirectDrawSurface7_Restore(a));CHECK(IDirectDrawSurface7_Restore(b));
    RECT second={100,40,164,104};
    CHECK(IDirectDrawSurface7_Blt(primary,&second,b,NULL,DDBLT_WAIT,NULL));
    for(unsigned y=0;y<64;y+=7)for(unsigned x=0;x<64;x+=5)
        assert(d3d_native_window_pixel(100+x,40+y)==expect_stretched(x,y,&fill));
    dc=NULL;CHECK(IDirectDrawSurface7_GetDC(primary,&dc));assert(dc);CHECK(IDirectDrawSurface7_ReleaseDC(primary,dc));
    assert(d3d_native_window_pixel(16,16)==pattern2d(0,0)); /* GetDC's write-back keeps the window's contents */
    d3d_native_caps_only();
    assert(d3d_native_presents()==presented && d3d_native_window_requests()==requests);
    puts("PASS D3D7 normal level without a device: primary through the clipper window by GDI, Restore, SetDisplayMode; "
        "no GPU client, present or window region");
    IDirectDrawSurface7_Release(primary);IDirectDrawSurface7_Release(b);
    return a; /* kept across the switch to full screen */
}
#endif

#if D3D_VERSION == 7
/* fx-d3dsav round 6: windowed Direct3D 7 on a family that cannot render
 * windowed. GetCaps has no DDCAPS2_CANRENDERWINDOWED ("The driver is capable
 * of rendering in windowed mode."), so the DirectX 7 framework would choose
 * full screen; a program that tries anyway gets a clean refusal: no device,
 * no GPU client, no window region. It then takes the framework's fallback,
 * full screen on the same DirectDraw, and the scene runs there. */
static void windowed_refused7(IDirectDraw7 *dd,IDirect3D7 *d3d) {
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS,.ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE}};
    IDirectDrawSurface7 *primary=NULL,*target=NULL,*depth=NULL;IDirect3DDevice7 *device=NULL;
    HRESULT hp=IDirectDraw7_CreateSurface(dd,&desc,&primary,NULL),ht=E_FAIL,hz=E_FAIL,hd=E_FAIL;
    RECT client={0,0,0,0};assert(GetClientRect((HWND)7,&client) && client.right>0 && client.bottom>0);
    desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT,
        .dwWidth=client.right,.dwHeight=client.bottom,.ddsCaps={.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_3DDEVICE}};
    ht=IDirectDraw7_CreateSurface(dd,&desc,&target,NULL);
    if(SUCCEEDED(ht)) {
        desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,
            .dwWidth=client.right,.dwHeight=client.bottom,.ddsCaps={.dwCaps=DDSCAPS_ZBUFFER},
            .ddpfPixelFormat={.dwSize=sizeof(DDPIXELFORMAT),.dwFlags=DDPF_ZBUFFER,.dwZBufferBitDepth=16,.dwZBitMask=0xffff}};
        hz=IDirectDraw7_CreateSurface(dd,&desc,&depth,NULL);
        if(SUCCEEDED(hz)) CHECK(IDirectDrawSurface7_AddAttachedSurface(target,depth));
        hd=IDirect3D7_CreateDevice(d3d,&IID_IDirect3DHALDevice,target,&device);
    }
    printf("D3D7 windowed without windowed rendering: primary=%08x target=%08x depth=%08x device=%08x records=%s\n",
        (unsigned)hp,(unsigned)ht,(unsigned)hz,(unsigned)hd,d3d_native_diag_records());
    assert(FAILED(hd) && !device);
    d3d_native_caps_only();assert(!d3d_native_window_requests());
    if(depth)IDirectDrawSurface7_Release(depth);
    if(target)IDirectDrawSurface7_Release(target);
    if(primary)IDirectDrawSurface7_Release(primary);
    (void)d3d;d3d_native_caps_only();
    printf("PASS Wine 9 D3D7 windowed refused without windowed rendering: no DDCAPS2_CANRENDERWINDOWED, CreateDevice %08x, no GPU client or window region\n",
        (unsigned)hd);
    IDirectDrawSurface7 *kept=cpu_2d7(dd); /* fx-d3dsav round 9 */
    d3d_windowed=0; /* the DirectX 7 framework's fallback: full screen */
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw7_SetDisplayMode(dd,320,240,d3d_native_color_bits(),0,0));
    /* A surface of the CPU path on the GL swapchain's device: lost by the
     * level change, restored, its system-memory contents read and blitted
     * (Wine keeps them; no stale GPU location). */
    assert(IDirectDrawSurface7_IsLost(kept)==DDERR_SURFACELOST);
    CHECK(IDirectDrawSurface7_Restore(kept));
    check_surface(kept,expect_pattern,NULL,"CPU-path surface on the GL device");
    IDirectDrawSurface7 *copy;
    DDSURFACEDESC2 desc2={.dwSize=sizeof(desc2),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT,.dwWidth=64,.dwHeight=64,
        .ddsCaps={.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_VIDEOMEMORY}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc2,&copy,NULL));
    CHECK(IDirectDrawSurface7_Blt(copy,NULL,kept,NULL,DDBLT_WAIT,NULL));check_surface(copy,expect_pattern,NULL,"GL-device Blt");
    IDirectDrawSurface7_Release(copy);IDirectDrawSurface7_Release(kept);
    puts("PASS D3D7 CPU-path surfaces on the full-screen GL device: restored, contents and Blt kept");
}
#endif

#if D3D_VERSION == 7
/* fx-d3dsav round 8 (lead decision 1 on round 7): a full-screen Direct3D 7
 * program that sets the cooperative level again while its device exists.
 * Wine's DirectDraw replaces the swapchain at every SetCooperativeLevel
 * (ddraw.c ddraw_set_cooperative_level), and a device must never be left
 * without one.
 * A: the same exclusive level again (programs that call it on every
 *    activation): the flip chain is bound to the new swapchain's drawable
 *    and Flip presents its selected plane again, instead of DDERR_UNSUPPORTED.
 * B: back to the normal level on a family without windowed rendering. On
 *    Windows SetCooperativeLevel answers DD_OK and the flip chain is lost
 *    (Wine dlls/ddraw/tests/ddraw7.c test_lost_device, which runs on
 *    Windows: SetCooperativeLevel(DDSCL_NORMAL) DD_OK, IsLost and Flip
 *    DDERR_SURFACELOST); the windowed swapchain is refused there (round 6),
 *    so the device keeps its full-screen one (parked: no present, no window
 *    region, the window's style back as after the level change) and its
 *    draws keep a GL context instead of none.
 * C: back to full screen as games do (level, mode, Restore): the chain is
 *    bound again and the device presents through it. */
static void draw7(IDirect3DDevice7 *device) {
    CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    CHECK(CALL(BeginScene));
    CHECK(CALL(DrawPrimitive,D3DPT_TRIANGLESTRIP,vertex_format(),(void *)vertices(),4,0));
    CHECK(CALL(EndScene));
}
/* fx-d3d89 round 3: every Flip of the scene inside the counted scope of
 * Wine's blit route (mesa_common.inc d3d_native_flip_scope; empty on a family
 * with selected planes). */
static HRESULT flip_scoped(IDirectDrawSurface7 *surface,IDirectDrawSurface7 *target,DWORD flags) {
    d3d_native_flip_scope(1);
    HRESULT hr=IDirectDrawSurface7_Flip(surface,target,flags);
    d3d_native_flip_scope(0);
    return hr;
}
static void flip7(IDirect3DDevice7 *device,IDirectDrawSurface7 *primary,unsigned *flip_count) {
    draw7(device);d3d_scene_cost();d3d_native_check_draw(!(*flip_count&1));
    unsigned before=d3d_native_selected_presents(),presented=d3d_native_presents();
    CHECK(flip_scoped(primary,NULL,DDFLIP_WAIT));
    assert(d3d_native_presents()==presented+1);
    d3d_native_check_flip(before,!(*flip_count&1));(*flip_count)++;d3d_scene_cost();
}
static void coop_level7(IDirectDraw7 *dd,IDirect3DDevice7 *device,IDirectDrawSurface7 *primary,
    IDirectDrawSurface7 *target,IDirectDrawSurface7 *depth) {
    unsigned requests=d3d_native_window_requests(),flip_count=0;
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    /* The focus loss above cleared DirectDraw's exclusive window, so this
     * level change loses the surfaces (upstream ddraw.c; Windows in
     * test_coop_level_d3d_state); the program restores them, as the DirectX 7
     * framework does on DDERR_SURFACELOST. */
    CHECK(IDirectDraw7_RestoreAllSurfaces(dd));
    CHECK(IDirectDrawSurface7_IsLost(primary));CHECK(IDirectDrawSurface7_IsLost(target));
    /* The new drawable's planes: the chain's front texture GL_FRONT, its back
     * texture GL_BACK, as at CreateDevice (flip_count 0). */
    flip7(device,primary,&flip_count);flip7(device,primary,&flip_count);
    assert(d3d_native_window_requests()==requests);
    printf("PASS D3D7 SetCooperativeLevel again with the device: the flip chain %s\n",
        d3d_native_planes()?"bound to the new swapchain, selected-plane Flips":"presented by Wine's blit (no selected plane on this family)");
    if(d3d_native_window_rendering()) return;
    unsigned presented=d3d_native_presents();
    LONG_PTR style=GetWindowLongPtrA((HWND)7,GWL_STYLE);
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_NORMAL));
    d3d_native_lease(0); /* USER grants no lease to a window after the level change */
    assert(d3d_native_window_requests()==requests);
    printf("D3D7 normal level with the device: records=%s style=%lx->%lx\n",d3d_native_diag_records(),
        (unsigned long)style,(unsigned long)GetWindowLongPtrA((HWND)7,GWL_STYLE));
    assert(strstr(d3d_native_diag_records(),"load wineddraw.dll direct3d:swapchain-parked;"));
    assert(GetWindowLongPtrA((HWND)7,GWL_STYLE)==(WS_OVERLAPPEDWINDOW|WS_VISIBLE)); /* the window's own style again */
    assert(IDirectDraw7_TestCooperativeLevel(dd)==DD_OK);
    assert(IDirectDrawSurface7_IsLost(primary)==DDERR_SURFACELOST);
    assert(flip_scoped(primary,NULL,DDFLIP_WAIT)==DDERR_SURFACELOST);
    /* The device keeps its swapchain: state calls and draws answer, nothing
     * is presented and no window region is asked for. */
    DWORD value=0;CHECK(CALL(GetRenderState,STATE(ZENABLE),&value));assert(value==D3DZB_TRUE);
    IDirectDrawSurface7 *current=NULL;CHECK(CALL(GetRenderTarget,&current));assert(current==target);
    IDirectDrawSurface7_Release(current);
    draw7(device);
    assert(d3d_native_presents()==presented && d3d_native_window_requests()==requests);
    puts("PASS D3D7 normal level with the device on a family without windowed rendering: DD_OK, chain lost, "
        "full-screen swapchain parked, draws without a present or window region");
    d3d_native_lease(1); /* the full-screen window is eligible again */
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw7_SetDisplayMode(dd,320,240,d3d_native_color_bits(),0,0));
    CHECK(IDirectDrawSurface7_Restore(primary));CHECK(IDirectDrawSurface7_Restore(depth));
    CHECK(IDirectDrawSurface7_IsLost(primary));CHECK(IDirectDrawSurface7_IsLost(target));
    CHECK(CALL(GetRenderTarget,&current));assert(current==target);IDirectDrawSurface7_Release(current);
    flip_count=0;flip7(device,primary,&flip_count);flip7(device,primary,&flip_count);
    assert(d3d_native_window_requests()==requests);
    printf("PASS D3D7 back to full screen with the same device: chain restored and %s\n",
        d3d_native_planes()?"bound again, selected-plane Flips":"presented by Wine's blit (no selected plane on this family)");
}
#endif

#if D3D_VERSION == 7
/* fx-d3dsav round 9 (lead decision 1 on round 8): the normal level reached
 * with a live device (round 8: its full-screen swapchain parked) and then the
 * device released: no device keeps the parked swapchain, DirectDraw replaces
 * it with the normal level's GDI-presented one and its 2D operations run on
 * WineD3D's CPU path, as when the normal level is set without a device; a
 * new device stays refused there. */
static void unpark7(IDirectDraw7 *dd,IDirect3D7 *d3d,IDirect3DDevice7 *device) {
    unsigned requests=d3d_native_window_requests();
    CHECK(CALL(SetTexture,0,NULL));CHECK(CALL(SetTexture,1,NULL));
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_NORMAL));
    d3d_native_lease(0); /* USER grants no lease after the level change */
    assert(!strstr(d3d_native_diag_records(),"direct3d:swapchain-unparked;"));
    IDirect3DDevice7_Release(device);
    const char *records=d3d_native_diag_records();
    printf("D3D7 device released at the normal level: records=%s\n",records);
    assert(strstr(records,"load wineddraw.dll direct3d:swapchain-unparked;"));
    d3d_native_no_gpu_client(); /* the parked swapchain's GL contexts are gone */
    unsigned presented=d3d_native_presents();
    offscreen_2d7(dd,NULL,NULL,NULL);
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT,.dwWidth=64,.dwHeight=64,
        .ddsCaps={.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_3DDEVICE}};
    IDirectDrawSurface7 *target;IDirect3DDevice7 *refused=NULL;
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&target,NULL));
    assert(IDirect3D7_CreateDevice(d3d,&IID_IDirect3DHALDevice,target,&refused)==DDERR_OUTOFMEMORY && !refused);
    IDirectDrawSurface7_Release(target);
    d3d_native_no_gpu_client();
    assert(d3d_native_presents()==presented && d3d_native_window_requests()==requests);
    d3d_native_lease(1);
    puts("PASS D3D7 device released at the normal level: parked swapchain replaced by the GDI-presented one, "
        "2D on the CPU path, a new device refused, no GPU client, present or window region");
}
#endif

#if D3D_VERSION == 7
/* fx-d3dsav round 10 (lead decision 1 on round 9): 2D at the normal level
 * while a Direct3D 7 device keeps its full-screen swapchain parked (round 8),
 * on a family without windowed rendering. The program renders into an
 * offscreen 3D target and Blts it to a plain primary (the full-screen form of
 * the DirectX 7 framework's "Blt instead of Flip"); at the normal level its
 * primary is lost, so it creates a plain primary with a clipper on its window
 * there (a flip chain could not be replaced while the device renders into
 * it). DirectDraw's 2D then runs on WineD3D's CPU path with no hardware work
 * (the parked context has no lease on the trial machine): Lock, Blt,
 * stretched Blt, colour fill and GetDC on offscreen surfaces, a Blt and a
 * colour fill into the device's own target, the primary through GDI into the
 * clipper window (pixels in window 7's surface). The device's next draw goes
 * into its target without a transfer. Back at full screen the CPU path's
 * contents are kept and the device draws again; released at the normal
 * level, the GDI-presented swapchain keeps the same window route. */
static void check_rect(IDirectDrawSurface7 *s,const RECT *r,unsigned (*expect)(unsigned,unsigned,void *),void *c,
    const char *what) {
    DDSURFACEDESC2 d={.dwSize=sizeof(d)};
    CHECK(IDirectDrawSurface7_Lock(s,NULL,&d,DDLOCK_WAIT|DDLOCK_READONLY,NULL));
    for(unsigned y=(unsigned)r->top;y<(unsigned)r->bottom;y++)for(unsigned x=(unsigned)r->left;x<(unsigned)r->right;x++) {
        unsigned want=expect(x-(unsigned)r->left,y-(unsigned)r->top,c),have=surface_pixel(&d,x,y);
        if(want!=have) { fprintf(stderr,"%s: pixel %u,%u %06x expected %06x\n",what,x,y,have,want);assert(want==have); }
    }
    CHECK(IDirectDrawSurface7_Unlock(s,NULL));
}
static unsigned expect_fill(unsigned x,unsigned y,void *c) { (void)x;(void)y;return *(unsigned *)c; }
static IDirectDrawSurface7 *clipped_primary7(IDirectDraw7 *dd) {
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS,.ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE}};
    IDirectDrawSurface7 *primary;CHECK(IDirectDraw7_CreateSurface(dd,&desc,&primary,NULL));
    IDirectDrawClipper *clipper;CHECK(IDirectDraw7_CreateClipper(dd,0,&clipper,NULL));
    CHECK(IDirectDrawClipper_SetHWnd(clipper,0,(HWND)7));CHECK(IDirectDrawSurface7_SetClipper(primary,clipper));
    IDirectDrawClipper_Release(clipper);
    return primary;
}
static void window_pattern7(unsigned left,unsigned top,const char *what) {
    for(unsigned y=0;y<64;y+=7)for(unsigned x=0;x<64;x+=5)
        if(d3d_native_window_pixel(left+x,top+y)!=pattern2d(x,y)) {
            fprintf(stderr,"%s: window pixel %u,%u %06x expected %06x\n",what,left+x,top+y,
                d3d_native_window_pixel(left+x,top+y),pattern2d(x,y));
            assert(!"window pixel");
        }
}
static void parked_2d7(IDirectDraw7 *dd,IDirect3D7 *d3d) {
    unsigned requests=d3d_native_window_requests(),bits=d3d_native_color_bits();
    d3d_native_lease(1);
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw7_SetDisplayMode(dd,320,240,bits,0,0));
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS,.ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE}};
    IDirectDrawSurface7 *primary,*target,*depth;IDirect3DDevice7 *device;
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&primary,NULL));
    desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT,.dwWidth=320,.dwHeight=240,
        .ddsCaps={.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_3DDEVICE|DDSCAPS_VIDEOMEMORY}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&target,NULL));
    desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,
        .dwWidth=320,.dwHeight=240,.ddsCaps={.dwCaps=DDSCAPS_ZBUFFER},
        .ddpfPixelFormat={.dwSize=sizeof(DDPIXELFORMAT),.dwFlags=DDPF_ZBUFFER,.dwZBufferBitDepth=16,.dwZBitMask=0xffff}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&depth,NULL));
    CHECK(IDirectDrawSurface7_AddAttachedSurface(target,depth));
    CHECK(IDirect3D7_CreateDevice(d3d,&IID_IDirect3DHALDevice,target,&device));
    CHECK(CALL(SetRenderState,STATE(LIGHTING),FALSE));CHECK(CALL(SetRenderState,STATE(CULLMODE),D3DCULL_NONE));
    draw7(device);
    /* The normal level with the device: its swapchain parked, the plain primary lost. */
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_NORMAL));
    d3d_native_lease(0); /* USER grants no lease after the level change */
    assert(IDirectDrawSurface7_IsLost(primary)==DDERR_SURFACELOST);
    IDirectDrawSurface7_Release(primary);
    CHECK(IDirectDraw7_RestoreAllSurfaces(dd));
    unsigned presented=d3d_native_presents();
    d3d_native_quiet(1);
    IDirectDrawSurface7 *a,*b;unsigned fill=0;
    offscreen_2d7(dd,&a,&b,&fill);
    primary=clipped_primary7(dd);
    RECT first={16,16,80,80},second={100,40,164,104},third={200,100,264,164},source={0,0,64,64};
    CHECK(IDirectDrawSurface7_Blt(primary,&first,a,NULL,DDBLT_WAIT,NULL));
    window_pattern7(16,16,"parked primary Blt");
    unsigned fill2=bits==16?0x07e0:0x00ff00;
    DDBLTFX fx={.dwSize=sizeof(fx),.dwFillColor=fill2};
    CHECK(IDirectDrawSurface7_Blt(primary,&second,NULL,NULL,DDBLT_COLORFILL|DDBLT_WAIT,&fx));
    for(unsigned y=0;y<64;y+=9)for(unsigned x=0;x<64;x+=7)assert(d3d_native_window_pixel(100+x,40+y)==fill2);
    /* The device's target as a 2D source and destination: its draws are not
     * read (undefined for the CPU path), the CPU results are coherent. */
    CHECK(IDirectDrawSurface7_Blt(primary,&third,target,&source,DDBLT_WAIT,NULL));
    RECT in_target={0,0,64,64},filled={64,0,128,64};
    CHECK(IDirectDrawSurface7_Blt(target,&in_target,a,NULL,DDBLT_WAIT,NULL));
    fx.dwFillColor=fill;
    CHECK(IDirectDrawSurface7_Blt(target,&filled,NULL,NULL,DDBLT_COLORFILL|DDBLT_WAIT,&fx));
    check_rect(target,&in_target,expect_pattern,NULL,"device target Blt on the CPU path");
    check_rect(target,&filled,expect_fill,&fill,"device target colour fill on the CPU path");
    CHECK(IDirectDrawSurface7_Blt(primary,&third,target,&source,DDBLT_WAIT,NULL));
    window_pattern7(200,100,"device target through the primary");
    HDC dc=NULL;CHECK(IDirectDrawSurface7_GetDC(primary,&dc));assert(dc);CHECK(IDirectDrawSurface7_ReleaseDC(primary,dc));
    window_pattern7(16,16,"primary after GetDC");
    d3d_native_quiet(0);
    const char *records=d3d_native_diag_records();
    printf("D3D7 parked 2D: records=%s\n",records);
    assert(strstr(records,"load wineddraw.dll direct3d:parked-primary-gdi;"));
    assert(d3d_native_presents()==presented && d3d_native_window_requests()==requests);
    puts("PASS D3D7 normal level with a parked device: Lock, Blt, stretched Blt, colour fill and GetDC on the CPU path, "
        "the device target as source and destination, the primary through the clipper window by GDI; no hardware work, "
        "present or window region");
    unsigned long long attachments=d3d_native_attachment_total();
    draw7(device);
    assert(d3d_native_attachment_total()==attachments);
    assert(d3d_native_presents()==presented && d3d_native_window_requests()==requests);
    puts("PASS D3D7 parked device draws after the CPU path without reloading its target");
    /* Back to full screen with the same device. */
    d3d_native_lease(1);
    IDirectDrawSurface7_Release(primary);
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw7_SetDisplayMode(dd,320,240,bits,0,0));
    CHECK(IDirectDraw7_RestoreAllSurfaces(dd));
    /* Round 12: a primary created here, with the device alive, keeps the
     * video-memory surfaces the CPU path wrote (round 11 had to leave it
     * out: Wine 9.0's state-resetting reset discarded them). */
    desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS,.ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE}};
    IDirectDrawSurface7 *full_primary;
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&full_primary,NULL));
    assert(strstr(d3d_native_diag_records(),"direct3d:primary-contents-kept;"));
    check_surface(a,expect_pattern,NULL,"CPU-path surface back at full screen");
    check_surface(b,expect_stretched,&fill,"CPU-path stretch back at full screen");
    draw7(device);
    IDirectDrawSurface7_Release(full_primary);
    assert(d3d_native_window_requests()==requests);
    puts("PASS D3D7 back to full screen after the parked 2D: contents kept (also across a primary created there), "
        "the device draws");
    /* Released while parked: the GDI-presented swapchain keeps the window route. */
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_NORMAL));
    d3d_native_lease(0);
    CHECK(IDirectDraw7_RestoreAllSurfaces(dd));
    IDirect3DDevice7_Release(device);
    d3d_native_no_gpu_client();
    primary=clipped_primary7(dd);
    CHECK(IDirectDrawSurface7_Blt(primary,&second,a,NULL,DDBLT_WAIT,NULL));
    window_pattern7(100,40,"primary after the device release");
    check_surface(a,expect_pattern,NULL,"CPU-path surface after the device release");
    assert(d3d_native_window_requests()==requests);
    d3d_native_lease(1);
    IDirectDrawSurface7_Release(primary);IDirectDrawSurface7_Release(a);IDirectDrawSurface7_Release(b);
    IDirectDrawSurface7_Release(depth);IDirectDrawSurface7_Release(target);
    puts("PASS D3D7 device released at the normal level after the parked 2D: the same window route, contents kept");
}

/* fx-d3dsav round 11 (lead decisions 1 and 3 on round 10). A Direct3D 7
 * device created on an offscreen target (windowed: the window target of the
 * DirectX 7 framework's CreateWindowedBuffers; full screen: its "Blt instead
 * of Flip" form) whose program then goes to the exclusive level, creates a
 * flip chain while the device lives and points the device at its back buffer
 * with SetRenderTarget.
 * 1: the primary's creation keeps the device's render target, render states,
 *    viewport and attached depth buffer, as Windows keeps them across the
 *    level change (Wine dlls/ddraw/tests/ddraw7.c test_coop_level_d3d_state,
 *    which runs on Windows); upstream's wined3d_device_reset there dropped
 *    them, so the next Clear of the depth buffer failed.
 * 3: SetRenderTarget applies CreateDevice's binding rule to the new chain
 *    (round 8 applied it only after level changes and SetDisplayMode), so its
 *    Flips present the selected plane instead of DDERR_UNSUPPORTED. */
static IDirectDrawSurface7 *depth7(IDirectDraw7 *dd,unsigned w,unsigned h) {
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,
        .dwWidth=w,.dwHeight=h,.ddsCaps={.dwCaps=DDSCAPS_ZBUFFER},
        .ddpfPixelFormat={.dwSize=sizeof(DDPIXELFORMAT),.dwFlags=DDPF_ZBUFFER,.dwZBufferBitDepth=16,.dwZBitMask=0xffff}};
    IDirectDrawSurface7 *depth;CHECK(IDirectDraw7_CreateSurface(dd,&desc,&depth,NULL));
    return depth;
}
/* fx-d3dsav round 12 (lead decision 1 on round 11): a 64x64 video-memory
 * surface in the display format holding the 2D test pattern (Lock). */
static IDirectDrawSurface7 *pattern_surface7(IDirectDraw7 *dd,DWORD caps) {
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT,.dwWidth=64,.dwHeight=64,
        .ddsCaps={.dwCaps=caps}};
    IDirectDrawSurface7 *s;CHECK(IDirectDraw7_CreateSurface(dd,&desc,&s,NULL));
    DDSURFACEDESC2 lock={.dwSize=sizeof(lock)};
    CHECK(IDirectDrawSurface7_Lock(s,NULL,&lock,DDLOCK_WAIT|DDLOCK_WRITEONLY,NULL));
    assert(lock.ddpfPixelFormat.dwRGBBitCount==d3d_native_color_bits());
    for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++) {
        BYTE *row=(BYTE *)lock.lpSurface+(size_t)y*lock.lPitch;
        if(d3d_native_color_bits()==16)((WORD *)row)[x]=(WORD)pattern2d(x,y);else ((DWORD *)row)[x]=pattern2d(x,y);
    }
    CHECK(IDirectDrawSurface7_Unlock(s,NULL));
    return s;
}
/* The device draws with the texture on stage 0; the GL texture WineD3D bound
 * there (unit 0) is read back and compared with the pattern: the pixels the
 * game's draws sample. Returns the mismatching texels. */
static unsigned texture_mismatches7(IDirect3DDevice7 *device,IDirectDrawSurface7 *texture,DWORD clear,const char *what) {
    static unsigned char rgba[64*64*4];
    unsigned w=0,h=0,miss=0;
    CHECK(CALL(SetTexture,0,texture));
    CHECK(CALL(Clear,0,NULL,clear,0,1,0));
    CHECK(CALL(BeginScene));
    CHECK(CALL(DrawPrimitive,D3DPT_TRIANGLESTRIP,vertex_format(),(void *)vertices(),4,0));
    CHECK(CALL(EndScene));
    d3d_native_unit0_texture(rgba,64*64,&w,&h);assert(w==64 && h==64);
    for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++) {
        const unsigned char *p=rgba+4*(y*64+x);
        unsigned have=d3d_native_color_bits()==16 ? ((p[0]>>3u)<<11)|((p[1]>>2u)<<5)|(p[2]>>3u)
            : ((unsigned)p[0]<<16)|((unsigned)p[1]<<8)|p[2];
        if(have!=pattern2d(x,y) && !miss++)
            fprintf(stderr,"%s: texel %u,%u %06x expected %06x\n",what,x,y,have,pattern2d(x,y));
    }
    CHECK(CALL(SetTexture,0,NULL));
    printf("D3D7 video-memory texture %s: texels=4096 mismatches=%u\n",what,miss);
    return miss;
}
static void retarget7(IDirectDraw7 *dd,IDirect3D7 *d3d,int windowed) {
    unsigned bits=d3d_native_color_bits(),w=320,h=240;
    IDirectDrawSurface7 *primary,*target,*depth,*back,*back_depth,*current;IDirect3DDevice7 *device;
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS,.ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE}};
    d3d_native_lease(1);
    if(windowed) { /* still at the windowed scene's normal level and swapchain */
        primary=clipped_primary7(dd);
        RECT client={0,0,0,0};assert(GetClientRect((HWND)7,&client) && client.right>0 && client.bottom>0);
        w=(unsigned)client.right;h=(unsigned)client.bottom;
    } else {
        CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
        CHECK(IDirectDraw7_SetDisplayMode(dd,320,240,bits,0,0));
        CHECK(IDirectDraw7_CreateSurface(dd,&desc,&primary,NULL));
    }
    desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT,.dwWidth=w,.dwHeight=h,
        .ddsCaps={.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_3DDEVICE|DDSCAPS_VIDEOMEMORY}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&target,NULL));
    depth=depth7(dd,w,h);CHECK(IDirectDrawSurface7_AddAttachedSurface(target,depth));
    CHECK(IDirect3D7_CreateDevice(d3d,&IID_IDirect3DHALDevice,target,&device));
    if(windowed) assert(strstr(d3d_native_diag_records(),"direct3d:window-target-bound;"));
    D3DVIEWPORT7 viewport={.dwX=0,.dwY=0,.dwWidth=w,.dwHeight=h,.dvMinZ=0,.dvMaxZ=1},got;
    CHECK(CALL(SetViewport,&viewport));
    CHECK(CALL(SetRenderState,STATE(LIGHTING),FALSE));CHECK(CALL(SetRenderState,STATE(CULLMODE),D3DCULL_NONE));
    CHECK(CALL(SetRenderState,STATE(FOGENABLE),TRUE));CHECK(CALL(SetRenderState,STATE(FOGCOLOR),0x00123456));
    CHECK(CALL(SetRenderState,STATE(FOGENABLE),FALSE));
    draw7(device);
    if(windowed) {
        /* The framework's windowed frame: the bound target's full-window Blt
         * is the drawable's swap (round 4). At full screen the same Blt reads
         * the target back (upstream, record 6.3); not this case's subject. */
        d3d_native_window_blt(1);
        CHECK(IDirectDrawSurface7_Blt(primary,NULL,target,NULL,DDBLT_WAIT,NULL));
        d3d_native_window_blt(0);
    }
    /* The program goes to full screen and replaces its primary by a flip
     * chain. Windowed, the level change takes the window target's drawable
     * away: its last frame is read into system memory (round 4, as at the
     * device's release in the windowed scene). */
    if(windowed) d3d_native_rt_switch(1);
    d3d_windowed=0; /* USER: the exclusive full-screen window takes the lease (windowed_refused7) */
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    if(windowed) d3d_native_rt_switch(0);
    CHECK(IDirectDraw7_SetDisplayMode(dd,320,240,bits,0,0));
    IDirectDrawSurface7_Release(primary);
    CHECK(IDirectDraw7_RestoreAllSurfaces(dd));
    /* Round 12: a texture and a sprite in video memory, loaded before the
     * primary as games load them; the texture is drawn once (uploaded), which
     * also leaves a frame in the device's target. */
    IDirectDrawSurface7 *texture=pattern_surface7(dd,DDSCAPS_TEXTURE|DDSCAPS_VIDEOMEMORY);
    IDirectDrawSurface7 *sprite=pattern_surface7(dd,DDSCAPS_OFFSCREENPLAIN|DDSCAPS_VIDEOMEMORY);
    assert(!texture_mismatches7(device,texture,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,"before the primary's creation"));
    desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_BACKBUFFERCOUNT,.dwBackBufferCount=1,
        .ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE|DDSCAPS_FLIP|DDSCAPS_COMPLEX|DDSCAPS_3DDEVICE}};
    /* Round 12: the creation resizes the swapchain without a state reset
     * (Wine 9.12 commit 69138c85), so WineD3D unloads nothing: no surface is
     * read back or discarded, the target's frame stays in its drawable, and
     * no attachment is touched (attachment_transfer's guard). */
    unsigned long long attachments=d3d_native_attachment_total();
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&primary,NULL));
    assert(d3d_native_attachment_total()==attachments);
    const char *records=d3d_native_diag_records();
    printf("D3D7 primary created with the device (%s): records=%s\n",windowed?"windowed device":"full screen",records);
    assert(strstr(records,"direct3d:primary-device-state-kept;"));
    assert(strstr(records,"direct3d:primary-contents-kept;"));
    /* Decision 1: the device's state is the program's, not a reset device's. */
    CHECK(CALL(GetRenderTarget,&current));assert(current==target);IDirectDrawSurface7_Release(current);
    DWORD value=0;
    CHECK(CALL(GetRenderState,STATE(ZENABLE),&value));assert(value==D3DZB_TRUE);
    CHECK(CALL(GetRenderState,STATE(LIGHTING),&value));assert(!value);
    CHECK(CALL(GetRenderState,STATE(CULLMODE),&value));assert(value==D3DCULL_NONE);
    CHECK(CALL(GetRenderState,STATE(FOGCOLOR),&value));assert(value==0x00123456);
    CHECK(CALL(GetViewport,&got));
    assert(got.dwX==0 && got.dwY==0 && got.dwWidth==w && got.dwHeight==h);
    DDSCAPS2 zcaps={.dwCaps=DDSCAPS_ZBUFFER};
    CHECK(IDirectDrawSurface7_GetAttachedSurface(target,&zcaps,&current));assert(current==depth);
    IDirectDrawSurface7_Release(current);
    /* Clear of the depth buffer (D3DCLEAR_ZBUFFER needs the device's depth
     * view) and a draw, with no attachment transfer. Round 12: the texture
     * draws with its pixels (with Wine 9.0's reset_state TRUE the unload had
     * discarded them and the draw sampled an uninitialised texture), the
     * sprite keeps its pattern, and the target is drawn where its frame is
     * (only the depth buffer is cleared: the program's pixels stay). */
    assert(!texture_mismatches7(device,texture,D3DCLEAR_ZBUFFER,"after the primary's creation"));
    assert(d3d_native_attachment_total()==attachments);
    check_surface(sprite,expect_pattern,NULL,"video-memory sprite after the primary's creation");
    printf("PASS D3D7 video-memory contents kept across the primary's creation (%s): texture sampled with its pixels, "
        "sprite pattern, no readback or reload\n",windowed?"windowed device":"full screen");
    printf("PASS D3D7 primary created at the exclusive level with a live device (%s): render target, render states, "
        "viewport and depth buffer kept, Clear with the depth buffer\n",windowed?"windowed device":"full screen");
    /* Decision 3: the device pointed at the new chain's back buffer. */
    DDSCAPS2 caps={.dwCaps=DDSCAPS_BACKBUFFER};
    CHECK(IDirectDrawSurface7_GetAttachedSurface(primary,&caps,&back));
    back_depth=depth7(dd,320,240);CHECK(IDirectDrawSurface7_AddAttachedSurface(back,back_depth));
    unsigned requests=d3d_native_window_requests();
    /* The offscreen target leaves the drawable's GL_BACK (no FBOs on these
     * families): upstream reads it into its texture once, at the binding's
     * first context activation, its contents kept as on Windows (round 4's
     * render-target switch). */
    d3d_native_rt_switch(1);
    CHECK(CALL(SetRenderTarget,back,0));
    CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    d3d_native_rt_switch(0);
    assert(strstr(d3d_native_diag_records(),"direct3d:primary-device-state-kept;"));
    CHECK(CALL(GetRenderTarget,&current));assert(current==back);IDirectDrawSurface7_Release(current);
    CHECK(CALL(GetRenderState,STATE(ZENABLE),&value));assert(value==D3DZB_TRUE);
    viewport.dwWidth=320;viewport.dwHeight=240;CHECK(CALL(SetViewport,&viewport));
    unsigned flip_count=0;
    flip7(device,primary,&flip_count);flip7(device,primary,&flip_count);flip7(device,primary,&flip_count);
    assert(d3d_native_window_requests()==requests);
    printf("PASS D3D7 SetRenderTarget to a flip chain created after the level change (%s): chain %s, "
        "%u %s Flips\n",windowed?"windowed device":"full screen",d3d_native_planes()?"bound":"presented by Wine's blit",
        flip_count,d3d_native_planes()?"selected-plane":"blit");
    IDirect3DDevice7_Release(device);
    IDirectDrawSurface7_Release(back_depth);IDirectDrawSurface7_Release(back);IDirectDrawSurface7_Release(primary);
    IDirectDrawSurface7_Release(depth);IDirectDrawSurface7_Release(target);
    IDirectDrawSurface7_Release(sprite);IDirectDrawSurface7_Release(texture);
}
#endif

#if D3D_VERSION != 7
/* fx-d3d89: a full-screen mode change through Reset, as a Direct3D 8 game
 * changes its resolution. Microsoft's IDirect3DDevice8::Reset / IDirect3D-
 * Device9::Reset reset "the type, size, and format of the swap chain"; the
 * adapter lists the full-screen modes (GetAdapterModeCount/EnumAdapterModes).
 * GTA III's RenderWare skeleton requires a 640x480 mode among them (re3
 * src/skel/win/win.cpp psSelectDevice: "Cannot find 640x480 video mode").
 * Here: 640x480 is listed in the back buffer's format, Reset to it changes
 * the display mode, the GL client reopens at that size under the lease, the
 * device draws and presents there with its managed texture kept, and a
 * Reset back to the first mode does the same. */
/* fx-d3d89: blend caps reported truthfully. Every source and destination
 * factor the device advertises (D3DCAPS8/9 SrcBlendCaps, DestBlendCaps:
 * D3DPBLENDCAPS bit 1<<(n-1) for D3DBLEND n = ZERO 1 .. BOTHINVSRCALPHA 13;
 * Direct3D 9's BLENDFACTOR bit covers BLENDFACTOR 14 and INVBLENDFACTOR 15)
 * validates (ValidateDevice D3D_OK, one pass) and draws in hardware: no GL
 * error, no software fallback, no rejected packet (d3d_scene_cost). Source
 * factors are drawn against DESTBLEND INVSRCALPHA, destination factors under
 * SRCBLEND ONE (BOTH* source factors override DESTBLEND, D3DBLEND). The
 * factors the device does not advertise are listed. */
static void blend_sweep89(TYPE(IDirect3DDevice) *device,DWORD src_caps,DWORD dst_caps,TYPE(IDirect3DTexture) *texture)
{
    static const char *const names[]={"","ZERO","ONE","SRCCOLOR","INVSRCCOLOR","SRCALPHA","INVSRCALPHA","DESTALPHA",
        "INVDESTALPHA","DESTCOLOR","INVDESTCOLOR","SRCALPHASAT","BOTHSRCALPHA","BOTHINVSRCALPHA","BLENDFACTOR","INVBLENDFACTOR"};
    char missing[2][192]={"",""},refused[192]="";unsigned drawn[2]={0,0},zero_pairs=0;
    vertex_state(device);
    CHECK(CALL(SetRenderState,STATE(LIGHTING),FALSE));CHECK(CALL(SetRenderState,STATE(CULLMODE),D3DCULL_NONE));
    CHECK(CALL(SetTexture,0,(void *)texture));
    /* One stage, GL_MODULATE on colour and alpha: valid with blending on
     * every family, the legacy texture environments included. */
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_MODULATE));
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLORARG1,D3DTA_TEXTURE));CHECK(CALL(SetTextureStageState,0,D3DTSS_COLORARG2,D3DTA_DIFFUSE));
    CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_MODULATE));
    CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE));CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAARG2,D3DTA_DIFFUSE));
    CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_DISABLE));CHECK(CALL(SetTextureStageState,1,D3DTSS_ALPHAOP,D3DTOP_DISABLE));
    CHECK(CALL(SetRenderState,STATE(ALPHABLENDENABLE),TRUE));
    for(unsigned side=0;side<2;side++) {
        const DWORD caps=side?dst_caps:src_caps,last=D3D_VERSION==9?15:13;
        for(DWORD f=1;f<=last;f++) {
            const DWORD bit=f<=13?1u<<(f-1):0x2000u /* D3DPBLENDCAPS_BLENDFACTOR */;
            if(!(caps&bit)) { strcat(missing[side],missing[side][0]?",":"");strcat(missing[side],names[f]);continue; }
            CHECK(CALL(SetRenderState,STATE(SRCBLEND),side?D3DBLEND_ONE:f));
            CHECK(CALL(SetRenderState,STATE(DESTBLEND),side?f:D3DBLEND_INVSRCALPHA));
            DWORD passes=0;HRESULT hr=CALL(ValidateDevice,&passes);
            if(hr!=D3D_OK)fprintf(stderr,"D3D%d blend %s %s: ValidateDevice %08x\n",D3D_VERSION,side?"DESTBLEND":"SRCBLEND",names[f],(unsigned)hr);
            assert(hr==D3D_OK && passes==1);
            CHECK(CALL(BeginScene));CHECK(CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,vertices(),vertex_stride()));CHECK(CALL(EndScene));
            printf("D3D%d blend %s %s\n",D3D_VERSION,side?"DESTBLEND":"SRCBLEND",names[f]);d3d_scene_cost();drawn[side]++;
            if(side) continue;
            /* The same source factor over DESTBLEND ZERO: a pair the HAL may
             * refuse (ValidateDevice D3DERR_CONFLICTINGRENDERSTATE, e.g. the
             * Matrox blender's SRCALPHASAT/ZERO); validated, it draws in
             * hardware. */
            CHECK(CALL(SetRenderState,STATE(DESTBLEND),D3DBLEND_ZERO));
            passes=0xdeadbeef;hr=CALL(ValidateDevice,&passes);
            if(hr!=D3D_OK) {
                assert(hr==D3DERR_CONFLICTINGRENDERSTATE && passes==0xdeadbeef);
                strcat(refused,refused[0]?",":"");strcat(refused,names[f]);continue;
            }
            assert(passes==1);
            CHECK(CALL(BeginScene));CHECK(CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,vertices(),vertex_stride()));CHECK(CALL(EndScene));
            printf("D3D%d blend SRCBLEND %s DESTBLEND ZERO\n",D3D_VERSION,names[f]);d3d_scene_cost();zero_pairs++;
        }
    }
    CHECK(CALL(SetRenderState,STATE(SRCBLEND),D3DBLEND_SRCALPHA));CHECK(CALL(SetRenderState,STATE(DESTBLEND),D3DBLEND_INVSRCALPHA));
    CHECK(CALL(SetRenderState,STATE(ALPHABLENDENABLE),FALSE));CHECK(CALL(SetTexture,0,NULL));
    printf("PASS Wine 9 D3D%d advertised blend factors draw in hardware: src caps=%08lx drawn=%u unadvertised=%s; dest caps=%08lx drawn=%u unadvertised=%s; source over ZERO drawn=%u refused=%s\n",
        D3D_VERSION,(unsigned long)src_caps,drawn[0],missing[0][0]?missing[0]:"none",(unsigned long)dst_caps,drawn[1],missing[1][0]?missing[1]:"none",
        zero_pairs,refused[0]?refused:"none");
}
static void alt_tab89(TYPE(IDirect3DDevice) *,D3DPRESENT_PARAMETERS *,TYPE(IDirect3DTexture) *,unsigned,unsigned);
static void mode_reset89(TYPE(IDirect3D) *d3d,TYPE(IDirect3DDevice) *device,D3DPRESENT_PARAMETERS pp,TYPE(IDirect3DTexture) *texture)
{
    if(!d3d_native_mode_changes() || d3d_mode_w==640) return;
    const unsigned first_w=pp.BackBufferWidth,first_h=pp.BackBufferHeight;
    int listed=0;
#if D3D_VERSION == 8
    UINT modes=IDirect3D8_GetAdapterModeCount(d3d,0);
    for(UINT i=0;i<modes;i++) {
        D3DDISPLAYMODE m;CHECK(IDirect3D8_EnumAdapterModes(d3d,0,i,&m));
        if(m.Width==640 && m.Height==480 && m.Format==pp.BackBufferFormat)listed=1;
    }
#else
    UINT modes=IDirect3D9_GetAdapterModeCount(d3d,0,pp.BackBufferFormat);
    for(UINT i=0;i<modes;i++) {
        D3DDISPLAYMODE m;CHECK(IDirect3D9_EnumAdapterModes(d3d,0,pp.BackBufferFormat,i,&m));
        if(m.Width==640 && m.Height==480 && m.Format==pp.BackBufferFormat)listed=1;
    }
#endif
    assert(listed);
    d3d_native_track_display_mode(1);
    for(unsigned pass=0;pass<2;pass++) {
        const unsigned w=pass?first_w:640,h=pass?first_h:480;
        unsigned changes=d3d_display_changes,opens=d3d_native_opens(),presented=d3d_native_presents();
        pp.BackBufferWidth=w;pp.BackBufferHeight=h;
        CHECK(CALL(Reset,&pp));CHECK(CALL(TestCooperativeLevel));
        assert(d3d_display_changes>changes && d3d_mode_w==w && d3d_mode_h==h);
        TYPE(IDirect3DSurface) *back;
#if D3D_VERSION == 8
        CHECK(CALL(GetBackBuffer,0,D3DBACKBUFFER_TYPE_MONO,&back));
#else
        CHECK(CALL(GetBackBuffer,0,0,D3DBACKBUFFER_TYPE_MONO,&back));
#endif
        D3DSURFACE_DESC desc;CHECK(DX(Surface,GetDesc)(back,&desc));DX(Surface,Release)(back);
        assert(desc.Width==w && desc.Height==h && desc.Format==pp.BackBufferFormat);
        D3DLOCKED_RECT lock;CHECK(DX(Texture,LockRect)(texture,0,&lock,NULL,D3DLOCK_READONLY));check_texture(lock.pBits,lock.Pitch);
        CHECK(DX(Texture,UnlockRect)(texture,0));
        vertex_state(device);
        CHECK(CALL(SetRenderState,STATE(LIGHTING),FALSE));CHECK(CALL(SetRenderState,STATE(CULLMODE),D3DCULL_NONE));
        CHECK(CALL(SetTexture,0,(void *)texture));
        CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
        CHECK(CALL(BeginScene));CHECK(CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,vertices(),vertex_stride()));CHECK(CALL(EndScene));
        CHECK(CALL(Present,NULL,NULL,NULL,NULL));
        unsigned open_w=0,open_h=0;d3d_native_open_size(&open_w,&open_h);
        printf("D3D%d mode Reset %ux%u: display changes=%u client opens=%u open=%ux%u presents=%u\n",D3D_VERSION,w,h,
            d3d_display_changes-changes,d3d_native_opens()-opens,open_w,open_h,d3d_native_presents()-presented);
        assert(d3d_native_opens()>opens && open_w==w && open_h==h && d3d_native_presents()>presented);
        d3d_scene_cost();
        if(!pass) alt_tab89(device,&pp,texture,first_w,first_h); /* fx-d3dbeta: Alt+Tab at the game's mode */
    }
    d3d_native_track_display_mode(0);
    CHECK(CALL(SetTexture,0,NULL));
    printf("PASS Wine 9 D3D%d full-screen mode change through Reset: 640x480 listed, display mode, lease and client at the new size, draw and present, managed texture kept, back to %ux%u\n",
        D3D_VERSION,first_w,first_h);
}

/* fx-d3dbeta: Alt+Tab away from a full-screen Direct3D 8/9 device and back.
 * Wine's dlls/d3d8/tests/device.c and dlls/d3d9/tests/device.c
 * test_lost_device (which pass on Windows): with the focus elsewhere,
 * TestCooperativeLevel and Present return D3DERR_DEVICELOST and Reset
 * returns D3DERR_DEVICELOST ("App not active"); back in the foreground,
 * TestCooperativeLevel returns D3DERR_DEVICENOTRESET and Present still
 * D3DERR_DEVICELOST until a Reset, after which the device presents again.
 * Microsoft, "Lost Devices (Direct3D 9)": "Reset is the only method that has
 * an effect when a device is lost". Deactivation restores the desktop mode
 * (Wine 9 wined3d_swapchain_activate -> wined3d_restore_display_modes) and
 * USER revokes the present lease; the Reset sets the device's mode again
 * (swapchain reapply_mode) under the new lease. A managed texture survives.
 * desktop_w/h: the registry mode the deactivation restores, when the step
 * runs at another mode with the display mode tracked (mode_reset89). */
static void alt_tab89(TYPE(IDirect3DDevice) *device,D3DPRESENT_PARAMETERS *pp,TYPE(IDirect3DTexture) *texture,
    unsigned desktop_w,unsigned desktop_h)
{
    const unsigned w=pp->BackBufferWidth,h=pp->BackBufferHeight,presented=d3d_native_presents(),changes=d3d_display_changes;
    CHECK(CALL(TestCooperativeLevel));
    d3d_native_lease(0);d3d_native_focus(0);
    assert(CALL(TestCooperativeLevel)==D3DERR_DEVICELOST);
    assert(CALL(Present,NULL,NULL,NULL,NULL)==D3DERR_DEVICELOST && d3d_native_presents()==presented);
    assert(CALL(Reset,pp)==D3DERR_DEVICELOST);
    assert(CALL(TestCooperativeLevel)==D3DERR_DEVICELOST);
    if(desktop_w) assert(d3d_display_changes>changes && d3d_mode_w==desktop_w && d3d_mode_h==desktop_h);
    d3d_native_lease(1);d3d_native_focus(1);
    assert(CALL(TestCooperativeLevel)==D3DERR_DEVICENOTRESET);
    assert(CALL(Present,NULL,NULL,NULL,NULL)==D3DERR_DEVICELOST && d3d_native_presents()==presented);
    CHECK(CALL(Reset,pp));CHECK(CALL(TestCooperativeLevel));
    assert(d3d_mode_w==w && d3d_mode_h==h);
    D3DLOCKED_RECT lock;CHECK(DX(Texture,LockRect)(texture,0,&lock,NULL,D3DLOCK_READONLY));check_texture(lock.pBits,lock.Pitch);
    CHECK(DX(Texture,UnlockRect)(texture,0));
    vertex_state(device);
    CHECK(CALL(SetRenderState,STATE(LIGHTING),FALSE));CHECK(CALL(SetRenderState,STATE(CULLMODE),D3DCULL_NONE));
    CHECK(CALL(SetTexture,0,(void *)texture));
    CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    CHECK(CALL(BeginScene));CHECK(CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,vertices(),vertex_stride()));CHECK(CALL(EndScene));
    CHECK(CALL(Present,NULL,NULL,NULL,NULL));assert(d3d_native_presents()>presented);
    d3d_scene_cost();CHECK(CALL(SetTexture,0,NULL));
    printf("PASS Wine 9 D3D%d Alt+Tab at %ux%u: inactive TestCooperativeLevel, Present and Reset D3DERR_DEVICELOST%s, active again D3DERR_DEVICENOTRESET until Reset, presenting under a new lease, managed texture kept\n",
        D3D_VERSION,w,h,desktop_w?", desktop mode restored":"");
}
/* fx-d3dbeta: a vertex shader draw. The scene's device uses
 * D3DCREATE_SOFTWARE_VERTEXPROCESSING, under which Windows' runtime runs
 * vertex shaders on the CPU whatever the HAL's VertexShaderVersion (no
 * Microsoft Learn page found on 2026-12-19 states the supported versions:
 * docs/design/wine9-direct3d-port.md, fx-d3dbeta deviations, asks for a check
 * on Windows). WineD3D runs shaders only through its GL backend
 * (shader.c shader_set_function: a version above d3d_info->limits.vs_version
 * is D3DERR_INVALIDCALL), so a vs_1_1 shader draws where the GL exports
 * ARB_vertex_program (Matrox G400: Mesa's software vertex programs under
 * driconf arb_vertex_program; R200: its TCL vertex programs,
 * drmSupportsVertexProgram) and is refused elsewhere: that refusal is a
 * deviation from Windows, asserted here so a change is noticed. The shader:
 * mov oPos, v0; mov oD0, v1; mov oT0.xy, v2 (positions in clip space). */
static void vshader89(TYPE(IDirect3DDevice) *device,DWORD vs_version,TYPE(IDirect3DTexture) *texture)
{
    static const struct { float x,y,z;DWORD color;float u,v; } clip_quad[]={
        {-1,1,.25f,0x80ffffff,0,0},{1,1,.25f,0x80ffffff,1,0},{-1,-1,.25f,0x80ffffff,0,1},{1,-1,.25f,0x80ffffff,1,1}};
#if D3D_VERSION == 8
    static const DWORD declaration[]={D3DVSD_STREAM(0),D3DVSD_REG(0,D3DVSDT_FLOAT3),D3DVSD_REG(1,D3DVSDT_D3DCOLOR),
        D3DVSD_REG(2,D3DVSDT_FLOAT2),D3DVSD_END()};
    static const DWORD code[]={0xfffe0101,0x00000001,0xc00f0000,0x90e40000,0x00000001,0xd00f0000,0x90e40001,
        0x00000001,0xe0030000,0x90e40002,0x0000ffff};
    DWORD shader=0;HRESULT hr=CALL(CreateVertexShader,declaration,code,&shader,0);
#else
    static const D3DVERTEXELEMENT9 elements[]={
        {0,0,D3DDECLTYPE_FLOAT3,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_POSITION,0},
        {0,12,D3DDECLTYPE_D3DCOLOR,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_COLOR,0},
        {0,16,D3DDECLTYPE_FLOAT2,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_TEXCOORD,0},D3DDECL_END()};
    /* vs_1_1 with dcl_position v0, dcl_color v1, dcl_texcoord v2 (Direct3D 9 needs the declarations) */
    static const DWORD code[]={0xfffe0101,0x0000001f,0x80000000,0x900f0000,0x0000001f,0x8000000a,0x900f0001,
        0x0000001f,0x80000005,0x900f0002,0x00000001,0xc00f0000,0x90e40000,0x00000001,0xd00f0000,0x90e40001,
        0x00000001,0xe0030000,0x90e40002,0x0000ffff};
    IDirect3DVertexDeclaration9 *declaration=NULL;CHECK(CALL(CreateVertexDeclaration,elements,&declaration));
    IDirect3DVertexShader9 *shader=NULL;HRESULT hr=CALL(CreateVertexShader,code,&shader);
#endif
    if(vs_version<D3DVS_VERSION(1,1)) {
        assert(hr==D3DERR_INVALIDCALL && !shader);
#if D3D_VERSION == 9
        IDirect3DVertexDeclaration9_Release(declaration);
#endif
        printf("DEVIATION Wine 9 D3D%d vs_1_1 on a software-vertex-processing device without a GL vertex program: CreateVertexShader D3DERR_INVALIDCALL (Windows runs it in software)\n",D3D_VERSION);
        return;
    }
    CHECK(hr);
#if D3D_VERSION == 8
    CHECK(CALL(SetVertexShader,shader));
#else
    CHECK(CALL(SetVertexDeclaration,declaration));CHECK(CALL(SetVertexShader,shader));
#endif
    CHECK(CALL(SetRenderState,STATE(LIGHTING),FALSE));CHECK(CALL(SetRenderState,STATE(CULLMODE),D3DCULL_NONE));
    CHECK(CALL(SetTexture,0,(void *)texture));
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_MODULATE));
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLORARG1,D3DTA_TEXTURE));CHECK(CALL(SetTextureStageState,0,D3DTSS_COLORARG2,D3DTA_DIFFUSE));
    CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_DISABLE));
    unsigned presented=d3d_native_presents();
    CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    CHECK(CALL(BeginScene));CHECK(CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,clip_quad,sizeof(*clip_quad)));CHECK(CALL(EndScene));
    CHECK(CALL(Present,NULL,NULL,NULL,NULL));assert(d3d_native_presents()>presented);
    d3d_scene_cost();
#if D3D_VERSION == 8
    CHECK(CALL(SetVertexShader,vertex_format()));CHECK(CALL(DeleteVertexShader,shader));
#else
    CHECK(CALL(SetVertexShader,NULL));vertex_state(device);
    IDirect3DVertexShader9_Release(shader);IDirect3DVertexDeclaration9_Release(declaration);
#endif
    CHECK(CALL(SetTexture,0,NULL));
    printf("PASS Wine 9 D3D%d vs_1_1 vertex shader draw (HAL VertexShaderVersion %lx): no GL error, software fallback or rejected packet\n",
        D3D_VERSION,(unsigned long)vs_version);
}
/* fx-d3dbeta round 2: the HAL's pixel shader version and a pixel shader
 * draw. WineD3D reports the GLSL backend's model (glsl_shader.c
 * shader_glsl_get_caps: 0 without ARB_fragment_shader); Direct3D 8 reports
 * any model as ps_1_4 (d3d8 device.c d3dcaps_from_wined3dcaps, "D3D8 doesn't
 * support SM 2.0 or higher"), Direct3D 9 as D3DPS_VERSION(model,0). Where
 * the HAL has no pixel shaders CreatePixelShader is D3DERR_INVALIDCALL, as
 * on Windows (pixel shaders have no software path: the DirectX 8.1 and 9 SDK
 * "Pixel Shader Differences" and IDirect3DDevice9::CreatePixelShader, and
 * d3d8_main.c/d3d9 device.c compare the token with the caps). Where it has
 * them, ps_1_1 "tex t0; mul r0, t0, v0" (and on Direct3D 9 ps_2_0
 * "dcl t0; dcl v0; dcl_2d s0; texld r0, t0, s0; mul r0, r0, v0; mov oC0, r0")
 * draws the textured quad through the family's fragment program. */
static DWORD expected_ps_version(void)
{
    unsigned model=d3d_native_pixel_shader_model();
    if(!model) return D3DPS_VERSION(0,0);
#if D3D_VERSION == 8
    return D3DPS_VERSION(1,4);
#else
    return D3DPS_VERSION(model,0);
#endif
}
static void pshader_draw(TYPE(IDirect3DDevice) *device,const DWORD *code,DWORD ps_version,TYPE(IDirect3DTexture) *texture)
{
    DWORD version=code[0];
#if D3D_VERSION == 8
    DWORD shader=0;HRESULT hr=CALL(CreatePixelShader,code,&shader);
#else
    IDirect3DPixelShader9 *shader=NULL;HRESULT hr=CALL(CreatePixelShader,code,&shader);
#endif
    if(ps_version<version) {
        assert(hr==D3DERR_INVALIDCALL && !shader);
        printf("PASS Wine 9 D3D%d ps_%lu_%lu refused on HAL PixelShaderVersion %lx: CreatePixelShader D3DERR_INVALIDCALL\n",
            D3D_VERSION,(unsigned long)D3DSHADER_VERSION_MAJOR(version),(unsigned long)D3DSHADER_VERSION_MINOR(version),(unsigned long)ps_version);
        return;
    }
    CHECK(hr);
    vertex_state(device);
    CHECK(CALL(SetRenderState,STATE(LIGHTING),FALSE));CHECK(CALL(SetRenderState,STATE(CULLMODE),D3DCULL_NONE));
    CHECK(CALL(SetTexture,0,(void *)texture));CHECK(CALL(SetPixelShader,shader));
    unsigned presented=d3d_native_presents();
    CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    CHECK(CALL(BeginScene));CHECK(CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,vertices(),vertex_stride()));CHECK(CALL(EndScene));
    CHECK(CALL(Present,NULL,NULL,NULL,NULL));assert(d3d_native_presents()>presented);
    d3d_scene_cost();
#if D3D_VERSION == 8
    CHECK(CALL(SetPixelShader,0));CHECK(CALL(DeletePixelShader,shader));
#else
    CHECK(CALL(SetPixelShader,NULL));IDirect3DPixelShader9_Release(shader);
#endif
    CHECK(CALL(SetTexture,0,NULL));
    printf("PASS Wine 9 D3D%d ps_%lu_%lu pixel shader draw (HAL PixelShaderVersion %lx): no GL error, software fallback or rejected packet\n",
        D3D_VERSION,(unsigned long)D3DSHADER_VERSION_MAJOR(version),(unsigned long)D3DSHADER_VERSION_MINOR(version),(unsigned long)ps_version);
}
static void pshader89(TYPE(IDirect3DDevice) *device,DWORD ps_version,TYPE(IDirect3DTexture) *texture)
{
    static const DWORD ps11[]={0xffff0101,0x00000042,0xb00f0000,0x00000005,0x800f0000,0xb0e40000,0x90e40000,0x0000ffff};
    assert(ps_version==expected_ps_version());
    pshader_draw(device,ps11,ps_version,texture);
#if D3D_VERSION == 9
    static const DWORD ps20[]={0xffff0200,0x0200001f,0x80000000,0xb00f0000,0x0200001f,0x80000000,0x900f0000,
        0x0200001f,0x90000000,0xa00f0800,0x03000042,0x800f0000,0xb0e40000,0xa0e40800,
        0x03000005,0x800f0000,0x80e40000,0x90e40000,0x02000001,0x800f0800,0x80e40000,0x0000ffff};
    pshader_draw(device,ps20,ps_version,texture);
#endif
}
#endif

#if D3D_VERSION == 9
/* fx-d3dsav round 8 (lead item 2 on round 7): a Direct3D 9Ex device and
 * ResetEx, which shares d3d9_device_reset with Reset (round 7's windowed
 * refusal). Windows' Direct3D 9Ex has no lost or not-reset state: a ResetEx
 * that fails with D3DERR_INVALIDCALL leaves TestCooperativeLevel D3D_OK and
 * the device presenting (Wine dlls/d3d9/tests/d3d9ex.c test_reset_ex, which
 * runs on Windows), and a full-screen ResetEx takes the mode with it. Where
 * the family renders no windows the windowed ResetEx is refused before a
 * window region is asked for; where it does (--windowed on Savage) the
 * windowed device's ResetEx keeps rendering through the window. Default-pool
 * resources survive ResetEx (Direct3D 9Ex), so no texture is recreated. */
extern HRESULT WINAPI d3d9_native_Direct3DCreate9Ex(UINT,IDirect3D9Ex **);
static void draw9ex(IDirect3DDevice9Ex *device,IDirect3DTexture9 *texture) {
    CHECK(IDirect3DDevice9Ex_SetFVF(device,vertex_format()));
    CHECK(IDirect3DDevice9Ex_SetRenderState(device,D3DRS_LIGHTING,FALSE));
    CHECK(IDirect3DDevice9Ex_SetRenderState(device,D3DRS_CULLMODE,D3DCULL_NONE));
    CHECK(IDirect3DDevice9Ex_SetTexture(device,0,(IDirect3DBaseTexture9 *)texture));
    CHECK(IDirect3DDevice9Ex_Clear(device,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    CHECK(IDirect3DDevice9Ex_BeginScene(device));
    CHECK(IDirect3DDevice9Ex_DrawPrimitiveUP(device,D3DPT_TRIANGLESTRIP,2,vertices(),vertex_stride()));
    CHECK(IDirect3DDevice9Ex_EndScene(device));
}
static void present9ex(IDirect3DDevice9Ex *device,IDirect3DTexture9 *texture) {
    unsigned presented=d3d_native_presents();
    draw9ex(device,texture);
    CHECK(IDirect3DDevice9Ex_PresentEx(device,NULL,NULL,NULL,NULL,0));
    assert(d3d_native_presents()>presented);
    d3d_scene_cost();
}
static void ex_reset9(void) {
    IDirect3D9Ex *d3d=NULL;IDirect3DDevice9Ex *device=NULL;IDirect3DTexture9 *texture=NULL;
    d3d_native_lease(0);
    CHECK(d3d9_native_Direct3DCreate9Ex(D3D_SDK_VERSION,&d3d));
    d3d_native_lease(1);
    D3DDISPLAYMODE desktop;CHECK(IDirect3D9Ex_GetAdapterDisplayMode(d3d,0,&desktop));
    D3DFORMAT format=d3d_native_color_bits()==16?D3DFMT_R5G6B5:D3DFMT_X8R8G8B8;
    D3DDISPLAYMODEEX mode={.Size=sizeof(mode),.Width=320,.Height=240,.Format=format};
    D3DPRESENT_PARAMETERS pp={.BackBufferWidth=320,.BackBufferHeight=240,.BackBufferFormat=format,
        .BackBufferCount=1,.SwapEffect=D3DSWAPEFFECT_DISCARD,.hDeviceWindow=(HWND)7,
        .EnableAutoDepthStencil=TRUE,.AutoDepthStencilFormat=d3d_depth_format};
    D3DPRESENT_PARAMETERS wp=pp;wp.Windowed=TRUE;wp.BackBufferFormat=desktop.Format;wp.BackBufferWidth=wp.BackBufferHeight=0;
    int windowed=d3d_windowed && d3d_native_window_rendering();
    unsigned requests=d3d_native_window_requests();
    CHECK(IDirect3D9Ex_CreateDeviceEx(d3d,0,D3DDEVTYPE_HAL,(HWND)7,D3DCREATE_SOFTWARE_VERTEXPROCESSING,
        windowed?&wp:&pp,windowed?NULL:&mode,&device));
    CHECK(IDirect3DDevice9Ex_CreateTexture(device,8,8,1,D3DUSAGE_DYNAMIC,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&texture,NULL));
    D3DLOCKED_RECT lock;CHECK(IDirect3DTexture9_LockRect(texture,0,&lock,NULL,D3DLOCK_DISCARD));
    for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++)((DWORD *)((BYTE *)lock.pBits+y*lock.Pitch))[x]=0x80ffffff;
    CHECK(IDirect3DTexture9_UnlockRect(texture,0));
    present9ex(device,texture);
    if(windowed) {
        /* The shared path's other branch: windowed rendering is available. */
        CHECK(IDirect3DDevice9Ex_ResetEx(device,&wp,NULL));CHECK(IDirect3DDevice9Ex_TestCooperativeLevel(device));
        present9ex(device,texture);
        puts("PASS Wine 9 D3D9Ex windowed ResetEx through the window region, default-pool texture kept");
    } else {
        if(!d3d_native_window_rendering()) {
            assert(IDirect3DDevice9Ex_ResetEx(device,&wp,NULL)==D3DERR_INVALIDCALL);
            assert(d3d_native_window_requests()==requests);
            CHECK(IDirect3DDevice9Ex_TestCooperativeLevel(device)); /* Direct3D 9Ex: no not-reset state */
            present9ex(device,texture); /* still presenting, without a second ResetEx */
            puts("PASS Wine 9 D3D9Ex windowed ResetEx refused without windowed rendering: D3DERR_INVALIDCALL, "
                "no window region, TestCooperativeLevel D3D_OK, presenting without another ResetEx");
        }
        CHECK(IDirect3DDevice9Ex_ResetEx(device,&pp,&mode));CHECK(IDirect3DDevice9Ex_TestCooperativeLevel(device));
        present9ex(device,texture);
        assert(d3d_native_window_requests()==requests);
        puts("PASS Wine 9 D3D9Ex full-screen ResetEx: presenting, default-pool texture kept");
    }
    CHECK(IDirect3DDevice9Ex_SetTexture(device,0,NULL));
    IDirect3DTexture9_Release(texture);
    assert(!IDirect3DDevice9Ex_Release(device));assert(!IDirect3D9Ex_Release(d3d));
}
#endif

#if D3D_VERSION == 7
/* fx-d3dsav round 14 (lead decision 1 on round 13): a DirectDraw-first
 * program reads IDirectDraw7::GetCaps before any QueryInterface(IID_
 * IDirect3D7). The authored DirectDraw answers DDCAPS2_CANRENDERWINDOWED
 * with sdk/win32/ddraw/glcaps.c over this family's production opengl32 (the
 * question Wine's DirectDraw asks); after the hand-over Wine's DirectDraw
 * answers from WineD3D's adapter. Both must be the family's windowed
 * rendering at the display depth (Savage at 32 bpp only).
 *
 * fx-d3dbeta (lead decision 2 of 2026-12-19): the fixture's capability
 * enumeration (d3d_native_surface_open) left opengl32 the record of this
 * display generation, so the authored GetCaps answers from it without a
 * capability window; in a new generation it asks the family itself (one
 * window). Both answers must be Wine's. */
extern int d3d_authored_window_caps(void);
extern int d3d_authored_window_caps_windows(unsigned expected);
extern void d3d_native_next_generation(void);
void ddraw_first(void) {
    int recorded=d3d_authored_window_caps_windows(0);
    d3d_native_next_generation();
    int authored=d3d_authored_window_caps();
    printf("DDRAW-FIRST recorded=%d asked=%d\n",recorded,authored);
    assert(recorded==authored);
    d3d_native_caps_only();
    IDirectDraw7 *dd;CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd,&IID_IDirectDraw7,NULL));
    d3d_native_caps_only();
    DDCAPS hal={.dwSize=sizeof(hal)};CHECK(IDirectDraw7_GetCaps(dd,&hal,NULL));
    int wine=!!(hal.dwCaps2&DDCAPS2_CANRENDERWINDOWED);
    printf("DDRAW-FIRST authored=%d wine=%d window_rendering=%d bits=%u\n",authored,wine,
        d3d_native_window_rendering(),d3d_native_color_bits());
    assert(authored==wine && wine==d3d_native_window_rendering());
    IDirectDraw7_Release(dd);
    printf("PASS fx-d3dsav DirectDraw-first CANRENDERWINDOWED: authored and Wine's DirectDraw agree (%d)\n",authored);
}
#endif

/* fx-gtad3d (platform.c --caps-mode-change, mesa_common.inc): the T23
 * trial's GTA III start (boot 187). WineD3D created its capability window on
 * the 1024x768 desktop; Half-Life, started meanwhile, set 640x480; then
 * every gl_caps_format QUERY asked for the window's 1018x741 extent, larger
 * than the new mode (drm.c dispatch: EINVAL above the frame buffer), so
 * wined3d_adapter_init_fb_cfgs found no pixel format, wined3d_adapter_gl_init
 * failed and d3d8 kept a Direct3D object without a HAL
 * ("load d3d8.dll direct3d8:no-hal-gl-refused"). A Windows ICD's pixel
 * formats are the device's, independent of a window's size (Microsoft
 * Learn, DescribePixelFormat: "The pixel formats that a device context
 * supports are identified by positive one-based integer indexes"; X11/GLX
 * fbconfigs are per screen). The program's Direct3D object must have its HAL
 * and draw in hardware at the new mode. */
extern unsigned d3d_native_caps_mode_changes(void);
extern unsigned long long d3d_native_draws(void);
extern int d3d_caps_mode_change;
/* fx-gtad3d round 3 (--caps-mode-change=none): GTA III alone on the T23
 * (boot 187, pid 50). The capability window is 1018x741 on the 1024x768x32
 * desktop and no program changes the mode. Its one winediag record
 * (class=err function=wined3d_adapter_gl_init) is not a failure. That
 * function has two winediag ERRs (Wine 9 adapter_gl.c). "Requested invalid
 * GL version" needs a MaxVersionGL below 1.0. "You are using the backbuffer
 * for offscreen rendering" is printed by every adapter that initialises
 * while ORM_BACKBUFFER is the setting, and the platform patch makes
 * ORM_BACKBUFFER the default (wined3d_main.c). ntdll sends one record per
 * (channel, function) per process (sdk/win32/ntdll/wine_debug.c). The
 * adapter must have its HAL, and the ERRs of wined3d_adapter_gl_init must
 * be that notice alone. */
extern const char *d3d_native_wine_errors(void);
static void caps_alone_errors(void) {
    const char *e=d3d_native_wine_errors(),*notice="wine:winediag:wined3d_adapter_gl_init: You are using the backbuffer "
        "for offscreen rendering. This is unsupported, and will be removed in a future version.\n";
    unsigned notices=0,others=0;
    for(const char *p=e;(p=strstr(p,"wined3d_adapter_gl_init: "));p++)
        if(!strncmp(p-strlen("wine:winediag:"),notice,strlen(notice))) notices++; else others++;
    printf("CAPS-ALONE D3D%d wined3d_adapter_gl_init ERRs: notice=%u other=%u\n",D3D_VERSION,notices,others);
    assert(notices>=1 && !others);
}
static int caps_mode_changed(int hal,const char *what) {
    const char *records=d3d_native_diag_records();
    const int alone=d3d_caps_mode_change==3;
    printf("CAPS-MODE-CHANGE D3D%d at=%s mode_changes=%u mode=%ux%u %s=%d records: %s\n",D3D_VERSION,
        alone?"none":d3d_caps_mode_change==1?"context":"formats",d3d_native_caps_mode_changes(),d3d_mode_w,d3d_mode_h,
        what,hal,records);
    if(alone) {
        assert(d3d_native_driver()==1 && d3d_native_caps_mode_changes()==0 && d3d_mode_w==1024 && d3d_mode_h==768);
        if(hal && !strstr(records,"no-hal")) {
            caps_alone_errors();
            /* D3D8/9: the device's own mode set changes the mode, as the
             * fx-d3d89 Reset step models it. D3D7 keeps the counted-only
             * SetDisplayMode of its other fixture runs. */
            if(D3D_VERSION!=7) d3d_native_track_display_mode(1);
            return 1;
        }
    } else assert(d3d_native_driver()==1 && d3d_native_caps_mode_changes()==1 && d3d_mode_w==640 && d3d_mode_h==480);
    if(hal && !strstr(records,"no-hal")) return 1;
    printf("FAIL fx-gtad3d D3D%d: no HAL adapter after the display mode changed under WineD3D's capability window\n",D3D_VERSION);
    return 0;
}
#if D3D_VERSION == 7
struct hal_search { int found; };
static HRESULT CALLBACK find_hal(char *description,char *name,D3DDEVICEDESC7 *desc,void *context) {
    (void)description;(void)name;
    if(IsEqualGUID(&desc->deviceGUID,&IID_IDirect3DHALDevice)) ((struct hal_search *)context)->found=1;
    return D3DENUMRET_OK;
}
#endif
#define CAPS_MODE_CHANGE_(v) caps_mode_change##v
#define CAPS_MODE_CHANGE(v) CAPS_MODE_CHANGE_(v)
void CAPS_MODE_CHANGE(D3D_VERSION)(void) {
    assert(d3d_native_driver()==1 && d3d_mode_w==1024 && d3d_mode_h==768 && !d3d_windowed);
    const unsigned bits=d3d_native_color_bits();
#if D3D_VERSION == 7
    IDirectDraw7 *dd=NULL;
    HRESULT created=ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd,&IID_IDirectDraw7,NULL);
    d3d_native_caps_only();
    if(FAILED(created)) {
        /* WineD3D refused: the process took the authored DirectDraw (its
         * fixture stub answers 0x887600aa), Direct3D without a HAL. */
        printf("D3D7 DirectDrawCreateEx=%08x\n",(unsigned)created);
        assert(caps_mode_changed(0,"wine_directdraw"));
    }
    DDCAPS hal={.dwSize=sizeof(hal)};CHECK(IDirectDraw7_GetCaps(dd,&hal,NULL));
    IDirect3D7 *d3d=NULL;
    HRESULT hr=IDirectDraw7_QueryInterface(dd,&IID_IDirect3D7,(void **)&d3d);
    struct hal_search search={0};
    if(SUCCEEDED(hr)) CHECK(IDirect3D7_EnumDevices(d3d,find_hal,&search));
    assert(caps_mode_changed(SUCCEEDED(hr) && (hal.dwCaps&DDCAPS_3D) && search.found,"hal_device"));
    IDirect3DDevice7 *device;IDirectDrawSurface7 *primary,*target,*depth;
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw7_SetDisplayMode(dd,640,480,bits,0,0));
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_BACKBUFFERCOUNT,.dwBackBufferCount=1,
        .ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE|DDSCAPS_FLIP|DDSCAPS_COMPLEX|DDSCAPS_3DDEVICE}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&primary,NULL));
    DDSCAPS2 back={.dwCaps=DDSCAPS_BACKBUFFER};CHECK(IDirectDrawSurface7_GetAttachedSurface(primary,&back,&target));
    desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,
        .dwWidth=640,.dwHeight=480,.ddsCaps={.dwCaps=DDSCAPS_ZBUFFER},
        .ddpfPixelFormat={.dwSize=sizeof(DDPIXELFORMAT),.dwFlags=DDPF_ZBUFFER,.dwZBufferBitDepth=16,.dwZBitMask=0xffff}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&depth,NULL));
    CHECK(IDirectDrawSurface7_AddAttachedSurface(target,depth));
    CHECK(IDirect3D7_CreateDevice(d3d,&IID_IDirect3DHALDevice,target,&device));
    D3DVIEWPORT7 vp={0,0,640,480,0,1};CHECK(CALL(SetViewport,&vp));
    CHECK(CALL(SetRenderState,STATE(LIGHTING),FALSE));CHECK(CALL(SetRenderState,STATE(CULLMODE),D3DCULL_NONE));
    unsigned presented=d3d_native_presents();
    draw7(device);
    assert(d3d_native_draws()>0);
    CHECK(flip_scoped(primary,NULL,DDFLIP_WAIT));
    assert(d3d_native_opens()>0 && d3d_native_presents()>presented);
    IDirect3DDevice7_Release(device);IDirectDrawSurface7_Release(depth);IDirectDrawSurface7_Release(target);
    IDirectDrawSurface7_Release(primary);IDirect3D7_Release(d3d);
    CHECK(IDirectDraw7_RestoreDisplayMode(dd));IDirectDraw7_Release(dd);
#else
    d3d_native_lease(0);
    TYPE(IDirect3D) *d3d=FACTORY(D3D_SDK_VERSION);
    d3d_native_caps_only();
    assert(d3d);
    TYPE(D3DCAPS) caps;HRESULT hr=DX(,GetDeviceCaps)(d3d,0,D3DDEVTYPE_HAL,&caps);
    assert(caps_mode_changed(hr==D3D_OK,"hal_caps"));
    d3d_native_lease(1);
    TYPE(IDirect3DDevice) *device;TYPE(IDirect3DTexture) *texture;
    D3DPRESENT_PARAMETERS pp={.BackBufferWidth=640,.BackBufferHeight=480,.BackBufferFormat=bits==16?D3DFMT_R5G6B5:D3DFMT_X8R8G8B8,
        .BackBufferCount=1,.SwapEffect=D3DSWAPEFFECT_DISCARD,.hDeviceWindow=(HWND)7,
        .EnableAutoDepthStencil=TRUE,.AutoDepthStencilFormat=d3d_depth_format};
    CHECK(DX(,CreateDevice)(d3d,0,D3DDEVTYPE_HAL,(HWND)7,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&device));
    {   /* fx-gtad3d round 2 (review r1 finding 3): the program's answers are
         * recorded (Wine 9 directx.c d3d8_ciuki_query): HAL caps D3D_OK, the
         * device created at 640x480 in the mode's format. */
        extern const char *d3d_native_query_records(void);
        const char *q=d3d_native_query_records();
        char caps_ok[64],created[96];
        snprintf(caps_ok,sizeof(caps_ok),"d3d%d.dll GetDeviceCaps:0:1:0:0:0:",D3D_VERSION);
        snprintf(created,sizeof(created),"d3d%d.dll CreateDevice:0:1:20:%x:0:280:1e0:1:",D3D_VERSION,(unsigned)pp.BackBufferFormat);
        printf("CAPS-MODE-CHANGE D3D%d query records: %s\n",D3D_VERSION,q);
        assert(strstr(q,caps_ok) && strstr(q,created) && !strstr(q,"8876086a"));
        printf("PASS fx-gtad3d round 2 D3D%d: the IDirect3D%d answers are recorded (HAL caps, CreateDevice 640x480)\n",
               D3D_VERSION,D3D_VERSION);
    }
#if D3D_VERSION == 8
    CHECK(CALL(CreateTexture,8,8,1,0,d3d_texture_format,D3DPOOL_MANAGED,&texture));
#else
    CHECK(CALL(CreateTexture,8,8,1,0,d3d_texture_format,D3DPOOL_MANAGED,&texture,NULL));
#endif
    D3DLOCKED_RECT lock;CHECK(DX(Texture,LockRect)(texture,0,&lock,NULL,0));
    fill_texture(lock.pBits,lock.Pitch);CHECK(DX(Texture,UnlockRect)(texture,0));
    d3d_native_start_scene();
    vertex_state(device);
    CHECK(CALL(SetRenderState,STATE(LIGHTING),FALSE));CHECK(CALL(SetRenderState,STATE(CULLMODE),D3DCULL_NONE));
    CHECK(CALL(SetRenderState,STATE(ZENABLE),D3DZB_TRUE));
    for(unsigned stage=0;stage<2;stage++) { /* the acceptance scene's frame 0 */
        CHECK(CALL(SetTexture,stage,(void *)texture));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_TEXCOORDINDEX,stage));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_COLORARG1,D3DTA_TEXTURE));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_COLORARG2,stage?D3DTA_CURRENT:D3DTA_DIFFUSE));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_ALPHAOP,D3DTOP_MODULATE));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_ALPHAARG1,D3DTA_TEXTURE));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_ALPHAARG2,stage?D3DTA_CURRENT:D3DTA_DIFFUSE));
    }
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_MODULATE));
    CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_DISABLE));
    unsigned presented=d3d_native_presents();
    CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    CHECK(CALL(BeginScene));CHECK(CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,vertices(),vertex_stride()));CHECK(CALL(EndScene));
    d3d_scene_cost();
    CHECK(CALL(Present,NULL,NULL,NULL,NULL));
    unsigned open_w=0,open_h=0;d3d_native_open_size(&open_w,&open_h);
    assert(d3d_native_opens()>0 && open_w==640 && open_h==480 && d3d_native_presents()>presented);
    CHECK(CALL(SetTexture,0,NULL));CHECK(CALL(SetTexture,1,NULL));
    DX(Texture,Release)(texture);
    assert(!CALL(Release));assert(!DX(,Release)(d3d));
#endif
    if(d3d_caps_mode_change==3) {
        d3d_native_track_display_mode(0);
        printf("PASS fx-gtad3d round 3 D3D%d: WineD3D's 1018x741 capability window on the 1024x768x%u desktop, no mode "
            "change: the adapter has its HAL, its one winediag ERR is the ORM_BACKBUFFER notice, the device draws and "
            "presents at 640x480x%u\n",D3D_VERSION,bits,bits);
        return;
    }
    printf("PASS fx-gtad3d D3D%d: the display mode changed from 1024x768 to 640x480 under WineD3D's %s capability "
        "window (at %s); WineD3D has its HAL adapter, the device draws and presents at 640x480x%u\n",D3D_VERSION,
        "1018x741",d3d_caps_mode_change==1?"the capability context's creation":"the pixel-format enumeration",bits);
}

/* fx-d3dbeta (lead decision 2 of 2026-12-19, --probe-cost): one GL
 * capability probe per process and display generation. On i915 and radeon
 * without a KMS provider and on vmwgfx every capability probe loads and
 * unloads the family's Linux module (fx-drmrender); WineD3D created a new
 * adapter, with its own capability context, for every Direct3DCreate8/9 and
 * DirectDrawCreate, and the authored DirectDraw asked at the first GetCaps
 * of every object. Windows' runtimes read the HAL information the display
 * driver reported (DrvGetDirectDrawInfo: DD_HALINFO, its ddCaps and
 * lpD3DGlobalDriverData; Microsoft Learn) and create no rendering context to
 * answer; no Microsoft Learn page states when the driver is asked again, so
 * here the answer belongs to the display generation. In one process: the first factory
 * probes once (opengl32 gl_mesa_caps_probes); a second object of the same
 * front end, the two other front ends and the authored DirectDraw's GetCaps
 * add no probe; a copied adapter has the same caps, identity and format
 * answers and draws and presents; a new display generation probes once
 * more, and a format table filled for another front end's creation flags on
 * that probe answers as the table of a probe made for this front end. D3D7:
 * a DirectDraw-first program asks twice per generation (the authored
 * GetCaps, then WineD3D's adapter at the hand-over), the recorded residual
 * (report, decisions). */
extern unsigned d3d_native_caps_probes(void);
extern void d3d_native_next_generation(void);
extern int d3d_authored_window_caps_windows(unsigned expected);
extern FARPROC WINAPI d3d_native_GetProcAddress(HMODULE,const char *);
static IUnknown *probe_cost_create(const char *factory) {
    FARPROC proc=d3d_native_GetProcAddress((HMODULE)1,factory);assert(proc);
    if(!strcmp(factory,"DirectDrawCreateEx")) {
        static const GUID iid_directdraw7={0x15e65ec0,0x3b9c,0x11d2,{0xb9,0x2f,0x00,0x60,0x97,0x97,0xea,0x5b}};
        void *dd=NULL;CHECK(((HRESULT (WINAPI *)(GUID *,void **,REFIID,IUnknown *))proc)(NULL,&dd,&iid_directdraw7,NULL));
        return dd;
    }
    IUnknown *d3d=((IUnknown *(WINAPI *)(UINT))proc)(!strcmp(factory,"Direct3DCreate8")?220u:32u);
    assert(d3d);return d3d;
}
static void probe_cost_expect(unsigned first,unsigned probes,const char *what) {
    unsigned now=d3d_native_caps_probes()-first;
    printf("PROBE-COST D3D%d probes=%u %s\n",D3D_VERSION,now,what);
    if(now!=probes) { fprintf(stderr,"D3D%d: %u capability probes after %s, expected %u\n",D3D_VERSION,now,what,probes); assert(now==probes); }
}
#if D3D_VERSION == 7
struct probe_cost_answers {
    DDCAPS hal,hel;
    D3DDEVICEDESC7 device;
    unsigned devices,zformats;
    DDPIXELFORMAT z[16];
};
static HRESULT CALLBACK probe_cost_device(char *description,char *name,D3DDEVICEDESC7 *desc,void *context) {
    struct probe_cost_answers *a=context;(void)description;(void)name;
    if(IsEqualGUID(&desc->deviceGUID,&IID_IDirect3DHALDevice)) { a->device=*desc;a->devices++; }
    return D3DENUMRET_OK;
}
static HRESULT CALLBACK probe_cost_zformat(DDPIXELFORMAT *format,void *context) {
    struct probe_cost_answers *a=context;
    assert(a->zformats<ARRAY_SIZE(a->z));a->z[a->zformats++]=*format;
    return D3DENUMRET_OK;
}
static void probe_cost_answers(IDirectDraw7 *dd,struct probe_cost_answers *a) {
    memset(a,0,sizeof(*a));a->hal.dwSize=a->hel.dwSize=sizeof(DDCAPS);
    CHECK(IDirectDraw7_GetCaps(dd,&a->hal,&a->hel));
    IDirect3D7 *d3d=NULL;CHECK(IDirectDraw7_QueryInterface(dd,&IID_IDirect3D7,(void **)&d3d));
    CHECK(IDirect3D7_EnumDevices(d3d,probe_cost_device,a));
    CHECK(IDirect3D7_EnumZBufferFormats(d3d,&IID_IDirect3DHALDevice,probe_cost_zformat,a));
    IDirect3D7_Release(d3d);
    assert(a->devices==1 && a->zformats && (a->hal.dwCaps&DDCAPS_3D));
}
static void probe_cost_same(const struct probe_cost_answers *a,const struct probe_cost_answers *b,const char *what) {
    assert(!memcmp(&a->hal,&b->hal,sizeof(a->hal)) && !memcmp(&a->hel,&b->hel,sizeof(a->hel)));
    assert(!memcmp(&a->device,&b->device,sizeof(a->device)) && a->zformats==b->zformats);
    assert(!memcmp(a->z,b->z,a->zformats*sizeof(*a->z)));
    printf("PROBE-COST D3D7 %s: the same DirectDraw caps, HAL device description and %u depth formats\n",what,a->zformats);
}
static void probe_cost_draw(IDirectDraw7 *dd) {
    const unsigned bits=d3d_native_color_bits();
    IDirect3D7 *d3d=NULL;CHECK(IDirectDraw7_QueryInterface(dd,&IID_IDirect3D7,(void **)&d3d));
    IDirect3DDevice7 *device;IDirectDrawSurface7 *primary,*target,*depth;
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw7_SetDisplayMode(dd,d3d_mode_w,d3d_mode_h,bits,0,0));
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_BACKBUFFERCOUNT,.dwBackBufferCount=1,
        .ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE|DDSCAPS_FLIP|DDSCAPS_COMPLEX|DDSCAPS_3DDEVICE}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&primary,NULL));
    DDSCAPS2 back={.dwCaps=DDSCAPS_BACKBUFFER};CHECK(IDirectDrawSurface7_GetAttachedSurface(primary,&back,&target));
    desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,
        .dwWidth=d3d_mode_w,.dwHeight=d3d_mode_h,.ddsCaps={.dwCaps=DDSCAPS_ZBUFFER},
        .ddpfPixelFormat={.dwSize=sizeof(DDPIXELFORMAT),.dwFlags=DDPF_ZBUFFER,.dwZBufferBitDepth=16,.dwZBitMask=0xffff}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&depth,NULL));
    CHECK(IDirectDrawSurface7_AddAttachedSurface(target,depth));
    CHECK(IDirect3D7_CreateDevice(d3d,&IID_IDirect3DHALDevice,target,&device));
    D3DVIEWPORT7 vp={0,0,d3d_mode_w,d3d_mode_h,0,1};CHECK(CALL(SetViewport,&vp));
    CHECK(CALL(SetRenderState,STATE(LIGHTING),FALSE));CHECK(CALL(SetRenderState,STATE(CULLMODE),D3DCULL_NONE));
    unsigned presented=d3d_native_presents();
    draw7(device);
    assert(d3d_native_draws()>0);
    CHECK(flip_scoped(primary,NULL,DDFLIP_WAIT));
    assert(d3d_native_opens()>0 && d3d_native_presents()>presented);
    IDirect3DDevice7_Release(device);IDirectDrawSurface7_Release(depth);IDirectDrawSurface7_Release(target);
    IDirectDrawSurface7_Release(primary);IDirect3D7_Release(d3d);
    CHECK(IDirectDraw7_RestoreDisplayMode(dd));
}
void probe_cost7(void) {
    const unsigned first=d3d_native_caps_probes();
    struct probe_cost_answers a,b,c;
    IDirectDraw7 *dd_a=NULL,*dd_b=NULL,*dd_c=NULL;
    CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd_a,&IID_IDirectDraw7,NULL));
    probe_cost_expect(first,1,"DirectDrawCreateEx");
    probe_cost_answers(dd_a,&a);
    CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd_b,&IID_IDirectDraw7,NULL));
    probe_cost_expect(first,1,"a second DirectDrawCreateEx");
    probe_cost_answers(dd_b,&b);probe_cost_same(&a,&b,"second DirectDraw object (copied adapter)");
    IUnknown_Release(probe_cost_create("Direct3DCreate9"));probe_cost_expect(first,1,"Direct3DCreate9");
    IUnknown_Release(probe_cost_create("Direct3DCreate8"));probe_cost_expect(first,1,"Direct3DCreate8");
    int authored=d3d_authored_window_caps_windows(0);
    probe_cost_expect(first,1,"the authored DirectDraw's GetCaps (opengl32's record of the generation)");
    assert(authored==d3d_native_window_rendering() && authored==!!(a.hal.dwCaps2&DDCAPS2_CANRENDERWINDOWED));
    probe_cost_draw(dd_b);
    probe_cost_expect(first,1,"a HAL device on the copied adapter drew and presented");
    IDirectDraw7_Release(dd_b);IDirectDraw7_Release(dd_a);
    d3d_native_next_generation();
    IUnknown_Release(probe_cost_create("Direct3DCreate9"));
    probe_cost_expect(first,2,"Direct3DCreate9 first in a new display generation");
    CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd_c,&IID_IDirectDraw7,NULL));
    probe_cost_expect(first,2,"DirectDrawCreateEx (DirectDraw's format table from Direct3D 9's probe)");
    probe_cost_answers(dd_c,&c);probe_cost_same(&a,&c,"DirectDraw format table filled on Direct3D 9's probe");
    IDirectDraw7_Release(dd_c);
    /* The residual: a DirectDraw-first program in a new generation. */
    d3d_native_next_generation();
    authored=d3d_authored_window_caps_windows(1);
    probe_cost_expect(first,3,"the authored DirectDraw's GetCaps first in a new generation");
    CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd_c,&IID_IDirectDraw7,NULL));
    probe_cost_expect(first,4,"Wine's DirectDraw after the authored GetCaps (WineD3D's own probe)");
    IDirectDraw7_Release(dd_c);
    CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd_c,&IID_IDirectDraw7,NULL));
    probe_cost_expect(first,4,"another DirectDrawCreateEx");
    IDirectDraw7_Release(dd_c);
    assert(authored==d3d_native_window_rendering());
    printf("PASS fx-d3dbeta D3D7 one capability probe per process and display generation (DirectDraw-first: two)\n");
}
#else
#if D3D_VERSION == 8
#define PROBE_COST_OTHER "Direct3DCreate9"
#else
#define PROBE_COST_OTHER "Direct3DCreate8"
#endif
static const D3DFORMAT probe_cost_formats[]={
    D3DFMT_R8G8B8,D3DFMT_A8R8G8B8,D3DFMT_X8R8G8B8,D3DFMT_R5G6B5,D3DFMT_X1R5G5B5,D3DFMT_A1R5G5B5,D3DFMT_A4R4G4B4,
    D3DFMT_R3G3B2,D3DFMT_A8,D3DFMT_A8R3G3B2,D3DFMT_X4R4G4B4,D3DFMT_A2B10G10R10,D3DFMT_G16R16,D3DFMT_A8P8,D3DFMT_P8,
    D3DFMT_L8,D3DFMT_A8L8,D3DFMT_A4L4,D3DFMT_V8U8,D3DFMT_L6V5U5,D3DFMT_X8L8V8U8,D3DFMT_Q8W8V8U8,D3DFMT_V16U16,
    D3DFMT_UYVY,D3DFMT_YUY2,D3DFMT_DXT1,D3DFMT_DXT2,D3DFMT_DXT3,D3DFMT_DXT4,D3DFMT_DXT5,D3DFMT_D16_LOCKABLE,
    D3DFMT_D32,D3DFMT_D15S1,D3DFMT_D24S8,D3DFMT_D24X8,D3DFMT_D24X4S4,D3DFMT_D16};
static const DWORD probe_cost_usages[]={0,D3DUSAGE_RENDERTARGET,D3DUSAGE_DEPTHSTENCIL
#if D3D_VERSION == 9
    ,D3DUSAGE_AUTOGENMIPMAP,D3DUSAGE_QUERY_FILTER,D3DUSAGE_QUERY_SRGBREAD,D3DUSAGE_QUERY_SRGBWRITE,
    D3DUSAGE_QUERY_POSTPIXELSHADER_BLENDING,D3DUSAGE_QUERY_VERTEXTEXTURE
#endif
};
static const D3DRESOURCETYPE probe_cost_types[]={D3DRTYPE_SURFACE,D3DRTYPE_TEXTURE,D3DRTYPE_VOLUMETEXTURE,D3DRTYPE_CUBETEXTURE};
struct probe_cost_answers {
    TYPE(D3DCAPS) caps;
    TYPE(D3DADAPTER_IDENTIFIER) identifier;
    HRESULT formats[ARRAY_SIZE(probe_cost_formats)][ARRAY_SIZE(probe_cost_usages)][ARRAY_SIZE(probe_cost_types)];
    unsigned supported;
};
static void probe_cost_answers(TYPE(IDirect3D) *d3d,struct probe_cost_answers *a) {
    const D3DFORMAT display=d3d_native_color_bits()==16?D3DFMT_R5G6B5:D3DFMT_X8R8G8B8;
    memset(a,0,sizeof(*a));
    CHECK(DX(,GetDeviceCaps)(d3d,0,D3DDEVTYPE_HAL,&a->caps));
    CHECK(DX(,GetAdapterIdentifier)(d3d,0,0,&a->identifier));
    for(unsigned f=0;f<ARRAY_SIZE(probe_cost_formats);f++)
        for(unsigned u=0;u<ARRAY_SIZE(probe_cost_usages);u++)
            for(unsigned t=0;t<ARRAY_SIZE(probe_cost_types);t++) {
                HRESULT hr=DX(,CheckDeviceFormat)(d3d,0,D3DDEVTYPE_HAL,display,probe_cost_usages[u],probe_cost_types[t],probe_cost_formats[f]);
                a->formats[f][u][t]=hr;a->supported+=hr==D3D_OK;
            }
    assert(a->supported);
}
static void probe_cost_same(const struct probe_cost_answers *a,const struct probe_cost_answers *b,const char *what) {
    assert(!memcmp(&a->caps,&b->caps,sizeof(a->caps)));
    assert(!memcmp(&a->identifier,&b->identifier,sizeof(a->identifier)));
    for(unsigned f=0;f<ARRAY_SIZE(probe_cost_formats);f++)
        for(unsigned u=0;u<ARRAY_SIZE(probe_cost_usages);u++)
            for(unsigned t=0;t<ARRAY_SIZE(probe_cost_types);t++)
                if(a->formats[f][u][t]!=b->formats[f][u][t]) {
                    fprintf(stderr,"D3D%d %s: format %#x usage %#lx type %u: %08x, then %08x\n",D3D_VERSION,what,
                        (unsigned)probe_cost_formats[f],(unsigned long)probe_cost_usages[u],(unsigned)probe_cost_types[t],
                        (unsigned)a->formats[f][u][t],(unsigned)b->formats[f][u][t]);
                    assert(0);
                }
    printf("PROBE-COST D3D%d %s: the same HAL caps, identifier and %u of %u CheckDeviceFormat answers D3D_OK\n",D3D_VERSION,
        what,a->supported,(unsigned)(ARRAY_SIZE(probe_cost_formats)*ARRAY_SIZE(probe_cost_usages)*ARRAY_SIZE(probe_cost_types)));
}
static void probe_cost_draw(TYPE(IDirect3D) *d3d) {
    const unsigned bits=d3d_native_color_bits();
    d3d_native_lease(1);
    TYPE(IDirect3DDevice) *device;TYPE(IDirect3DTexture) *texture;
    D3DPRESENT_PARAMETERS pp={.BackBufferWidth=d3d_mode_w,.BackBufferHeight=d3d_mode_h,
        .BackBufferFormat=bits==16?D3DFMT_R5G6B5:D3DFMT_X8R8G8B8,.BackBufferCount=1,.SwapEffect=D3DSWAPEFFECT_DISCARD,
        .hDeviceWindow=(HWND)7,.EnableAutoDepthStencil=TRUE,.AutoDepthStencilFormat=d3d_depth_format};
    CHECK(DX(,CreateDevice)(d3d,0,D3DDEVTYPE_HAL,(HWND)7,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&device));
#if D3D_VERSION == 8
    CHECK(CALL(CreateTexture,8,8,1,0,d3d_texture_format,D3DPOOL_MANAGED,&texture));
#else
    CHECK(CALL(CreateTexture,8,8,1,0,d3d_texture_format,D3DPOOL_MANAGED,&texture,NULL));
#endif
    D3DLOCKED_RECT lock;CHECK(DX(Texture,LockRect)(texture,0,&lock,NULL,0));
    fill_texture(lock.pBits,lock.Pitch);CHECK(DX(Texture,UnlockRect)(texture,0));
    d3d_native_start_scene();
    vertex_state(device);
    CHECK(CALL(SetRenderState,STATE(LIGHTING),FALSE));CHECK(CALL(SetRenderState,STATE(CULLMODE),D3DCULL_NONE));
    CHECK(CALL(SetRenderState,STATE(ZENABLE),D3DZB_TRUE));
    for(unsigned stage=0;stage<2;stage++) { /* the acceptance scene's frame 0 */
        CHECK(CALL(SetTexture,stage,(void *)texture));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_TEXCOORDINDEX,stage));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_COLORARG1,D3DTA_TEXTURE));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_COLORARG2,stage?D3DTA_CURRENT:D3DTA_DIFFUSE));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_ALPHAOP,D3DTOP_MODULATE));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_ALPHAARG1,D3DTA_TEXTURE));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_ALPHAARG2,stage?D3DTA_CURRENT:D3DTA_DIFFUSE));
    }
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_MODULATE));
    CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_DISABLE));
    unsigned presented=d3d_native_presents();
    CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    CHECK(CALL(BeginScene));CHECK(CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,vertices(),vertex_stride()));CHECK(CALL(EndScene));
    d3d_scene_cost();
    CHECK(CALL(Present,NULL,NULL,NULL,NULL));
    assert(d3d_native_opens()>0 && d3d_native_presents()>presented);
    CHECK(CALL(SetTexture,0,NULL));CHECK(CALL(SetTexture,1,NULL));
    DX(Texture,Release)(texture);
    assert(!CALL(Release));
}
#define PROBE_COST_(v) probe_cost##v
#define PROBE_COST(v) PROBE_COST_(v)
void PROBE_COST(D3D_VERSION)(void) {
    const unsigned first=d3d_native_caps_probes();
    static struct probe_cost_answers a,b,c;
    d3d_native_lease(0);
    TYPE(IDirect3D) *d3d_a=FACTORY(D3D_SDK_VERSION);assert(d3d_a);
    probe_cost_expect(first,1,"the first Direct3DCreate");
    d3d_native_caps_only();
    probe_cost_answers(d3d_a,&a);
    TYPE(IDirect3D) *d3d_b=FACTORY(D3D_SDK_VERSION);assert(d3d_b);
    probe_cost_expect(first,1,"a second Direct3DCreate");
    probe_cost_answers(d3d_b,&b);probe_cost_same(&a,&b,"second Direct3D object (copied adapter)");
    IUnknown_Release(probe_cost_create(PROBE_COST_OTHER));probe_cost_expect(first,1,PROBE_COST_OTHER);
    IUnknown_Release(probe_cost_create("DirectDrawCreateEx"));probe_cost_expect(first,1,"DirectDrawCreateEx");
    int authored=d3d_authored_window_caps_windows(0);
    probe_cost_expect(first,1,"the authored DirectDraw's GetCaps (opengl32's record of the generation)");
    assert(authored==d3d_native_window_rendering());
    probe_cost_draw(d3d_b);
    probe_cost_expect(first,1,"a HAL device on the copied adapter drew and presented");
    assert(!DX(,Release)(d3d_b));assert(!DX(,Release)(d3d_a));
    d3d_native_lease(0);
    d3d_native_next_generation();
    IUnknown *other=probe_cost_create(PROBE_COST_OTHER);
    probe_cost_expect(first,2,PROBE_COST_OTHER " first in a new display generation");
    TYPE(IDirect3D) *d3d_c=FACTORY(D3D_SDK_VERSION);assert(d3d_c);
    probe_cost_expect(first,2,"Direct3DCreate (this front end's format table from the other's probe)");
    probe_cost_answers(d3d_c,&c);probe_cost_same(&a,&c,"format table filled on the other front end's probe");
    authored=d3d_authored_window_caps_windows(0);
    probe_cost_expect(first,2,"the authored DirectDraw's GetCaps in the new generation");
    assert(authored==d3d_native_window_rendering());
    assert(!DX(,Release)(d3d_c));IUnknown_Release(other);
    d3d_native_lease(1);
    printf("PASS fx-d3dbeta D3D%d one capability probe per process and display generation\n",D3D_VERSION);
}
#endif

void scene(void) {
#if D3D_VERSION == 7
    IDirectDraw7 *dd; IDirect3D7 *d3d; IDirect3DDevice7 *device;
    IDirectDrawSurface7 *primary,*target,*texture,*depth;
    int parked_case=0; /* fx-d3dsav round 10 */
    CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd,&IID_IDirectDraw7,NULL));
    d3d_native_caps_only();
    if(d3d_windowed) {
        /* fx-d3dsav round 3 (lead item 1): windowed Direct3D 7 as the DirectX 7
         * SDK framework (d3dframe.cpp CreateWindowedBuffers): DDSCL_NORMAL on
         * the desktop mode, no display-mode change. */
        CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_NORMAL));
    } else {
        CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
        CHECK(IDirectDraw7_SetDisplayMode(dd,d3d_mode_w,d3d_mode_h,d3d_native_color_bits(),0,0));
    }
    CHECK(IDirectDraw7_QueryInterface(dd,&IID_IDirect3D7,(void **)&d3d));
    {
        /* fx-d3dsav round 2: windowed 3D through the GPU region; primary
         * gamma where the family's lease takes the ramp in hardware. Round 6:
         * windowed rendering only where the family presents windows. */
        DDCAPS hal={.dwSize=sizeof(hal)};CHECK(IDirectDraw7_GetCaps(dd,&hal,NULL));
        printf("D3D7 ddcaps2=%08lx\n",(unsigned long)hal.dwCaps2);
        assert(!!(hal.dwCaps2&DDCAPS2_CANRENDERWINDOWED)==d3d_native_window_rendering());
        assert(!!(hal.dwCaps2&DDCAPS2_PRIMARYGAMMA)==(d3d_native_driver()==1));
        /* fx-d3d89 round 2: the board through Wine's DirectDraw too: the
         * identifier and the video memory (total less the desktop's frame
         * buffer, ddraw7_GetAvailableVidMem). */
        DDDEVICEIDENTIFIER2 id;memset(&id,0,sizeof(id));
        CHECK(IDirectDraw7_GetDeviceIdentifier(dd,&id,0));
        DDSCAPS2 vidcaps={.dwCaps=DDSCAPS_VIDEOMEMORY|DDSCAPS_LOCALVIDMEM};DWORD total=0,avail=0;
        CHECK(IDirectDraw7_GetAvailableVidMem(dd,&vidcaps,&total,&avail));
        printf("D3D7 adapter vendor=%04lx device=%04lx description=\"%s\" driver=\"%s\" vidmem total=%lu free=%lu\n",
            (unsigned long)id.dwVendorId,(unsigned long)id.dwDeviceId,id.szDescription,id.szDriver,
            (unsigned long)total,(unsigned long)avail);
        assert(id.dwVendorId==d3d_native_pci_vendor() && id.dwDeviceId==d3d_native_pci_device());
        assert(!strcmp(id.szDescription,d3d_native_wined3d_description()));
        assert(total>0 && total<d3d_native_vram_bytes() && total+d3d_mode_w*d3d_mode_h*4u>=d3d_native_vram_bytes());
        assert(avail<=total);
    }
    if(d3d_windowed && !d3d_native_window_rendering()) windowed_refused7(dd,d3d);
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_BACKBUFFERCOUNT,.dwBackBufferCount=1,
        .ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE|DDSCAPS_FLIP|DDSCAPS_COMPLEX|DDSCAPS_3DDEVICE}};
    RECT client={0,0,0,0};
    if(d3d_windowed) {
        /* The primary surface clipped to the window, and an offscreen 3D
         * render target of the client size in the desktop format. */
        desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS,.ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE}};
        CHECK(IDirectDraw7_CreateSurface(dd,&desc,&primary,NULL));
        IDirectDrawClipper *clipper;CHECK(IDirectDraw7_CreateClipper(dd,0,&clipper,NULL));
        CHECK(IDirectDrawClipper_SetHWnd(clipper,0,(HWND)7));CHECK(IDirectDrawSurface7_SetClipper(primary,clipper));
        IDirectDrawClipper_Release(clipper);
        assert(GetClientRect((HWND)7,&client) && client.right>0 && client.bottom>0);
        desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT,
            .dwWidth=client.right,.dwHeight=client.bottom,.ddsCaps={.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_3DDEVICE}};
        CHECK(IDirectDraw7_CreateSurface(dd,&desc,&target,NULL));
    } else {
        if(d3d_unbound_flip)desc.dwBackBufferCount=2;
        CHECK(IDirectDraw7_CreateSurface(dd,&desc,&primary,NULL));
        DDSCAPS2 caps={.dwCaps=DDSCAPS_BACKBUFFER};
        CHECK(IDirectDrawSurface7_GetAttachedSurface(primary,&caps,&target));
    }
    /* --mode selects the color target; its depth/viewport must match it. */
    DDSURFACEDESC2 target_desc={.dwSize=sizeof(target_desc)};
    CHECK(IDirectDrawSurface7_GetSurfaceDesc(target,&target_desc));
    desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,
        .dwWidth=target_desc.dwWidth,.dwHeight=target_desc.dwHeight,
        .ddsCaps={.dwCaps=DDSCAPS_ZBUFFER}, /* round 4: windowed, the client size (DX7 framework) */
        .ddpfPixelFormat={.dwSize=sizeof(DDPIXELFORMAT),.dwFlags=DDPF_ZBUFFER,.dwZBufferBitDepth=16,.dwZBitMask=0xffff}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&depth,NULL));
    CHECK(IDirectDrawSurface7_AddAttachedSurface(target,depth));
    CHECK(IDirect3D7_CreateDevice(d3d,&IID_IDirect3DHALDevice,target,&device));
    IDirectDrawSurface7 *rtt=NULL;
    /* fx-d3dsav round 4: a target of the window's client size is bound to the
     * window drawable's back buffer where the family presents windows. */
    int window_bound=d3d_windowed && !d3d_no_window_present;
    if(d3d_windowed) {
        printf("D3D7 windowed records: %s\n",d3d_native_diag_records());
        assert(strstr(d3d_native_diag_records(),window_bound?"load wineddraw.dll direct3d:window-target-bound;"
            :"load wineddraw.dll direct3d:window-target-unavailable;"));
        DDSURFACEDESC2 r={.dwSize=sizeof(r),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT,.dwWidth=64,.dwHeight=64,
            .ddsCaps={.dwCaps=DDSCAPS_TEXTURE|DDSCAPS_3DDEVICE|DDSCAPS_VIDEOMEMORY}};
        CHECK(IDirectDraw7_CreateSurface(dd,&r,&rtt,NULL));
    }
    D3DDEVICEDESC7 device_caps;CHECK(CALL(GetCaps,&device_caps));
    check_texture_caps(device_caps.dwTextureOpCaps,device_caps.wMaxTextureBlendStages,
        device_caps.wMaxSimultaneousTextures,device_caps.dpcTriCaps.dwSrcBlendCaps,
        device_caps.dpcTriCaps.dwDestBlendCaps,device_caps.dpcTriCaps.dwAlphaCmpCaps,
        device_caps.dpcTriCaps.dwRasterCaps,device_caps.dpcTriCaps.dwTextureFilterCaps);
    if(d3d_formats_only) {
        unsigned count=0;CHECK(IDirect3D7_EnumZBufferFormats(d3d,&IID_IDirect3DHALDevice,enum_format,&count));assert(count);
        count=0;CHECK(CALL(EnumTextureFormats,enum_format,&count));assert(count);
        IDirect3DDevice7_Release(device);IDirectDrawSurface7_Release(depth);IDirectDrawSurface7_Release(target);
        if(rtt)IDirectDrawSurface7_Release(rtt);
        IDirectDrawSurface7_Release(primary);IDirect3D7_Release(d3d);
        CHECK(IDirectDraw7_RestoreDisplayMode(dd));IDirectDraw7_Release(dd);return;
    }
    desc.dwWidth=desc.dwHeight=8;desc.ddsCaps.dwCaps=DDSCAPS_TEXTURE;desc.ddsCaps.dwCaps2=DDSCAPS2_TEXTUREMANAGE;
    desc.ddpfPixelFormat=input_format();
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&texture,NULL));
    DDSURFACEDESC2 lock={.dwSize=sizeof(lock)};
    CHECK(IDirectDrawSurface7_Lock(texture,NULL,&lock,DDLOCK_WAIT,NULL));
    void *bits=lock.lpSurface;int pitch=lock_pitch(&lock);
#else
    d3d_native_lease(0);
    TYPE(IDirect3D) *d3d=FACTORY(D3D_SDK_VERSION);
    d3d_native_caps_only();
    if(d3d_expected_rejection) { assert(!d3d);printf("PASS D3D%d unsupported adapter rejection\n",D3D_VERSION);return; }
    assert(d3d);
    if(d3d_formats_only) {
        formats(d3d,d3d_native_color_bits()==16?D3DFMT_R5G6B5:D3DFMT_X8R8G8B8);
        d3d_native_lease(0);d3d_native_caps_only();DX(,Release)(d3d);return;
    }
    d3d_native_lease(1);
    TYPE(IDirect3DDevice) *device; TYPE(IDirect3DTexture) *texture;
    D3DPRESENT_PARAMETERS pp={.BackBufferWidth=d3d_mode_w,.BackBufferHeight=d3d_mode_h,.BackBufferFormat=d3d_native_color_bits()==16?D3DFMT_R5G6B5:D3DFMT_X8R8G8B8,
        .BackBufferCount=1,.SwapEffect=D3DSWAPEFFECT_DISCARD,.hDeviceWindow=(HWND)7,
        .EnableAutoDepthStencil=TRUE,.AutoDepthStencilFormat=d3d_depth_format};
    /* fx-d3dsav round 2: windowed, the back buffer is the client area in the
     * desktop format; WineD3D renders through the window's GPU region. */
    if(d3d_windowed) { pp.Windowed=TRUE; pp.BackBufferFormat=D3DFMT_UNKNOWN; pp.BackBufferWidth=pp.BackBufferHeight=0; }
    /* fx-d3dsav round 6: how a program learns whether it can run in a window:
     * D3DCAPS2_CANRENDERWINDOWED (Direct3D 8; DirectX 8 SDK framework
     * d3dapp.cpp BuildDeviceList: bCanDoWindowed) and CheckDeviceType with
     * Windowed TRUE on the desktop format (Direct3D 9, "Selecting a Device"). */
    {
        D3DDISPLAYMODE desktop;CHECK(DX(,GetAdapterDisplayMode)(d3d,0,&desktop));
        HRESULT windowed_type=DX(,CheckDeviceType)(d3d,0,D3DDEVTYPE_HAL,desktop.Format,desktop.Format,TRUE);
        TYPE(D3DCAPS) adapter_caps;CHECK(DX(,GetDeviceCaps)(d3d,0,D3DDEVTYPE_HAL,&adapter_caps));
        printf("D3D%d windowed CheckDeviceType=%08x adapter caps2=%08lx window_rendering=%d\n",D3D_VERSION,
            (unsigned)windowed_type,(unsigned long)adapter_caps.Caps2,d3d_native_window_rendering());
#if D3D_VERSION == 8
        assert(!!(adapter_caps.Caps2&D3DCAPS2_CANRENDERWINDOWED)==d3d_native_window_rendering());
#endif
        assert(d3d_native_window_rendering() ? windowed_type==D3D_OK : windowed_type==D3DERR_NOTAVAILABLE);
        if(d3d_windowed && !d3d_native_window_rendering()) {
            device=NULL;
            HRESULT hr=DX(,CreateDevice)(d3d,0,D3DDEVTYPE_HAL,(HWND)7,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&device);
            assert(hr==D3DERR_NOTAVAILABLE && !device);
            d3d_native_caps_only();assert(!d3d_native_window_requests());
            printf("PASS Wine 9 D3D%d windowed refused without windowed rendering: CheckDeviceType and CreateDevice D3DERR_NOTAVAILABLE, no GPU client or window region\n",D3D_VERSION);
            /* The DirectX 8 framework's choice without bCanDoWindowed: full
             * screen, on the same Direct3D object. */
            d3d_windowed=0;pp.Windowed=FALSE;pp.BackBufferWidth=320;pp.BackBufferHeight=240;
            pp.BackBufferFormat=d3d_native_color_bits()==16?D3DFMT_R5G6B5:D3DFMT_X8R8G8B8;
        }
    }
    CHECK(DX(,CreateDevice)(d3d,0,D3DDEVTYPE_HAL,(HWND)7,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&device));
    TYPE(D3DCAPS) caps;CHECK(CALL(GetDeviceCaps,&caps));
    {
        /* fx-i740 round 7: the Intel740's own identity in WineD3D (fx-i740 round 6,
         * ciuki-platform.patch CARD_INTEL_I740: gfx.inf's device description).
         * fx-d3d89 round 2: every family's own board, from the kernel's display
         * record through opengl32's gl_adapter_query (never a card guessed from
         * the GL strings), and the board's video memory. */
        TYPE(D3DADAPTER_IDENTIFIER) id;memset(&id,0,sizeof(id));
        CHECK(DX(,GetAdapterIdentifier)(d3d,0,0,&id));
        printf("D3D%d adapter vendor=%04lx device=%04lx description=\"%s\" driver=\"%s\"\n",D3D_VERSION,
            (unsigned long)id.VendorId,(unsigned long)id.DeviceId,id.Description,id.Driver);
        assert(id.VendorId==d3d_native_pci_vendor() && id.DeviceId==d3d_native_pci_device());
        assert(!strcmp(id.Description,d3d_native_wined3d_description()));
        assert(!strcmp(id.Driver,d3d_native_wined3d_driver()));
        assert(d3d_native_display_queries()>0); /* the kernel's record, not the GL strings */
        UINT texture_mem=CALL(GetAvailableTextureMem);
        extern uint32_t gl_mesa_agp_bytes(void);
        unsigned budget=d3d_native_vram_bytes()+gl_mesa_agp_bytes();
        printf("D3D%d texture memory=%u of %u\n",D3D_VERSION,texture_mem,budget);
        assert(texture_mem>0 && texture_mem<=budget);
    }
    check_texture_caps(caps.TextureOpCaps,caps.MaxTextureBlendStages,caps.MaxSimultaneousTextures,
        caps.SrcBlendCaps,caps.DestBlendCaps,caps.AlphaCmpCaps,caps.RasterCaps,caps.TextureFilterCaps);
    printf("D3D%d caps stages=%u textures=%u VS=%x PS=%x\n",D3D_VERSION,caps.MaxTextureBlendStages,caps.MaxSimultaneousTextures,caps.VertexShaderVersion,caps.PixelShaderVersion);
    printf("D3D%d max_texture=%u,%u\n",D3D_VERSION,caps.MaxTextureWidth,caps.MaxTextureHeight);
    /* fx-d3dsav round 2: FULLSCREENGAMMA only where the lease takes the ramp
     * in hardware; round 6: CANRENDERWINDOWED only where the family presents
     * windows (fx-glwindow regions). */
    printf("D3D%d caps2=%08lx\n",D3D_VERSION,(unsigned long)caps.Caps2);
#if D3D_VERSION == 8
    /* round 6: only where the family renders windowed (dropped from d3d9caps.h) */
    assert(!!(caps.Caps2&D3DCAPS2_CANRENDERWINDOWED)==d3d_native_window_rendering());
#endif
    assert(!!(caps.Caps2&D3DCAPS2_FULLSCREENGAMMA)==(d3d_native_driver()==1));
    assert(caps.MaxSimultaneousTextures>=d3d_native_texture_units() && caps.PixelShaderVersion==expected_ps_version());
#if D3D_VERSION == 8
    CHECK(CALL(CreateTexture,8,8,1,0,d3d_texture_format,D3DPOOL_MANAGED,&texture));
#else
    CHECK(CALL(CreateTexture,8,8,1,0,d3d_texture_format,D3DPOOL_MANAGED,&texture,NULL));
#endif
    D3DLOCKED_RECT lock;CHECK(DX(Texture,LockRect)(texture,0,&lock,NULL,0));
    void *bits=lock.pBits;int pitch=lock.Pitch;
#endif
    fill_texture(bits,pitch);
#if D3D_VERSION == 7
    CHECK(IDirectDrawSurface7_Unlock(texture,NULL));
    D3DVIEWPORT7 vp={0,0,target_desc.dwWidth,target_desc.dwHeight,0,1};
    CHECK(CALL(SetViewport,&vp));
    if(!d3d_windowed)d3d_native_swap_guard(); /* the selected-plane guard of the exclusive chain */
#else
    CHECK(DX(Texture,UnlockRect)(texture,0));
#endif
    d3d_native_start_scene();
    vertex_state(device);
    CHECK(CALL(SetRenderState,STATE(LIGHTING),FALSE));
    CHECK(CALL(SetRenderState,STATE(CULLMODE),D3DCULL_NONE));
    CHECK(CALL(SetRenderState,STATE(ZENABLE),D3DZB_TRUE));
    CHECK(CALL(SetRenderState,STATE(SRCBLEND),D3DBLEND_SRCALPHA));
    CHECK(CALL(SetRenderState,STATE(DESTBLEND),D3DBLEND_INVSRCALPHA));
    for(unsigned stage=0;stage<2;stage++) {
        CHECK(CALL(SetTexture,stage,(void *)texture));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_TEXCOORDINDEX,stage));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_COLORARG1,D3DTA_TEXTURE));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_COLORARG2,stage?D3DTA_CURRENT:D3DTA_DIFFUSE));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_ALPHAOP,D3DTOP_MODULATE));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_ALPHAARG1,D3DTA_TEXTURE));
        CHECK(CALL(SetTextureStageState,stage,D3DTSS_ALPHAARG2,stage?D3DTA_CURRENT:D3DTA_DIFFUSE));
    }
    limited_validation(device);
    unsigned flip_count=0;
    for(unsigned frame=0;frame<(limited_texenv()?9u:3u);frame++) {
        if(d3d_selected_scene>=0 && frame!=(unsigned)d3d_selected_scene)continue;
        if(frame==4 && !d3d_native_texenv_add())continue; /* Mesa SiS and the i740 have no ADD. */
        if(single_unit() && (frame==1 || frame==6)) {
            /* fx-i740 round 7: one texture unit (the Intel740, as Intel's HAL:
             * one stage). The multitexture frame and the CURRENT-only stage
             * before a sampled second stage are refused by ValidateDevice, as
             * an application probing for a second stage sees it; nothing is
             * drawn for them. */
            CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,frame==6?D3DTOP_SELECTARG2:D3DTOP_MODULATE));
            CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_MODULATE));
            expect_validation(device,D3DERR_TOOMANYOPERATIONS);
            CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_DISABLE));
            printf("PASS D3D%d single texture unit: frame %u (a second stage) refused by ValidateDevice\n",D3D_VERSION,frame);
            if(d3d_selected_scene==(int)frame) {
                /* --scene=1/6 isolated a refused frame: the rest of the run
                 * (Reset, lease loss, recovery) draws the single-texture frame */
                d3d_selected_scene=0;frame=~0u;
            }
            continue;
        }
        unsigned presented=d3d_native_presents();
        CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_MODULATE));
        /* fx-i740 round 7: on one unit the alpha frame (2) blends one stage */
        CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,frame && frame<3 && !single_unit()?D3DTOP_MODULATE:D3DTOP_DISABLE));
        CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_MODULATE));
        CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE));
        if(frame==3) {
            CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_SELECTARG1));
            CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1));
            CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAARG1,
                alpha_texture()?D3DTA_TEXTURE:D3DTA_CURRENT));
        } else if(frame==4) {
            CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_ADD));
            CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE));
        } else if(frame==5) {
            CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_BLENDTEXTUREALPHA));
            CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1));
            CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAARG1,D3DTA_CURRENT));
        } else if(frame==6) {
            CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_SELECTARG2));
            CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG2));
            CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_MODULATE));
        } else if(frame==7) {
            CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_SELECTARG2));
            CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG2));
        } else if(frame==8) {
            /* fx-gtatexenv: RenderWare's stage for alpha sprites (GTA III's menu
             * art; trial upd14m boot 206: color=4:2:0 alpha=2:2:0 with blending
             * and alpha test): MODULATE(TEXTURE, DIFFUSE) colour, SELECTARG1
             * (TEXTURE) alpha. No legacy environment has the texture's alpha
             * alone: ValidateDevice reports the pair, and the draw keeps the
             * texture with GL_MODULATE (exact for an opaque diffuse) instead of
             * drawing the diffuse colour alone (the white rectangles). */
            CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1));
        }
        CHECK(CALL(SetRenderState,STATE(ALPHABLENDENABLE),frame==2 || frame==8));
        CHECK(CALL(SetRenderState,STATE(ALPHATESTENABLE),frame==8));
        if(frame==8) expect_validation(device,D3DERR_UNSUPPORTEDALPHAOPERATION);
        else { DWORD passes;CHECK(CALL(ValidateDevice,&passes));assert(passes==1); }
#if D3D_VERSION == 7
        /* fx-d3dsav round 4, render-target switch A: a texture rendered
         * before the frame. Its draw must first read the window target out
         * of GL_BACK; the frame's draw into the window target then reads the
         * texture's frame into the texture (upstream, leaving an offscreen
         * target; Wine 9 defers full clears, WINED3D_LOCATION_CLEARED, so
         * the switches happen at the draws). */
        int switched=d3d_windowed && frame==2;
        if(switched) { d3d_native_rt_switch(1);render_to_texture(device,rtt,target,&vp); }
#endif
        CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
        CHECK(CALL(BeginScene));
#if D3D_VERSION == 7
        CHECK(CALL(DrawPrimitive,D3DPT_TRIANGLESTRIP,vertex_format(),(void *)vertices(),4,0));
#else
        CHECK(CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,vertices(),vertex_stride()));
#endif
        CHECK(CALL(EndScene));
#if D3D_VERSION == 7
        if(switched) d3d_native_rt_switch(0);
        d3d_scene_cost();
        d3d_native_check_legacy(frame);check_texenv_record(frame);
        if(!frame && compressed_texture())d3d_native_check_compressed();
        if(d3d_windowed) {
            /* fx-d3dsav round 4: the bound window target renders onscreen
             * (no offscreen y flip), as the window shows it. */
            assert(d3d_native_onscreen(d3d_xyz)==window_bound);
            /* Render-target switch B: a texture rendered after the frame,
             * before its Blt. The window target is read out of GL_BACK and
             * loaded again by the Blt, which reads the texture's frame
             * first (upstream). */
            int late=frame==5;
            if(late) { d3d_native_rt_switch(1);render_to_texture(device,rtt,target,&vp);d3d_native_rt_switch(0); }
            /* DX7 SDK ShowFrame (windowed): Blt the render target to the
             * client rectangle in screen coordinates; the swapchain window's
             * GPU region shows it (fx-glwindow). Round 4: bound, it is the
             * drawable's swap. */
            d3d_native_window_blt(!window_bound?2:late?3:1);
            CHECK(IDirectDrawSurface7_Blt(primary,&client,target,NULL,DDBLT_WAIT,NULL));
            d3d_native_window_blt(0);
            assert(d3d_native_presents()>presented);
            d3d_scene_cost();
            continue;
        }
        d3d_native_check_draw(!(flip_count&1));
        if(d3d_readback)application_readback(target);
        if(!d3d_draw_only) {
            if(d3d_unbound_flip) {
                /* fx-d3d89 round 3: a chain the drawable does not hold is
                 * presented as Wine presents a Flip without page flipping
                 * (no longer DDERR_UNSUPPORTED): one swap, no selected plane. */
                CHECK(flip_scoped(primary,NULL,DDFLIP_WAIT));
                assert(d3d_native_presents()==presented+1 && !d3d_native_selected_presents());
                assert(strstr(d3d_native_diag_records(),"direct3d:flip-blit;"));
                d3d_scene_cost();puts("PASS unmatched flip chain presented by Wine's blit and the swap, no selected plane");
                goto release_d3d7;
            }
            assert(d3d_native_presents()==presented); /* Front-plane draws stay private too. */
            unsigned before=d3d_native_selected_presents();
            CHECK(flip_scoped(primary,NULL,DDFLIP_WAIT));
            assert(d3d_native_presents()==presented+1);
            d3d_native_check_flip(before,!(flip_count++&1));
        }
#else
        d3d_scene_cost();d3d_native_check_legacy(frame);check_texenv_record(frame);
        if(!frame && compressed_texture())d3d_native_check_compressed();
        CHECK(CALL(Present,NULL,NULL,NULL,NULL));
        assert(d3d_native_presents()>presented);
        if(!frame && d3d_native_driver()==1 && !d3d_windowed) {
            /* fx-d3dsav round 2 (lead decision 4): SetGammaRamp reaches the
             * display hardware on the next frame (32 bpp; the kernel
             * refuses 16 bpp, where upstream bypasses the CLUT). */
            D3DGAMMARAMP ramp,back;unsigned short last[768];
            for(unsigned i=0;i<256;i++) {
                unsigned v=i*257u+(i<128?i*64u:0u);
                ramp.red[i]=(WORD)(v>65535?65535:v);ramp.green[i]=(WORD)(i*257u);ramp.blue[i]=(WORD)(i*128u);
            }
            unsigned before=d3d_native_hardware_gamma(NULL);
#if D3D_VERSION == 8
            CALL(SetGammaRamp,0 /* D3DSGR_NO_CALIBRATION */,&ramp);
#else
            CALL(SetGammaRamp,0,0 /* D3DSGR_NO_CALIBRATION */,&ramp);
#endif
            CHECK(CALL(Present,NULL,NULL,NULL,NULL));
            unsigned after=d3d_native_hardware_gamma(last);
#if D3D_VERSION == 8
            CALL(GetGammaRamp,&back);
#else
            CALL(GetGammaRamp,0,&back);
#endif
            printf("GAMMA before=%u after=%u last_match=%d get_match=%d\n",before,after,!memcmp(last,&ramp,sizeof(last)),!memcmp(&back,&ramp,sizeof(back)));
            if(d3d_native_color_bits()==32) {
                assert(after>before && !memcmp(last,&ramp,sizeof(last)) && !memcmp(&back,&ramp,sizeof(back)));
                printf("PASS D3D%d full-screen gamma in hardware: ramp loads=%u\n",D3D_VERSION,after);
            } else {
                assert(after==before);
                printf("PASS D3D%d full-screen gamma refused at 16 bpp (CLUT bypassed)\n",D3D_VERSION);
            }
        }
#endif
        d3d_scene_cost();
    }
    if(limited_texenv()) {
        CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_MODULATE));
        CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_MODULATE));
        CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE));
        CHECK(CALL(SetRenderState,STATE(ALPHABLENDENABLE),FALSE));
        CHECK(CALL(SetRenderState,STATE(ALPHATESTENABLE),FALSE)); /* fx-gtatexenv: frame 8 */
    }
#if D3D_VERSION == 7
    if(d3d_windowed) {
        /* Lease loss does not apply to a window; every frame was a Blt to it. */
        CHECK(CALL(SetTexture,0,NULL));CHECK(CALL(SetTexture,1,NULL));
        /* fx-d3dsav round 4: releasing the device unbinds the window target,
         * its last frame read into system memory (the drawable is no longer
         * its storage); an unbound target is not read. */
        if(window_bound) d3d_native_rt_switch(1);
        IDirect3DDevice7_Release(device);
        if(window_bound) d3d_native_rt_switch(0);
        /* An ordinary offscreen surface again: DirectDraw's upstream route
         * still presents it (glFlush of the window's front plane). */
        unsigned presented=d3d_native_presents();
        d3d_native_window_blt(2);
        CHECK(IDirectDrawSurface7_Blt(primary,&client,target,NULL,DDBLT_WAIT,NULL));
        d3d_native_window_blt(0);
        assert(d3d_native_presents()>presented);
        unsigned long long hardware=0,upstream=0,upstream_bytes=0;
        d3d_native_window_routes(&hardware,&upstream,&upstream_bytes);
        const char *records=d3d_native_diag_records();
        printf("D3D7 windowed routes: hardware_presents=%llu upstream_blts=%llu upstream_readback_bytes=%llu records=%s\n",
            hardware,upstream,upstream_bytes,records);
        if(window_bound) assert(hardware && upstream==1 && strstr(records,"load wineddraw.dll direct3d:window-present;"));
        else assert(!hardware && upstream>1 && !strstr(records,"direct3d:window-present;"));
        IDirectDrawSurface7_Release(rtt);IDirectDrawSurface7_Release(texture);
        IDirectDrawSurface7_Release(depth);IDirectDrawSurface7_Release(target);IDirectDrawSurface7_Release(primary);
        if(window_bound) { retarget7(dd,d3d,1);CHECK(IDirectDraw7_RestoreDisplayMode(dd)); } /* fx-d3dsav round 11 */
        IDirect3D7_Release(d3d);IDirectDraw7_Release(dd);
        if(window_bound) printf("PASS Wine 9 D3D7 windowed render target bound to the window drawable's back buffer: "
            "%llu Blts presented by its GPU swap without readback, render-target switches and release keep it\n",hardware);
        else printf("PASS Wine 9 D3D7 windowed render target without a window present: upstream Blt route, "
            "%llu Blts, readback bytes=%llu\n",upstream,upstream_bytes);
        return;
    }
    unsigned before_loss=d3d_native_presents();
    d3d_native_lease(0);d3d_native_focus(0);
    assert(IDirectDraw7_TestCooperativeLevel(dd)==DDERR_NOEXCLUSIVEMODE);
    assert(IDirectDrawSurface7_IsLost(primary)==DDERR_SURFACELOST);
    assert(flip_scoped(primary,NULL,DDFLIP_WAIT)==DDERR_SURFACELOST);
    assert(d3d_native_presents()==before_loss);
    d3d_native_lease(1);d3d_native_focus(1);
    CHECK(IDirectDraw7_TestCooperativeLevel(dd));
    assert(IDirectDrawSurface7_IsLost(primary)==DDERR_SURFACELOST);
    CHECK(IDirectDrawSurface7_Restore(primary));CHECK(IDirectDrawSurface7_Restore(depth));
    CHECK(IDirectDrawSurface7_IsLost(primary));CHECK(IDirectDrawSurface7_IsLost(target));
    CHECK(IDirectDrawSurface7_Lock(texture,NULL,&lock,DDLOCK_READONLY|DDLOCK_WAIT,NULL));check_texture(lock.lpSurface,lock_pitch(&lock));
    CHECK(IDirectDrawSurface7_Unlock(texture,NULL));
    CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    CHECK(CALL(BeginScene));
    CHECK(CALL(DrawPrimitive,D3DPT_TRIANGLESTRIP,vertex_format(),(void *)vertices(),4,0));
    CHECK(CALL(EndScene));d3d_scene_cost();d3d_native_check_draw(!(flip_count&1));
    if(d3d_readback)application_readback(target);
    if(!d3d_draw_only) {
        unsigned before=d3d_native_selected_presents();
        CHECK(flip_scoped(primary,NULL,DDFLIP_WAIT));
        d3d_native_check_flip(before,!(flip_count++&1));
        assert(d3d_native_presents()>before_loss);d3d_scene_cost();
        /* Exercise the real target override and NOVSYNC route without
         * changing the rendering state or requesting any CPU readback. */
        before=d3d_native_selected_presents();
        CHECK(flip_scoped(primary,target,DDFLIP_NOVSYNC));
        d3d_native_check_flip(before,!(flip_count++&1));d3d_scene_cost();
        before=d3d_native_selected_presents();
        unsigned displayed=d3d_native_presents();
        d3d_native_fail_present(1);
        assert(flip_scoped(primary,NULL,DDFLIP_WAIT)==DDERR_SURFACELOST);
        flip_count++; /* Wine rotates resource parents before Present. */
        assert(d3d_native_selected_presents()==before && d3d_native_presents()==displayed);
        assert(IDirectDrawSurface7_IsLost(primary)==DDERR_SURFACELOST);
        d3d_native_fail_present(0);
        CHECK(IDirectDrawSurface7_Restore(primary));CHECK(IDirectDrawSurface7_Restore(depth));
        CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
        CHECK(CALL(BeginScene));
        CHECK(CALL(DrawPrimitive,D3DPT_TRIANGLESTRIP,vertex_format(),(void *)vertices(),4,0));
        CHECK(CALL(EndScene));
        d3d_scene_cost();d3d_native_check_draw(!(flip_count&1));
        CHECK(flip_scoped(primary,NULL,DDFLIP_WAIT));
        d3d_native_check_flip(before,!(flip_count++&1));d3d_scene_cost();
        puts("PASS D3D7 transport failure becomes SURFACELOST, selector consumed, Restore and Flip recover");
    }
    puts("PASS D3D7 focus/lease loss, rejected Flip, explicit Restore and managed contents");
    if(!d3d_draw_only) coop_level7(dd,device,primary,target,depth); /* fx-d3dsav round 8 */
    if(!d3d_draw_only && !d3d_native_window_rendering()) { unpark7(dd,d3d,device);device=NULL;parked_case=1; } /* round 9 */
release_d3d7:
    if(device) {
        CHECK(CALL(SetTexture,0,NULL));CHECK(CALL(SetTexture,1,NULL));
        IDirect3DDevice7_Release(device);
    }
    IDirectDrawSurface7_Release(texture);
    IDirectDrawSurface7_Release(depth);IDirectDrawSurface7_Release(target);IDirectDrawSurface7_Release(primary);
    if(parked_case) parked_2d7(dd,d3d); /* fx-d3dsav round 10 */
    if(!d3d_draw_only && !d3d_unbound_flip) retarget7(dd,d3d,0); /* fx-d3dsav round 11 */
    IDirect3D7_Release(d3d);CHECK(IDirectDraw7_RestoreDisplayMode(dd));IDirectDraw7_Release(dd);
#else
    CHECK(CALL(SetTexture,0,NULL));CHECK(CALL(SetTexture,1,NULL));
    if(d3d_windowed) {
        /* Lease loss does not apply to a window; its swaps were windowed presents. */
        DX(Texture,Release)(texture);DX(Device,Release)(device);DX(,Release)(d3d);
        printf("PASS Wine 9 D3D%d windowed swapchain through the GPU window region\n",D3D_VERSION);
#if D3D_VERSION == 9
        ex_reset9(); /* fx-d3dsav round 8 */
#endif
        return;
    }
    if(!d3d_native_window_rendering()) {
        /* fx-d3dsav round 7 (lead decision 1 on round 6): Alt+Enter style
         * Reset of the full-screen device to a window on a family without
         * windowed rendering: D3DERR_INVALIDCALL before the swapchain or a
         * window region changes, the device "not reset" as after any failed
         * Reset on Windows (Wine tests/device.c test_reset), and a full-screen
         * Reset brings it back to presenting through its lease. */
        D3DDISPLAYMODE desktop;CHECK(DX(,GetAdapterDisplayMode)(d3d,0,&desktop));
        D3DPRESENT_PARAMETERS wp=pp;wp.Windowed=TRUE;wp.BackBufferFormat=desktop.Format;
        wp.BackBufferWidth=wp.BackBufferHeight=0;
#if D3D_VERSION == 8
        wp.FullScreen_PresentationInterval=0;
#else
        wp.PresentationInterval=0;
#endif
        unsigned requests=d3d_native_window_requests(),before_reset=d3d_native_presents();
        assert(CALL(Reset,&wp)==D3DERR_INVALIDCALL);
        assert(d3d_native_window_requests()==requests);
        assert(CALL(TestCooperativeLevel)==D3DERR_DEVICENOTRESET);
        assert(CALL(Present,NULL,NULL,NULL,NULL)==D3DERR_DEVICELOST && d3d_native_presents()==before_reset);
        CHECK(CALL(Reset,&pp));CHECK(CALL(TestCooperativeLevel));
        assert(d3d_native_window_requests()==requests);
        vertex_state(device);
        CHECK(CALL(SetRenderState,STATE(LIGHTING),FALSE));CHECK(CALL(SetRenderState,STATE(CULLMODE),D3DCULL_NONE));
        CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
        CHECK(CALL(BeginScene));CHECK(CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,vertices(),vertex_stride()));CHECK(CALL(EndScene));
        CHECK(CALL(Present,NULL,NULL,NULL,NULL));assert(d3d_native_presents()>before_reset);
        d3d_scene_cost();
        printf("PASS Wine 9 D3D%d windowed Reset refused without windowed rendering: D3DERR_INVALIDCALL, no window region, not reset until a full-screen Reset, presenting again\n",D3D_VERSION);
    }
    TYPE(IDirect3DSurface) *retained;
#if D3D_VERSION == 8
    CHECK(CALL(CreateRenderTarget,32,32,pp.BackBufferFormat,D3DMULTISAMPLE_NONE,FALSE,&retained));
#else
    CHECK(CALL(CreateRenderTarget,32,32,pp.BackBufferFormat,D3DMULTISAMPLE_NONE,0,FALSE,&retained,NULL));
#endif
#if D3D_VERSION == 8
    assert(CALL(Reset,&pp)==(HRESULT)0x88760868);
#else
    assert(CALL(Reset,&pp)==(HRESULT)0x8876086c);
#endif
    DX(Surface,Release)(retained);
    d3d_native_lease(0);
    unsigned before_loss=d3d_native_presents();
    assert(CALL(Present,NULL,NULL,NULL,NULL)==(HRESULT)0x88760868);
    assert(d3d_native_presents()==before_loss);
    assert(CALL(TestCooperativeLevel)==(HRESULT)0x88760869);
    d3d_native_lease(1);
    CHECK(CALL(Reset,&pp));
    CHECK(CALL(TestCooperativeLevel));
    CHECK(DX(Texture,LockRect)(texture,0,&lock,NULL,D3DLOCK_READONLY));check_texture(lock.pBits,lock.Pitch);
    CHECK(DX(Texture,UnlockRect)(texture,0));
    /* Reset destroys device state: sample the retained data after restoring
     * the actual API state, and require a new hardware presentation. */
    vertex_state(device);
    CHECK(CALL(SetRenderState,STATE(LIGHTING),FALSE));CHECK(CALL(SetRenderState,STATE(CULLMODE),D3DCULL_NONE));
    CHECK(CALL(SetTexture,0,(void *)texture));
    CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    CHECK(CALL(BeginScene));CHECK(CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,vertices(),vertex_stride()));CHECK(CALL(EndScene));
    CHECK(CALL(Present,NULL,NULL,NULL,NULL));assert(d3d_native_presents()>before_loss);
    d3d_scene_cost();CHECK(CALL(SetTexture,0,NULL));
    alt_tab89(device,&pp,texture,0,0); /* fx-d3dbeta */
    vshader89(device,caps.VertexShaderVersion,texture); /* fx-d3dbeta */
    pshader89(device,caps.PixelShaderVersion,texture); /* fx-d3dbeta round 2 */
    blend_sweep89(device,caps.SrcBlendCaps,caps.DestBlendCaps,texture); /* fx-d3d89 */
    mode_reset89(d3d,device,pp,texture); /* fx-d3d89 */
    DX(Texture,Release)(texture);DX(Device,Release)(device);DX(,Release)(d3d);
#if D3D_VERSION == 9
    ex_reset9(); /* fx-d3dsav round 8 */
#endif
#endif
    printf("PASS Wine 9 D3D%d packet scene and resource teardown\n",D3D_VERSION);
}
