/* SPDX-License-Identifier: MIT
 * Synthetic geometry and textures, same D3D8 device and local heap as rwstream-local.
 * Only the SuperSavage boundary decodes these registers. */
#include <time.h>
#include "rwframe.h"
extern unsigned d3d_native_unit0_level(unsigned,unsigned char *,unsigned,unsigned *,unsigned *);
extern const char *d3d_native_texenv_records(void); /* fx-gtatexenv */

static void check_compressed_chain(unsigned tag) {
    BYTE rgba[64*32*4];
    /* SuperSavage packs the three smallest levels into four blocks.
     * The preceding four images occupy 16x8, 8x4, 4x2 and 2x2 blocks. */
    const unsigned block=tag==RW_DXT1_ALPHA?8:16;
    const BYTE *card=rw_local_texture((128+32+8+4+4)*block);
    for(unsigned level=0;level<7;level++) {
        unsigned w,h;
        d3d_native_unit0_level(level,rgba,64*32,&w,&h);
        assert(w==(64u>>level) && h==(level==6?1:32u>>level));
        if(level==6) assert(rgba[0]>=248 && !rgba[1] && !rgba[2] && rgba[3]==255);
        else assert(!rgba[3]);
        if(w>=2) assert(rgba[4]>=248 && !rgba[5] && !rgba[6] && rgba[7]==255);
        if(level>=4) {
            unsigned index=172+(unsigned[]){0,2,3}[level-4];
            for(unsigned b=0;b<block;b++) assert(card[index*block+b]==texel(tag,level,0,b));
        }
    }
}

static void check_lod(IDirect3DDevice8 *device,unsigned level) {
    struct rw_metrics sample;
    quad(device,80,40,360,144,0xffcb8040);
    rw_measure(&sample);
    assert(rw_base_level()==level);
    assert((sample.desc&0xff)==0x56-0x11*level);
    assert(((sample.control>>12)&15)==6-level);
}

