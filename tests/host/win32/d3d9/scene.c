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
extern void d3d_native_lease(int),d3d_native_caps_only(void),d3d_native_start_scene(void);
extern void d3d_native_focus(int);
extern void d3d_native_window_blt(int); /* fx-d3dsav round 3: windowed D3D7 Blt bracket */
extern int d3d_native_s3tc(void);
extern void d3d_native_application_readback(int);
extern unsigned d3d_native_driver(void);
extern int d3d_windowed; /* fx-d3dsav round 2: D3D8/9 windowed swapchain; round 3: D3D7 DDSCL_NORMAL + clipper */
/* fx-d3dsav round 2: hardware ramps the kernel took (W32_DISPLAY_GAMMA_HARDWARE). */
extern unsigned d3d_native_hardware_gamma(unsigned short *last);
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

void scene(void) {
#if D3D_VERSION == 7
    IDirectDraw7 *dd; IDirect3D7 *d3d; IDirect3DDevice7 *device;
    IDirectDrawSurface7 *primary,*target,*texture,*depth;
    CHECK(ddraw_native_DirectDrawCreateEx(NULL,(void **)&dd,&IID_IDirectDraw7,NULL));
    d3d_native_caps_only();
    if(d3d_windowed) {
        /* fx-d3dsav round 3 (lead item 1): windowed Direct3D 7 as the DirectX 7
         * SDK framework (d3dframe.cpp CreateWindowedBuffers): DDSCL_NORMAL on
         * the desktop mode, no display-mode change. */
        assert(d3d_native_driver()==1 && d3d_native_color_bits()==32);
        CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_NORMAL));
    } else {
        CHECK(IDirectDraw7_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
        CHECK(IDirectDraw7_SetDisplayMode(dd,320,240,d3d_native_color_bits(),0,0));
    }
    CHECK(IDirectDraw7_QueryInterface(dd,&IID_IDirect3D7,(void **)&d3d));
    {
        /* fx-d3dsav round 2: windowed 3D through the GPU region; primary
         * gamma where the family's lease takes the ramp in hardware. */
        DDCAPS hal={.dwSize=sizeof(hal)};CHECK(IDirectDraw7_GetCaps(dd,&hal,NULL));
        printf("D3D7 ddcaps2=%08lx\n",(unsigned long)hal.dwCaps2);
        assert(hal.dwCaps2&DDCAPS2_CANRENDERWINDOWED);
        assert(!!(hal.dwCaps2&DDCAPS2_PRIMARYGAMMA)==(d3d_native_driver()==1));
    }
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
    desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,
        .dwWidth=320,.dwHeight=240,.ddsCaps={.dwCaps=DDSCAPS_ZBUFFER},
        .ddpfPixelFormat={.dwSize=sizeof(DDPIXELFORMAT),.dwFlags=DDPF_ZBUFFER,.dwZBufferBitDepth=16,.dwZBitMask=0xffff}};
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&depth,NULL));
    CHECK(IDirectDrawSurface7_AddAttachedSurface(target,depth));
    CHECK(IDirect3D7_CreateDevice(d3d,&IID_IDirect3DHALDevice,target,&device));
    D3DDEVICEDESC7 device_caps;CHECK(CALL(GetCaps,&device_caps));
    check_texture_caps(device_caps.dwTextureOpCaps,device_caps.wMaxTextureBlendStages,
        device_caps.wMaxSimultaneousTextures,device_caps.dpcTriCaps.dwSrcBlendCaps,
        device_caps.dpcTriCaps.dwDestBlendCaps,device_caps.dpcTriCaps.dwAlphaCmpCaps,
        device_caps.dpcTriCaps.dwRasterCaps,device_caps.dpcTriCaps.dwTextureFilterCaps);
    if(d3d_formats_only) {
        unsigned count=0;CHECK(IDirect3D7_EnumZBufferFormats(d3d,&IID_IDirect3DHALDevice,enum_format,&count));assert(count);
        count=0;CHECK(CALL(EnumTextureFormats,enum_format,&count));assert(count);
        IDirect3DDevice7_Release(device);IDirectDrawSurface7_Release(depth);IDirectDrawSurface7_Release(target);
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
    D3DPRESENT_PARAMETERS pp={.BackBufferWidth=320,.BackBufferHeight=240,.BackBufferFormat=d3d_native_color_bits()==16?D3DFMT_R5G6B5:D3DFMT_X8R8G8B8,
        .BackBufferCount=1,.SwapEffect=D3DSWAPEFFECT_DISCARD,.hDeviceWindow=(HWND)7,
        .EnableAutoDepthStencil=TRUE,.AutoDepthStencilFormat=d3d_depth_format};
    /* fx-d3dsav round 2: windowed, the back buffer is the client area in the
     * desktop format; WineD3D renders through the window's GPU region. */
    if(d3d_windowed) { assert(d3d_native_driver()==1 && d3d_native_color_bits()==32); pp.Windowed=TRUE; pp.BackBufferFormat=D3DFMT_UNKNOWN; pp.BackBufferWidth=pp.BackBufferHeight=0; }
    CHECK(DX(,CreateDevice)(d3d,0,D3DDEVTYPE_HAL,(HWND)7,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&device));
    TYPE(D3DCAPS) caps;CHECK(CALL(GetDeviceCaps,&caps));
    check_texture_caps(caps.TextureOpCaps,caps.MaxTextureBlendStages,caps.MaxSimultaneousTextures,
        caps.SrcBlendCaps,caps.DestBlendCaps,caps.AlphaCmpCaps,caps.RasterCaps,caps.TextureFilterCaps);
    printf("D3D%d caps stages=%u textures=%u VS=%x PS=%x\n",D3D_VERSION,caps.MaxTextureBlendStages,caps.MaxSimultaneousTextures,caps.VertexShaderVersion,caps.PixelShaderVersion);
    printf("D3D%d max_texture=%u,%u\n",D3D_VERSION,caps.MaxTextureWidth,caps.MaxTextureHeight);
    /* fx-d3dsav round 2: CANRENDERWINDOWED (fx-glwindow regions) everywhere,
     * FULLSCREENGAMMA only where the lease takes the ramp in hardware. */
    printf("D3D%d caps2=%08lx\n",D3D_VERSION,(unsigned long)caps.Caps2);
#if D3D_VERSION == 8
    assert(caps.Caps2&D3DCAPS2_CANRENDERWINDOWED); /* dropped from d3d9caps.h: always windowed */
#endif
    assert(!!(caps.Caps2&D3DCAPS2_FULLSCREENGAMMA)==(d3d_native_driver()==1));
    assert(caps.MaxSimultaneousTextures>=2 && !(caps.PixelShaderVersion&0xffff));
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
    D3DVIEWPORT7 vp={0,0,320,240,0,1};CHECK(CALL(SetViewport,&vp));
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
    for(unsigned frame=0;frame<(limited_texenv()?8u:3u);frame++) {
        if(d3d_selected_scene>=0 && frame!=(unsigned)d3d_selected_scene)continue;
        if(frame==4 && d3d_native_driver()==3)continue; /* Mesa SiS has no ADD. */
        unsigned presented=d3d_native_presents();
        CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_MODULATE));
        CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,frame && frame<3?D3DTOP_MODULATE:D3DTOP_DISABLE));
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
        }
        CHECK(CALL(SetRenderState,STATE(ALPHABLENDENABLE),frame==2));
        DWORD passes;CHECK(CALL(ValidateDevice,&passes));assert(passes==1);
        CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
        CHECK(CALL(BeginScene));
