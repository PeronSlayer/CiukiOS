/* fx-d3dsav round 14: focused regressions for the Wine upstream fixes
 * backported to the Wine 9.0 graphics lane (third_party/wine9-d3d/README.md,
 * "fx-d3dsav round 14"), where the upstream commit carries no conformance
 * test of its own or the test needs a fault the conformance suite cannot
 * make. Complete upstream COM -> WineD3D -> production WGL/Mesa family, the
 * fixture's DRM verifier; packets and counters, not rasterized pixels.
 * Run: d3d_mesa_<family> <7|8|9> --backport. SPDX-License-Identifier: MIT */
#define COBJMACROS
#include <windows.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if D3D_VERSION == 7
#include <ddraw.h>
#include <d3d.h>
extern HRESULT WINAPI ddraw_native_DirectDrawCreateEx(GUID *,void **,REFIID,IUnknown *);
extern HRESULT WINAPI ddraw_native_DirectDrawCreate(GUID *,IDirectDraw **,IUnknown *);
#elif D3D_VERSION == 8
#include <d3d8.h>
extern IDirect3D8 *WINAPI d3d8_native_Direct3DCreate8(UINT);
#else
#include <d3d9.h>
extern IDirect3D9 *WINAPI d3d9_native_Direct3DCreate9(UINT);
#endif
#define CHECK(x) do { HRESULT result=(x); if(FAILED(result)) { fprintf(stderr,"D3D%d %s failed: %08x at %d\n",D3D_VERSION,#x,(unsigned)result,__LINE__); assert(SUCCEEDED(result)); } } while(0)
extern unsigned d3d_native_color_bits(void),d3d_native_gl_errors(void);
extern void d3d_native_lease(int),d3d_native_caps_only(void),d3d_native_start_scene(void);
/* platform.c: one calloc of SIZE fails (link --wrap=calloc); DC accounting per window. */
extern size_t d3d_calloc_fail_size;
extern unsigned d3d_calloc_failures;
extern unsigned d3d_dc_gets[24],d3d_dc_releases[24];
/* mesa_common.inc: the next wglMakeCurrent on window W's DC fails once. */
extern void d3d_native_fail_make_current(unsigned window);
extern unsigned d3d_native_make_current_failures(void);
extern void d3d_backport_color_key(void); /* backport_wined3d.c */
/* mesa_common.inc: no hardware work inside a quiet bracket (round 10); attachment
 * bytes so far; GPU submissions, hardware draws and GL matrices of the current
 * context (round 14). backport_wined3d.c: bytes uploaded to WineD3D's streaming buffers. */
extern void d3d_native_quiet(int begin);
extern unsigned long long d3d_native_attachment_total(void);
extern unsigned long long d3d_native_submissions(void),d3d_native_draws(void),d3d_native_streaming_bytes(void);
extern unsigned long long d3d_native_command_bytes(void);
extern void d3d_native_gl_matrices(float *projection,float *modelview);
extern void d3d_native_focus(int);

#if D3D_VERSION == 7
/* B1, Wine commit 1600f2e6 (ddraw_texture_init failure cleanup): a video
 * memory surface without a separate draw texture whose 16-bit-mode memory
 * reservation fails (ddraw_surface_reserve_memory's calloc) reached the fail
 * label with draw_texture NULL and dereferenced it. Upstream returns the
 * error; the root surface stays referenced there (unchanged in Wine 11.0). */
static void b1_failed_reservation(void) {
    if(d3d_native_color_bits()!=16) { puts("SKIP B1 1600f2e6: the reservation exists in 16-bit modes only");return; }
    IDirectDraw7 *dd;CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd,&IID_IDirectDraw7,NULL));
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw7_SetDisplayMode(dd,320,240,16,0,0));
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT,.dwWidth=64,.dwHeight=64,
        .ddsCaps={.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_VIDEOMEMORY}};
    IDirectDrawSurface7 *surface=(IDirectDrawSurface7 *)1;
    d3d_calloc_fail_size=64*64*2+0x10000; /* the resource plus the reservation's extra 64 KiB */
    HRESULT hr=IDirectDraw7_CreateSurface(dd,&desc,&surface,NULL);
    printf("B1 1600f2e6 failed reservation CreateSurface=%08x failures=%u\n",(unsigned)hr,d3d_calloc_failures);
    assert(d3d_calloc_failures==1 && !d3d_calloc_fail_size && FAILED(hr));
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&surface,NULL)); /* the next one succeeds */
    IDirectDrawSurface7_Release(surface);
    CHECK(IDirectDraw7_RestoreDisplayMode(dd));IDirectDraw7_Release(dd);
    puts("PASS B1 1600f2e6: a failed reservation without a draw texture returns its error");
}
/* B1, Wine commit 2c8d4f5a: Tomb Raider 3 writes its own text into the
 * description buffer IDirect3D3::EnumDevices passed for the RGB device
 * (Wine-Bug 56367); the buffer now has room for 63 characters. ASan
 * reports the overrun of the former 23-byte array. */
static unsigned rgb_seen;
static HRESULT CALLBACK tomb_raider_enum(GUID *guid,char *description,char *name,D3DDEVICEDESC *hal,
                                          D3DDEVICEDESC *hel,void *context) {
    (void)name;(void)hal;(void)hel;(void)context;
    if(IsEqualGUID(guid,&IID_IDirect3DRGBDevice)) {
        rgb_seen++;
        if(rgb_seen==2) assert(strlen(description)==63 && description[62]=='3');
        memset(description,'3',63);description[63]=0;
    }
    return D3DENUMRET_OK;
}
static void b1_reference_description(void) {
    IDirectDraw *dd;IDirect3D3 *d3d;
    CHECK(ddraw_native_DirectDrawCreate(NULL,&dd,NULL));
    CHECK(IDirectDraw_QueryInterface(dd,&IID_IDirect3D3,(void **)&d3d));
    CHECK(IDirect3D3_EnumDevices(d3d,tomb_raider_enum,NULL));
    CHECK(IDirect3D3_EnumDevices(d3d,tomb_raider_enum,NULL));
    assert(rgb_seen==2);
    IDirect3D3_Release(d3d);IDirectDraw_Release(dd);
    puts("PASS B1 2c8d4f5a: a 63-character RGB device description fits the enumeration buffer");
}
#endif

#if D3D_VERSION == 9
static IDirect3DDevice9 *device9(IDirect3D9 *d3d,D3DPRESENT_PARAMETERS *pp) {
    IDirect3DDevice9 *device;
    *pp=(D3DPRESENT_PARAMETERS){.BackBufferWidth=320,.BackBufferHeight=240,
        .BackBufferFormat=d3d_native_color_bits()==16?D3DFMT_R5G6B5:D3DFMT_X8R8G8B8,.BackBufferCount=1,
        .SwapEffect=D3DSWAPEFFECT_DISCARD,.hDeviceWindow=(HWND)7,.EnableAutoDepthStencil=TRUE,
        .AutoDepthStencilFormat=D3DFMT_D16};
    CHECK(IDirect3D9_CreateDevice(d3d,0,D3DDEVTYPE_HAL,(HWND)7,D3DCREATE_SOFTWARE_VERTEXPROCESSING,pp,&device));
    return device;
}
struct quad { float x,y,z,rhw; DWORD color; float u,v; };
static void draw9(IDirect3DDevice9 *device,IDirect3DTexture9 *texture) {
    static const struct quad quad[]={{0,0,0.5f,1,0xffffffff,0,0},{320,0,0.5f,1,0xffffffff,1,0},
                                     {0,240,0.5f,1,0xffffffff,0,1},{320,240,0.5f,1,0xffffffff,1,1}};
    CHECK(IDirect3DDevice9_SetFVF(device,D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1));
    CHECK(IDirect3DDevice9_SetTexture(device,0,(IDirect3DBaseTexture9 *)texture));
    CHECK(IDirect3DDevice9_BeginScene(device));
    CHECK(IDirect3DDevice9_DrawPrimitiveUP(device,D3DPT_TRIANGLESTRIP,2,quad,sizeof(*quad)));
    CHECK(IDirect3DDevice9_EndScene(device));
    CHECK(IDirect3DDevice9_SetTexture(device,0,NULL));
}
static IDirect3DTexture9 *texture9(IDirect3DDevice9 *device) {
    IDirect3DTexture9 *texture;D3DLOCKED_RECT lock;
    CHECK(IDirect3DDevice9_CreateTexture(device,8,8,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&texture,NULL));
    CHECK(IDirect3DTexture9_LockRect(texture,0,&lock,NULL,0));
    for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++)((DWORD *)((BYTE *)lock.pBits+y*lock.Pitch))[x]=0xff000000u|(x*32<<16)|(y*32);
    CHECK(IDirect3DTexture9_UnlockRect(texture,0));
    return texture;
}
/* B1, Wine commit 83efb10b: D3DSAMP_MAXANISOTROPY 0 with anisotropic
 * filters selects no anisotropy (the sampler's GL maximum would be 0, below
 * GL's minimum of 1). None of the six families exposes
 * EXT_texture_filter_anisotropic, so the draw must simply stay error-free. */
