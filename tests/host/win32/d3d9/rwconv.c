/* fx-gtatexconv: GTA III's first-run texture conversion, its Direct3D 8
 * sequence on the complete upstream COM -> WineD3D -> production WGL/Mesa
 * family path (the fixture's DRM verifier; packets and counters, not
 * rasterized pixels).
 *
 * What the sequence is, and where it comes from:
 *  - the device: the T23's [win32] d3d-query CreateDevice record of GTA III
 *    (boot 193): adapter 0, D3DDEVTYPE_HAL, behaviour 0x50
 *    (HARDWARE_VERTEXPROCESSING | PUREDEVICE), 640x480 R5G6B5 back buffer,
 *    full screen, D3DSWAPEFFECT_FLIP, D16 automatic depth;
 *  - the format questions: CheckDeviceFormat(adapter format R5G6B5, usage 0,
 *    D3DRTYPE_TEXTURE) for the RenderWare raster formats (8888, 888, 1555,
 *    565, 4444, 555, the palette format P8 and DXT1), as the game's
 *    video-card check asks them (re3 TexRead.cpp CheckVideoCardCaps, read
 *    for behaviour only; the T23 answered P8 D3DERR_NOTAVAILABLE);
 *  - per texture of a dictionary: CreateTexture(w, h, levels, 0, format,
 *    D3DPOOL_MANAGED), then per level LockRect(level, NULL, 0), write,
 *    UnlockRect (librw d3d8.cpp readNativeTexture / d3d.cpp createTexture,
 *    the open reimplementation of RenderWare's D3D8 driver; a palettized
 *    raster on a device without P8 is created in a 32-bit format and written
 *    expanded); the dictionary written to TXD.IMG reads every level back with
 *    LockRect(level, NULL, D3DLOCK_READONLY) (writeNativeTexture); the
 *    dictionary is then released (CStreaming::RemoveTxd);
 *  - between dictionaries one progress frame (ConvertingTexturesScreen):
 *    Clear, BeginScene, the splash quad textured, untextured rectangles,
 *    EndScene, Present.
 * With --rwconv-draw every texture is also drawn once in its dictionary's
 * frame (what the menu and the game do with converted textures afterwards).
 * The check: every call succeeds, every level reads back what was written,
 * no GL error, no fallback, and the process heap and the texture memory the
 * device reports come back to their level after each released dictionary
 * (a texture the conversion cannot create or a leak that exhausts memory
 * partway would stop the game's conversion as the T23 trial showed).
 * Run: d3d_mesa_savage16 8 --mode=640x480 --rwconv. SPDX-License-Identifier: MIT */
#define COBJMACROS
#include <windows.h>
#include <assert.h>
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <d3d8.h>
extern IDirect3D8 *WINAPI d3d8_native_Direct3DCreate8(UINT);
#define CHECK(x) do { HRESULT result=(x); if(FAILED(result)) { fprintf(stderr,"RWCONV %s failed: %08x at %d\n",#x,(unsigned)result,__LINE__); assert(SUCCEEDED(result)); } } while(0)
extern unsigned d3d_native_color_bits(void),d3d_native_gl_errors(void),d3d_native_presents(void);
extern unsigned d3d_native_unit0_texture(unsigned char *,unsigned,unsigned *,unsigned *);
extern void d3d_scene_cost(void);
extern uint32_t gl_mesa_agp_bytes(void);
extern void d3d_native_lease(int),d3d_native_caps_only(void),d3d_native_start_scene(void);
extern unsigned d3d_mode_w,d3d_mode_h;
extern int d3d_rwconv_draw,d3d_rwstream;
extern const char *d3d_native_query_records(void); /* platform.c: d3d8/d3d9's d3d-query records */
struct rw_vertex { float x,y,z,rhw; DWORD color; float u,v; };
#define RW_FVF (D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1)
static void quad(IDirect3DDevice8 *device,float x0,float y0,float x1,float y1,DWORD color) {
    struct rw_vertex v[4]={{x0,y0,0,1,color,0,0},{x1,y0,0,1,color,1,0},{x0,y1,0,1,color,0,1},{x1,y1,0,1,color,1,1}};
    CHECK(IDirect3DDevice8_DrawPrimitiveUP(device,D3DPT_TRIANGLESTRIP,2,v,sizeof(*v)));
}
static unsigned bytes_per_block(D3DFORMAT f,unsigned *block) {
    *block=1;
    switch(f) {
    case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8: return 4;
    case D3DFMT_DXT1: *block=4; return 8;
    case D3DFMT_DXT3: case D3DFMT_DXT5: *block=4; return 16;
    default: return 2;
    }
}
/* Reserved test tag. DXT1 endpoints black < red, index 3 transparent,
 * index 1 red. The last 1x1 mip is opaque so zero fill cannot pass. */
