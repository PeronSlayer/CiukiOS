/* SPDX-License-Identifier: MIT */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include "ciuki_mesa.h"
#include "mesa_r128_mock.h"
#include "src/kernel/include/ciuki/abi.h" /* ciuki_drm_wait_vblank (fx-legacydrm round 3) */
#include "mesa_swap_control.inc"
static void triangle(void) {
    glBegin(GL_TRIANGLES);glColor4f(1,.5f,.25f,.5f);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,0);glVertex3f(-.5f,-.5f,0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,0);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,0);glVertex3f(.5f,-.5f,0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,1);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,1);glVertex3f(-.5f,.5f,0);
    glEnd();
}
static void reject(struct mock *m,struct cm_r128_wire *w,unsigned bytes) {
    unsigned before=m->submits;uint32_t f=0,d=0;
    assert(r128_mesa_control(m->drm,m->saved_command,w,bytes,&f,&d)<0 && before==m->submits);
}
static void hostile(struct mock *m) {
    assert(m->saved);unsigned n=m->saved_bytes;
    struct cm_r128_wire *w=malloc(n+4);assert(w);
    memcpy(w,m->saved,n);w->state.context_state.dst_pitch_offset_c=0;reject(m,w,n);
    memcpy(w,m->saved,n);w->state.context_state.z_offset_c=0;reject(m,w,n);
    memcpy(w,m->saved,n);w->state.context_state.z_pitch_c^=1;reject(m,w,n);
    memcpy(w,m->saved,n);w->state.tex_state[0].tex_offset[0]=m->config.texture+m->config.texture_bytes-32;reject(m,w,n);
    memcpy(w,m->saved,n);w->state.boxes[0].x2=641;reject(m,w,n);
    memcpy(w,m->saved,n);w->state.pfAllowPageFlip=1;reject(m,w,n);
    memcpy(w,m->saved,n);w->vertex_bytes=CM_R128_BUFFER_BYTES+1;reject(m,w,n);
    memcpy(w,m->saved,n);w->argument[1]=0xffffffffu;reject(m,w,n);
    memcpy(w,m->saved,n);w->state.vertsize=0;reject(m,w,n);
    memcpy(w,m->saved,n);((uint32_t *)(w+1))[0]=0x7fc00000u;reject(m,w,n);
    memcpy(w,m->saved,n);((uint32_t *)(w+1))[5]=0x7fc00000u;reject(m,w,n);
    memcpy(w,m->saved,n);w->argument[7]=1;reject(m,w,n);
    memcpy(w,m->saved,n);reject(m,w,n-1);reject(m,w,n+4); /* bad tail emits no prefix */
    free(w);puts("r128 verifier: private targets, texture footprint, clips, NaN, lengths and bad tail PASS");
}
static void indexed(struct mock *m) {
    unsigned bytes=sizeof(struct cm_r128_wire)+CM_R128_BUFFER_BYTES;
    struct cm_r128_wire *w=calloc(1,bytes);assert(w && m->saved);
    *w=*m->saved;memset(w->argument,0,sizeof(w->argument));w->vertex_bytes=CM_R128_BUFFER_BYTES;
    unsigned data=m->saved->vertex_bytes,header=(data+7u)&~7u,start=header+20;
    w->argument[0]=4;w->argument[1]=start;w->argument[2]=start+6;w->argument[3]=1;
    memcpy(w+1,m->saved+1,data);uint16_t *indices=(void *)((unsigned char *)(w+1)+start);
    indices[0]=0;indices[1]=1;indices[2]=2;
    uint32_t f=0,d=0;unsigned before=m->indexed;
    assert(!r128_mesa_control(m->drm,DRM_R128_INDICES,w,bytes,&f,&d) && m->indexed==before+1);
    unsigned submitted=m->submits;indices[2]=3;
    assert(r128_mesa_control(m->drm,DRM_R128_INDICES,w,bytes,&f,&d)==-22 && m->submits==submitted);
    indices[2]=2;w->argument[2]=CM_R128_BUFFER_BYTES;
    assert(r128_mesa_control(m->drm,DRM_R128_INDICES,w,bytes,&f,&d)==-22 && m->submits==submitted);
    free(w);puts("r128 indexed replay: original indirect packet, odd-index endian padding and out-of-range rejection PASS");
}
struct fw_mock { unsigned writes,idles;uint32_t high,low;int stuck; };
static int fw_idle(void *ctx) { struct fw_mock *m=ctx;m->idles++;return m->stuck?-5:0; }
static uint32_t fw_read(void *ctx,unsigned reg) { (void)ctx;(void)reg;return 0; }
static int fw_write(void *ctx,unsigned reg,uint32_t v) {
    struct fw_mock *m=ctx;
    if(!m->writes) assert(reg==0x7d4 && !v);
    else { assert(reg==(m->writes&1?0x7dc:0x7e0));if(m->writes==1)m->high=v;if(m->writes==2)m->low=v; }
    m->writes++;return 0;
}
static void firmware(void) {
    FILE *f=fopen("third_party/linux-firmware/r128/r128_cce.bin","rb");assert(f);
    unsigned char bytes[2048];assert(fread(bytes,1,sizeof(bytes),f)==sizeof(bytes));fclose(f);
    struct fw_mock m={0};struct r128_mesa_host h={.ctx=&m,.idle=fw_idle,.read=fw_read,.write=fw_write};
    assert(r128_mesa_load_microcode(&h,bytes,2047)==-22 && !m.writes);
    m.stuck=1;assert(r128_mesa_load_microcode(&h,bytes,2048)==-5 && !m.writes);
    m.stuck=0;assert(!r128_mesa_load_microcode(&h,bytes,2048) && m.writes==513 && m.high==0 && m.low==0x10803800u);
    puts("r128 firmware: exact length, idle failure, original 256 big-endian high/low writes PASS");
}
static void attachment_transfers(void) {
    for(unsigned format=0;format<2;format++) {
        struct mock m={.config=layout()};
        if(format){m.config.color_bits=16;m.config.depth_bits=16;}
        m.memory=calloc(1,0x1000000);m.depth_pixels=calloc(1,640u*480u*4u);assert(m.memory && m.depth_pixels);
        struct r128_mesa_host h={.ctx=&m,.alloc=allocate,.free=deallocate,.submit=submit,.idle=idle,.memory=memory_transfer};
        m.drm=r128_mesa_create(&h,&m.config);assert(m.drm);
        unsigned bpp=format?2:4,row=640*bpp;
        uint32_t source[9]={0x81abcdef,0x23456789,0x12ffffff,0x44000000,0x55aaaaaa,0x66bbbbbb,0x77cccccc,0x88dddddd,0x99eeeeee};
        unsigned char output[sizeof(source)];
        for(unsigned plane=2;plane<=4;plane++) {
            assert(!r128_mesa_transfer(m.drm,plane,row-4,source,sizeof(source),1));
            memset(output,0,sizeof(output));assert(!r128_mesa_transfer(m.drm,plane,row-4,output,sizeof(output),0));
            assert(!memcmp(source,output,sizeof(output)));
        }
        unsigned before=m.submits;
        assert(r128_mesa_transfer(m.drm,4,row*480-3,output,4,1)==-22 && before==m.submits);
        assert(r128_mesa_transfer(m.drm,4,1,output,4,1)==-22 && before==m.submits);
        m.stuck=1;assert(r128_mesa_transfer(m.drm,3,0,output,4,1)==-5);m.stuck=0;
        r128_mesa_destroy(m.drm);assert(!m.allocations);free(m.memory);free(m.depth_pixels);
    }
    puts("r128 attachments: packed/padded color, original tiled depth span copies, D16/D24S8 bytes, row crossing and bounds PASS");
}
/* fx-legacydrm round 3: GETPARAM is the original r128_getparam in the
 * verifier (R128_PARAM_IRQ_NR = the owner's installed line), never a
 * submission; PRESENT is the original r128_cce_dispatch_swap into the leased
 * scanout, which leaves the client's own front/back and frame counter as
 * they were. */