static void b1_zero_anisotropy(IDirect3DDevice9 *device,IDirect3DTexture9 *texture) {
    CHECK(IDirect3DDevice9_SetSamplerState(device,0,D3DSAMP_MAGFILTER,D3DTEXF_ANISOTROPIC));
    CHECK(IDirect3DDevice9_SetSamplerState(device,0,D3DSAMP_MINFILTER,D3DTEXF_ANISOTROPIC));
    CHECK(IDirect3DDevice9_SetSamplerState(device,0,D3DSAMP_MAXANISOTROPY,0));
    d3d_native_start_scene();
    draw9(device,texture);
    printf("B1 83efb10b zero anisotropy GL_errors=%u\n",d3d_native_gl_errors());
    assert(!d3d_native_gl_errors());
    CHECK(IDirect3DDevice9_SetSamplerState(device,0,D3DSAMP_MAXANISOTROPY,1));
    CHECK(IDirect3DDevice9_SetSamplerState(device,0,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR));
    CHECK(IDirect3DDevice9_SetSamplerState(device,0,D3DSAMP_MINFILTER,D3DTEXF_LINEAR));
    puts("PASS B1 83efb10b: zero MAXANISOTROPY with anisotropic filters draws without GL errors");
}
/* B1, Wine commit 5b4237d2: a context whose window DC cannot be made current
 * falls back to the device's backup window and must release the window DC it
 * held (wined3d_context_gl_set_gl_context). The device's first context fails
 * its first wglMakeCurrent on window 7's DC; every DC of window 7 is
 * released by the end. */
static void b1_backup_dc(IDirect3D9 *d3d) {
    D3DPRESENT_PARAMETERS pp;
    unsigned gets=d3d_dc_gets[7],releases=d3d_dc_releases[7];
    d3d_native_fail_make_current(7);
    IDirect3DDevice9 *device=device9(d3d,&pp);
    printf("B1 5b4237d2 backup DC make_current_failures=%u window7 gets=%u releases=%u\n",
        d3d_native_make_current_failures(),d3d_dc_gets[7]-gets,d3d_dc_releases[7]-releases);
    assert(d3d_native_make_current_failures()==1);
    assert(!IDirect3DDevice9_Release(device));
    printf("B1 5b4237d2 after release window7 gets=%u releases=%u\n",d3d_dc_gets[7]-gets,d3d_dc_releases[7]-releases);
    assert(d3d_dc_gets[7]-gets==d3d_dc_releases[7]-releases);
    puts("PASS B1 5b4237d2: the window DC is released when the context falls back to the backup DC");
}
#endif

/* ---- B2 ---- */
#if D3D_VERSION == 7
static IDirectDrawSurface7 *depth7(IDirectDraw7 *dd,unsigned w,unsigned h) {
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,.dwWidth=w,.dwHeight=h,
        .ddsCaps={.dwCaps=DDSCAPS_ZBUFFER},
        .ddpfPixelFormat={.dwSize=sizeof(DDPIXELFORMAT),.dwFlags=DDPF_ZBUFFER,.dwZBufferBitDepth=16,.dwZBitMask=0xffff}};
    IDirectDrawSurface7 *depth;CHECK(IDirectDraw7_CreateSurface(dd,&desc,&depth,NULL));
    return depth;
}
/* B2, Wine commit c9a49ed5 ("Clear scene state on device state reset"): the
 * scene is ended only by a reset that resets the state. A Direct3D 7 primary
 * created at the exclusive level with a live device resizes the swapchain
 * without a state reset (Wine 9.12 commit 69138c85, round 12), so a scene the
 * program began before it stays open: EndScene succeeds. */
static void b2_scene_across_primary(void) {
    IDirectDraw7 *dd;IDirect3D7 *d3d;IDirect3DDevice7 *device;IDirectDrawSurface7 *target,*depth,*primary;
    d3d_native_lease(1);
    CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd,&IID_IDirectDraw7,NULL));
    CHECK(IDirectDraw7_QueryInterface(dd,&IID_IDirect3D7,(void **)&d3d));
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw7_SetDisplayMode(dd,320,240,d3d_native_color_bits(),0,0));
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT,.dwWidth=320,.dwHeight=240,
        .ddsCaps={.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_3DDEVICE|DDSCAPS_VIDEOMEMORY}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&target,NULL));
    depth=depth7(dd,320,240);CHECK(IDirectDrawSurface7_AddAttachedSurface(target,depth));
    CHECK(IDirect3D7_CreateDevice(d3d,&IID_IDirect3DHALDevice,target,&device));
    CHECK(IDirect3DDevice7_BeginScene(device));
    desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_BACKBUFFERCOUNT,.dwBackBufferCount=1,
        .ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE|DDSCAPS_FLIP|DDSCAPS_COMPLEX|DDSCAPS_3DDEVICE}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&primary,NULL));
    HRESULT hr=IDirect3DDevice7_EndScene(device);
    printf("B2 c9a49ed5 D3D7 scene across the primary's creation EndScene=%08x\n",(unsigned)hr);
    assert(hr==D3D_OK);
    assert(IDirect3DDevice7_EndScene(device)==D3DERR_SCENE_NOT_IN_SCENE);
    IDirect3DDevice7_Release(device);IDirectDrawSurface7_Release(primary);
    IDirectDrawSurface7_Release(depth);IDirectDrawSurface7_Release(target);
    CHECK(IDirectDraw7_RestoreDisplayMode(dd));IDirect3D7_Release(d3d);IDirectDraw7_Release(dd);
    puts("PASS B2 c9a49ed5: a D3D7 scene stays open across a primary created without a state reset");
}
#else
#define SUFFIX D3D_VERSION
#define JOIN_(a,b) a##b
#define JOIN(a,b) JOIN_(a,b)
#define TYPE(a) JOIN(a,SUFFIX)
#define DX_(a,b,c) IDirect3D##a##b##_##c
#define DX_I(a,b,c) DX_(a,b,c)
#define DX(a,c) DX_I(a,SUFFIX,c)
typedef TYPE(IDirect3DDevice) Device;
typedef TYPE(IDirect3DTexture) Texture;
extern unsigned d3d_native_unit0_texture(unsigned char *,unsigned,unsigned *,unsigned *);
static Device *device_n(TYPE(IDirect3D) *d3d,D3DPRESENT_PARAMETERS *pp) {
    Device *device;
    *pp=(D3DPRESENT_PARAMETERS){.BackBufferWidth=320,.BackBufferHeight=240,
        .BackBufferFormat=d3d_native_color_bits()==16?D3DFMT_R5G6B5:D3DFMT_X8R8G8B8,.BackBufferCount=1,
        .SwapEffect=D3DSWAPEFFECT_DISCARD,.hDeviceWindow=(HWND)7,.EnableAutoDepthStencil=TRUE,
        .AutoDepthStencilFormat=D3DFMT_D16};
    CHECK(DX(,CreateDevice)(d3d,0,D3DDEVTYPE_HAL,(HWND)7,D3DCREATE_SOFTWARE_VERTEXPROCESSING,pp,&device));
    return device;
}
static HRESULT create_texture_n(Device *device,unsigned w,unsigned h,Texture **texture) {
#if D3D_VERSION == 8
    return IDirect3DDevice8_CreateTexture(device,w,h,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,texture);
#else
    return IDirect3DDevice9_CreateTexture(device,w,h,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,texture,NULL);
#endif
}
/* fx-gtamenu2. Exhaust the actual budget with a default VB. Another
 * default resource still fails, but managed resources must survive both
 * creation and release with zero space left. */