#define RW_DXT1_ALPHA (~0u)
#define RW_DXT3_ALPHA (~1u)
#define RW_DXT5_ALPHA (~2u)
static BYTE texel(unsigned t,unsigned level,unsigned row,unsigned b) {
    static const BYTE alpha_block[8]={0,0,0,0xf8,0x57,0x55,0x55,0x55};
    /* Explicit nibbles (DXT3) and interpolated alpha (DXT5). */
    if(t==RW_DXT3_ALPHA || t==RW_DXT5_ALPHA) {
        static const BYTE explicit_alpha[8]={0xf0,0xff,0xff,0xff,0xff,0xff,0xff,0xff};
        static const BYTE interpolated[8]={255,0,1,0,0,0,0,0};
        static const BYTE red[8]={0,0xf8,0,0,0,0,0,0};
        if(b%16>=8) return b%16==14?(BYTE)level:red[b%8];
        if(level==6 && b==(t==RW_DXT3_ALPHA?0:2)) return t==RW_DXT3_ALPHA?0xff:0;
        return t==RW_DXT3_ALPHA?explicit_alpha[b%8]:interpolated[b%8];
    }
    if(t==RW_DXT1_ALPHA) {
        if(level==6 && b==4) return 0x55;
        return b%8==6?(BYTE)level:alpha_block[b%8];
    }
    return (BYTE)(t*31u+level*7u+row*13u+b*3u+(b>>5));
}
/* One RenderWare raster: the levels written as readNativeTexture writes them. */
static IDirect3DTexture8 *raster(IDirect3DDevice8 *device,unsigned t,unsigned w,unsigned h,unsigned levels,D3DFORMAT f) {
    IDirect3DTexture8 *texture=NULL;
    CHECK(IDirect3DDevice8_CreateTexture(device,w,h,levels,0,f,D3DPOOL_MANAGED,&texture));
    assert(IDirect3DTexture8_GetLevelCount(texture)==levels);
    for(unsigned l=0;l<levels;l++) {
        D3DSURFACE_DESC desc;CHECK(IDirect3DTexture8_GetLevelDesc(texture,l,&desc));
        assert(desc.Format==f && desc.Pool==D3DPOOL_MANAGED);
        unsigned block,unit=bytes_per_block(f,&block),rows=(desc.Height+block-1)/block,row=(desc.Width+block-1)/block*unit;
        D3DLOCKED_RECT lock;CHECK(IDirect3DTexture8_LockRect(texture,l,&lock,NULL,0));
        assert(lock.pBits && (unsigned)lock.Pitch>=row);
        for(unsigned y=0;y<rows;y++) for(unsigned b=0;b<row;b++) ((BYTE *)lock.pBits)[y*lock.Pitch+b]=texel(t,l,y,b);
        CHECK(IDirect3DTexture8_UnlockRect(texture,l));
    }
    return texture;
}
static unsigned read_back(IDirect3DTexture8 *texture,unsigned t,D3DFORMAT f) {
    unsigned wrong=0,levels=IDirect3DTexture8_GetLevelCount(texture);
    for(unsigned l=0;l<levels;l++) {
        D3DSURFACE_DESC desc;CHECK(IDirect3DTexture8_GetLevelDesc(texture,l,&desc));
        unsigned block,unit=bytes_per_block(f,&block),rows=(desc.Height+block-1)/block,row=(desc.Width+block-1)/block*unit;
        D3DLOCKED_RECT lock;CHECK(IDirect3DTexture8_LockRect(texture,l,&lock,NULL,D3DLOCK_READONLY));
        for(unsigned y=0;y<rows;y++) for(unsigned b=0;b<row;b++) wrong+=((BYTE *)lock.pBits)[y*lock.Pitch+b]!=texel(t,l,y,b);
        CHECK(IDirect3DTexture8_UnlockRect(texture,l));
    }
    return wrong;
}
static unsigned full_chain(unsigned w,unsigned h) { unsigned n=1; while(w>1 || h>1) { w=w>1?w/2:1; h=h>1?h/2:1; n++; } return n; }
/* Check the GL copy bound by the draw, separately from the CPU lock. */
static void check_stream_texture(unsigned frame) {
    unsigned side=frame==1?128:512,w,h;
    BYTE *rgba=malloc(side*side*4);
    assert(rgba);
    d3d_native_unit0_texture(rgba,side*side,&w,&h);
    assert(w==side && h==side);
    for(unsigned y=0;y<side;y++) for(unsigned x=0;x<side;x++) {
        const BYTE *p=rgba+4*(y*side+x);
        for(unsigned i=0;i<3;i++) {
            BYTE expected=frame==1?texel(71,0,y,4*x+2-i):0x59;
            assert((p[i]>>3)==(expected>>3));
        }
    }
    free(rgba);
}
static void progress_frame(IDirect3DDevice8 *device,IDirect3DTexture8 *splash,unsigned done,unsigned count,
                           IDirect3DTexture8 **drawn,unsigned ndrawn) {
    float w=(float)d3d_mode_w,h=(float)d3d_mode_h;
    CHECK(IDirect3DDevice8_Clear(device,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    CHECK(IDirect3DDevice8_BeginScene(device));
    CHECK(IDirect3DDevice8_SetTexture(device,0,(IDirect3DBaseTexture8 *)splash));
    quad(device,0,0,w,h,0xffffffffu);
    if(d3d_rwstream) check_stream_texture(done);
    for(unsigned i=0;i<ndrawn;i++) {
        CHECK(IDirect3DDevice8_SetTexture(device,0,(IDirect3DBaseTexture8 *)drawn[i]));
        float x=(float)(i%16)*w/16,y=(float)(i/16%8)*h/16;
        quad(device,x,y,x+w/16,y+h/16,0xffffffffu);
    }
    CHECK(IDirect3DDevice8_SetTexture(device,0,NULL));
    quad(device,w*200/640,h*240/448,w-w*200/640,h*248/448,0xff404040u);
    quad(device,w*200/640,h*240/448,w*200/640+(w-w*400/640)*done/count,h*248/448,0xffffd96au);
    CHECK(IDirect3DDevice8_EndScene(device));
    CHECK(IDirect3DDevice8_Present(device,NULL,NULL,NULL,NULL));
}
/* fx-gtamenu2. Keep the menu working set alive. Model a successful read of
 * 33 sectors followed by conversion of one 128x128 X8R8G8B8 raster. The
 * final sector represents dictionary overhead/padding. Retry the same
 * chunk on conversion failure, bounded so the old behaviour is observable. */
static void stream_dictionary(IDirect3DDevice8 *device) {
    enum { MENU=36, MAX_SMALL=16, SIDE=128, CHUNK=33*2048 };
    IDirect3DTexture8 *menu[MENU],*icons[MAX_SMALL],*entry=NULL;
    unsigned n=0,s=0,reads=0;
    UINT initial=IDirect3DDevice8_GetAvailableTextureMem(device);
    HRESULT hr=D3D_OK;
    for(;n<MENU;n++) {
        hr=IDirect3DDevice8_CreateTexture(device,512,512,1,0,D3DFMT_X8R8G8B8,D3DPOOL_MANAGED,&menu[n]);
        if(FAILED(hr)) break;
        D3DLOCKED_RECT lock;
        CHECK(IDirect3DTexture8_LockRect(menu[n],0,&lock,NULL,0));
        for(unsigned y=0;y<512;y++) memset((BYTE *)lock.pBits+y*lock.Pitch,0x59+n,512*4);
        CHECK(IDirect3DTexture8_UnlockRect(menu[n],0));
    }
    /* A failed 512 square can leave less than 1 MiB for smaller rasters. */
    for(;s<MAX_SMALL;s++) {
        hr=IDirect3DDevice8_CreateTexture(device,SIDE,SIDE,1,0,D3DFMT_X8R8G8B8,D3DPOOL_MANAGED,&icons[s]);
        if(FAILED(hr)) break;
    }
    BYTE chunk[CHUNK]={0};
    FILE *dictionary=tmpfile();
    assert(dictionary);
    for(unsigned y=0;y<SIDE;y++) for(unsigned b=0;b<SIDE*4;b++) chunk[y*SIDE*4+b]=texel(71,0,y,b);
    assert(fwrite(chunk,1,CHUNK,dictionary)==CHUNK && fputc(42,dictionary)==42);
    do {
        rewind(dictionary);
        assert(fread(chunk,1,CHUNK,dictionary)==CHUNK);
        reads++;
        hr=IDirect3DDevice8_CreateTexture(device,SIDE,SIDE,1,0,D3DFMT_X8R8G8B8,D3DPOOL_MANAGED,&entry);
    } while(hr==D3DERR_OUTOFVIDEOMEMORY && reads<3);
    printf("RWSTREAM initial=%u menu=%u small=%u chunk=%u reads=%u hr=%08x\n",
           initial,n,s,CHUNK,reads,(unsigned)hr);
    if(FAILED(hr)) {
        fprintf(stderr,"RWSTREAM menu=%u small=%u reads=%u hr=%08x records=%s\n",
                n,s,reads,(unsigned)hr,d3d_native_query_records());
    }
    assert(n==MENU && s==MAX_SMALL && reads==1 && hr==D3D_OK);
    assert(fgetc(dictionary)==42 && !fclose(dictionary));
    assert(initial==15532032u+(d3d_rwstream==1?16u<<20:0));
    assert(IDirect3DDevice8_GetAvailableTextureMem(device)==initial);
    D3DLOCKED_RECT lock;
    CHECK(IDirect3DTexture8_LockRect(entry,0,&lock,NULL,0));
    for(unsigned y=0;y<SIDE;y++) memcpy((BYTE *)lock.pBits+y*lock.Pitch,chunk+y*SIDE*4,SIDE*4);
    CHECK(IDirect3DTexture8_UnlockRect(entry,0));
    progress_frame(device,entry,1,2,menu,n);
    progress_frame(device,menu[0],2,2,&entry,1);
    d3d_scene_cost();
    assert(!read_back(entry,71,D3DFMT_X8R8G8B8));
    assert(!d3d_native_gl_errors() && !strstr(d3d_native_query_records(),"CreateTexture:"));
    assert(!IDirect3DTexture8_Release(entry));
    for(unsigned i=0;i<s;i++) assert(!IDirect3DTexture8_Release(icons[i]));
    for(unsigned i=0;i<n;i++) assert(!IDirect3DTexture8_Release(menu[i]));
    assert(IDirect3DDevice8_GetAvailableTextureMem(device)==initial);
    puts("PASS fx-gtamenu2 D3D8 dictionary loaded on first read and redrawn past the texture budget");
}
#include "rwframe.inc"
void rwconv8(void) {
    assert(d3d_native_color_bits()==16 && d3d_mode_w==640 && d3d_mode_h==480);
    d3d_native_lease(0);
    IDirect3D8 *d3d=d3d8_native_Direct3DCreate8(D3D_SDK_VERSION);assert(d3d);
    d3d_native_caps_only();
    static const struct { D3DFORMAT format; const char *name; HRESULT expect; } questions[]={
        {D3DFMT_A8R8G8B8,"8888",D3D_OK},{D3DFMT_X8R8G8B8,"888",D3D_OK},{D3DFMT_A1R5G5B5,"1555",D3D_OK},
        {D3DFMT_R5G6B5,"565",D3D_OK},{D3DFMT_A4R4G4B4,"4444",D3D_OK},{D3DFMT_X1R5G5B5,"555",D3D_OK},
        {D3DFMT_P8,"PAL8",D3DERR_NOTAVAILABLE},{D3DFMT_DXT1,"DXT1",D3D_OK},{D3DFMT_DXT3,"DXT3",D3D_OK}};
    for(unsigned i=0;i<sizeof(questions)/sizeof(*questions);i++) {
        HRESULT hr=IDirect3D8_CheckDeviceFormat(d3d,0,D3DDEVTYPE_HAL,D3DFMT_R5G6B5,0,D3DRTYPE_TEXTURE,questions[i].format);
        printf("RWCONV CheckDeviceFormat raster=%s format=%u hr=%08x\n",questions[i].name,(unsigned)questions[i].format,(unsigned)hr);
        assert(hr==questions[i].expect);
    }
    d3d_native_lease(1);
    D3DPRESENT_PARAMETERS pp={.BackBufferWidth=640,.BackBufferHeight=480,.BackBufferFormat=D3DFMT_R5G6B5,.BackBufferCount=1,
        .SwapEffect=D3DSWAPEFFECT_FLIP,.hDeviceWindow=(HWND)7,.Windowed=FALSE,.EnableAutoDepthStencil=TRUE,
        .AutoDepthStencilFormat=D3DFMT_D16};
    IDirect3DDevice8 *device;
    CHECK(IDirect3D8_CreateDevice(d3d,0,D3DDEVTYPE_HAL,(HWND)7,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_PUREDEVICE,&pp,&device));
    d3d_native_start_scene();
    CHECK(IDirect3DDevice8_SetVertexShader(device,RW_FVF));
    CHECK(IDirect3DDevice8_SetRenderState(device,D3DRS_LIGHTING,FALSE));
    CHECK(IDirect3DDevice8_SetRenderState(device,D3DRS_CULLMODE,D3DCULL_NONE));
    CHECK(IDirect3DDevice8_SetRenderState(device,D3DRS_ZENABLE,D3DZB_FALSE));
    CHECK(IDirect3DDevice8_SetTextureStageState(device,0,D3DTSS_ADDRESSU,D3DTADDRESS_CLAMP));
    CHECK(IDirect3DDevice8_SetTextureStageState(device,0,D3DTSS_ADDRESSV,D3DTADDRESS_CLAMP));
    if(d3d_rwstream) {
        /* librw d3ddevice.cpp initializes stage-zero alpha modulation.
         * Savage can represent this colour and alpha pair in GL_MODULATE. */
        CHECK(IDirect3DDevice8_SetTextureStageState(device,0,D3DTSS_ALPHAOP,D3DTOP_MODULATE));
        if(d3d_rwframe) {
            assert(rw_measure);
            frame_textures(device);
            indexed_frame(device,0);
            indexed_frame(device,1);
            CHECK(IDirect3DDevice8_SetRenderState(device,D3DRS_LIGHTING,TRUE));
            CHECK(IDirect3DDevice8_SetRenderState(device,D3DRS_AMBIENT,0xffffffff));
            CHECK(IDirect3DDevice8_SetRenderState(device,D3DRS_AMBIENTMATERIALSOURCE,D3DMCS_COLOR1));
            indexed_frame(device,2);
            indexed_frame(device,3);
        } else stream_dictionary(device);
        assert(!IDirect3DDevice8_Release(device));
        IDirect3D8_Release(d3d);
        assert(!gl_mesa_agp_bytes());
        return;
    }
    IDirect3DTexture8 *splash=raster(device,999,512,512,1,D3DFMT_X8R8G8B8);
    /* The dictionaries: the RenderWare raster formats the T23 accepts, square
     * and oblong power-of-two sizes from 8 to 512, single level and full mip
     * chains, a palettized raster expanded to 8888 or 888. */
    static const D3DFORMAT formats[]={D3DFMT_A8R8G8B8,D3DFMT_X8R8G8B8,D3DFMT_A1R5G5B5,D3DFMT_R5G6B5,D3DFMT_A4R4G4B4,
                                      D3DFMT_X1R5G5B5,D3DFMT_DXT1,D3DFMT_DXT3};
    enum { DICTIONARIES=160, PER=24 };
    UINT memory0=IDirect3DDevice8_GetAvailableTextureMem(device);
    struct mallinfo2 heap0={0};
    size_t heap_max=0;
    unsigned created=0,levels_total=0,wrong=0,presents0=d3d_native_presents();
    for(unsigned d=0;d<DICTIONARIES;d++) {
        IDirect3DTexture8 *textures[PER];D3DFORMAT used[PER];
        progress_frame(device,splash,d,DICTIONARIES,NULL,0);
        for(unsigned i=0;i<PER;i++) {
            unsigned t=d*PER+i,ws=3+(t*7u)%7u,hs=3+(t*5u+(t>>3))%7u;      /* 8..512 */
            unsigned w=1u<<ws,h=1u<<hs,levels=t%3==0?full_chain(w,h):1;
            used[i]=formats[(t*3u+d)%(sizeof(formats)/sizeof(*formats))];
            textures[i]=raster(device,t,w,h,levels,used[i]);
            created++;levels_total+=levels;
        }
        if(d3d_rwconv_draw) progress_frame(device,splash,d,DICTIONARIES,textures,PER);
        for(unsigned i=0;i<PER;i++) wrong+=read_back(textures[i],d*PER+i,used[i]);
        for(unsigned i=0;i<PER;i++) assert(!IDirect3DTexture8_Release(textures[i]));
        struct mallinfo2 heap=mallinfo2();
        if(d==1) heap0=heap;
        if(d>1 && heap.uordblks>heap_max) heap_max=heap.uordblks;
        assert(IDirect3DDevice8_GetAvailableTextureMem(device)==memory0);
    }
    progress_frame(device,splash,DICTIONARIES,DICTIONARIES,NULL,0);
    printf("RWCONV dictionaries=%u textures=%u levels=%u wrong_bytes=%u presents=%u gl_errors=%u heap_after_2=%zu heap_max=%zu texture_mem=%u draw=%d\n",
           DICTIONARIES,created,levels_total,wrong,d3d_native_presents()-presents0,d3d_native_gl_errors(),
           heap0.uordblks,heap_max,(unsigned)memory0,d3d_rwconv_draw);
    assert(!wrong && !d3d_native_gl_errors());
    assert(d3d_native_presents()-presents0==DICTIONARIES+1+(d3d_rwconv_draw?DICTIONARIES:0));
    /* A leak of one dictionary's textures (PER textures, at least 8 KB of
     * texels on average) per dictionary would add about 1.3 MB here. */
    assert(heap_max<=heap0.uordblks+256u*1024u);
    /* The conversion sent no device-failure record (fx-gtatexconv: d3d8
     * device.c and texture.c record failed CreateTexture, LockRect,
     * BeginScene, Present and Reset calls and a TestCooperativeLevel that is
     * not D3D_OK). Then three failures the API defines, each recorded once
     * with its arguments: a palettized texture the adapter refused, a lock
     * of a level the texture does not have, a nested BeginScene. */
    static const char *const device_calls[]={"CreateTexture:","LockRect:","BeginScene:","Present:","Reset:","TestCooperativeLevel:"};
    for(unsigned i=0;i<sizeof(device_calls)/sizeof(*device_calls);i++) assert(!strstr(d3d_native_query_records(),device_calls[i]));
    IDirect3DTexture8 *refused=(IDirect3DTexture8 *)1;
    HRESULT p8=IDirect3DDevice8_CreateTexture(device,64,32,1,0,D3DFMT_P8,D3DPOOL_MANAGED,&refused);
    HRESULT again=IDirect3DDevice8_CreateTexture(device,64,32,1,0,D3DFMT_P8,D3DPOOL_MANAGED,&refused);
    assert(FAILED(p8) && again==p8 && !refused);
    IDirect3DTexture8 *one;D3DLOCKED_RECT lock;
    CHECK(IDirect3DDevice8_CreateTexture(device,8,8,1,0,D3DFMT_A1R5G5B5,D3DPOOL_MANAGED,&one));
    HRESULT level=IDirect3DTexture8_LockRect(one,3,&lock,NULL,D3DLOCK_READONLY);
    assert(level==D3DERR_INVALIDCALL);
    assert(!IDirect3DTexture8_Release(one));
    CHECK(IDirect3DDevice8_BeginScene(device));
    HRESULT nested=IDirect3DDevice8_BeginScene(device);
    assert(nested==D3DERR_INVALIDCALL);
    CHECK(IDirect3DDevice8_EndScene(device));
    char want[3][160];
    snprintf(want[0],sizeof(want[0]),"d3d8.dll CreateTexture:0:400020:1:29:%x:0:1:0:0;",(unsigned)p8);
    snprintf(want[1],sizeof(want[1]),"d3d8.dll LockRect:0:3:10:0:%x:0:0:0:0;",(unsigned)level);
    snprintf(want[2],sizeof(want[2]),"d3d8.dll BeginScene:0:0:0:0:%x:0:0:0:0;",(unsigned)nested);
    for(unsigned i=0;i<3;i++) {
        const char *at=strstr(d3d_native_query_records(),want[i]);
        printf("RWCONV device record %s %s\n",want[i],at?"present":"MISSING");
        assert(at && !strstr(at+1,want[i]));
    }
    assert(!IDirect3DTexture8_Release(splash));
    assert(!IDirect3DDevice8_Release(device));
    IDirect3D8_Release(d3d);
    printf("PASS fx-gtatexconv RenderWare conversion sequence on D3D8: %u managed textures created, written, read back and released, "
           "no GL error, heap and texture memory steady, no device-failure record\n",created);
    puts("PASS fx-gtatexconv d3d8 device-failure records: CreateTexture, LockRect and BeginScene failures once each with their arguments");
}