static void getparam_and_present(void) {
    struct mock m={.config=layout(),.dma_gpu=R128_CCE_VERTEX_GPU};
    struct r128_mesa_host h={.ctx=&m,.alloc=allocate,.free=deallocate,.submit=submit,.idle=idle,.dma_address=m.dma_gpu};
    m.drm=r128_mesa_create(&h,&m.config);assert(m.drm);
    struct cm_r128_wire w={.version=CM_R128_WIRE_VERSION};uint32_t f=7,d=7;
    w.argument[0]=R128_PARAM_IRQ_NR;
    assert(!r128_mesa_control(m.drm,DRM_R128_GETPARAM,&w,sizeof(w),&f,&d) && f==0 && !d);
    r128_mesa_set_irq(m.drm,10);
    assert(!r128_mesa_control(m.drm,DRM_R128_GETPARAM,&w,sizeof(w),&f,&d) && f==10);
    r128_mesa_set_irq(m.drm,16);   /* not a PC/AT line */
    assert(!r128_mesa_control(m.drm,DRM_R128_GETPARAM,&w,sizeof(w),&f,&d) && f==0);
    r128_mesa_set_irq(m.drm,10);
    w.argument[0]=99;assert(r128_mesa_control(m.drm,DRM_R128_GETPARAM,&w,sizeof(w),&f,&d)==-22);
    w.argument[0]=R128_PARAM_IRQ_NR;w.argument[1]=1;
    assert(r128_mesa_control(m.drm,DRM_R128_GETPARAM,&w,sizeof(w),&f,&d)==-22);
    w.argument[1]=0;assert(r128_mesa_control(m.drm,DRM_R128_GETPARAM,&w,sizeof(w)+4,&f,&d)==-22);
    w.state.pfAllowPageFlip=1;assert(r128_mesa_control(m.drm,DRM_R128_GETPARAM,&w,sizeof(w),&f,&d)==-22);
    assert(!m.submits);
    /* A client frame first: SWAP back -> private front, frame 1. */
    memset(&w,0,sizeof(w));w.version=CM_R128_WIRE_VERSION;w.state.nbox=1;w.state.boxes[0]=(struct drm_clip_rect){0,0,640,480};
    assert(!r128_mesa_control(m.drm,DRM_R128_SWAP,&w,sizeof(w),&f,&d) && f==1 && m.swaps==1 && m.registers[0x15e0/4]==1);
    m.presenting=1;m.present_at=0;m.present_pitch=4096;
    assert(!r128_mesa_present(m.drm,0,4096) && m.presents==1 && m.submits==2);
    assert(m.registers[0x15e0/4]==2);   /* the swap's own LAST_FRAME_REG write */
    unsigned submits=m.submits;
    assert(r128_mesa_present(m.drm,0,0)==-22 && r128_mesa_present(m.drm,0,4100)==-22 &&
           r128_mesa_present(m.drm,0,2048)==-22 && r128_mesa_present(m.drm,16,4096)==-22 &&
           r128_mesa_present(m.drm,1u<<26,4096)==-22 && r128_mesa_present(m.drm,0,8192*4)==-22 && m.submits==submits);
    m.present_at=0x40000;assert(!r128_mesa_present(m.drm,0x40000,4096) && m.presents==2);
    m.fail_submit=1;assert(r128_mesa_present(m.drm,0x40000,4096)==-5 && m.presents==2);m.fail_submit=0;
    m.presenting=0;
    /* The client's next SWAP still targets its own front, frame 2: the
     * presentation restored the pitch/offset words and the counter. */
    assert(!r128_mesa_control(m.drm,DRM_R128_SWAP,&w,sizeof(w),&f,&d) && f==2 && m.swaps==2);
    r128_mesa_destroy(m.drm);assert(!m.allocations);
    puts("r128 GETPARAM (original r128_getparam, IRQ_NR = installed line, no submission) and PRESENT (original r128_cce_dispatch_swap into the leased scanout, client front/back/frame kept, bad pitch/offset refused before any submission) PASS");
}
/* fx-legacydrm round 3: CIUKI_DRM_WAIT_VBLANK as the kernel's shared core
 * answers it: one vblank per call; a target ahead is a sleep (counted). */