static void managed_budget(TYPE(IDirect3D) *d3d) {
    D3DPRESENT_PARAMETERS pp;
    Device *device=device_n(d3d,&pp);
    TYPE(IDirect3DVertexBuffer) *reserve,*vb;
    TYPE(IDirect3DIndexBuffer) *ib;
    TYPE(IDirect3DCubeTexture) *cube;
    TYPE(IDirect3DVolumeTexture) *volume;
    Texture *texture=NULL;
    TYPE(D3DCAPS) caps;
    CHECK(DX(Device,GetDeviceCaps)(device,&caps));
    UINT available=DX(Device,GetAvailableTextureMem)(device);
    assert(available);
#if D3D_VERSION == 8
#define CREATE(method,...) DX(Device,method)(device,__VA_ARGS__)
#else
#define CREATE(method,...) DX(Device,method)(device,__VA_ARGS__,NULL)
#endif
    CHECK(CREATE(CreateVertexBuffer,available,0,0,D3DPOOL_DEFAULT,&reserve));
    assert(!DX(Device,GetAvailableTextureMem)(device));
    HRESULT hr=CREATE(CreateTexture,8,8,1,0,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&texture);
    assert(hr==D3DERR_OUTOFVIDEOMEMORY && !texture);
    CHECK(create_texture_n(device,128,128,&texture));
    CHECK(CREATE(CreateVertexBuffer,4096,0,0,D3DPOOL_MANAGED,&vb));
    CHECK(CREATE(CreateIndexBuffer,4096,0,D3DFMT_INDEX16,D3DPOOL_MANAGED,&ib));
    if(caps.TextureCaps&D3DPTEXTURECAPS_CUBEMAP) {
        CHECK(CREATE(CreateCubeTexture,16,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&cube));
        assert(!DX(CubeTexture,Release)(cube));
    }
    if(caps.TextureCaps&D3DPTEXTURECAPS_VOLUMEMAP) {
        CHECK(CREATE(CreateVolumeTexture,16,16,4,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&volume));
        assert(!DX(VolumeTexture,Release)(volume));
    }
#undef CREATE
    assert(!DX(VertexBuffer,Release)(vb));
    assert(!DX(IndexBuffer,Release)(ib));
    assert(!DX(Texture,Release)(texture));
    assert(!DX(Device,GetAvailableTextureMem)(device));
    assert(!DX(VertexBuffer,Release)(reserve));
    assert(DX(Device,GetAvailableTextureMem)(device)==available);
    assert(!DX(Device,Release)(device));
    printf("PASS fx-gtamenu2 D3D%d managed at zero budget cube=%u volume=%u default=%08x restored=%u\n",
           D3D_VERSION,!!(caps.TextureCaps&D3DPTEXTURECAPS_CUBEMAP),
           !!(caps.TextureCaps&D3DPTEXTURECAPS_VOLUMEMAP),(unsigned)hr,available);
}
static void fill_n(Texture *texture,DWORD colour,DWORD flags) {
    D3DLOCKED_RECT lock;CHECK(DX(Texture,LockRect)(texture,0,&lock,NULL,flags));
    for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++)((DWORD *)((BYTE *)lock.pBits+y*lock.Pitch))[x]=colour;
    CHECK(DX(Texture,UnlockRect)(texture,0));
}
struct quad_n { float x,y,z,rhw; DWORD color; float u,v; };
/* Draws TEXTURE and reads back what WineD3D uploaded to GL texture unit 0. */
static DWORD drawn_n(Device *device,Texture *texture) {
    static const struct quad_n quad[]={{0,0,0.5f,1,0xffffffff,0,0},{320,0,0.5f,1,0xffffffff,1,0},
                                       {0,240,0.5f,1,0xffffffff,0,1},{320,240,0.5f,1,0xffffffff,1,1}};
#if D3D_VERSION == 8
    CHECK(IDirect3DDevice8_SetVertexShader(device,D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1));
    CHECK(IDirect3DDevice8_SetTexture(device,0,(IDirect3DBaseTexture8 *)texture));
#else
    CHECK(IDirect3DDevice9_SetFVF(device,D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1));
    CHECK(IDirect3DDevice9_SetTexture(device,0,(IDirect3DBaseTexture9 *)texture));
#endif
    CHECK(DX(Device,SetRenderState)(device,D3DRS_LIGHTING,FALSE));
    CHECK(DX(Device,BeginScene)(device));
    CHECK(DX(Device,DrawPrimitiveUP)(device,D3DPT_TRIANGLESTRIP,2,quad,sizeof(*quad)));
    CHECK(DX(Device,EndScene)(device));
    static unsigned char rgba[256*4];unsigned w=0,h=0;
    d3d_native_unit0_texture(rgba,256,&w,&h);
    /* Every pixel the same colour; RGBA bytes back to ARGB (channels are 0 or 255). */
    DWORD first=0;
    for(unsigned i=0;i<w*h;i++) {
        DWORD c=(rgba[i*4+3]>=0x80?0xff000000u:0)|(rgba[i*4]>=0x80?0xff0000u:0)|(rgba[i*4+1]>=0x80?0xff00u:0)|(rgba[i*4+2]>=0x80?0xffu:0);
        if(!i)first=c;else assert(c==first);
    }
#if D3D_VERSION == 8
    CHECK(IDirect3DDevice8_SetTexture(device,0,NULL));
#else
    CHECK(IDirect3DDevice9_SetTexture(device,0,NULL));
#endif
    return first;
}
/* B2 (769e0e2f, add_dirty_rect_test's managed part): a two-level managed
 * texture (16x16, 8x8) whose levels the program writes through
 * D3DLOCK_READONLY locks only; the base level selected with MAXMIPLEVEL
 * samples each level as written. Reads level LEVEL of the texture on unit 0
 * after a draw. (Unichrome's GL readback of a 4x4 level returns two of its
 * four rows, with and without the backport; 8x8 is the smallest level read.) */
extern unsigned d3d_native_unit0_level(unsigned,unsigned char *,unsigned,unsigned *,unsigned *);
static DWORD level_colour_n(unsigned level) {
    static unsigned char rgba[256*4];unsigned w=0,h=0;
    d3d_native_unit0_level(level,rgba,256,&w,&h);assert(w==16u>>level && h==16u>>level);
    DWORD first=0;
    for(unsigned i=0;i<w*h;i++) {
        DWORD c=(rgba[i*4+3]>=0x80?0xff000000u:0)|(rgba[i*4]>=0x80?0xff0000u:0)|(rgba[i*4+1]>=0x80?0xff00u:0)|(rgba[i*4+2]>=0x80?0xffu:0);
        if(!i)first=c;
        else if(c!=first) { printf("B2 level %u texel %u: %02x%02x%02x%02x after %08x\n",level,i,rgba[i*4+3],rgba[i*4],
                                   rgba[i*4+1],rgba[i*4+2],(unsigned)first);assert(c==first); }
    }
    return first;
}
static void fill_level_n(Texture *texture,unsigned level,DWORD colour,DWORD flags) {
    D3DLOCKED_RECT lock;CHECK(DX(Texture,LockRect)(texture,level,&lock,NULL,flags));
    for(unsigned y=0;y<(16u>>level);y++)for(unsigned x=0;x<(16u>>level);x++)((DWORD *)((BYTE *)lock.pBits+y*lock.Pitch))[x]=colour;
    CHECK(DX(Texture,UnlockRect)(texture,level));
}
static void b2_managed_levels(TYPE(IDirect3D) *d3d) {
    D3DPRESENT_PARAMETERS pp;Device *device=device_n(d3d,&pp);Texture *texture;
#if D3D_VERSION == 8
    CHECK(IDirect3DDevice8_CreateTexture(device,16,16,2,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&texture));
    CHECK(IDirect3DDevice8_SetTextureStageState(device,0,D3DTSS_MIPFILTER,D3DTEXF_POINT));
#else
    CHECK(IDirect3DDevice9_CreateTexture(device,16,16,2,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&texture,NULL));
    CHECK(IDirect3DDevice9_SetSamplerState(device,0,D3DSAMP_MIPFILTER,D3DTEXF_POINT));
#endif
    fill_level_n(texture,0,0xffffff00,D3DLOCK_READONLY);
    fill_level_n(texture,1,0xffff00ff,D3DLOCK_READONLY);
    DWORD colour[2];
    for(unsigned level=0;level<2;level++) {
#if D3D_VERSION == 8
        CHECK(IDirect3DDevice8_SetTextureStageState(device,0,D3DTSS_MAXMIPLEVEL,level));
#else
        CHECK(IDirect3DDevice9_SetSamplerState(device,0,D3DSAMP_MAXMIPLEVEL,level));
#endif
        drawn_n(device,texture);
        colour[level]=level_colour_n(level);
    }
    printf("B2 769e0e2f D3D%d two-level managed texture written read-only: level0=%08x level1=%08x\n",
        D3D_VERSION,(unsigned)colour[0],(unsigned)colour[1]);
    assert(colour[0]==0xffffff00 && colour[1]==0xffff00ff);
    DX(Texture,Release)(texture);
    assert(!DX(Device,Release)(device));
    printf("PASS B2 769e0e2f: D3D%d both levels of an initially dirty managed texture are uploaded\n",D3D_VERSION);
}
/* B2, Wine commits c9a49ed5 + 10bd0238/f3c28065 (test_scene): Reset clears
 * the scene state: EndScene after a Reset that came inside a scene fails with
 * D3DERR_INVALIDCALL, and a new scene works. Also when the device was lost
 * (focus and lease lost) inside the scene and reset after recovery. */
static void b2_reset_in_scene(TYPE(IDirect3D) *d3d) {
    D3DPRESENT_PARAMETERS pp;Device *device=device_n(d3d,&pp);
    CHECK(DX(Device,BeginScene)(device));
    CHECK(DX(Device,Reset)(device,&pp));
    HRESULT hr=DX(Device,EndScene)(device);
    printf("B2 c9a49ed5 D3D%d EndScene after Reset in a scene=%08x\n",D3D_VERSION,(unsigned)hr);
    assert(hr==D3DERR_INVALIDCALL);
    CHECK(DX(Device,BeginScene)(device));CHECK(DX(Device,EndScene)(device));
    /* Lost inside a scene (Alt+Tab), back, Reset. */
    CHECK(DX(Device,BeginScene)(device));
    d3d_native_lease(0);d3d_native_focus(0);
    assert(DX(Device,TestCooperativeLevel)(device)==D3DERR_DEVICELOST);
    d3d_native_lease(1);d3d_native_focus(1);
    assert(DX(Device,TestCooperativeLevel)(device)==D3DERR_DEVICENOTRESET);
    CHECK(DX(Device,Reset)(device,&pp));
    CHECK(DX(Device,TestCooperativeLevel)(device));
    hr=DX(Device,EndScene)(device);
    printf("B2 c9a49ed5 D3D%d EndScene after a lost device's Reset=%08x\n",D3D_VERSION,(unsigned)hr);
    assert(hr==D3DERR_INVALIDCALL);
    CHECK(DX(Device,BeginScene)(device));CHECK(DX(Device,EndScene)(device));
    assert(!DX(Device,Release)(device));
    printf("PASS B2 c9a49ed5: D3D%d Reset ends the scene, also after a device loss\n",D3D_VERSION);
}
/* B2, Wine commit 769e0e2f + 4ed71ed6/dba168f0 (add_dirty_rect_test): a
 * managed texture starts in system memory and dirty (Wine-Bug 58483), so
 * what a program writes through its first D3DLOCK_READONLY lock is uploaded
 * at first use; after that a read-only lock uploads nothing. Contents
 * survive a Reset (reloaded from that system memory). The system memory is
 * allocated at creation: its failure fails CreateTexture. */
