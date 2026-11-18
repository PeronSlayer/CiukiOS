/* fx-d3dhl: Half-Life's software renderer and launcher mode set under the
 * ddraw-wined3d shim, through the complete Wine 9 DirectDraw -> WineD3D ->
 * production WGL/Mesa Savage. With the shim the whole hl.exe process uses
 * Wine's DirectDraw, so the 2D path must work too: DirectDrawCreate, the
 * exclusive full-screen mode set, a primary with one back buffer, then per
 * frame Lock/write/Unlock of the back buffer and Flip(DDFLIP_WAIT), Alt+Tab
 * loss and Restore. Gates: every Flip presents, Wine consumes no GL error,
 * the CPU-written frame reaches the GPU through texture uploads, never
 * through the DRM attachment transfer path. Packets, not pixels; no PE32.
 * SPDX-License-Identifier: MIT */
#define COBJMACROS
#include <windows.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ddraw.h>
extern HRESULT WINAPI ddraw_native_DirectDrawCreate(GUID *,IDirectDraw **,IUnknown *);
extern unsigned d3d_native_color_bits(void),d3d_native_presents(void),d3d_native_gl_errors(void);
extern unsigned d3d_native_attachment_bytes(void);
extern void d3d_native_lease(int),d3d_native_start_scene(void),d3d_native_focus(int);
extern unsigned d3d_mode_w,d3d_mode_h;
#define CHECK(x) do { HRESULT result=(x); if(FAILED(result)) { fprintf(stderr,"DD5 %s failed: %08x at %d\n",#x,(unsigned)result,__LINE__); assert(SUCCEEDED(result)); } } while(0)

static void paint(IDirectDrawSurface *s,unsigned frame) {
    DDSURFACEDESC lock={.dwSize=sizeof(lock)};
    CHECK(IDirectDrawSurface_Lock(s,NULL,&lock,DDLOCK_WAIT|DDLOCK_WRITEONLY,NULL));
    assert(lock.dwWidth==d3d_mode_w && lock.dwHeight==d3d_mode_h && lock.lpSurface);
    unsigned bytes=d3d_native_color_bits()/8;
    for(unsigned y=0;y<d3d_mode_h;y++) {
        BYTE *row=(BYTE *)lock.lpSurface+y*lock.lPitch;
        for(unsigned x=0;x<d3d_mode_w;x++) {
            DWORD v=(x*3+y*5+frame*17)*0x010101u;
            memcpy(row+x*bytes,&v,bytes);
        }
    }
    CHECK(IDirectDrawSurface_Unlock(s,NULL));
}

void scene5(void) {
    IDirectDraw *dd;IDirectDrawSurface *primary,*back;
    CHECK(ddraw_native_DirectDrawCreate(NULL,&dd,NULL));
    CHECK(IDirectDraw_SetCooperativeLevel(dd,(HWND)7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    CHECK(IDirectDraw_SetDisplayMode(dd,d3d_mode_w,d3d_mode_h,d3d_native_color_bits()));
    DDSURFACEDESC desc={.dwSize=sizeof(desc),.dwFlags=DDSD_CAPS|DDSD_BACKBUFFERCOUNT,.dwBackBufferCount=1,
        .ddsCaps={.dwCaps=DDSCAPS_PRIMARYSURFACE|DDSCAPS_FLIP|DDSCAPS_COMPLEX}};
    CHECK(IDirectDraw_CreateSurface(dd,&desc,&primary,NULL));
    DDSCAPS caps={.dwCaps=DDSCAPS_BACKBUFFER};
    CHECK(IDirectDrawSurface_GetAttachedSurface(primary,&caps,&back));
    d3d_native_start_scene();
    unsigned attachments=d3d_native_attachment_bytes();
    for(unsigned frame=0;frame<6;frame++) {
        unsigned presented=d3d_native_presents();
        paint(back,frame);
        CHECK(IDirectDrawSurface_Flip(primary,NULL,DDFLIP_WAIT));
        assert(d3d_native_presents()>presented);
    }
    unsigned before_loss=d3d_native_presents();
    d3d_native_lease(0);d3d_native_focus(0);
    assert(IDirectDrawSurface_IsLost(primary)==DDERR_SURFACELOST);
    assert(IDirectDrawSurface_Flip(primary,NULL,DDFLIP_WAIT)==DDERR_SURFACELOST);
    assert(d3d_native_presents()==before_loss);
    d3d_native_lease(1);d3d_native_focus(1);
    CHECK(IDirectDrawSurface_Restore(primary));
    for(unsigned frame=0;frame<2;frame++) {
        paint(back,frame+10);
        CHECK(IDirectDrawSurface_Flip(primary,NULL,DDFLIP_WAIT));
    }
    assert(d3d_native_presents()>before_loss);
    unsigned errors=d3d_native_gl_errors();
    printf("DD5 presents=%u gl_errors=%u attachment_bytes=%u\n",d3d_native_presents(),errors,
        d3d_native_attachment_bytes()-attachments);
    assert(!errors && d3d_native_attachment_bytes()==attachments);
    IDirectDrawSurface_Release(back);IDirectDrawSurface_Release(primary);
    CHECK(IDirectDraw_RestoreDisplayMode(dd));IDirectDraw_Release(dd);
    printf("PASS Half-Life software renderer under ddraw-wined3d %ux%ux%u: mode set, Lock/Unlock + Flip "
           "of 8 CPU frames, Alt+Tab loss and Restore, no GL error, no attachment transfer\n",
           d3d_mode_w,d3d_mode_h,d3d_native_color_bits());
}