static uint32_t vbl_count;
static unsigned vbl_queries,vbl_sleeps;
static int wait_vblank(void *opaque,struct ciuki_drm_wait_vblank *w) {
    (void)opaque;vbl_queries++;vbl_count++;
    uint32_t want=w->type&1u?vbl_count+w->sequence:w->sequence;
    if((uint32_t)(want-vbl_count)-1u<(1u<<23)) { vbl_sleeps++;vbl_count=want; }
    w->type&=~1u;w->sequence=vbl_count;w->tval_sec=vbl_count/60u;w->tval_usec=vbl_count%60u*16666u;return 0;
}
/* fx-legacydrm round 5: the fx-cxwglswap oracle on the same hook, after
 * the replay's own counter. */
static int oracle_mode;
static int replay_vblank(void *opaque,struct ciuki_drm_wait_vblank *w) {
    return oracle_mode?test_vblank(opaque,w):wait_vblank(opaque,w);
}
/* Mesa r128 asks GETPARAM IRQ_NR at screen creation (r128_screen.c 118-131)
 * and selects its vblank flags from it (r128_context.c 348-350): with the
 * kernel's answer it leaves VBLANK_FLAG_NO_IRQ and follows vblank_mode,
 * whose default is interval 0 (r128_screen.c 58): queries only, never a
 * sleep per swap. */
