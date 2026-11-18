/* fx-d3dhl: a Half-Life-class DirectX 6 immediate-mode sequence through the
 * complete Wine 9 DirectDraw (IDirectDraw4/IDirect3D3/IDirect3DDevice3) ->
 * WineD3D -> production WGL/Mesa Savage, at the modes Half-Life's D3D
 * renderer uses (640x480 and 800x600, 16 and 32 bpp).
 *
 * The engine (hw.dll) imports only DirectDrawCreate from ddraw.dll and reaches
 * Direct3D through QueryInterface, as DirectX 6 titles do: DirectDrawCreate,
 * IDirectDraw4, IDirect3D3 device enumeration, exclusive full-screen mode,
 * a complex flip chain with a 3D device and a D16 Z-buffer, the HAL device,
 * managed 16-bit textures plus lightmaps (two texture stages where
 * ValidateDevice admits them, otherwise a second DESTCOLOR*ZERO pass), Flip
 * with DDFLIP_WAIT, Alt+Tab focus loss and RestoreAllSurfaces. The gates are
 * the fixture's: sampled uploads, hardware draws with zero fallback, zero
 * software spans and zero GL errors, the drawn plane equals the plane each
 * Flip presents, and no attachment transfers. The DRM mock checks packets,
 * not rasterized pixels; PE32 execution is the lead's QEMU/hardware gate.
 * SPDX-License-Identifier: MIT */
#define COBJMACROS
#include <windows.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ddraw.h>
#include <d3d.h>
extern HRESULT WINAPI ddraw_native_DirectDrawCreate(GUID *,IDirectDraw **,IUnknown *);
extern void d3d_scene_cost(void);
extern unsigned d3d_native_color_bits(void),d3d_native_presents(void),d3d_native_selected_presents(void);
extern void d3d_native_check_flip(unsigned,int),d3d_native_check_draw(int);
extern void d3d_native_swap_guard(void),d3d_native_lease(int),d3d_native_caps_only(void);
extern void d3d_native_start_scene(void),d3d_native_focus(int);
extern unsigned d3d_mode_w,d3d_mode_h;
#define CHECK(x) do { HRESULT result=(x); if(FAILED(result)) { fprintf(stderr,"D3D6 %s failed: %08x at %d\n",#x,(unsigned)result,__LINE__); assert(SUCCEEDED(result)); } } while(0)

struct tlvertex { float x,y,z,rhw; DWORD color; float u0,v0,u1,v1; };
#define TLVERTEX_FVF (D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX2)