static void frame_textures(IDirect3DDevice8 *device) {
    static const struct { D3DFORMAT format; unsigned savage; } formats[]={
        {D3DFMT_X8R8G8B8,3},{D3DFMT_A8R8G8B8,3},{D3DFMT_R5G6B5,6},
        {D3DFMT_A1R5G5B5,4},{D3DFMT_DXT1,0},{D3DFMT_DXT3,8},{D3DFMT_DXT5,9}};
    /* Rejected alpha -> supported alpha with no rebind. Then change
     * only an alpha consumer while the default pair stays selected.
     * fx-gtatexenv: the rejected pair (MODULATE colour, SELECTARG1 alpha
     * with an alpha consumer: RenderWare's alpha sprites) keeps its texture
     * with GL_MODULATE (Savage ModulateAlpha), as every other pass does;
     * before, it drew the diffuse colour alone (GTA III's white menu
     * rectangles, trial upd14m). */
    static const struct { DWORD alpha; BOOL test,blend,rejected; } passes[]={
        {D3DTOP_SELECTARG1,TRUE,FALSE,TRUE}, {D3DTOP_MODULATE,TRUE,FALSE,FALSE},
        {D3DTOP_MODULATE,FALSE,FALSE,FALSE}, {D3DTOP_SELECTARG1,FALSE,FALSE,FALSE},
        {D3DTOP_SELECTARG1,TRUE,FALSE,TRUE}, {D3DTOP_SELECTARG1,FALSE,FALSE,FALSE},
        {D3DTOP_SELECTARG1,FALSE,TRUE,TRUE}, {D3DTOP_MODULATE,FALSE,TRUE,FALSE}};
    CHECK(IDirect3DDevice8_SetTextureStageState(device,0,D3DTSS_MIPFILTER,D3DTEXF_LINEAR));
    CHECK(IDirect3DDevice8_BeginScene(device));
    for(unsigned i=0;i<sizeof(formats)/sizeof(*formats);i++) {
        D3DFORMAT f=formats[i].format;
        unsigned tag=f==D3DFMT_DXT1?RW_DXT1_ALPHA:f==D3DFMT_DXT3?RW_DXT3_ALPHA:
                f==D3DFMT_DXT5?RW_DXT5_ALPHA:31+i;
        IDirect3DTexture8 *tex=raster(device,tag,64,32,7,f);
        CHECK(IDirect3DDevice8_SetTexture(device,0,(IDirect3DBaseTexture8 *)tex));
        for(unsigned pass=0;pass<sizeof(passes)/sizeof(*passes);pass++) {
            struct rw_metrics before,after;
            CHECK(IDirect3DDevice8_SetTextureStageState(device,0,D3DTSS_ALPHAOP,passes[pass].alpha));
            CHECK(IDirect3DDevice8_SetRenderState(device,D3DRS_ALPHATESTENABLE,passes[pass].test));
            CHECK(IDirect3DDevice8_SetRenderState(device,D3DRS_ALPHABLENDENABLE,passes[pass].blend));
            rw_measure(&before);
            quad(device,80,40,360,144,0xffcb8040);
            rw_measure(&after);
            assert(after.packets==before.packets+1 && after.textured==before.textured+1);
            assert(after.enabled==before.enabled+1 && after.disabled==before.disabled);
            if(passes[pass].rejected) {
                /* wined3d's rejection record (once per tuple) names the
                 * environment drawn: GL_MODULATE (0x2100), not 0. */
                char head[96];
                snprintf(head,sizeof(head),"00000000:00000004:00000002:00000001:00000002:00000002:00000001:%08x:",(unsigned)f);
                const char *record=strstr(d3d_native_texenv_records(),head);
                assert(record && !strncmp(record+14*9,"00002100;",9));
            }
            assert((after.desc&0xfff)==(formats[i].savage<<8|0x56)); /* log2 64x32 */
            assert((after.control&0xf004)==0x6004 && after.blend==0x00110011); /* mip 6, ModulateAlpha */
            if(!pass) {
                assert(after.uploaded>before.uploaded);
                if(tag>=RW_DXT5_ALPHA) check_compressed_chain(tag);
            } else assert(after.uploaded==before.uploaded);
        }
        assert(!read_back(tex,tag,f));
        if(f==D3DFMT_A8R8G8B8) {
            /* SetLOD mutates the bound managed texture in place. Both
             * that and an explicit sampler change must bypass reuse. */
            assert(rw_base_level && !rw_base_level());
            struct rw_metrics a,b;
            rw_measure(&a);
            assert(!IDirect3DTexture8_SetLOD(tex,2));
            check_lod(device,2);
            assert(IDirect3DTexture8_SetLOD(tex,0)==2);
            check_lod(device,0);
            CHECK(IDirect3DDevice8_SetTextureStageState(device,0,D3DTSS_MAXMIPLEVEL,1));
            check_lod(device,1);
            CHECK(IDirect3DDevice8_SetTextureStageState(device,0,D3DTSS_MAXMIPLEVEL,0));
            check_lod(device,0);
            CHECK(IDirect3DDevice8_SetTextureStageState(device,0,D3DTSS_MIPFILTER,D3DTEXF_NONE));
            quad(device,80,40,360,144,0xffcb8040);
            rw_measure(&b);
            assert(b.parameters>=a.parameters+5 && b.parameters-a.parameters==b.nonalloc-a.nonalloc);
            CHECK(IDirect3DDevice8_SetTextureStageState(device,0,D3DTSS_MIPFILTER,D3DTEXF_LINEAR));
            check_lod(device,0);
            rw_measure(&a);
            assert(a.parameters==b.parameters+1 && a.uploaded>b.uploaded);
        }
        CHECK(IDirect3DDevice8_SetTexture(device,0,NULL));
        IDirect3DTexture8_Release(tex);
    }
    CHECK(IDirect3DDevice8_EndScene(device));
    CHECK(IDirect3DDevice8_SetRenderState(device,D3DRS_ALPHABLENDENABLE,FALSE));
    puts("PASS legacy sampler transitions, seven formats and DXT1/3/5 alpha mips");
}