static void irq_replay(uint32_t irq) {
    struct mock m={.config=layout(),.dma_gpu=R128_CCE_VERTEX_GPU};
    struct r128_mesa_host h={.ctx=&m,.alloc=allocate,.free=deallocate,.submit=submit,.idle=idle,.dma_address=m.dma_gpu};
    m.drm=r128_mesa_create(&h,&m.config);assert(m.drm);r128_mesa_set_irq(m.drm,irq);
    vbl_queries=vbl_sleeps=0;
    unsigned char *fb=calloc(1,0x1000000);assert(fb);
    struct cm_display d={.driver=6,.chipset=0x5046,.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .double_buffer=1,.alpha_bits=8,.stencil_bits=8,.front=m.config.front,.back=m.config.back,.depth=m.config.depth,
        .color_pitch=2560,.depth_pitch=2560,.texture=m.config.texture,.texture_bytes=m.config.texture_bytes,
        .framebuffer=fb,.framebuffer_bytes=0x1000000,.opaque=&m,.ioctl=control,.wait_vblank=irq?replay_vblank:test_vblank};
    struct cm_context *c=cm_create(&d,NULL);assert(c);
    glViewport(0,0,640,480);glMatrixMode(GL_PROJECTION);glLoadIdentity();glMatrixMode(GL_MODELVIEW);glLoadIdentity();
    unsigned oracle_calls=vblank_calls;
    for(unsigned i=0;i<3;i++) { glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();assert(!cm_finish(c) && !cm_swap(c)); }
    assert(glGetError()==GL_NO_ERROR && m.swaps==3 && m.draws>=3);
    printf("Mesa r128 IRQ_NR %u: GETPARAM x%u answered %u, %u vblank queries, %u sleeps\n",irq,m.getparams,m.irq_answer,
           vbl_queries,vbl_sleeps);
    /* Mesa asked the kernel (r128_screen.c 118) and got the installed line.
     * The CiukiOS drawable has swap_interval 0 (no DRI swap-interval API;
     * WGL_EXT_swap_control is another lane), so r128MakeCurrent skips
     * driDrawableInitVBlank and no swap queries or sleeps. */
    assert(m.getparams==1 && m.irq_answer==irq && !vbl_sleeps && !vbl_queries && vblank_calls==oracle_calls);
    /* fx-legacydrm round 5 + fx-cxwglswap: swap control exists only with
     * the kernel's interrupt (IRQ_NR != 0), on the one wait hook. */
    if(irq) { oracle_mode=1;test_mesa_swap_control(c);test_mesa_swap_timeout(c);oracle_mode=0; }
    else test_mesa_no_swap_control(c,1);
    cm_destroy(c);r128_mesa_destroy(m.drm);assert(!m.allocations);free(m.saved);free(fb);
}
/* fx-legacydrm round 4 (L.8.2): the asynchronous transport under real Mesa.
 * A model engine runs the queued requests late (it keeps `lag` requests
 * behind, completing more only when a buffer or a frame wait needs it),
 * with 8 DMA buffers aged by the LAST_DISPATCH_REG value each request
 * writes. Mesa's r128WaitForFrameCompletion spins on the copied
 * LAST_FRAME_REG with nothing updating it (r128_ioctl.c 226-244): the replay
 * only ends because every reply keeps at most R128_MAX_OUTSTANDING swaps
 * pending and the SDK shows the hardware's frame. */