static void b2_managed_initial(TYPE(IDirect3D) *d3d) {
    D3DPRESENT_PARAMETERS pp;Device *device=device_n(d3d,&pp);Texture *texture=(Texture *)1;
    CHECK(create_texture_n(device,8,8,&texture));
    fill_n(texture,0xffffff00,D3DLOCK_READONLY); /* initially dirty: uploaded */
    DWORD first=drawn_n(device,texture);
    fill_n(texture,0xffff00ff,0);                 /* read-write: uploaded */
    DWORD second=drawn_n(device,texture);
    fill_n(texture,0xff00ffff,D3DLOCK_READONLY); /* read-only: not uploaded */
    DWORD third=drawn_n(device,texture);
    CHECK(DX(Device,Reset)(device,&pp));
    DWORD reset=drawn_n(device,texture);
    printf("B2 769e0e2f D3D%d managed uploads first=%08x read_write=%08x read_only=%08x after_reset=%08x\n",
        D3D_VERSION,(unsigned)first,(unsigned)second,(unsigned)third,(unsigned)reset);
    assert(first==0xffffff00 && second==0xffff00ff && third==0xffff00ff);
    assert(reset==0xff00ffff); /* reloaded from the system memory copy the read-only lock wrote */
    DX(Texture,Release)(texture);
    /* 16x8 A8R8G8B8: 512 bytes plus WineD3D's 16-byte alignment pad. */
    texture=(Texture *)1;
    d3d_calloc_fail_size=16*8*4+16;unsigned failures=d3d_calloc_failures;
    HRESULT hr=create_texture_n(device,16,8,&texture);
    d3d_calloc_fail_size=0;
    printf("B2 769e0e2f D3D%d managed texture without system memory CreateTexture=%08x failures=%u\n",
        D3D_VERSION,(unsigned)hr,d3d_calloc_failures-failures);
    assert(d3d_calloc_failures==failures+1 && FAILED(hr) && !texture);
    assert(!DX(Device,Release)(device));
    printf("PASS B2 769e0e2f: D3D%d managed textures start dirty in system memory\n",D3D_VERSION);
}
#endif

/* ---- B3 ---- */
#if D3D_VERSION == 7
static IDirectDrawSurface7 *sysmem7(IDirectDraw7 *dd,unsigned w,unsigned h,unsigned bits) {
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,.dwWidth=w,.dwHeight=h,
        .ddsCaps={.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_SYSTEMMEMORY},
        .ddpfPixelFormat={.dwSize=sizeof(DDPIXELFORMAT),.dwFlags=DDPF_RGB,.dwRGBBitCount=bits,
            .dwRBitMask=bits==16?0xf800:0xff0000,.dwGBitMask=bits==16?0x07e0:0xff00,.dwBBitMask=bits==16?0x001f:0xff}};
    IDirectDrawSurface7 *s;CHECK(IDirectDraw7_CreateSurface(dd,&desc,&s,NULL));
    return s;
}
static void fill7(IDirectDrawSurface7 *s,const RECT *r,DWORD colour) {
    DDBLTFX fx={.dwSize=sizeof(fx),.dwFillColor=colour};
    CHECK(IDirectDrawSurface7_Blt(s,(RECT *)r,NULL,NULL,DDBLT_COLORFILL|DDBLT_WAIT,&fx));
}
static DWORD pixel7(IDirectDrawSurface7 *s,unsigned x,unsigned y) {
    DDSURFACEDESC2 d={.dwSize=sizeof(d)};CHECK(IDirectDrawSurface7_Lock(s,NULL,&d,DDLOCK_READONLY|DDLOCK_WAIT,NULL));
    BYTE *row=(BYTE *)d.lpSurface+y*d.lPitch;
    DWORD v=d.ddpfPixelFormat.dwRGBBitCount==16?((WORD *)row)[x]:((DWORD *)row)[x];
    CHECK(IDirectDrawSurface7_Unlock(s,NULL));
    return v;
}
/* A full-screen Direct3D 7 device on the family (the GL context the
 * quiet/work brackets read), at the exclusive level. */
struct device7 { IDirectDraw7 *dd;IDirect3D7 *d3d;IDirect3DDevice7 *device;IDirectDrawSurface7 *primary,*back; };
static void device7_open(struct device7 *d) {
    d3d_native_lease(1);
    CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&d->dd,&IID_IDirectDraw7,NULL));
    CHECK(IDirectDraw7_QueryInterface(d->dd,&IID_IDirect3D7,(void **)&d->d3d));
    CHECK(IDirectDraw7_SetCooperativeLevel(d->dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw7_SetDisplayMode(d->dd,320,240,d3d_native_color_bits(),0,0));
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_BACKBUFFERCOUNT,.dwBackBufferCount=1,
        .ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE|DDSCAPS_FLIP|DDSCAPS_COMPLEX|DDSCAPS_3DDEVICE}};
    CHECK(IDirectDraw7_CreateSurface(d->dd,&desc,&d->primary,NULL));
    DDSCAPS2 caps={.dwCaps=DDSCAPS_BACKBUFFER};CHECK(IDirectDrawSurface7_GetAttachedSurface(d->primary,&caps,&d->back));
    CHECK(IDirect3D7_CreateDevice(d->d3d,&IID_IDirect3DHALDevice,d->back,&d->device));
    CHECK(IDirect3DDevice7_Clear(d->device,0,NULL,D3DCLEAR_TARGET,0,1,0)); /* the context is current */
}
static void device7_close(struct device7 *d) {
    IDirect3DDevice7_Release(d->device);IDirectDrawSurface7_Release(d->back);IDirectDrawSurface7_Release(d->primary);
    CHECK(IDirectDraw7_RestoreDisplayMode(d->dd));IDirect3D7_Release(d->d3d);IDirectDraw7_Release(d->dd);
}
/* B3, Wine commits d6204ccd, 469442db and 5942da6c (final; the intermediate
 * b712d6c8 is history only): a colour fill of a system-memory surface runs
 * on the CPU on the surface's own system memory (Wine-Bug 56205): its X
 * byte keeps the program's value (Wine test_sysmem_x_channel, The Egyptian
 * Prophecy), a pointer kept from an earlier Lock sees the fill and what the
 * program writes there reaches a later Blt (Wine test_pinned_sysmem,
 * Emperor: Rise of the Middle Kingdom), with no GPU work and no readback
 * (Windows 98 fills system memory with the CPU: the HEL). Video-memory
 * targets keep WineD3D's GPU clear. */
static void b3_sysmem_fill(void) {
    struct device7 d;device7_open(&d);
    IDirectDrawSurface7 *x=sysmem7(d.dd,32,32,32),*a=sysmem7(d.dd,32,32,16),*b=sysmem7(d.dd,32,32,16);
    d3d_native_quiet(1);
    fill7(x,NULL,0x0000ff00);
    DWORD xrgb=pixel7(x,0,0);
    fill7(x,&(RECT){8,8,16,16},0x00123456);
    DWORD keyed=pixel7(x,8,8),outside=pixel7(x,7,7);
    /* An X byte in the fill value is not a colour channel: WineD3D converts the
     * colour to XRGB (recorded only; Wine's tests cover X = 0). */
    fill7(x,&(RECT){20,20,24,24},0xff00ff00);
    DWORD xff=pixel7(x,20,20);
    /* The pinned pointer. */
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc)};
    CHECK(IDirectDrawSurface7_Lock(a,NULL,&desc,DDLOCK_WAIT,NULL));CHECK(IDirectDrawSurface7_Unlock(a,NULL));
    WORD *pinned=desc.lpSurface;LONG pitch=desc.lPitch;
    fill7(a,NULL,0xface);
    WORD seen=pinned[0];
    for(unsigned y=0;y<16;y++)memset((BYTE *)pinned+y*pitch,0x55,32*2);
    CHECK(IDirectDrawSurface7_BltFast(b,0,0,a,NULL,DDBLTFAST_WAIT));
    DWORD written=pixel7(b,0,0),kept=pixel7(b,0,16);
    d3d_native_quiet(0);
    printf("B3 5942da6c sysmem fill xrgb=%08x rect=%08x outside=%08x x_ff_fill=%08x pinned=%04x blt=%04x/%04x\n",
        (unsigned)xrgb,(unsigned)keyed,(unsigned)outside,(unsigned)xff,seen,(unsigned)written,(unsigned)kept);
    assert(xrgb==0x0000ff00 && keyed==0x00123456 && outside==0x0000ff00 && (xff&0xffffff)==0x00ff00);
    assert(seen==0xface && written==0x5555 && kept==0xface);
    /* A video-memory 3D target: WineD3D's GPU clear, nothing read back. */
    unsigned long long attachments=d3d_native_attachment_total();
    unsigned long long commands=d3d_native_submissions()+d3d_native_command_bytes();
    fill7(d.back,&(RECT){0,0,64,64},0); /* a partial fill: no deferred (CLEARED) full clear */
    printf("B3 5942da6c video-memory fill: GPU commands=%llu attachment bytes=%llu\n",
        d3d_native_submissions()+d3d_native_command_bytes()-commands,d3d_native_attachment_total()-attachments);
    assert(d3d_native_submissions()+d3d_native_command_bytes()>commands && d3d_native_attachment_total()==attachments);
    IDirectDrawSurface7_Release(b);IDirectDrawSurface7_Release(a);IDirectDrawSurface7_Release(x);
    device7_close(&d);
    puts("PASS B3 5942da6c: system-memory fills on the CPU (X byte kept, pinned pointer coherent), video memory on the GPU");
}
#endif

