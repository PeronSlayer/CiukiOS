/* SPDX-License-Identifier: MIT
 * Synthetic lightmap traffic through Mesa, the Linux verifier and an
 * independent packet decoder. The sink separates submission from retirement
 * like mesa_mock.h. CPU samples exclude real PCI, scheduling and GPU time. */
#include <time.h>
#include <pthread.h>
#include "savagetex.h"
struct light_frame {
    struct mock m;
    unsigned uploads,bytes,idles,waits,controls,upload_waits,tail_waits;
    uint64_t control_ns,upload_ns;
    unsigned char *card;
    /* The upload callback observes actual control order and reader proof. */
    unsigned watch_upload,upload_draws,upload_controls,upload_tail;
    unsigned context,a_draws,upload_a_draws;
    uint32_t upload_offset;
    uint64_t upload_ticket;
    unsigned sample_chip,sample_draws,sample_reg;
    uint32_t sample_corner;
    /* fx-hllows: called at each transfer of context A (context==1). */
    void (*on_upload)(struct light_frame *,uint32_t offset,uint32_t bytes);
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
    unsigned before=f->m.draws;
    int e=control(ctx,cmd,arg,bytes);
    if(f->context==1) f->a_draws+=f->m.draws-before;
    f->control_ns+=light_ns()-start;
    return e;
}
static int light_upload(void *ctx,uint32_t offset,const void *data,uint32_t bytes) {
    struct light_frame *f=ctx;
    uint64_t start=light_ns();
    assert(offset>=0x600000 && bytes && offset<=0x1000000-bytes);
    uint64_t ticket=0;
    assert(!mesa_drm_texture_ticket(f->m.drm,false,offset-0x600000,bytes,&ticket));
    if(f->on_upload && f->context==1) f->on_upload(f,offset,bytes);
    if(f->watch_upload) {
        f->upload_a_draws=f->a_draws; f->upload_draws=f->m.draws; f->upload_controls=f->controls;
        f->upload_offset=offset; f->upload_ticket=ticket; f->upload_tail=f->m.submits;
    }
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

/* B runs on a second GL thread, joined before A resumes. Same-thread
 * MakeCurrent flushes A by specification and would hide the aging case. */
struct light_other_context {
    struct cm_context *context;
    const uint32_t *pixels;
    GLuint names[6];
    unsigned count;
    int keep;
};
static void *light_other_allocate(void *arg)
{
    struct light_other_context *other=arg;
    assert(cm_make_current(other->context));
    glViewport(0,0,1024,768);glEnable(GL_TEXTURE_2D);
    unsigned count=other->count ? other->count : 1;assert(count<=6);
    glGenTextures(count,other->names);
    for(unsigned i=0;i<count;i++) {
        glBindTexture(GL_TEXTURE_2D,other->names[i]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,other->pixels);
        light_surface();glFinish();assert(!glGetError());
    }
    if(!other->keep) glDeleteTextures(count,other->names);
    assert(cm_make_current(NULL));return NULL;
}
/* fx-hllows round 2: context B allocates at every lock point of A's upload.
 * A lock point is an acquisition by A that reaches drmGetLock (contended),
 * where another context can run before A gets the lock. */
enum { LIGHT_B_RUNS=8 };
static struct {
    struct light_frame *frame;
    savageContextPtr a;
    savageTexObjPtr texture;
    struct light_other_context other[LIGHT_B_RUNS];
    unsigned passes,runs;       /* B allocation passes per lock point; passes run */
    unsigned locks,allocs,alloc_lock,upload_lock,held;
    unsigned uploads,bytes;
    int armed;                  /* from A's draw to A's first transfer */
    uint32_t stolen;
} light_lock;
static void light_interleave(int fd,drm_context_t context)
{
    if(!light_lock.armed || fd!=(int)light_lock.a->driFd || context!=(drm_context_t)light_lock.a->hHWContext) return;
    struct light_frame *f=light_lock.frame;
    assert(++light_lock.locks<=4); /* bounds a regression that keeps losing the block */
    if(light_lock.locks==1) {
        /* The upload's first lock, before savageGetLock ages the heap:
         * A still holds its stale block and its two draws are buffered. */
        assert(light_lock.texture->base.memBlock);
        light_lock.stolen=light_lock.texture->setup.physAddr;
        assert(f->a_draws==f->upload_a_draws && light_lock.a->cmdBuf.write>light_lock.a->cmdBuf.start);
    }
    for(unsigned pass=0;pass<light_lock.passes;pass++) {
        assert(light_lock.runs<LIGHT_B_RUNS);
        f->context=2;pthread_t thread;
        assert(!pthread_create(&thread,NULL,light_other_allocate,&light_lock.other[light_lock.runs++]));
        assert(!pthread_join(thread,NULL));f->context=1;
    }
    assert(SAVAGE_CONTEXT(_mesa_get_current_context())==light_lock.a);
    /* B's six 64-square objects fill the 96 KiB heap: A's old block is B's. */
    uint32_t texel;memcpy(&texel,f->card+light_lock.stolen,4);assert(texel==0x33333333);
    light_lock.uploads=f->uploads; /* excludes B's uploads */
    light_lock.bytes=f->bytes;
    /* Model a waiter at every later lock of A as well: its unlock takes the
     * contended path, so A's next acquisition reaches drmGetLock again. */
    contended_lock=light_lock.a->driHwLock;
}
static void light_allocation(driTextureObject *t)
{
    if(light_lock.armed && t==&light_lock.texture->base) { light_lock.allocs++;light_lock.alloc_lock=light_lock.locks; }
}
static void light_held(struct light_frame *f,uint32_t offset,uint32_t bytes)
{
    /* A's transfer. Every acquisition by A while armed reaches drmGetLock:
     * the first because its lock word was cleared, each later one because
     * light_interleave marks the held lock contended, so A's unlock clears
     * it (DRM_UNLOCK -> drmUnlock), as do this port's submissions
     * (savage_command). So no lock point, and no chance for B, lies between
     * A's allocation and this transfer, and the block written is A's own. */
    assert(light_lock.texture->base.memBlock && light_lock.texture->base.heap);
    assert(offset==light_lock.texture->setup.physAddr && bytes==light_lock.texture->base.totalSize);
    assert(light_lock.allocs==1 && light_lock.alloc_lock==light_lock.locks);
    light_lock.upload_lock=light_lock.locks;light_lock.held++;
    light_lock.armed=0;f->on_upload=NULL;
}
static void light_sample_own(struct mock *m,uint32_t header,const uint32_t *v,unsigned count,unsigned stride)
{
    (void)header;(void)v;(void)count;(void)stride;
    struct light_frame *f=(struct light_frame *)m;
    unsigned sub=f->sample_chip<=3 ? 4 : 8;
    uint32_t base=m->state[f->sample_reg]&~7u;
    assert(base>=0x600000 && base<=0x1000000-16384);
    /* Decode the actual draw's address and every RGBA8 texel. The 16-square
     * corner is sample_corner, the rest is A's 0x77, never B's 0x33. */
    for(unsigned y=0;y<64;y++) for(unsigned x=0;x<64;x++) {
        unsigned tile=y/16*2+x/32,st=y%16/8*(32/sub)+x%32/sub;
        unsigned at=base+tile*2048+st*sub*32+y%8*sub*4+x%sub*4;
        uint32_t value;memcpy(&value,f->card+at,4);
        assert(value==(x<16 && y<16 ? f->sample_corner : 0x77777777u));
    }
    f->sample_draws++;
}
/* Real contexts and tiny heap; no forced eviction or command-buffer edits.
 * Other residents put A at the LRU end while the reads are local to Mesa.
 * 64-square RGBA8 textures are legal under both chips' conservative
 * two-unit/full-chain limit for a 96 KiB heap (128-square is not on S4).
 * shared: 0 one context, 1 B allocates before A's draw, 2 B allocates at
 * every lock point of A's upload (fx-hllows), 3 the same with two B passes
 * per lock point (the round 1 double-steal probe as a regression row). */
static void light_eviction(unsigned chip,int shared)
{
    struct light_frame f={.m.s3d=chip<=2};
    struct mesa_drm_config c={.chipset=chip,.width=1024,.height=768,.color_bits=16,.depth_bits=16,
        .heap_first=0x100000,.heap_bytes=0xf00000,.front=0x100000,.back=0x280000,.depth=0x400000,
        .color_pitch=2048,.depth_pitch=2048,.texture=0x600000,.texture_bytes=3*32768};
    struct mesa_drm_host host={&f,allocate,deallocate,submit,async_tail,async_wait,submit_more,NULL,NULL};
    f.m.drm=mesa_drm_create(&host,&c); assert(f.m.drm && !mesa_drm_start(f.m.drm));
    unsigned char *fb=calloc(1,0x1000000),*aperture=calloc(1,0x5000000);
    f.card=calloc(1,0x1000000); assert(f.card && fb && aperture);
    struct cm_display d={.driver=1,.chipset=chip,.width=c.width,.height=c.height,.color_bits=16,.depth_bits=16,
        .double_buffer=1,.front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.framebuffer=fb,.aperture=aperture,
        .framebuffer_bytes=0x1000000,.aperture_bytes=0x5000000,.aperture_pitch=chip<=2?8192:4096,
        .opaque=&f,.ioctl=light_control,.upload=light_upload};
    struct cm_context *a=cm_create(&d,NULL),*b=shared ? cm_create(&d,NULL) : NULL;
    assert(a && (!shared || b) && cm_make_current(a));
    savageContextPtr sa=SAVAGE_CONTEXT(_mesa_get_current_context());
    glViewport(0,0,1024,768); glEnable(GL_TEXTURE_2D);
    enum { RESIDENTS=6 };
    GLuint names[RESIDENTS+1]; glGenTextures(RESIDENTS+1,names);
    f.context=1;
    static uint32_t pixels[64*64]; memset(pixels,0x77,sizeof(pixels));
    if(shared) {
        /* Prime Mesa's global-to-TLS dispatch transition before A has any
         * pending work; the first second-thread MakeCurrent may flush it. */
        struct light_other_context other={.context=b,.pixels=pixels};pthread_t thread;f.context=2;
        assert(!pthread_create(&thread,NULL,light_other_allocate,&other));
        assert(!pthread_join(thread,NULL));f.context=1;assert(cm_make_current(a));
    }
    savageTexObjPtr resident[RESIDENTS];
    for(unsigned i=0;i<RESIDENTS;i++) {
        glBindTexture(GL_TEXTURE_2D,names[i]); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
        light_surface(); glFinish();
        resident[i]=(savageTexObjPtr)sa->CurrentTexObj[0]; assert(resident[i] && resident[i]->base.memBlock);
    }
    uint32_t base=resident[0]->setup.physAddr;
    unsigned draws=f.a_draws,controls=f.controls;
    for(unsigned i=shared ? RESIDENTS-2 : 0;i<RESIDENTS;i++) { glBindTexture(GL_TEXTURE_2D,names[i]);light_surface();FLUSH_VERTICES(_mesa_get_current_context(),0); }
    savageFlushVertices(sa); assert(f.a_draws==draws && sa->cmdBuf.write>sa->cmdBuf.start);
    if(shared==1) {
        /* B allocates over A's heap. A's residency is not updated until
         * its next LOCK_HARDWARE takes savageGetLock and ages the SAREA. */
        f.context=2;
        struct light_other_context other={.context=b,.pixels=pixels};pthread_t thread;
        assert(!pthread_create(&thread,NULL,light_other_allocate,&other));
        assert(!pthread_join(thread,NULL));f.context=1;
        assert(SAVAGE_CONTEXT(_mesa_get_current_context())==sa);
        assert(f.a_draws==draws && sa->cmdBuf.write>sa->cmdBuf.start);
        assert(resident[0]->base.memBlock); /* the stale resident snapshot */
        glBindTexture(GL_TEXTURE_2D,names[0]);
        glTexSubImage2D(GL_TEXTURE_2D,0,0,0,16,16,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    } else if(!shared) {
        glBindTexture(GL_TEXTURE_2D,names[RESIDENTS]);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    } else {
        static uint32_t foreign[64*64],updated[16*16];
        memset(foreign,0x33,sizeof(foreign));memset(updated,0x99,sizeof(updated));
        glBindTexture(GL_TEXTURE_2D,names[0]);
        glTexSubImage2D(GL_TEXTURE_2D,0,0,0,16,16,GL_RGBA,GL_UNSIGNED_BYTE,updated);
        memset(&light_lock,0,sizeof(light_lock));
        light_lock.frame=&f;light_lock.a=sa;light_lock.texture=resident[0];
        /* A just marked its region most recent. Each B pass fills B's heap, so
         * its real allocations also reclaim that region, without forced eviction. */
        light_lock.passes=(unsigned)shared-1;
        for(unsigned i=0;i<LIGHT_B_RUNS;i++)
            light_lock.other[i]=(struct light_other_context){.context=b,.pixels=foreign,.count=6,.keep=1};
        f.upload_a_draws=f.a_draws;
        sa->driHwLock->lock=0; /* A's first acquisition must age the heap. */
        f.on_upload=light_held;lock_hook=light_interleave;alloc_hook=light_allocation;light_lock.armed=1;
    }
    unsigned before=f.a_draws; f.watch_upload=1; f.upload_draws=f.upload_controls=0;
    light_surface(); FLUSH_VERTICES(_mesa_get_current_context(),0); savageFlushVertices(sa);
    if(shared<2) assert(f.upload_controls>controls && f.upload_a_draws==draws+(shared ? 2u : RESIDENTS));
    if(!shared) assert(f.upload_offset==base && f.upload_ticket==f.upload_tail);
    if(!shared) { assert(!resident[0]->base.memBlock && f.upload_a_draws==before+RESIDENTS); }
    if(shared>=2) {
        lock_hook=NULL;alloc_hook=NULL;
        /* One lock point in the whole upload, before A's allocation; A's
         * transfer ran under that same lock (light_held). */
        assert(!light_lock.armed && light_lock.held==1 && light_lock.locks==1 && light_lock.upload_lock==1);
        assert(light_lock.runs==light_lock.passes && !contended_lock && !f.on_upload);
        f.sample_chip=chip;f.sample_reg=chip<=2 ? 0x1a : 0x22;f.sample_corner=0x99999999u;f.m.on_draw=light_sample_own;
        glFinish(); /* the current draw must sample A before another state change */
        f.m.on_draw=NULL;
        assert(f.upload_controls>controls && f.upload_a_draws==draws+2);
        assert(f.sample_draws==1 && resident[0]->base.memBlock && resident[0]->base.heap);
        assert(f.uploads==light_lock.uploads+1 && f.upload_offset==resident[0]->setup.physAddr);
        assert(f.bytes-light_lock.bytes==resident[0]->base.totalSize && resident[0]->base.totalSize==16384);
        assert(!resident[0]->base.dirty_images[0]);
        printf("fx-hllows chip=%u %s: B took %x at the upload's only lock point, A allocated %x and uploaded it whole under that lock, CMDBUF first, own updated and untouched texels sampled PASS\n",
            chip,shared==2 ? "B cannot interleave" : "double steal (2 B passes), heap kept",light_lock.stolen,f.upload_offset);
        /* Delete B's retained objects in its context, after the oracle. */
        assert(cm_make_current(b));
        for(unsigned i=0;i<light_lock.runs;i++) glDeleteTextures(light_lock.other[i].count,light_lock.other[i].names);
        assert(cm_make_current(a));
    }
    assert(!glGetError() && !f.m.rejected);
    printf("fx-hlslow chip=%u %s: buffered A CMDBUF precedes reused-range upload, reader ticket=%llu PASS\n",
        chip,shared==3 ? "double steal" : shared==2 ? "one-lock upload" : shared ? "two-context heap aging" : "3 x 32 KiB eviction",
        (unsigned long long)f.upload_ticket);
    f.watch_upload=0; glFinish();glDeleteTextures(RESIDENTS+1,names);cm_destroy(a);if(b)cm_destroy(b);
    mesa_drm_destroy(f.m.drm);free(f.card);free(aperture);free(fb);
    if(shared>=2) memset(&light_lock,0,sizeof(light_lock));
}
/* fx-hllows round 2: a failed allocation (upstream's heap == -1, injected at
 * driAllocateTextureOrdered) leaves the object with no heap or block. Each
 * caller (S3D unit 0, S4 units 0 and 1) then textures in software instead of
 * reading heap->heapId; the next validation clears the fallback, uploads and
 * the hardware draw samples the object. */
static void light_unresident(unsigned chip,unsigned unit)
{
    struct light_frame f={.m.s3d=chip<=2};
    struct mesa_drm_config c={.chipset=chip,.width=1024,.height=768,.color_bits=16,.depth_bits=16,
        .heap_first=0x100000,.heap_bytes=0xf00000,.front=0x100000,.back=0x280000,.depth=0x400000,
        .color_pitch=2048,.depth_pitch=2048,.texture=0x600000,.texture_bytes=3*32768};
    struct mesa_drm_host host={&f,allocate,deallocate,submit,async_tail,async_wait,submit_more,NULL,NULL};
    f.m.drm=mesa_drm_create(&host,&c); assert(f.m.drm && !mesa_drm_start(f.m.drm));
    unsigned char *fb=calloc(1,0x1000000),*aperture=calloc(1,0x5000000);
    f.card=calloc(1,0x1000000); assert(f.card && fb && aperture);
    struct cm_display d={.driver=1,.chipset=chip,.width=c.width,.height=c.height,.color_bits=16,.depth_bits=16,
        .double_buffer=1,.front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.framebuffer=fb,.aperture=aperture,
        .framebuffer_bytes=0x1000000,.aperture_bytes=0x5000000,.aperture_pitch=chip<=2?8192:4096,
        .opaque=&f,.ioctl=light_control,.upload=light_upload};
    struct cm_context *a=cm_create(&d,NULL); assert(a && cm_make_current(a));
    savageContextPtr sa=SAVAGE_CONTEXT(_mesa_get_current_context());
    assert(unit<(chip<=2 ? 1u : 2u));
    glViewport(0,0,1024,768);
    static uint32_t pixels[64*64]; memset(pixels,0x77,sizeof(pixels));
    GLuint names[2]; glGenTextures(2,names);
    for(unsigned u=0;u<=unit;u++) {
        glActiveTextureARB(GL_TEXTURE0_ARB+u);glBindTexture(GL_TEXTURE_2D,names[u]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
        glEnable(GL_TEXTURE_2D);
        if(u<unit) { light_surface();glFinish(); } /* unit 0 resident first */
    }
    savageTexObjPtr other=unit ? (savageTexObjPtr)sa->CurrentTexObj[0] : NULL;
    assert(!unit || (other && other->base.memBlock));
    /* The draw's only allocation is this unit's object: it fails. */
    f.context=1;fail_allocations=1;
    struct cm_cost before,after;cm_get_cost(a,&before);
    unsigned draws=f.m.draws;
    light_surface();glFinish();
    cm_get_cost(a,&after);
    savageTexObjPtr t=(savageTexObjPtr)sa->CurrentTexObj[unit];
    assert(!fail_allocations && t && t!=other && (!unit || sa->CurrentTexObj[0]==&other->base));
    assert(!t->base.memBlock && !t->base.heap && t->base.dirty_images[0]);
    assert(!unit || (other->base.memBlock && other->base.heap));
    assert((after.fallback_mask&SAVAGE_FALLBACK_TEXTURE) && after.software_spans>before.software_spans);
    assert(f.m.draws==draws && !after.error && !glGetError() && !f.m.rejected);
    /* The next texture validation allocates, uploads and leaves the fallback. */
    glActiveTextureARB(GL_TEXTURE0_ARB+unit);glDisable(GL_TEXTURE_2D);glEnable(GL_TEXTURE_2D);
    f.sample_chip=chip;f.sample_reg=chip<=2 ? 0x1a : 0x22+unit;f.sample_corner=0x77777777u;f.m.on_draw=light_sample_own;
    light_surface();glFinish();f.m.on_draw=NULL;
    cm_get_cost(a,&after);
    assert(!(after.fallback_mask&SAVAGE_FALLBACK_TEXTURE) && f.sample_draws==1 && f.m.draws==draws+1);
    assert(t->base.memBlock && t->base.heap && !t->base.dirty_images[0]);
    assert(!after.error && !glGetError() && !f.m.rejected);
    printf("fx-hllows chip=%u unit=%u failed allocation: no heap read, unit textured in software (software_spans +%llu), next validation uploads and the hardware draw samples it PASS\n",
        chip,unit,(unsigned long long)(after.software_spans-before.software_spans));
    glDeleteTextures(2,names);cm_destroy(a);
    mesa_drm_destroy(f.m.drm);free(f.card);free(aperture);free(fb);
}