static HRESULT CALLBACK enum_device(GUID *guid,char *description,char *name,
                                    D3DDEVICEDESC *hal,D3DDEVICEDESC *hel,void *context) {
    (void)description;(void)name;(void)hel;
    if(IsEqualGUID(guid,&IID_IDirect3DHALDevice) && (hal->dwFlags&D3DDD_DEVCAPS) &&
       (hal->dwDevCaps&D3DDEVCAPS_HWRASTERIZATION))
        *(int *)context=1;
    return D3DENUMRET_OK;
}
static WORD texel(unsigned x,unsigned y,unsigned seed) {
    return (WORD)((((x*7+seed)&31)<<11)|(((y*13+seed*3)&63)<<5)|((x^y^seed)&31));
}
static IDirectDrawSurface4 *texture(IDirectDraw4 *dd,unsigned seed) {
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,
        .dwWidth=16,.dwHeight=16,.ddsCaps={.dwCaps=DDSCAPS_TEXTURE,.dwCaps2=DDSCAPS2_TEXTUREMANAGE},
        .ddpfPixelFormat={.dwSize=sizeof(DDPIXELFORMAT),.dwFlags=DDPF_RGB,.dwRGBBitCount=16,
            .dwRBitMask=0xf800,.dwGBitMask=0x07e0,.dwBBitMask=0x001f}};
    IDirectDrawSurface4 *s;CHECK(IDirectDraw4_CreateSurface(dd,&desc,&s,NULL));
    DDSURFACEDESC2 lock={.dwSize=sizeof(lock)};
    CHECK(IDirectDrawSurface4_Lock(s,NULL,&lock,DDLOCK_WAIT|DDLOCK_WRITEONLY,NULL));
    for(unsigned y=0;y<16;y++)for(unsigned x=0;x<16;x++)
        ((WORD *)((BYTE *)lock.lpSurface+y*lock.lPitch))[x]=texel(x,y,seed);
    CHECK(IDirectDrawSurface4_Unlock(s,NULL));
    return s;
}
static void check_texture(IDirectDrawSurface4 *s,unsigned seed) {
    DDSURFACEDESC2 lock={.dwSize=sizeof(lock)};
    CHECK(IDirectDrawSurface4_Lock(s,NULL,&lock,DDLOCK_WAIT|DDLOCK_READONLY,NULL));
    for(unsigned y=0;y<16;y++)for(unsigned x=0;x<16;x++)
        assert(((WORD *)((BYTE *)lock.lpSurface+y*lock.lPitch))[x]==texel(x,y,seed));
    CHECK(IDirectDrawSurface4_Unlock(s,NULL));
}
static void draw(IDirect3DDevice3 *device,IDirect3DViewport3 *viewport,IDirect3DTexture2 *base,IDirect3DTexture2 *light,int two_stage) {
    float w=(float)d3d_mode_w,h=(float)d3d_mode_h;
    struct tlvertex quad[]={{0,0,.5f,1,0xffffffff,0,0,0,0},{w,0,.5f,1,0xffffffff,1,0,1,0},
        {0,h,.5f,1,0xffffffff,0,1,0,1},{w,h,.5f,1,0xffffffff,1,1,1,1}};
    D3DRECT all={.x1=0,.y1=0,.x2=(LONG)d3d_mode_w,.y2=(LONG)d3d_mode_h};
    CHECK(IDirect3DViewport3_Clear2(viewport,1,&all,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    CHECK(IDirect3DDevice3_BeginScene(device));
    CHECK(IDirect3DDevice3_SetTexture(device,0,base));
    CHECK(IDirect3DDevice3_SetTextureStageState(device,0,D3DTSS_TEXCOORDINDEX,0));
    CHECK(IDirect3DDevice3_SetTextureStageState(device,0,D3DTSS_COLOROP,D3DTOP_MODULATE));
    CHECK(IDirect3DDevice3_SetTextureStageState(device,0,D3DTSS_COLORARG1,D3DTA_TEXTURE));
    CHECK(IDirect3DDevice3_SetTextureStageState(device,0,D3DTSS_COLORARG2,D3DTA_DIFFUSE));
    CHECK(IDirect3DDevice3_SetTextureStageState(device,0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG2));
    CHECK(IDirect3DDevice3_SetTextureStageState(device,0,D3DTSS_ALPHAARG2,D3DTA_DIFFUSE));
    CHECK(IDirect3DDevice3_SetRenderState(device,D3DRENDERSTATE_ALPHABLENDENABLE,FALSE));
    CHECK(IDirect3DDevice3_SetRenderState(device,D3DRENDERSTATE_ZFUNC,D3DCMP_LESSEQUAL));
    if(two_stage) {
        CHECK(IDirect3DDevice3_SetTexture(device,1,light));
        CHECK(IDirect3DDevice3_SetTextureStageState(device,1,D3DTSS_TEXCOORDINDEX,1));
        CHECK(IDirect3DDevice3_SetTextureStageState(device,1,D3DTSS_COLOROP,D3DTOP_MODULATE));
        CHECK(IDirect3DDevice3_SetTextureStageState(device,1,D3DTSS_COLORARG1,D3DTA_TEXTURE));
        CHECK(IDirect3DDevice3_SetTextureStageState(device,1,D3DTSS_COLORARG2,D3DTA_CURRENT));
        CHECK(IDirect3DDevice3_SetTextureStageState(device,1,D3DTSS_ALPHAOP,D3DTOP_SELECTARG2));
        CHECK(IDirect3DDevice3_SetTextureStageState(device,1,D3DTSS_ALPHAARG2,D3DTA_CURRENT));
        DWORD passes=0;CHECK(IDirect3DDevice3_ValidateDevice(device,&passes));assert(passes==1);
        CHECK(IDirect3DDevice3_DrawPrimitive(device,D3DPT_TRIANGLESTRIP,TLVERTEX_FVF,quad,4,0));
        CHECK(IDirect3DDevice3_SetTextureStageState(device,1,D3DTSS_COLOROP,D3DTOP_DISABLE));
        CHECK(IDirect3DDevice3_SetTexture(device,1,NULL));
    } else {
        /* The single-texture-unit route: base pass, then the lightmap
         * multiplied into the frame buffer (DESTCOLOR * texture + 0). */
        CHECK(IDirect3DDevice3_SetTextureStageState(device,1,D3DTSS_COLOROP,D3DTOP_DISABLE));
        DWORD passes=0;CHECK(IDirect3DDevice3_ValidateDevice(device,&passes));assert(passes==1);
        CHECK(IDirect3DDevice3_DrawPrimitive(device,D3DPT_TRIANGLESTRIP,TLVERTEX_FVF,quad,4,0));
        CHECK(IDirect3DDevice3_SetTexture(device,0,light));
        CHECK(IDirect3DDevice3_SetTextureStageState(device,0,D3DTSS_TEXCOORDINDEX,1));
        CHECK(IDirect3DDevice3_SetTextureStageState(device,0,D3DTSS_COLOROP,D3DTOP_SELECTARG1));
        CHECK(IDirect3DDevice3_SetRenderState(device,D3DRENDERSTATE_ALPHABLENDENABLE,TRUE));
        CHECK(IDirect3DDevice3_SetRenderState(device,D3DRENDERSTATE_SRCBLEND,D3DBLEND_DESTCOLOR));
        CHECK(IDirect3DDevice3_SetRenderState(device,D3DRENDERSTATE_DESTBLEND,D3DBLEND_ZERO));
        CHECK(IDirect3DDevice3_SetRenderState(device,D3DRENDERSTATE_ZWRITEENABLE,FALSE));
        CHECK(IDirect3DDevice3_ValidateDevice(device,&passes));assert(passes==1);
        CHECK(IDirect3DDevice3_DrawPrimitive(device,D3DPT_TRIANGLESTRIP,TLVERTEX_FVF,quad,4,0));
        CHECK(IDirect3DDevice3_SetRenderState(device,D3DRENDERSTATE_ZWRITEENABLE,TRUE));
        CHECK(IDirect3DDevice3_SetRenderState(device,D3DRENDERSTATE_ALPHABLENDENABLE,FALSE));
    }
    CHECK(IDirect3DDevice3_EndScene(device));
}

void scene6(void) {
    IDirectDraw *dd1;IDirectDraw4 *dd;IDirect3D3 *d3d;IDirect3DDevice3 *device;IDirect3DViewport3 *viewport;
    IDirectDrawSurface4 *primary,*back,*depth;
    CHECK(ddraw_native_DirectDrawCreate(NULL,&dd1,NULL));
    CHECK(IDirectDraw_QueryInterface(dd1,&IID_IDirectDraw4,(void **)&dd));
    IDirectDraw_Release(dd1);
    CHECK(IDirectDraw4_QueryInterface(dd,&IID_IDirect3D3,(void **)&d3d));
    int hal=0;CHECK(IDirect3D3_EnumDevices(d3d,enum_device,&hal));
    assert(hal); /* the renderer list offers D3D only for a HAL device */
    d3d_native_caps_only(); /* enumeration opens no GPU client */
    CHECK(IDirectDraw4_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw4_SetDisplayMode(dd,d3d_mode_w,d3d_mode_h,d3d_native_color_bits(),0,0));
    DDSURFACEDESC2 desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_BACKBUFFERCOUNT,.dwBackBufferCount=1,
        .ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE|DDSCAPS_FLIP|DDSCAPS_COMPLEX|DDSCAPS_3DDEVICE}};
    CHECK(IDirectDraw4_CreateSurface(dd,&desc,&primary,NULL));
    DDSCAPS2 caps={.dwCaps=DDSCAPS_BACKBUFFER};
    CHECK(IDirectDrawSurface4_GetAttachedSurface(primary,&caps,&back));
    desc=(DDSURFACEDESC2){.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,
        .dwWidth=d3d_mode_w,.dwHeight=d3d_mode_h,.ddsCaps={.dwCaps=DDSCAPS_ZBUFFER},
        .ddpfPixelFormat={.dwSize=sizeof(DDPIXELFORMAT),.dwFlags=DDPF_ZBUFFER,.dwZBufferBitDepth=16,.dwZBitMask=0xffff}};
    CHECK(IDirectDraw4_CreateSurface(dd,&desc,&depth,NULL));
    CHECK(IDirectDrawSurface4_AddAttachedSurface(back,depth));
    CHECK(IDirect3D3_CreateDevice(d3d,&IID_IDirect3DHALDevice,back,&device,NULL));
    D3DDEVICEDESC hw={.dwSize=sizeof(hw)},sw={.dwSize=sizeof(sw)};
    CHECK(IDirect3DDevice3_GetCaps(device,&hw,&sw));
    printf("D3D6 HAL caps stages=%u textures=%u src=%08x dst=%08x zcmp=%08x\n",
        hw.wMaxTextureBlendStages,hw.wMaxSimultaneousTextures,(unsigned)hw.dpcTriCaps.dwSrcBlendCaps,
        (unsigned)hw.dpcTriCaps.dwDestBlendCaps,(unsigned)hw.dpcTriCaps.dwZCmpCaps);
    assert(hw.dpcTriCaps.dwSrcBlendCaps&D3DPBLENDCAPS_DESTCOLOR);
    assert(hw.dpcTriCaps.dwDestBlendCaps&D3DPBLENDCAPS_ZERO);
    CHECK(IDirect3D3_CreateViewport(d3d,&viewport,NULL));
    CHECK(IDirect3DDevice3_AddViewport(device,viewport));
    D3DVIEWPORT2 vp={.dwSize=sizeof(vp),.dwWidth=d3d_mode_w,.dwHeight=d3d_mode_h,
        .dvClipX=-1,.dvClipY=1,.dvClipWidth=2,.dvClipHeight=2,.dvMinZ=0,.dvMaxZ=1};
    CHECK(IDirect3DViewport3_SetViewport2(viewport,&vp));
    CHECK(IDirect3DDevice3_SetCurrentViewport(device,viewport));
    IDirectDrawSurface4 *base_surface=texture(dd,1),*light_surface=texture(dd,5);
    IDirect3DTexture2 *base,*light;
    CHECK(IDirectDrawSurface4_QueryInterface(base_surface,&IID_IDirect3DTexture2,(void **)&base));
    CHECK(IDirectDrawSurface4_QueryInterface(light_surface,&IID_IDirect3DTexture2,(void **)&light));
    d3d_native_swap_guard();
    d3d_native_start_scene();
    CHECK(IDirect3DDevice3_SetRenderState(device,D3DRENDERSTATE_ZENABLE,D3DZB_TRUE));
    CHECK(IDirect3DDevice3_SetRenderState(device,D3DRENDERSTATE_CULLMODE,D3DCULL_NONE));
    CHECK(IDirect3DDevice3_SetRenderState(device,D3DRENDERSTATE_SHADEMODE,D3DSHADE_GOURAUD));
    int two_stage=hw.wMaxSimultaneousTextures>=2;
    unsigned flip_count=0;
    for(unsigned frame=0;frame<6;frame++) {
        unsigned presented=d3d_native_presents();
        draw(device,viewport,base,light,two_stage && !(frame&1));
        d3d_scene_cost();
        d3d_native_check_draw(!(flip_count&1));
        assert(d3d_native_presents()==presented); /* nothing presented before Flip */
        unsigned before=d3d_native_selected_presents();
        CHECK(IDirectDrawSurface4_Flip(primary,NULL,DDFLIP_WAIT));
        assert(d3d_native_presents()==presented+1);
        d3d_native_check_flip(before,!(flip_count++&1));
    }
    /* Alt+Tab: the exclusive mode and the surfaces are lost, Flip is refused
     * without presenting; back in focus, RestoreAllSurfaces recovers and the
     * managed textures keep their contents. */
    unsigned before_loss=d3d_native_presents();
    d3d_native_lease(0);d3d_native_focus(0);
    assert(IDirectDraw4_TestCooperativeLevel(dd)==DDERR_NOEXCLUSIVEMODE);
    assert(IDirectDrawSurface4_IsLost(primary)==DDERR_SURFACELOST);
    assert(IDirectDrawSurface4_Flip(primary,NULL,DDFLIP_WAIT)==DDERR_SURFACELOST);
    assert(d3d_native_presents()==before_loss);
    d3d_native_lease(1);d3d_native_focus(1);
    CHECK(IDirectDraw4_TestCooperativeLevel(dd));
    CHECK(IDirectDraw4_RestoreAllSurfaces(dd));
    CHECK(IDirectDrawSurface4_IsLost(primary));CHECK(IDirectDrawSurface4_IsLost(back));
    check_texture(base_surface,1);check_texture(light_surface,5);
    for(unsigned frame=0;frame<2;frame++) {
        draw(device,viewport,base,light,two_stage && !frame);
        d3d_scene_cost();d3d_native_check_draw(!(flip_count&1));
        unsigned before=d3d_native_selected_presents();
        CHECK(IDirectDrawSurface4_Flip(primary,NULL,DDFLIP_WAIT));
        d3d_native_check_flip(before,!(flip_count++&1));
    }
    assert(d3d_native_presents()>before_loss);
    CHECK(IDirect3DDevice3_SetTexture(device,0,NULL));CHECK(IDirect3DDevice3_SetTexture(device,1,NULL));
    IDirect3DTexture2_Release(base);IDirect3DTexture2_Release(light);
    IDirectDrawSurface4_Release(base_surface);IDirectDrawSurface4_Release(light_surface);
    CHECK(IDirect3DDevice3_DeleteViewport(device,viewport));IDirect3DViewport3_Release(viewport);
    IDirect3DDevice3_Release(device);IDirectDrawSurface4_Release(depth);IDirectDrawSurface4_Release(back);
    IDirectDrawSurface4_Release(primary);IDirect3D3_Release(d3d);
    CHECK(IDirectDraw4_RestoreDisplayMode(dd));IDirectDraw4_Release(dd);
    printf("PASS Half-Life-class D3D6 %ux%ux%u: DirectDrawCreate/IDirectDraw4/IDirect3D3 HAL enumeration, "
           "flip chain with D16, %s lightmaps, %u Flips of the drawn plane, Alt+Tab loss and RestoreAllSurfaces\n",
           d3d_mode_w,d3d_mode_h,d3d_native_color_bits(),two_stage?"two-stage and two-pass":"two-pass",flip_count);
}