/* ---- B4 ---- */
#if D3D_VERSION == 7
/* B4, Wine commit 12444052 (Wine-Bug 57283): a stretched Blt of a
 * system-memory surface onto an overlapping part of itself reads the source
 * from a copy (Wine test_blit_to_self: XY stretch, shrink, offset copies;
 * here also Y-only and X-only stretches and a non-overlapping one). If the
 * copy cannot be allocated, upstream stretches in place (the old result). */
extern size_t d3d_malloc_fail_size;
extern unsigned d3d_malloc_failures;
static unsigned blit_to_self7(IDirectDrawSurface7 *s,const RECT *src,const RECT *dst) {
    DDSURFACEDESC2 d={.dwSize=sizeof(d)};
    CHECK(IDirectDrawSurface7_Lock(s,NULL,&d,DDLOCK_WAIT,NULL));
    for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++)((DWORD *)((BYTE *)d.lpSurface+y*d.lPitch))[x]=(y<<8)|x;
    CHECK(IDirectDrawSurface7_Unlock(s,NULL));
    CHECK(IDirectDrawSurface7_Blt(s,(RECT *)dst,s,(RECT *)src,DDBLT_WAIT,NULL));
    unsigned bad=0;
    CHECK(IDirectDrawSurface7_Lock(s,NULL,&d,DDLOCK_WAIT|DDLOCK_READONLY,NULL));
    for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++) {
        DWORD c=((DWORD *)((BYTE *)d.lpSurface+y*d.lPitch))[x],want=(y<<8)|x;
        if((LONG)x>=dst->left && (LONG)x<dst->right && (LONG)y>=dst->top && (LONG)y<dst->bottom) {
            unsigned sx=(x-dst->left)*(src->right-src->left)/(dst->right-dst->left)+src->left;
            unsigned sy=(y-dst->top)*(src->bottom-src->top)/(dst->bottom-dst->top)+src->top;
            want=(sy<<8)|sx;
        }
        bad+=c!=want;
    }
    CHECK(IDirectDrawSurface7_Unlock(s,NULL));
    return bad;
}
static void b4_blit_to_self(void) {
    IDirectDraw7 *dd;CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd,&IID_IDirectDraw7,NULL));
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_NORMAL));
    IDirectDrawSurface7 *s=sysmem7(dd,64,64,32);
    static const struct { RECT src,dst; const char *what; } cases[]={
        {{16,16,24,24},{18,18,26,26},"copy down-right"},{{16,16,24,24},{14,14,22,22},"copy up-left"},
        {{16,16,24,24},{12,12,28,28},"XY stretch"},{{16,16,24,24},{18,18,22,22},"shrink"},
        {{16,16,24,24},{16,18,24,34},"Y-only stretch"},{{16,16,24,24},{14,16,30,24},"X-only stretch"},
        {{16,16,24,24},{40,40,56,56},"no overlap"}};
    for(unsigned i=0;i<sizeof(cases)/sizeof(*cases);i++) {
        unsigned bad=blit_to_self7(s,&cases[i].src,&cases[i].dst);
        printf("B4 12444052 %s mismatches=%u\n",cases[i].what,bad);
        assert(!bad);
    }
    /* The copy's allocation fails: upstream stretches in place; recorded. */
    d3d_malloc_fail_size=8*64*4; /* the 8 source rows of a 64-pixel XRGB surface */
    unsigned failures=d3d_malloc_failures;
    unsigned bad=blit_to_self7(s,&cases[2].src,&cases[2].dst);
    printf("B4 12444052 XY stretch without the copy (allocation failed %u) mismatches=%u\n",d3d_malloc_failures-failures,bad);
    assert(d3d_malloc_failures==failures+1 && !d3d_malloc_fail_size);
    IDirectDrawSurface7_Release(s);IDirectDraw7_Release(dd);
    puts("PASS B4 12444052: overlapping stretched Blts to self read the source from a copy");
}
#endif

/* ---- B5 ---- */
#if D3D_VERSION != 7
/* B5, Wine commit 5f0d6afc ("Don't skip FFP projection transform update";
 * dlls/wined3d/ffp_gl.c upstream, state.c in Wine 9.0): switching from
 * XYZRHW to XYZ vertices while the projection (or world) matrix is dirty
 * applied the matrix with the pre-switch transformed-vertex setup and then
 * skipped it. The GL projection and modelview after such a switch must equal
 * those after a clean switch. */
extern void d3d_native_gl_matrices(float *projection,float *modelview);
static void ffp_draw_n(Device *device,int rhw) {
    static const struct { float x,y,z,rhw; DWORD c; } t[]={{0,0,0.5f,1,0xffffffff},{320,0,0.5f,1,0xffffffff},{0,240,0.5f,1,0xffffffff}};
    static const struct { float x,y,z; DWORD c; } u[]={{-1,-1,0.5f,0xffffffff},{1,-1,0.5f,0xffffffff},{-1,1,0.5f,0xffffffff}};
#if D3D_VERSION == 8
    CHECK(IDirect3DDevice8_SetVertexShader(device,(rhw?D3DFVF_XYZRHW:D3DFVF_XYZ)|D3DFVF_DIFFUSE));
#else
    CHECK(IDirect3DDevice9_SetFVF(device,(rhw?D3DFVF_XYZRHW:D3DFVF_XYZ)|D3DFVF_DIFFUSE));
#endif
    CHECK(DX(Device,BeginScene)(device));
    if(rhw) CHECK(DX(Device,DrawPrimitiveUP)(device,D3DPT_TRIANGLELIST,1,t,sizeof(*t)));
    else CHECK(DX(Device,DrawPrimitiveUP)(device,D3DPT_TRIANGLELIST,1,u,sizeof(*u)));
    CHECK(DX(Device,EndScene)(device));
}
static void b5_ffp_matrices(TYPE(IDirect3D) *d3d) {
    D3DPRESENT_PARAMETERS pp;Device *device=device_n(d3d,&pp);
    D3DMATRIX projection={{{2,0,0,0,0,3,0,0,0,0,1,1,0,0,-0.5f,0}}},world={{{1,0,0,0,0,1,0,0,0,0,1,0,0.25f,-0.5f,0,1}}};
    D3DMATRIX identity={{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}};
    float reference[2][16],got[2][16];
    CHECK(DX(Device,SetRenderState)(device,D3DRS_LIGHTING,FALSE));
    d3d_native_start_scene();
    /* Reference: the matrices set, then a clean XYZ draw. */
    CHECK(DX(Device,SetTransform)(device,D3DTS_PROJECTION,&projection));
    CHECK(DX(Device,SetTransform)(device,D3DTS_WORLD,&world));
    ffp_draw_n(device,0);
    d3d_native_gl_matrices(reference[0],reference[1]);
    /* An XYZRHW draw, then the matrices dirty before the switch back. */
    CHECK(DX(Device,SetTransform)(device,D3DTS_PROJECTION,&identity));
    CHECK(DX(Device,SetTransform)(device,D3DTS_WORLD,&identity));
    ffp_draw_n(device,1);
    CHECK(DX(Device,SetTransform)(device,D3DTS_PROJECTION,&projection));
    CHECK(DX(Device,SetTransform)(device,D3DTS_WORLD,&world));
    ffp_draw_n(device,0);
    d3d_native_gl_matrices(got[0],got[1]);
    unsigned differ[2]={0,0};
    for(unsigned m=0;m<2;m++)for(unsigned i=0;i<16;i++)differ[m]+=got[m][i]!=reference[m][i];
    printf("B5 5f0d6afc D3D%d XYZRHW->XYZ with dirty matrices: projection_differs=%u modelview_differs=%u GL_errors=%u\n",
        D3D_VERSION,differ[0],differ[1],d3d_native_gl_errors());
    assert(!differ[0] && !differ[1] && !d3d_native_gl_errors());
    assert(!DX(Device,Release)(device));
    printf("PASS B5 5f0d6afc: D3D%d FFP projection and world applied after an XYZRHW->XYZ switch\n",D3D_VERSION);
}
#endif

/* ---- B6 ---- */
#if D3D_VERSION == 7
/* B6, Wine commit 696270eb (with the Windows 98 test fix 9fc3862d and the
 * test 211bc1ce): IDirectDraw7::GetCaps fills dwZBufferBitDepths with the
 * depths the adapter really offers as depth buffers at the display format
 * (D16, D24, D32 by wined3d_check_device_format), the formats
 * IDirect3D7::EnumZBufferFormats lists; never an unsupported D32. */
static HRESULT CALLBACK z_formats(DDPIXELFORMAT *format,void *context) {
    DWORD depth=__builtin_popcount(format->dwZBitMask); /* X8D24 enumerates with 32 bits, mask 0x00ffffff */
    if(format->dwFlags&DDPF_ZBUFFER) *(DWORD *)context|=depth==16?DDBD_16:depth==24?DDBD_24:depth==32?DDBD_32:0;
    return DDENUMRET_OK;
}
static void b6_zbuffer_depths(void) {
    IDirectDraw7 *dd;IDirect3D7 *d3d;
    CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd,&IID_IDirectDraw7,NULL));
    CHECK(IDirectDraw7_QueryInterface(dd,&IID_IDirect3D7,(void **)&d3d));
    DDCAPS hal={.dwSize=sizeof(hal)},hel={.dwSize=sizeof(hel)};CHECK(IDirectDraw7_GetCaps(dd,&hal,&hel));
    DWORD listed=0;CHECK(IDirect3D7_EnumZBufferFormats(d3d,&IID_IDirect3DHALDevice,z_formats,&listed));
    printf("B6 696270eb dwZBufferBitDepths hal=%08lx hel=%08lx EnumZBufferFormats=%08lx\n",
        (unsigned long)hal.dwZBufferBitDepths,(unsigned long)hel.dwZBufferBitDepths,(unsigned long)listed);
    assert(hal.dwZBufferBitDepths&DDBD_16);
    assert((hal.dwZBufferBitDepths&(DDBD_16|DDBD_24|DDBD_32))==(listed&(DDBD_16|DDBD_24|DDBD_32)));
    IDirect3D7_Release(d3d);IDirectDraw7_Release(dd);
    puts("PASS B6 696270eb: dwZBufferBitDepths lists the depth formats the adapter offers");
}
/* B6, Wine commit 119499505 (test_rt_caps): a surface without memory caps
 * goes to video memory when the adapter can create it with its own binding
 * (a Z-buffer: depth/stencil), without also demanding a sampleable texture;
 * the separate-draw-allocation retry (CiukiOS) keeps D16 GPU-resident. */