struct async_mock {
    struct mock base;
    uint32_t age[R128_CCE_BUFFERS];int pending[R128_CCE_BUFFERS],reserved,lag;
    uint32_t queue_frame[256],queue_dispatch[256];unsigned head,tail;
    uint32_t hw_frame,hw_dispatch,max_behind;
    unsigned buffer_waits,frame_waits,queued,buffered,used_mask;
};
static void engine_run(struct async_mock *a,unsigned keep) {
    while(a->tail-a->head>keep) {
        a->hw_frame=a->queue_frame[a->head%256];a->hw_dispatch=a->queue_dispatch[a->head%256];a->head++;
    }
}
static int async_buffer(void *ctx,uint32_t *bus) {
    struct async_mock *a=ctx;
    if(a->reserved<0) for(;;) {
        for(unsigned i=0;i<R128_CCE_BUFFERS && a->reserved<0;i++)
            if(!a->pending[i] || a->age[i]<=a->hw_dispatch) { a->reserved=(int)i;a->pending[i]=0; }
        if(a->reserved>=0) break;
        assert(a->tail!=a->head);a->buffer_waits++;engine_run(a,a->tail-a->head-1);
    }
    *bus=R128_CCE_VERTEX_GPU+(uint32_t)a->reserved*R128_CCE_BUFFER_BYTES;return 0;
}
static int async_queue(void *ctx,const uint32_t *p,unsigned n,const void *vertices,unsigned bytes,uint32_t age) {
    struct async_mock *a=ctx;struct mock *m=&a->base;
    if(bytes) {
        assert(a->reserved>=0 && vertices && bytes==CM_R128_BUFFER_BYTES && age>a->hw_dispatch);
        m->dma_gpu=R128_CCE_VERTEX_GPU+(uint32_t)a->reserved*R128_CCE_BUFFER_BYTES;
        a->age[a->reserved]=age;a->pending[a->reserved]=1;a->used_mask|=1u<<a->reserved;a->reserved=-1;a->buffered++;
    } else assert(!vertices && !age);
    m->registers[0x15e4/4]=a->hw_dispatch;   /* only this request's own writes are new */
    decode(m,p,n,vertices,bytes,0);m->submits++;
    a->queue_frame[a->tail%256]=m->registers[0x15e0/4];a->queue_dispatch[a->tail%256]=m->registers[0x15e4/4];
    a->tail++;a->queued++;assert(a->tail-a->head<256);
    engine_run(a,(unsigned)a->lag);
    return 0;
}
static int async_ages(void *ctx,uint32_t frame,uint32_t outstanding,uint32_t *hw_frame,uint32_t *hw_dispatch) {
    struct async_mock *a=ctx;
    while(frame-a->hw_frame>outstanding) { assert(a->tail!=a->head);a->frame_waits++;engine_run(a,a->tail-a->head-1); }
    if(frame-a->hw_frame>a->max_behind && outstanding==UINT32_MAX) a->max_behind=frame-a->hw_frame;
    *hw_frame=a->hw_frame;*hw_dispatch=a->hw_dispatch;return 0;
}
static int async_idle(void *ctx) { struct async_mock *a=ctx;engine_run(a,0);return 0; }
static void async_replay(void) {
    struct async_mock a={.base={.config=layout()},.reserved=-1,.lag=40};struct mock *m=&a.base;
    struct r128_mesa_host h={.ctx=&a,.alloc=allocate,.free=deallocate,.submit=submit,.idle=async_idle,
        .dma_address=R128_CCE_VERTEX_GPU,.buffer=async_buffer,.queue=async_queue,.ages=async_ages};
    m->drm=r128_mesa_create(&h,&m->config);assert(m->drm);
    /* allocate()/deallocate() count on the mock at ctx: the verifier was
     * created with ctx=&a, whose first member is the mock. */
    unsigned char *fb=calloc(1,0x1000000);assert(fb);
    struct cm_display d={.driver=6,.chipset=0x5046,.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .double_buffer=1,.alpha_bits=8,.stencil_bits=8,.front=m->config.front,.back=m->config.back,.depth=m->config.depth,
        .color_pitch=2560,.depth_pitch=2560,.texture=m->config.texture,.texture_bytes=m->config.texture_bytes,
        .framebuffer=fb,.framebuffer_bytes=0x1000000,.opaque=m,.ioctl=control};
    struct cm_context *c=cm_create(&d,NULL);assert(c);
    glViewport(0,0,640,480);glMatrixMode(GL_PROJECTION);glLoadIdentity();glMatrixMode(GL_MODELVIEW);glLoadIdentity();
    GLuint texture;glGenTextures(1,&texture);glBindTexture(GL_TEXTURE_2D,texture);
    unsigned char *pixels=malloc(256*256*4);assert(pixels);memset(pixels,0x5a,256*256*4);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,256,256,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);glEnable(GL_TEXTURE_2D);
    glEnable(GL_DEPTH_TEST);
    const unsigned frames=12;
    for(unsigned f=0;f<frames;f++) {
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        for(unsigned t=0;t<40;t++) triangle();
        assert(!cm_swap(c));assert(glGetError()==GL_NO_ERROR);
    }
    assert(!cm_finish(c));
    struct cm_cost cost;cm_get_cost(c,&cost);
    assert(!cost.error && !cost.software_spans && !cost.fallback_mask);
    assert(m->swaps==frames && m->draws>=frames && m->blits);
    assert(a.used_mask==(1u<<R128_CCE_BUFFERS)-1u && a.buffer_waits && a.frame_waits && a.max_behind>=1 && a.max_behind<=2);
    assert(a.hw_frame==frames && a.head==a.tail);   /* glFinish: CCE_IDLE ran everything */
    printf("Mesa r128 asynchronous CCE: %u frames, %u requests (%u buffered in 8 aged DMA buffers), %u buffer waits, "
           "%u frame waits, hardware at most %u swaps behind PASS\n",frames,a.queued,a.buffered,a.buffer_waits,a.frame_waits,a.max_behind);
    glDeleteTextures(1,&texture);cm_destroy(c);r128_mesa_destroy(m->drm);assert(!m->allocations);
    free(m->saved);free(pixels);free(fb);
}
/* fx-legacydrm round 5 (mesa-drm-port.md L.10): page flip under real Mesa.
 * A full-screen lease's client (cm_display.page_flip, the kernel's
 * CIUKI_DRM_INFO_PAGE_FLIP) advertises pfAllowPageFlip as R128EnablePageFlip
 * does; Mesa's r128SwapBuffers then calls r128PageFlip, whose DRM_R128_FLIP
 * runs the original r128_cce_flip: r128_do_init_pageflip at the first one
 * (CRTC_OFFSET/CNTL saved by MMIO, the client's front shown, the flip
 * latch on), then r128_cce_dispatch_flip (WAIT_UNTIL_PAGE_FLIPPED,
 * CRTC_OFFSET of the other plane) per frame. Mesa draws and clears into the
 * plane not shown (driFlipRenderbuffers on the SAREA's pfCurrentPage;
 * r128_cce_dispatch_clear's page swap). No PRESENT; the close's cleanup gives
 * the console its saved scanout back. */