#if D3D_VERSION == 7
        CHECK(CALL(DrawPrimitive,D3DPT_TRIANGLESTRIP,vertex_format(),(void *)vertices(),4,0));
#else
        CHECK(CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,vertices(),vertex_stride()));
#endif
        CHECK(CALL(EndScene));
#if D3D_VERSION == 7
        d3d_scene_cost();
        d3d_native_check_legacy(frame);
        if(!frame && compressed_texture())d3d_native_check_compressed();
        if(d3d_windowed) {
            /* DX7 SDK ShowFrame (windowed): Blt the render target to the
             * client rectangle in screen coordinates; the swapchain window's
             * GPU region shows it (fx-glwindow). */
            d3d_native_window_blt(1);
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
                assert(IDirectDrawSurface7_Flip(primary,NULL,DDFLIP_WAIT)==DDERR_UNSUPPORTED);
                assert(d3d_native_presents()==presented && !d3d_native_selected_presents());
                d3d_scene_cost();puts("PASS unmatched flip chain rejected without presentation or attachment access");
                goto release_d3d7;
            }
            assert(d3d_native_presents()==presented); /* Front-plane draws stay private too. */
            unsigned before=d3d_native_selected_presents();
            CHECK(IDirectDrawSurface7_Flip(primary,NULL,DDFLIP_WAIT));
            assert(d3d_native_presents()==presented+1);
            d3d_native_check_flip(before,!(flip_count++&1));
        }