static void b6_vidmem_without_texture(void) {
    IDirectDraw7 *dd;IDirect3D7 *d3d;IDirect3DDevice7 *device;IDirectDrawSurface7 *target,*depth;
    d3d_native_lease(1);
    CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd,&IID_IDirectDraw7,NULL));
    CHECK(IDirectDraw7_QueryInterface(dd,&IID_IDirect3D7,(void **)&d3d));
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw7_SetDisplayMode(dd,320,240,d3d_native_color_bits(),0,0));
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT,.dwWidth=64,.dwHeight=64,
        .ddsCaps={.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_3DDEVICE}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&target,NULL));
    desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,.dwWidth=64,
        .dwHeight=64,.ddsCaps={.dwCaps=DDSCAPS_ZBUFFER},
        .ddpfPixelFormat={.dwSize=sizeof(DDPIXELFORMAT),.dwFlags=DDPF_ZBUFFER,.dwZBufferBitDepth=16,.dwZBitMask=0xffff}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&depth,NULL));
    DDSURFACEDESC2 got={.dwSize=sizeof(got)},got_target={.dwSize=sizeof(got_target)};
    CHECK(IDirectDrawSurface7_GetSurfaceDesc(depth,&got));CHECK(IDirectDrawSurface7_GetSurfaceDesc(target,&got_target));
    printf("B6 119499505 Z-buffer caps=%08lx target caps=%08lx\n",(unsigned long)got.ddsCaps.dwCaps,
        (unsigned long)got_target.ddsCaps.dwCaps);
    assert((got.ddsCaps.dwCaps&(DDSCAPS_VIDEOMEMORY|DDSCAPS_SYSTEMMEMORY))==DDSCAPS_VIDEOMEMORY);
    assert((got_target.ddsCaps.dwCaps&(DDSCAPS_VIDEOMEMORY|DDSCAPS_SYSTEMMEMORY))==DDSCAPS_VIDEOMEMORY);
    CHECK(IDirectDrawSurface7_AddAttachedSurface(target,depth));
    CHECK(IDirect3D7_CreateDevice(d3d,&IID_IDirect3DHALDevice,target,&device));
    d3d_native_start_scene();
    CHECK(IDirect3DDevice7_Clear(device,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    assert(!d3d_native_gl_errors());
    IDirect3DDevice7_Release(device);IDirectDrawSurface7_Release(depth);IDirectDrawSurface7_Release(target);
    CHECK(IDirectDraw7_RestoreDisplayMode(dd));IDirect3D7_Release(d3d);IDirectDraw7_Release(dd);
    puts("PASS B6 119499505: Z-buffers and 3D targets without memory caps are placed in video memory");
}
#endif
#if D3D_VERSION == 9
/* B6, Wine commit d8379aa2 (test f95380c0 test_format_conversion):
 * CheckDeviceFormatConversion answers from the formats' blit capability:
 * identical formats D3D_OK, a depth source or a non-RGB (A8) destination
 * D3DERR_NOTAVAILABLE; without a HAL every query stays NOTAVAILABLE
 * (platform.c gl_refused_check). */
static void b6_format_conversion(IDirect3D9 *d3d) {
    D3DFORMAT screen=d3d_native_color_bits()==16?D3DFMT_R5G6B5:D3DFMT_X8R8G8B8;
    HRESULT same=IDirect3D9_CheckDeviceFormatConversion(d3d,0,D3DDEVTYPE_HAL,screen,screen);
    HRESULT rgb=IDirect3D9_CheckDeviceFormatConversion(d3d,0,D3DDEVTYPE_HAL,D3DFMT_R5G6B5,D3DFMT_X8R8G8B8);
    HRESULT depth=IDirect3D9_CheckDeviceFormatConversion(d3d,0,D3DDEVTYPE_HAL,D3DFMT_D16,screen);
    HRESULT alpha=IDirect3D9_CheckDeviceFormatConversion(d3d,0,D3DDEVTYPE_HAL,screen,D3DFMT_A8);
    printf("B6 d8379aa2 CheckDeviceFormatConversion same=%08x 565->8888=%08x D16=%08x ->A8=%08x\n",
        (unsigned)same,(unsigned)rgb,(unsigned)depth,(unsigned)alpha);
    assert(same==D3D_OK && depth==D3DERR_NOTAVAILABLE && alpha==D3DERR_NOTAVAILABLE);
    assert(rgb==D3D_OK || rgb==D3DERR_NOTAVAILABLE);
    puts("PASS B6 d8379aa2: format conversion answers from the formats' blit capability");
}
/* B6, Wine commit 03321ea6: DrawPrimitive and DrawPrimitiveUP are not
 * instanced draws. With instance count 1 WineD3D took its instancing path,
 * which on a GL without ARB_instanced_arrays (every fixture family) draws
 * nothing for non-indexed primitives ("Non-indexed instanced drawing is not
 * supported"): untransformed (XYZ) vertices from a vertex buffer or a user
 * pointer were never drawn. Each call must reach the hardware. */
extern unsigned long long d3d_native_draws(void);
static void b6_noninstanced_draws(IDirect3D9 *d3d) {
    D3DPRESENT_PARAMETERS pp;IDirect3DDevice9 *device=device_n(d3d,&pp);
    static const struct { float x,y,z; DWORD c; } tri[]={{-1,-1,0.5f,0xffffffff},{1,-1,0.5f,0xffffffff},{-1,1,0.5f,0xffffffff}};
    IDirect3DVertexBuffer9 *vb;void *data;
    CHECK(IDirect3DDevice9_CreateVertexBuffer(device,sizeof(tri),0,D3DFVF_XYZ|D3DFVF_DIFFUSE,D3DPOOL_MANAGED,&vb,NULL));
    CHECK(IDirect3DVertexBuffer9_Lock(vb,0,0,&data,0));memcpy(data,tri,sizeof(tri));CHECK(IDirect3DVertexBuffer9_Unlock(vb));
    CHECK(IDirect3DDevice9_SetRenderState(device,D3DRS_LIGHTING,FALSE));
    CHECK(IDirect3DDevice9_SetRenderState(device,D3DRS_CULLMODE,D3DCULL_NONE));
    CHECK(IDirect3DDevice9_SetFVF(device,D3DFVF_XYZ|D3DFVF_DIFFUSE));
    CHECK(IDirect3DDevice9_Clear(device,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    d3d_native_start_scene();
    unsigned long long draws=d3d_native_draws();
    CHECK(IDirect3DDevice9_BeginScene(device));
    CHECK(IDirect3DDevice9_SetStreamSource(device,0,vb,0,sizeof(*tri)));
    CHECK(IDirect3DDevice9_DrawPrimitive(device,D3DPT_TRIANGLELIST,0,1));
    unsigned long long after_vb=d3d_native_draws();
    CHECK(IDirect3DDevice9_DrawPrimitiveUP(device,D3DPT_TRIANGLELIST,1,tri,sizeof(*tri)));
    CHECK(IDirect3DDevice9_EndScene(device));
    printf("B6 03321ea6 non-indexed XYZ draws: vertex buffer=%llu user pointer=%llu GL_errors=%u\n",
        after_vb-draws,d3d_native_draws()-after_vb,d3d_native_gl_errors());
    assert(after_vb>draws && d3d_native_draws()>after_vb && !d3d_native_gl_errors());
    IDirect3DVertexBuffer9_Release(vb);
    assert(!IDirect3DDevice9_Release(device));
    puts("PASS B6 03321ea6: non-indexed D3D9 draws reach the hardware without instancing");
}
#endif

/* ---- B7 ---- */
#if D3D_VERSION == 7
/* B7, Wine commits 4d289c0c, 498f0f11 and 6f2466ea (Wine-Bug 44863, Prince
 * of Persia 3D): DrawIndexedPrimitive uploads only the vertices its indices
 * use (with the base vertex shifted), IDirect3DVertexBuffer (version 4) lives
 * in system memory and draws through the user-pointer path, and
 * D3DDEVICEDESC.dwMaxVertexCount is the Windows 9x value 2048 (test_vb_desc:
 * a larger buffer is still created and drawn). The upload of the streaming
 * buffer is measured by WineD3D's bytes written to it. */
extern unsigned long long d3d_native_draws(void),d3d_native_streaming_bytes(void);
struct lvertex { float x,y,z,rhw; DWORD c; };
static unsigned max_vertex_count;
static HRESULT CALLBACK vertex_count_enum(GUID *guid,char *description,char *name,D3DDEVICEDESC *hal,
                                          D3DDEVICEDESC *hel,void *context) {
    (void)description;(void)name;(void)hel;(void)context;
    if(IsEqualGUID(guid,&IID_IDirect3DHALDevice)) max_vertex_count=hal->dwMaxVertexCount;
    return D3DENUMRET_OK;
}
static void b7_vertex_uploads(void) {
    struct device7 d;device7_open(&d);
    static struct lvertex big[4096];
    for(unsigned i=0;i<4096;i++)big[i]=(struct lvertex){-1e9f,-1e9f,0.5f,1,0xff0000ff}; /* never drawn */
    big[4000]=(struct lvertex){0,0,0.5f,1,0xffffffff};big[4001]=(struct lvertex){320,0,0.5f,1,0xffffffff};
    big[4002]=(struct lvertex){0,240,0.5f,1,0xffffffff};big[4003]=(struct lvertex){320,240,0.5f,1,0xffffffff};
    WORD indices[6]={4000,4001,4002,4002,4001,4003};
    d3d_native_start_scene();
    unsigned long long draws=d3d_native_draws(),uploaded=d3d_native_streaming_bytes();
    CHECK(IDirect3DDevice7_BeginScene(d.device));
    CHECK(IDirect3DDevice7_DrawIndexedPrimitive(d.device,D3DPT_TRIANGLELIST,D3DFVF_XYZRHW|D3DFVF_DIFFUSE,big,4096,indices,6,0));
    CHECK(IDirect3DDevice7_EndScene(d.device));
    unsigned long long vertex_bytes=d3d_native_streaming_bytes()-uploaded;
    printf("B7 4d289c0c DrawIndexedPrimitive 4096 vertices, 4 used: streaming bytes=%llu draws=%llu GL_errors=%u\n",
        vertex_bytes,d3d_native_draws()-draws,d3d_native_gl_errors());
    /* 4 vertices of 20 bytes, plus the 12 index bytes. */
    assert(vertex_bytes==4*sizeof(struct lvertex)+sizeof(indices));
    assert(d3d_native_draws()>draws && !d3d_native_gl_errors());
    device7_close(&d);
    /* Version 4 (IDirect3D3) vertex buffers live in system memory: a
     * DrawPrimitiveVB goes through the user-pointer route, uploading the
     * drawn vertices into the streaming buffer (a version 7 buffer draws from
     * its own GPU buffer). dwMaxVertexCount is 2048 and a 4096-vertex buffer
     * is still created, described with the program's caps, and drawn. */
    IDirectDraw *dd1;IDirectDraw4 *dd;IDirect3D3 *d3d3;IDirectDrawSurface4 *primary,*back;IDirect3DDevice3 *device;
    IDirect3DViewport3 *viewport;
    CHECK(ddraw_native_DirectDrawCreate(NULL,&dd1,NULL));
    CHECK(IDirectDraw_QueryInterface(dd1,&IID_IDirectDraw4,(void **)&dd));IDirectDraw_Release(dd1);
    CHECK(IDirectDraw4_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw4_SetDisplayMode(dd,320,240,d3d_native_color_bits(),0,0));
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_BACKBUFFERCOUNT,.dwBackBufferCount=1,
        .ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE|DDSCAPS_FLIP|DDSCAPS_COMPLEX|DDSCAPS_3DDEVICE}};
    CHECK(IDirectDraw4_CreateSurface(dd,&desc,&primary,NULL));
    DDSCAPS2 caps={.dwCaps=DDSCAPS_BACKBUFFER};CHECK(IDirectDrawSurface4_GetAttachedSurface(primary,&caps,&back));
    CHECK(IDirectDraw4_QueryInterface(dd,&IID_IDirect3D3,(void **)&d3d3));
    CHECK(IDirect3D3_EnumDevices(d3d3,vertex_count_enum,NULL));
    CHECK(IDirect3D3_CreateDevice(d3d3,&IID_IDirect3DHALDevice,back,&device,NULL));
    CHECK(IDirect3D3_CreateViewport(d3d3,&viewport,NULL));CHECK(IDirect3DDevice3_AddViewport(device,viewport));
    D3DVIEWPORT2 vp={.dwSize=sizeof(vp),.dwWidth=320,.dwHeight=240,.dvClipX=-1,.dvClipY=1,.dvClipWidth=2,
        .dvClipHeight=2,.dvMinZ=0,.dvMaxZ=1};
    CHECK(IDirect3DViewport3_SetViewport2(viewport,&vp));CHECK(IDirect3DDevice3_SetCurrentViewport(device,viewport));
    D3DVERTEXBUFFERDESC vb_desc={.dwSize=sizeof(vb_desc),.dwCaps=0,.dwFVF=D3DFVF_XYZRHW|D3DFVF_DIFFUSE,.dwNumVertices=4096};
    IDirect3DVertexBuffer *vb;CHECK(IDirect3D3_CreateVertexBuffer(d3d3,&vb_desc,&vb,0,NULL));
    D3DVERTEXBUFFERDESC got={.dwSize=sizeof(got)};CHECK(IDirect3DVertexBuffer_GetVertexBufferDesc(vb,&got));
    void *data;CHECK(IDirect3DVertexBuffer_Lock(vb,DDLOCK_WAIT,&data,NULL));memcpy(data,big,sizeof(big));
    CHECK(IDirect3DVertexBuffer_Unlock(vb));
    uploaded=d3d_native_streaming_bytes();draws=d3d_native_draws();
    CHECK(IDirect3DDevice3_BeginScene(device));
    CHECK(IDirect3DDevice3_DrawPrimitiveVB(device,D3DPT_TRIANGLESTRIP,vb,4000,4,0));
    CHECK(IDirect3DDevice3_EndScene(device));
    unsigned long long vb_bytes=d3d_native_streaming_bytes()-uploaded;
    printf("B7 498f0f11/6f2466ea dwMaxVertexCount=%u version-4 buffer caps=%08lx vertices=%lu "
        "DrawPrimitiveVB streaming bytes=%llu draws=%llu\n",max_vertex_count,(unsigned long)got.dwCaps,
        (unsigned long)got.dwNumVertices,vb_bytes,d3d_native_draws()-draws);
    assert(max_vertex_count==2048 && !got.dwCaps && got.dwNumVertices==4096);
    assert(vb_bytes==4*sizeof(struct lvertex) && d3d_native_draws()>draws);
    IDirect3DVertexBuffer_Release(vb);IDirect3DViewport3_Release(viewport);IDirect3DDevice3_Release(device);
    IDirect3D3_Release(d3d3);IDirectDrawSurface4_Release(back);IDirectDrawSurface4_Release(primary);
    CHECK(IDirectDraw4_RestoreDisplayMode(dd));IDirectDraw4_Release(dd);

    puts("PASS B7 4d289c0c/498f0f11/6f2466ea: used index range uploaded, version-4 buffers, dwMaxVertexCount 2048");
}
#endif

/* ---- B8 ---- */
#if D3D_VERSION == 7
/* B8, Wine commit b2494e99 (Wine-Bug 57599; test 0fc4abbc
 * test_coop_level_mode_set): releasing the primary of a program that changed
 * the display mode invalidates its window (RedrawWindow), so the window
 * repaints what the mode change left; 98d1f8bb: the primary is recognised as
 * GDI's front buffer by DDSCAPS_PRIMARYSURFACE (a single primary has no
 * DDSCAPS_FRONTBUFFER), so GDI drawing over it still reaches the screen. */
extern unsigned d3d_redraws[24];
static void b8_primary_release(void) {
    IDirectDraw7 *dd;IDirectDrawSurface7 *primary;
    CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd,&IID_IDirectDraw7,NULL));
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw7_SetDisplayMode(dd,320,240,d3d_native_color_bits(),0,0));
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS,.ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&primary,NULL));
    DDSURFACEDESC2 got={.dwSize=sizeof(got)};CHECK(IDirectDrawSurface7_GetSurfaceDesc(primary,&got));
    assert(got.ddsCaps.dwCaps&DDSCAPS_PRIMARYSURFACE);
    unsigned redraws=d3d_redraws[7];
    IDirectDrawSurface7_Release(primary);
    printf("B8 b2494e99 primary released: window 7 RedrawWindow calls=%u\n",d3d_redraws[7]-redraws);
    assert(d3d_redraws[7]==redraws+1);
    CHECK(IDirectDraw7_RestoreDisplayMode(dd));IDirectDraw7_Release(dd);
    puts("PASS B8 b2494e99: releasing the primary after a mode change invalidates the window");
}
/* B8, Wine commit 98d1f8bb (Wine-Bug 53751): at the exclusive level with
 * another window in front (a popup: GetForegroundWindow is not the
 * program's window), an update of a single primary (no back buffer, so no
 * DDSCAPS_FRONTBUFFER) is GDI's front buffer and goes through the swapchain;
 * the old test took the screen-DC route (GetDC(NULL) and a BitBlt). */