static void flip_replay(unsigned frames) {
    struct mock m={.config=layout(),.dma_gpu=R128_CCE_VERTEX_GPU,.flip_allowed=1};
    m.config.flip=1;
    m.registers[0x224/4]=0;m.registers[0x228/4]=0x00000200u;   /* the console's scanout, a CNTL bit to keep */
    struct r128_mesa_host h={.ctx=&m,.alloc=allocate,.free=deallocate,.submit=submit,.idle=idle,.dma_address=m.dma_gpu,
        .read=crtc_read,.write=crtc_write};
    m.drm=r128_mesa_create(&h,&m.config);assert(m.drm);
    unsigned char *fb=calloc(1,0x1000000);assert(fb);
    struct cm_display d={.driver=6,.chipset=0x5046,.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .double_buffer=1,.alpha_bits=8,.stencil_bits=8,.front=m.config.front,.back=m.config.back,.depth=m.config.depth,
        .color_pitch=2560,.depth_pitch=2560,.texture=m.config.texture,.texture_bytes=m.config.texture_bytes,
        .framebuffer=fb,.framebuffer_bytes=0x1000000,.opaque=&m,.ioctl=control,.page_flip=1};
    struct cm_context *c=cm_create(&d,NULL);assert(c && !cm_flipped(c));
    glViewport(0,0,640,480);glMatrixMode(GL_PROJECTION);glLoadIdentity();glMatrixMode(GL_MODELVIEW);glLoadIdentity();
    for(unsigned f=0;f<frames;f++) {
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();
        assert(!cm_swap(c) && glGetError()==GL_NO_ERROR);
        /* page f+1 is shown: the back plane after odd flips, the front after even */
        assert(m.registers[0x224/4]==((f&1u)?m.config.front:m.config.back));
        assert(m.flips_seen==f+1 && cm_flipped(c));
    }
    assert(!cm_finish(c));
    struct cm_cost cost;cm_get_cost(c,&cost);
    assert(!cost.error && !cost.software_spans && !m.swaps && m.draws>=frames && m.clears>=frames);
    /* r128_do_init_pageflip ran once: two MMIO reads, two writes (the front
     * shown, CNTL with R128_CRTC_OFFSET_FLIP_CNTL added to what it read). */
    assert(m.crtc_reads==2 && m.crtc_writes==2 && m.registers[0x228/4]==(0x00000200u|(1u<<16)));
    /* Mesa drew into both planes, never the shown one (decode asserts it). */
    assert(m.shown_draws[0] && (frames<2 || m.shown_draws[1]));
    /* A flipping client presents by flipping only: PRESENT is refused
     * before anything is staged. */
    unsigned submits=m.submits;
    assert(r128_mesa_flipping(m.drm) && r128_mesa_present(m.drm,0,2560)==-22 && m.submits==submits);
    /* Hostile SAREA page words and a FLIP from a client not laid out for it. */
    struct cm_r128_wire w={.version=CM_R128_WIRE_VERSION};uint32_t fr=0,di=0;
    w.state.pfAllowPageFlip=2;assert(r128_mesa_control(m.drm,DRM_R128_FLIP,&w,sizeof(w),&fr,&di)==-22);
    w.state.pfAllowPageFlip=1;w.state.pfCurrentPage=2;assert(r128_mesa_control(m.drm,DRM_R128_FLIP,&w,sizeof(w),&fr,&di)==-22);
    w.state.pfCurrentPage=1;w.argument[0]=1;assert(r128_mesa_control(m.drm,DRM_R128_FLIP,&w,sizeof(w),&fr,&di)==-22);
    assert(m.submits==submits);
    /* The close's cleanup: the original r128_do_cleanup_pageflip (saved
     * registers by MMIO, page 0 by the ring when page 1 is shown), idle, then
     * the saved console scanout again (page 0 is the client's front here). */
    unsigned flips=m.flips_seen;
    m.stuck=1;assert(r128_mesa_flip_cleanup(m.drm)==-5);m.stuck=0;   /* not idle: the error stands... */
    assert(m.registers[0x224/4]==0 && m.registers[0x228/4]==0x00000200u);   /* ...the console's registers written anyway */
    assert(r128_mesa_flipping(m.drm));
    assert(!r128_mesa_flip_cleanup(m.drm) && !r128_mesa_flipping(m.drm));   /* the retry completes */
    assert(m.registers[0x224/4]==0 && m.registers[0x228/4]==0x00000200u);
    assert(m.flips_seen==flips+(frames&1u));   /* the ring's own page-0 flip only when page 1 was shown */
    submits=m.submits;assert(!r128_mesa_flip_cleanup(m.drm) && m.submits==submits);
    printf("Mesa r128 page flip (%u frames): %u DRM_R128_FLIP, %u+%u draws into the hidden page, no swap blit, PRESENT refused, "
           "console scanout restored PASS\n",frames,frames,m.shown_draws[0],m.shown_draws[1]);
    cm_destroy(c);r128_mesa_destroy(m.drm);assert(!m.allocations);free(m.saved);free(fb);
    /* A verifier not laid out for flipping refuses FLIP before anything is
     * staged, and has no register access at all. */
    struct mock n={.config=layout(),.dma_gpu=R128_CCE_VERTEX_GPU};
    struct r128_mesa_host hn={.ctx=&n,.alloc=allocate,.free=deallocate,.submit=submit,.idle=idle,.dma_address=n.dma_gpu};
    n.drm=r128_mesa_create(&hn,&n.config);assert(n.drm);
    struct cm_r128_wire v={.version=CM_R128_WIRE_VERSION};
    assert(r128_mesa_control(n.drm,DRM_R128_FLIP,&v,sizeof(v),&fr,&di)==-95 && !n.submits && !r128_mesa_flipping(n.drm));
    v.state.pfAllowPageFlip=1;assert(r128_mesa_control(n.drm,DRM_R128_CCE_IDLE,&v,sizeof(v),&fr,&di)==-22);
    assert(!r128_mesa_flip_cleanup(n.drm));
    struct r128_mesa_config bad=layout();bad.flip=2;assert(!r128_mesa_create(&hn,&bad));
    r128_mesa_destroy(n.drm);assert(!n.allocations);
}
int main(void) {
    attachment_transfers();
    getparam_and_present();
    setbuf(stdout,NULL);firmware();struct mock m={.config=layout(),.dma_gpu=R128_CCE_VERTEX_GPU};
    struct r128_mesa_host h={.ctx=&m,.alloc=allocate,.free=deallocate,.submit=submit,.idle=idle,.dma_address=m.dma_gpu};
    m.drm=r128_mesa_create(&h,&m.config);assert(m.drm);
    unsigned char *fb=calloc(1,0x1000000);assert(fb);
    struct cm_display d={.driver=6,.chipset=0x5046,.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .double_buffer=1,.alpha_bits=8,.stencil_bits=8,.front=m.config.front,.back=m.config.back,.depth=m.config.depth,
        .color_pitch=2560,.depth_pitch=2560,.texture=m.config.texture,.texture_bytes=m.config.texture_bytes,
        .framebuffer=fb,.framebuffer_bytes=0x1000000,.opaque=&m,.ioctl=control};
    test_vblank_bridge();
    struct cm_context *unsupported=cm_create(&d,NULL);assert(unsupported);
    assert(!cm_swap_control(unsupported) && cm_set_swap_interval(unsupported,1)==-95);
    cm_destroy(unsupported);
    d.wait_vblank=test_vblank;
    struct cm_context *c=cm_create(&d,NULL);assert(c);
    glViewport(0,0,640,480);glMatrixMode(GL_PROJECTION);glLoadIdentity();glMatrixMode(GL_MODELVIEW);glLoadIdentity();
    GLuint textures[2];glGenTextures(2,textures);
    unsigned char *pixels=malloc(512*512*4);assert(pixels);memset(pixels,0x7f,512*512*4);
    for(unsigned i=0;i<2;i++) {
        glActiveTextureARB(GL_TEXTURE0_ARB+i);glBindTexture(GL_TEXTURE_2D,textures[i]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,i?GL_CLAMP:GL_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
        glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,i?8:512,i?8:512,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);glEnable(GL_TEXTURE_2D);
    }
    glActiveTextureARB(GL_TEXTURE0_ARB);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glEnable(GL_BLEND);
    for(unsigned i=0;i<4;i++) {
        glBlendFunc(i&1?GL_ONE:GL_SRC_ALPHA,i&1?GL_ONE:GL_ONE_MINUS_SRC_ALPHA);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();assert(!cm_finish(c));
        assert((m.registers[0x1c98/4]&0x70u)==0x20u); /* LEQUAL */
        assert((m.registers[0x1ca0/4]&0xff0000u)==(i&1?0x110000u:0x540000u));
        assert((m.registers[0x1cb0/4]&0x1eu)==0x12u && (m.registers[0x1d00/4]&0x1eu)==0x12u); /* LINEAR */
        assert((m.registers[0x1cb0/4]&0x300u)==0 && (m.registers[0x1d00/4]&0x300u)==0x300u); /* REPEAT/CLAMP */
        assert((m.registers[0x1cb4/4]&15u)==3 && (m.registers[0x1d04/4]&15u)==3); /* MODULATE */
        assert(!cm_swap(c));
        assert(glGetError()==GL_NO_ERROR);
    }
    struct cm_cost cost;cm_get_cost(c,&cost);
    assert(m.draws>=4 && m.blits && m.clears && m.swaps==4 && !cost.software_spans && !cost.fallback_mask && !cost.error);
    uint64_t uploaded=m.uploaded;triangle();assert(!cm_finish(c) && m.uploaded==uploaded);
    hostile(&m);indexed(&m);
    printf("Mesa r128 Q3 states: %u draws, %u texture blits, %llu upload bytes, zero software spans/fallback PASS\n",m.draws,m.blits,(unsigned long long)m.uploaded);
    struct cm_context *shared=cm_create(&d,c);assert(shared && cm_share(shared,c));
    /* A texture first uploaded by the share partner is resident in that
     * context's own heap. Destroying the partner must retire its heap (no
     * leak, no callback into freed driver state) and the survivor must
     * upload the still-shared texture again on its next bind. */
    GLuint partner;glGenTextures(1,&partner);
    glActiveTextureARB(GL_TEXTURE0_ARB);glBindTexture(GL_TEXTURE_2D,partner);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);glEnable(GL_TEXTURE_2D);
    triangle();assert(!cm_finish(shared));
    uint64_t partner_upload=m.uploaded;
    cm_destroy(shared);assert(cm_make_current(c));
    glActiveTextureARB(GL_TEXTURE0_ARB);glBindTexture(GL_TEXTURE_2D,partner);
    triangle();assert(!cm_finish(c) && m.uploaded>partner_upload);
    cm_get_cost(c,&cost);assert(!cost.software_spans && !cost.fallback_mask && !cost.error);
    assert(glGetError()==GL_NO_ERROR);
    printf("Mesa r128 share group: partner heap retired, shared texture uploaded again by survivor PASS\n");
    glDeleteTextures(1,&partner);glDeleteTextures(2,textures);
    /* fx-legacydrm round 5: this screen's IRQ_NR is 0 (no interrupt
     * installed): the wait hook alone gives no swap control. */
    test_mesa_no_swap_control(c,1);cm_destroy(c);
    irq_replay(10);irq_replay(0);
    async_replay();
    flip_replay(5);flip_replay(4);   /* fx-legacydrm round 5: the cleanup from page 1 and from page 0 */
    {
        /* fx-legacydrm round 3: a capability context (read_only, no DRM
         * client) gets the no-interrupt answer locally; r128CreateScreen
         * fails on any GETPARAM error and the kernel refuses a context
         * without a client. Nothing reaches the device. */
        unsigned getparams=m.getparams;
        d.read_only=1;
        struct cm_context *caps=cm_create(&d,NULL);
        assert(caps && m.getparams==getparams);
        cm_destroy(caps);d.read_only=0;
        puts("Mesa r128 capability context: screen created with the local IRQ_NR answer, no device request PASS");
    }
    puts("Mesa r128 IRQ_NR answered by the kernel's r128_getparam (0 and 10), no vblank query or sleep on the swap-interval-0 drawable PASS");
    cm_platform_shutdown();r128_mesa_destroy(m.drm);
    assert(!m.allocations);free(m.saved);free(pixels);free(fb);return 0;
}
