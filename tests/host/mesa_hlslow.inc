/* SPDX-License-Identifier: MIT
 * Synthetic lightmap traffic through Mesa, the Linux verifier and an
 * independent packet decoder. The sink separates submission from retirement
 * like mesa_mock.h. CPU samples exclude real PCI, scheduling and GPU time. */
#include <time.h>
struct light_frame {
    struct mock m;
    unsigned uploads,bytes,idles,waits,controls,upload_waits,tail_waits;
    uint64_t control_ns,upload_ns;
    unsigned char *card;
};
static uint64_t light_ns(void) {
    struct timespec t;
    assert(!clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t));
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
static int light_control(void *ctx,unsigned cmd,void *arg,size_t bytes) {
    struct light_frame *f=ctx;
    f->controls++;
    if(cmd==DRM_SAVAGE_BCI_EVENT_EMIT && ((drm_savage_event_emit_t *)arg)->flags) f->idles++;
    if(cmd==DRM_SAVAGE_BCI_EVENT_WAIT) f->waits++;
    uint64_t start=light_ns();
    int e=control(ctx,cmd,arg,bytes);
    f->control_ns+=light_ns()-start;
    return e;
}
static int light_upload(void *ctx,uint32_t offset,const void *data,uint32_t bytes) {
    struct light_frame *f=ctx;
    uint64_t start=light_ns();
    assert(offset>=0x600000 && bytes && offset<=0x1000000-bytes);
    uint64_t ticket=0;
    assert(!mesa_drm_texture_ticket(f->m.drm,false,offset-0x600000,bytes,&ticket));
    if(ticket>f->m.completed_ticket && ticket==async_tail(ctx)) f->tail_waits++;
    unsigned waits=f->m.completion_waits;
    assert(!async_wait(ctx,ticket));
    f->upload_waits+=f->m.completion_waits-waits;
    f->uploads++; f->bytes+=bytes;
    memcpy(f->card+offset,data,bytes);
    f->upload_ns+=light_ns()-start;
    return 0;
}
static void light_surface(void) {
    static const GLfloat corners[][2]={{.25f,0},{.75f,0},{1,.25f},{1,.5f},{.875f,.75f},{.75f,1},{.25f,1},{0,.75f},{0,.5f},{.125f,.25f}};
    glBegin(GL_POLYGON);
    for(unsigned i=0;i<10;i++) {
        float x=corners[i][0],y=corners[i][1];
        glTexCoord2f(x,y);
        glVertex3f(x-.5f,y-.5f,0);
    }
    glEnd();
}
static void light_texels(const struct light_frame *f,unsigned chip,uint32_t base,
                         const uint16_t expected[128][256]) {
    /* Independent raw 16-bit layout: 64x16 tiles, row-major subtiles.
     * The older chips use 4x8 subtiles; SuperSavage uses 8x8. */
    unsigned sub=chip<=3 ? 4 : 8;
    for(unsigned y=0;y<128;y++) for(unsigned x=0;x<256;x++) {
        unsigned tile=(y/16)*4+x/64,st=(y%16/8)*(64/sub)+(x%64/sub);
        unsigned at=base+tile*2048+st*sub*16+(y%8)*sub*2+(x%sub)*2;
        uint16_t value; memcpy(&value,f->card+at,2);
        assert(value==expected[y][x]);
    }
}
static void light_sparse(struct light_frame *f,unsigned chip,GLuint texture) {
    static uint32_t pixels[256*128];static uint16_t expected[128][256];
    memset(pixels,0x11,sizeof(pixels));memset(expected,0x11,sizeof(expected));
    glBindTexture(GL_TEXTURE_2D,texture);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA4,256,128,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    light_surface();glFinish();
    unsigned reg=chip<=2 ? 0x1a : 0x22;
    uint32_t base=f->m.state[reg]&~7u;
    light_texels(f,chip,base,expected);
    const unsigned rect[][5]={{192,112,16,16,1},{60,12,16,16,4},{0,32,256,16,4}};
    for(unsigned i=0;i<3;i++) {
        unsigned x=rect[i][0],y=rect[i][1],w=rect[i][2],h=rect[i][3];
        memset(pixels,0x22*(i+1),sizeof(pixels));
        unsigned bytes=f->bytes;
        glTexSubImage2D(GL_TEXTURE_2D,0,x,y,w,h,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
        light_surface();glFinish();
        assert(f->bytes-bytes==rect[i][4]*2048);
        for(unsigned row=y;row<y+h;row++) for(unsigned col=x;col<x+w;col++) expected[row][col]=(uint16_t)(0x2222*(i+1));
        light_texels(f,chip,base,expected);
    }
    /* Two disjoint changes before the draw keep both bits; bit 31 is set
     * again after an earlier upload consumed it. */
    unsigned bytes=f->bytes,calls=f->uploads;
    memset(pixels,0x88,sizeof(pixels));
    glTexSubImage2D(GL_TEXTURE_2D,0,0,64,16,16,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    glTexSubImage2D(GL_TEXTURE_2D,0,192,112,16,16,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    light_surface();glFinish();
    assert(f->bytes-bytes==4096 && f->uploads-calls==2);
    for(unsigned y=64;y<80;y++) for(unsigned x=0;x<16;x++) expected[y][x]=0x8888;
    for(unsigned y=112;y<128;y++) for(unsigned x=192;x<208;x++) expected[y][x]=0x8888;
    light_texels(f,chip,base,expected);
    bytes=f->bytes;light_surface();glFinish();assert(bytes==f->bytes && !glGetError());
    /* A non-base mip's bit vector uses that mip's dimensions. Tiny tails
     * in the same object retain their complete original upload. */
    memset(pixels,0x33,sizeof(pixels));
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST_MIPMAP_NEAREST);
    for(unsigned level=0,w=256,h=128;level<9;level++,w=w>1?w/2:1,h=h>1?h/2:1)
        glTexImage2D(GL_TEXTURE_2D,level,GL_RGBA4,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    light_surface();glFinish();base=f->m.state[reg]&~7u;bytes=f->bytes;
    memset(pixels,0x99,sizeof(pixels));
    glTexSubImage2D(GL_TEXTURE_2D,1,0,0,16,16,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    light_surface();glFinish();
    uint16_t value;memcpy(&value,f->card+base+65536,2);
    assert(value==0x9999 && f->bytes-bytes==2048 && !glGetError());
    /* DXT1 and tiny RGBA images keep full-storage transfers. Every update
     * must still send data after a previous upload consumed dirty bits. */
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    /* The original driver advertises EXT_s3tc only on Savage4 and later. */
    if(chip>=3) {
        unsigned char blocks[32];memset(blocks,0x44,sizeof(blocks));
        glCompressedTexImage2DARB(GL_TEXTURE_2D,0,GL_COMPRESSED_RGBA_S3TC_DXT1_EXT,8,8,0,sizeof(blocks),blocks);
        light_surface();glFinish();
        GLenum error=glGetError();
        if(error) fprintf(stderr,"light DXT initial chip=%u error=%x bytes=%u\n",chip,error,f->bytes);
        assert(!error);
        for(unsigned i=0;i<2;i++) {
            memset(blocks,0x55+i,sizeof(blocks));bytes=f->bytes;
            glCompressedTexSubImage2DARB(GL_TEXTURE_2D,0,0,0,8,8,GL_COMPRESSED_RGBA_S3TC_DXT1_EXT,sizeof(blocks),blocks);
            light_surface();glFinish();error=glGetError();
            if(f->bytes-bytes!=2048 || error) fprintf(stderr,"light DXT chip=%u bytes=%u error=%x\n",chip,f->bytes-bytes,error);
            assert(f->bytes-bytes==2048 && !error);
        }
    }
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA4,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    light_surface();glFinish();bytes=f->bytes;
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    light_surface();glFinish();assert(f->bytes-bytes==2048 && !glGetError());
    printf("fx-hlslow chip=%u sparse tiles: bit31 reused, crossing rectangle, contiguous run, disjoint updates and untouched texels decoded independently PASS\n",chip);
    printf("fx-hlslow chip=%u non-base mip partial upload and tiny full-storage upload%s PASS\n",chip,chip>=3 ? ", repeated DXT1 uploads" : "");
}
static void light_frames(unsigned chip) {
    enum { PAGES=19, DRAWS=1000 };
    struct light_frame f={.m.s3d=chip<=2};
    struct mesa_drm_config c={.chipset=chip,.width=1024,.height=768,.color_bits=16,.depth_bits=16,
        .heap_first=0x100000,.heap_bytes=0xf00000,.front=0x100000,.back=0x280000,.depth=0x400000,
        .color_pitch=2048,.depth_pitch=2048,.texture=0x600000,.texture_bytes=0xa00000};
    struct mesa_drm_host host={&f,allocate,deallocate,submit,async_tail,async_wait,submit_more,NULL,NULL};
    f.m.drm=mesa_drm_create(&host,&c); assert(f.m.drm && !mesa_drm_start(f.m.drm));
    unsigned char *fb=calloc(1,0x1000000),*aperture=calloc(1,0x5000000);
    f.card=calloc(1,0x1000000); assert(f.card && fb && aperture);
    struct cm_display d={.driver=1,.chipset=chip,.width=c.width,.height=c.height,.color_bits=16,.depth_bits=16,
        .double_buffer=1,.front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.framebuffer=fb,.aperture=aperture,
        .framebuffer_bytes=0x1000000,.aperture_bytes=0x5000000,.aperture_pitch=chip<=2?8192:4096,
        .opaque=&f,.ioctl=light_control,.upload=light_upload};
    struct cm_context *ctx=cm_create(&d,NULL); assert(ctx);
    glViewport(0,0,1024,768); glEnable(GL_TEXTURE_2D);
    GLuint names[PAGES+2]; glGenTextures(PAGES+2,names);
    static uint32_t pixels[128*128];
    memset(pixels,0x77,sizeof(pixels));
    for(unsigned i=0;i<PAGES+2;i++) {
        glBindTexture(GL_TEXTURE_2D,names[i]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,128,128,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
        light_surface();
    }
    glFinish();
    assert(!glGetError() && f.uploads==PAGES+2 && f.bytes==(PAGES+2)*32768);
    for(unsigned frame=0;frame<4;frame++) {
        struct light_frame before=f;
        struct cm_cost cost;
        memset(pixels,0x11*(frame+1),sizeof(pixels));
        uint64_t start=light_ns();
        unsigned page=0;
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        for(unsigned draw=0;draw<DRAWS;draw++) {
            /* Independent batch boundaries in a heavily split frame. */
            if(draw && !(draw%64)) glFlush();
            if(page<PAGES && draw==(page+1)*DRAWS/(PAGES+1)) {
                glBindTexture(GL_TEXTURE_2D,names[frame==3 ? 0 : page]);
                if(frame) glTexSubImage2D(GL_TEXTURE_2D,0,(page&1)*64,((page+frame)%8)*16,16,16,
                                          GL_RGBA,GL_UNSIGNED_BYTE,pixels);
                page++;
            } else glBindTexture(GL_TEXTURE_2D,names[PAGES+(draw&1)]);
            light_surface();
        }
        assert(!cm_swap(ctx));
        uint64_t elapsed=light_ns()-start;
        cm_get_cost(ctx,&cost);
        assert(!glGetError() && !cost.error && !cost.fallback_mask && !cost.software_spans && !f.m.rejected);
        assert(f.m.draws-before.m.draws==DRAWS);
        assert(!memcmp(f.card+c.texture,fb+c.texture,c.texture_bytes));
        assert(f.idles==before.idles);
        assert(f.bytes-before.bytes==(frame ? PAGES*2048u : 0));
        if(frame==1 || frame==2) assert(f.tail_waits==before.tail_waits);
        if(frame==3) assert(f.upload_waits-before.upload_waits>=PAGES-1);
        printf("HLSLOW chip=%u frame=%u draws=%u submits=%u chunks=%u words=%u controls=%u idle_events=%u waits=%u advances=%u worker_uploads=%u upload_waits=%u tail_waits=%u bytes=%u host_us=%llu control_us=%llu copy_us=%llu\n",
            chip,frame,f.m.draws-before.m.draws,f.m.submits-before.m.submits,
            f.m.continued-before.m.continued+f.m.submits-before.m.submits,f.m.words-before.m.words,
            f.controls-before.controls,f.idles-before.idles,f.waits-before.waits,f.m.completion_waits-before.m.completion_waits,
            f.uploads-before.uploads,f.upload_waits-before.upload_waits,f.tail_waits-before.tail_waits,f.bytes-before.bytes,(unsigned long long)(elapsed/1000),
            (unsigned long long)((f.control_ns-before.control_ns)/1000),(unsigned long long)((f.upload_ns-before.upload_ns)/1000));
    }
    light_sparse(&f,chip,names[0]);
    glDeleteTextures(PAGES+2,names); cm_destroy(ctx);
    mesa_drm_destroy(f.m.drm); free(f.card); free(aperture); free(fb);
}