extern void d3d_native_set_foreground(unsigned window);
extern unsigned long long d3d_native_front_update(int open);
extern unsigned d3d_native_driver(void);
static void b8_single_primary_front(void) {
    IDirectDraw7 *dd;IDirectDrawSurface7 *primary;
    if(d3d_native_driver()==6) {
        /* Rage 128: WineD3D's update of a single primary through the
         * swapchain (this route; also with the program's window in front,
         * before 98d1f8bb) finds B8G8R8X8 not texturable and repeats
         * GL_INVALID_OPERATION from glDisable(GL_TEXTURE_2D) (texture.c)
         * without end. Pre-existing; decision item of round 14's report. */
        puts("SKIP B8 98d1f8bb on Rage 128: the swapchain front-buffer route loops (pre-existing, reported)");
        return;
    }
    CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd,&IID_IDirectDraw7,NULL));
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw7_SetDisplayMode(dd,320,240,d3d_native_color_bits(),0,0));
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS,.ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&primary,NULL));
    DDSURFACEDESC2 got={.dwSize=sizeof(got)};CHECK(IDirectDrawSurface7_GetSurfaceDesc(primary,&got));
    assert((got.ddsCaps.dwCaps&DDSCAPS_PRIMARYSURFACE) && !(got.ddsCaps.dwCaps&DDSCAPS_FRONTBUFFER));
    /* A popup in front (no activation message); D3D_B8_FOREGROUND keeps the
     * program's window in front (the route's case before 98d1f8bb). */
    int foreground=getenv("D3D_B8_FOREGROUND")!=NULL;
    d3d_native_set_foreground(foreground?7:8);
    unsigned screen=d3d_dc_gets[0];
    /* Wine's swapchain route writes the front buffer drawable on these GL
     * families (no FBO); the fixture lets that scope through and counts it. */
    unsigned long long written=d3d_native_front_update(1);
    fill7(primary,&(RECT){0,0,32,32},0);
    written=d3d_native_front_update(0)-written;
    printf("B8 98d1f8bb single primary updated behind a popup: screen DCs=%u front attachment bytes=%llu\n",
        d3d_dc_gets[0]-screen,written);
    assert(d3d_dc_gets[0]==screen && written);
    (void)foreground;
    d3d_native_set_foreground(7);
    IDirectDrawSurface7_Release(primary);
    CHECK(IDirectDraw7_RestoreDisplayMode(dd));IDirectDraw7_Release(dd);
    puts("PASS B8 98d1f8bb: a single primary is GDI's front buffer (DDSCAPS_PRIMARYSURFACE)");
}
#endif
#if D3D_VERSION == 9
/* B8, Wine commit 3c99dab7: a full-screen swapchain presents its back
 * buffer's size, not the window's client rectangle, which a program can
 * leave empty (Fallout 3 after restoring its minimized window). */