#else
        d3d_scene_cost();d3d_native_check_legacy(frame);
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
    }
#if D3D_VERSION == 7
    if(d3d_windowed) {
        /* Lease loss does not apply to a window; every frame was a Blt to it. */
        CHECK(CALL(SetTexture,0,NULL));CHECK(CALL(SetTexture,1,NULL));
        IDirect3DDevice7_Release(device);IDirectDrawSurface7_Release(texture);
        IDirectDrawSurface7_Release(depth);IDirectDrawSurface7_Release(target);IDirectDrawSurface7_Release(primary);
        IDirect3D7_Release(d3d);IDirectDraw7_Release(dd);
        printf("PASS Wine 9 D3D7 windowed render target Blt through the GPU window region\n");
        return;
    }
    unsigned before_loss=d3d_native_presents();
    d3d_native_lease(0);d3d_native_focus(0);
    assert(IDirectDraw7_TestCooperativeLevel(dd)==DDERR_NOEXCLUSIVEMODE);
    assert(IDirectDrawSurface7_IsLost(primary)==DDERR_SURFACELOST);
    assert(IDirectDrawSurface7_Flip(primary,NULL,DDFLIP_WAIT)==DDERR_SURFACELOST);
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
        CHECK(IDirectDrawSurface7_Flip(primary,NULL,DDFLIP_WAIT));
        d3d_native_check_flip(before,!(flip_count++&1));
        assert(d3d_native_presents()>before_loss);d3d_scene_cost();
        /* Exercise the real target override and NOVSYNC route without
         * changing the rendering state or requesting any CPU readback. */
        before=d3d_native_selected_presents();
        CHECK(IDirectDrawSurface7_Flip(primary,target,DDFLIP_NOVSYNC));
        d3d_native_check_flip(before,!(flip_count++&1));d3d_scene_cost();
        before=d3d_native_selected_presents();
        unsigned displayed=d3d_native_presents();
        d3d_native_fail_present(1);
        assert(IDirectDrawSurface7_Flip(primary,NULL,DDFLIP_WAIT)==DDERR_SURFACELOST);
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
        CHECK(IDirectDrawSurface7_Flip(primary,NULL,DDFLIP_WAIT));
        d3d_native_check_flip(before,!(flip_count++&1));d3d_scene_cost();
        puts("PASS D3D7 transport failure becomes SURFACELOST, selector consumed, Restore and Flip recover");
    }
    puts("PASS D3D7 focus/lease loss, rejected Flip, explicit Restore and managed contents");
release_d3d7:
    CHECK(CALL(SetTexture,0,NULL));CHECK(CALL(SetTexture,1,NULL));
    IDirect3DDevice7_Release(device);IDirectDrawSurface7_Release(texture);
    IDirectDrawSurface7_Release(depth);IDirectDrawSurface7_Release(target);IDirectDrawSurface7_Release(primary);
    IDirect3D7_Release(d3d);CHECK(IDirectDraw7_RestoreDisplayMode(dd));IDirectDraw7_Release(dd);
#else
    CHECK(CALL(SetTexture,0,NULL));CHECK(CALL(SetTexture,1,NULL));
    if(d3d_windowed) {
        /* Lease loss does not apply to a window; its swaps were windowed presents. */
        DX(Texture,Release)(texture);DX(Device,Release)(device);DX(,Release)(d3d);
        printf("PASS Wine 9 D3D%d windowed swapchain through the GPU window region\n",D3D_VERSION);
        return;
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
    DX(Texture,Release)(texture);DX(Device,Release)(device);DX(,Release)(d3d);
#endif
    printf("PASS Wine 9 D3D%d packet scene and resource teardown\n",D3D_VERSION);
}