static void indexed_frame(IDirect3DDevice8 *device,unsigned variant) {
    /* Compare the same geometry with a resident set and an oversized
     * dictionary. Only the fixture chooses the texture order. */
    int dynamic=variant!=0,pressure=variant==3;
    unsigned cold=0,grouped=0;
    enum { DRAWS=384, VERTICES=48, INDICES=72, GROUPS=64, TEXTURES=16 };
    struct vertex { float x,y,z,nx,ny,nz; DWORD color; float u,v; };
    const DWORD fvf=D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1;
    IDirect3DTexture8 *tex[TEXTURES];
    IDirect3DVertexBuffer8 *vb;
    IDirect3DIndexBuffer8 *ib;
    BYTE *data;
    CHECK(IDirect3DDevice8_CreateVertexBuffer(device,sizeof(struct vertex)*VERTICES*GROUPS,
        D3DUSAGE_WRITEONLY|(dynamic?D3DUSAGE_DYNAMIC:0),fvf,D3DPOOL_DEFAULT,&vb));
    CHECK(IDirect3DDevice8_CreateIndexBuffer(device,INDICES*sizeof(WORD),D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&ib));
    CHECK(IDirect3DIndexBuffer8_Lock(ib,0,0,&data,0));
    for(unsigned i=0;i<INDICES;i++) ((WORD *)data)[i]=(WORD)(i/6*4+(unsigned[]){0,1,2,2,1,3}[i%6]);
    CHECK(IDirect3DIndexBuffer8_Unlock(ib));
    CHECK(IDirect3DVertexBuffer8_Lock(vb,0,0,&data,dynamic?D3DLOCK_DISCARD:0));
    for(unsigned i=0;i<VERTICES*GROUPS;i++) {
        float x=(i&1)?0.5f:-0.5f,y=(i&2)?0.5f:-0.5f;
        ((struct vertex *)data)[i]=(struct vertex){x,y,0.5f,0,0,1,0xffcb8040,x+0.5f,y+0.5f};
    }
    CHECK(IDirect3DVertexBuffer8_Unlock(vb));
    for(unsigned i=0;i<TEXTURES;i++)
        tex[i]=pressure?raster(device,i,512,512,10,D3DFMT_A8R8G8B8):
                raster(device,i,128,128,8,i%2?D3DFMT_DXT1:D3DFMT_A8R8G8B8);
    CHECK(IDirect3DDevice8_SetVertexShader(device,fvf));
    CHECK(IDirect3DDevice8_SetStreamSource(device,0,vb,sizeof(struct vertex)));
    if(variant==1) {
        struct rw_metrics before,after;
        IDirect3DIndexBuffer8 *wide;
        CHECK(IDirect3DDevice8_CreateIndexBuffer(device,3*sizeof(WORD),D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&wide));
        CHECK(IDirect3DIndexBuffer8_Lock(wide,0,0,&data,0));
        memcpy(data,(WORD[]){0,1,3071},3*sizeof(WORD));
        CHECK(IDirect3DIndexBuffer8_Unlock(wide));
        CHECK(IDirect3DDevice8_SetIndices(device,wide,0));
        CHECK(IDirect3DDevice8_SetTexture(device,0,(IDirect3DBaseTexture8 *)tex[0]));
        rw_measure(&before);
        CHECK(IDirect3DDevice8_BeginScene(device));
        CHECK(IDirect3DDevice8_DrawIndexedPrimitive(device,D3DPT_TRIANGLELIST,0,3072,0,1));
        CHECK(IDirect3DDevice8_EndScene(device));
        rw_measure(&after);
        assert(after.elements==before.elements+1 && after.packets==before.packets+1);
        assert(after.diffuse==0xffcb8040);
        CHECK(IDirect3DDevice8_SetIndices(device,NULL,0));
        assert(!IDirect3DIndexBuffer8_Release(wide));
        puts("PASS D3D8 split indexed BGRA 0..3071");
    }
    D3DMATERIAL8 mat={.Diffuse={1,1,1,1},.Ambient={1,1,1,1}};
    for(unsigned frame=0;frame<4;frame++) {
        struct rw_metrics before,after;
        rw_measure(&before);
        rw.pressure_start=before.packets;
        rw.draws_per_texture=pressure?(frame<2?DRAWS/TEXTURES:2):0;
        clock_t start=clock();
        CHECK(IDirect3DDevice8_Clear(device,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
        CHECK(IDirect3DDevice8_BeginScene(device));
        for(unsigned i=0;i<DRAWS;i++) {
            CHECK(IDirect3DDevice8_SetMaterial(device,&mat));
            CHECK(IDirect3DDevice8_SetIndices(device,ib,(i%GROUPS)*VERTICES));
            unsigned index=pressure && frame<2?i/(DRAWS/TEXTURES):(i/2)%TEXTURES;
            CHECK(IDirect3DDevice8_SetTexture(device,0,(IDirect3DBaseTexture8 *)tex[index]));
            CHECK(IDirect3DDevice8_DrawIndexedPrimitive(device,D3DPT_TRIANGLELIST,0,VERTICES,0,INDICES/3));
        }
        CHECK(IDirect3DDevice8_EndScene(device));
        rw.ms+=1000; /* Drive both real reporting paths without wall-clock sleeps. */
        CHECK(IDirect3DDevice8_Present(device,NULL,NULL,NULL,NULL));
        clock_t elapsed=clock()-start;
        rw_measure(&after);
        rw.draws_per_texture=0;
        printf("RWFRAME variant=%u frame=%u draws=%u begin=%u elements=%u exchanges=%u queued=%u display=%u upload=%u "
               "packets=%u textured=%u triangles=%u loads=%u samplers=%u tables=%u malloc=%u diffuse=%08x cpu_us=%.0f\n",
            variant,frame,DRAWS,after.begin-before.begin,after.elements-before.elements,
            after.exchanges-before.exchanges,after.queued-before.queued,after.display_queries-before.display_queries,after.uploaded-before.uploaded,
            after.packets-before.packets,after.textured-before.textured,after.triangles-before.triangles,
            after.loads-before.loads,after.samplers-before.samplers,after.tables-before.tables,
            after.allocations-before.allocations,after.diffuse,(double)elapsed*1000000/CLOCKS_PER_SEC);
        assert(after.begin==before.begin && after.elements-before.elements==DRAWS);
        assert(after.textured-before.textured==DRAWS && after.triangles-before.triangles==DRAWS*INDICES/3);
        assert(after.diffuse==0xffcb8040);
        assert(after.enabled-before.enabled==DRAWS && after.disabled==before.disabled);
        if(pressure) {
            assert(after.used && after.largest && after.lru+after.mru>before.lru+before.mru);
            if(frame==3) assert(after.mru>before.mru);
            unsigned bytes=after.uploaded-before.uploaded;
            if(!frame) {
                cold=bytes;
                assert(cold>13037568);
            } else if(frame==1) {
                grouped=bytes;
                assert(grouped && grouped<cold);
            } else {
                /* Strict LRU reloaded all 16 chains twelve times here.
                 * Bound both the bytes and worker records below that. */
                assert(bytes>grouped && bytes<=cold*8);
                assert(after.queued-before.queued<=8*TEXTURES*6+1);
            }
        } else if(frame) {
            assert(after.uploaded==before.uploaded && after.exchanges-before.exchanges<32);
            assert(after.queued-before.queued==1 && after.display_queries==before.display_queries);
            assert(after.loads-before.loads<=2*DRAWS && after.samplers==before.samplers);
            assert(after.tables-before.tables<=2*DRAWS);
            assert(after.allocations-before.allocations<DRAWS);
        }
    }
    d3d_scene_cost();
    CHECK(IDirect3DDevice8_SetTexture(device,0,NULL));
    CHECK(IDirect3DDevice8_SetIndices(device,NULL,0));
    CHECK(IDirect3DDevice8_SetStreamSource(device,0,NULL,0));
    for(unsigned i=0;i<TEXTURES;i++) assert(!IDirect3DTexture8_Release(tex[i]));
    assert(!IDirect3DVertexBuffer8_Release(vb));
    assert(!IDirect3DIndexBuffer8_Release(ib));
}