extern int d3d_empty_client_rect;
extern unsigned d3d_native_presents(void);
static void b8_fullscreen_present_size(IDirect3D9 *d3d) {
    D3DPRESENT_PARAMETERS pp;IDirect3DDevice9 *device=device_n(d3d,&pp);
    d3d_native_start_scene();
    CHECK(IDirect3DDevice9_Clear(device,0,NULL,D3DCLEAR_TARGET,0xff00ff00,1,0));
    unsigned presents=d3d_native_presents();
    d3d_empty_client_rect=1;
    HRESULT hr=IDirect3DDevice9_Present(device,NULL,NULL,NULL,NULL);
    d3d_empty_client_rect=0;
    printf("B8 3c99dab7 full-screen Present with an empty client rectangle=%08x presents=%u GL_errors=%u\n",
        (unsigned)hr,d3d_native_presents()-presents,d3d_native_gl_errors());
    assert(hr==D3D_OK && d3d_native_presents()==presents+1 && !d3d_native_gl_errors());
    assert(!IDirect3DDevice9_Release(device));
    puts("PASS B8 3c99dab7: full-screen presents use the back buffer size");
}
#endif
#if D3D_VERSION != 7
/* fx-i740 round 8 (CiukiOS platform patch; upstream Wine 9.0 and master
 * leak here): a Reset in the unchanged mode keeps wined3d's back buffer and
 * auto depth/stencil textures (wined3d_swapchain_resize_buffers) and wraps
 * them in new surfaces; the previous, unreferenced surfaces are freed, and
 * Direct3D 9's swapchain array is replaced, not leaked. Direct3D 9Ex: a back
 * buffer the program holds across ResetEx stays usable (its container is the
 * device) and is freed at its last Release. The --sanitize tier checks the
 * frees with LeakSanitizer and every later use with AddressSanitizer. */
typedef TYPE(IDirect3DSurface) Surface;
static Surface *r8_back_buffer(Device *device) {
    Surface *surface=NULL;
#if D3D_VERSION == 8
    CHECK(IDirect3DDevice8_GetBackBuffer(device,0,D3DBACKBUFFER_TYPE_MONO,&surface));
#else
    CHECK(IDirect3DDevice9_GetBackBuffer(device,0,0,D3DBACKBUFFER_TYPE_MONO,&surface));
#endif
    return surface;
}
static void r8_reset_surfaces(TYPE(IDirect3D) *d3d) {
    D3DPRESENT_PARAMETERS pp;Device *device=device_n(d3d,&pp);
    for(unsigned i=0;i<4;i++) {
        Surface *back=r8_back_buffer(device),*depth=NULL;
        CHECK(DX(Device,GetDepthStencilSurface)(device,&depth));
        D3DSURFACE_DESC desc;CHECK(DX(Surface,GetDesc)(back,&desc));
        assert(desc.Width==320 && desc.Height==240);
        assert(!DX(Surface,Release)(back));assert(!DX(Surface,Release)(depth));
        if(i<3) CHECK(DX(Device,Reset)(device,&pp));
    }
    CHECK(DX(Device,TestCooperativeLevel)(device));
    assert(!DX(Device,Release)(device));
#if D3D_VERSION == 9
    extern HRESULT WINAPI d3d9_native_Direct3DCreate9Ex(UINT,IDirect3D9Ex **);
    IDirect3D9Ex *ex=NULL;IDirect3DDevice9Ex *exdevice=NULL;IDirect3DSurface9 *held=NULL,*now=NULL;
    d3d_native_lease(0);
    CHECK(d3d9_native_Direct3DCreate9Ex(D3D_SDK_VERSION,&ex));
    d3d_native_lease(1);
    D3DDISPLAYMODEEX mode={.Size=sizeof(mode),.Width=320,.Height=240,.Format=pp.BackBufferFormat};
    CHECK(IDirect3D9Ex_CreateDeviceEx(ex,0,D3DDEVTYPE_HAL,(HWND)7,D3DCREATE_SOFTWARE_VERTEXPROCESSING,
        &pp,&mode,&exdevice));
    CHECK(IDirect3DDevice9Ex_GetBackBuffer(exdevice,0,0,D3DBACKBUFFER_TYPE_MONO,&held));
    CHECK(IDirect3DDevice9Ex_ResetEx(exdevice,&pp,&mode));
    CHECK(IDirect3DDevice9Ex_GetBackBuffer(exdevice,0,0,D3DBACKBUFFER_TYPE_MONO,&now));
    assert(now!=held);
    D3DSURFACE_DESC desc;CHECK(IDirect3DSurface9_GetDesc(held,&desc));
    assert(desc.Width==320 && desc.Height==240);
    IDirect3DDevice9 *container=NULL;
    CHECK(IDirect3DSurface9_GetContainer(held,&IID_IDirect3DDevice9,(void **)&container));
    assert((void *)container==(void *)exdevice);IDirect3DDevice9_Release(container);
    assert(!IDirect3DSurface9_Release(held));
    assert(!IDirect3DSurface9_Release(now));
    CHECK(IDirect3DDevice9Ex_ResetEx(exdevice,&pp,&mode));
    assert(!IDirect3DDevice9Ex_Release(exdevice));assert(!IDirect3D9Ex_Release(ex));
#endif
    printf("PASS fx-i740 round 8: D3D%d same-mode Reset frees the replaced back buffer and depth surfaces%s\n",
        D3D_VERSION,D3D_VERSION==9?", a back buffer held across ResetEx is freed at its last Release":"");
}
#endif

void backport(void) {
#if D3D_VERSION == 7
    d3d_backport_color_key();
    b1_failed_reservation();
    b1_reference_description();
    b2_scene_across_primary();
    b3_sysmem_fill();
    b4_blit_to_self();
    b6_zbuffer_depths();
    b6_vidmem_without_texture();
    b7_vertex_uploads();
    b8_primary_release();
    b8_single_primary_front();
#elif D3D_VERSION == 8
    d3d_native_lease(1);
    IDirect3D8 *d3d=d3d8_native_Direct3DCreate8(D3D_SDK_VERSION);assert(d3d);
    b2_reset_in_scene(d3d);
    b2_managed_levels(d3d);
    b2_managed_initial(d3d);
    managed_budget(d3d);
    b5_ffp_matrices(d3d);
    r8_reset_surfaces(d3d);
    assert(!IDirect3D8_Release(d3d));
#elif D3D_VERSION == 9
    d3d_native_lease(1);
    IDirect3D9 *d3d=d3d9_native_Direct3DCreate9(D3D_SDK_VERSION);assert(d3d);
    D3DPRESENT_PARAMETERS pp;
    IDirect3DDevice9 *device=device9(d3d,&pp);
    IDirect3DTexture9 *texture=texture9(device);
    b1_zero_anisotropy(device,texture);
    IDirect3DTexture9_Release(texture);
    assert(!IDirect3DDevice9_Release(device));
    b1_backup_dc(d3d);
    b2_reset_in_scene(d3d);
    b2_managed_levels(d3d);
    b2_managed_initial(d3d);
    managed_budget(d3d);
    b5_ffp_matrices(d3d);
    b6_format_conversion(d3d);
    b6_noninstanced_draws(d3d);
    b8_fullscreen_present_size(d3d);
    r8_reset_surfaces(d3d);
    assert(!IDirect3D9_Release(d3d));
#endif
    printf("PASS fx-d3dsav round 14 D3D%d upstream backport regressions\n",D3D_VERSION);
}
