/* SPDX-License-Identifier: MIT; real Mesa -> upstream driver -> Linux verifier. */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include "ciuki_mesa.h"
#include "mesa_unichrome_mock.h"
#include "via_context.h"
#include "via_ioctl.h"
#include "main/context.h"
#undef NDEBUG
#include <assert.h>
static int fail_idle;
static unsigned failed_submissions;
static int fail_recovery;
static int control(void *ctx,unsigned command,void *data,size_t bytes) {
    if(fail_recovery && (command==DRM_VIA_CMDBUF_SIZE || command==DRM_VIA_CMDBUFFER)) {
        failed_submissions++;
        if(failed_submissions==1)return -11; /* active attempt */
        fprintf(stderr,"recovery terminal EIO after %u SDK callbacks\n",failed_submissions);
        return -5; /* uncertified completion */
    }
    return fail_idle && command==DRM_VIA_FLUSH?-13:uc_control(ctx,command,data,bytes);
}
static void triangle(void) {
    glBegin(GL_TRIANGLES);glColor4f(1,.5,.25,.5);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,0);glVertex3f(-.5,-.5,0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,0);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,0);glVertex3f(.5,-.5,0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,1);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,1);glVertex3f(-.5,.5,0);glEnd();
}
static uint32_t modulate(uint32_t a,uint32_t b) {
    uint32_t result=0;
    for(unsigned s=0;s<32;s+=8) result|=((((a>>s)&255)*((b>>s)&255)+127)/255)<<s;
    return result;
}
static unsigned fuzz_submits;
static int fuzz_submit(void *ctx,const uint32_t *p,unsigned words) {
    (void)ctx;assert(!(words&1) && words<=34096);fuzz_submits++;
    for(unsigned i=0;i<words;i+=2) {
        unsigned r=p[i];
        assert(r==0x43c || (r>=0x440 && r<=0x47c && !(r&3)) ||
            r==0 || r==4 || r==8 || r==12 || r==16 || r==24 || r==44 || r==48 || r==52 || r==56);
    }
    return 0;
}
static void fuzz(const struct uc_mock *source,const struct uc_mesa_config *config) {
    struct uc_mesa_host host={NULL,uc_allocate,uc_deallocate,fuzz_submit};
    struct uc_mesa_drm *m=uc_mesa_create(&host,config);assert(m);
    uint32_t buffer[15001],random=0x715ac923;unsigned accepted=0,refused=0;
    for(unsigned i=0;i<5000;i++) {
        memcpy(buffer,source->captured,source->captured_bytes);
        unsigned words=source->captured_bytes/4;
        random=random*1664525u+1013904223u;unsigned index=random%words;
        random=random*1664525u+1013904223u;
        buffer[index]^=random;
        if(i%4==0) { words=4;buffer[0]=0xfe050000;buffer[1]=random;buffer[2]=0xf60000;buffer[3]=0; }
        if(i%4==1) {
            words=34;buffer[0]=0xf210f110;buffer[1]=0x14030000;
            for(unsigned j=2;j<words;j++) { random=random*1664525u+1013904223u;buffer[j]=random; }
        }
        drm_via_cmdbuffer_t b={(char *)buffer,words*4};
        unsigned previous=fuzz_submits;int e=uc_mesa_ioctl(m,DRM_VIA_PCICMD,&b,sizeof(b));
        if(e) { assert(fuzz_submits==previous);refused++; } else accepted++;
    }
    uc_mesa_destroy(m);assert(accepted && refused);
    printf("VIA parser mutation audit: 5000 GL/stipple/video-count streams, accepted=%u refused=%u, bounded MMIO and no rejected prefix PASS\n",accepted,refused);
}
static void rejections(struct uc_mock *m) {
    unsigned submits=m->submits;
    uint32_t captured[15001];assert(m->captured_bytes);
    memcpy(captured,m->captured,m->captured_bytes);captured[m->captured_bytes/4]=0xdeadbeef;
    drm_via_cmdbuffer_t replay={(char *)captured,m->captured_bytes+4};
    assert(uc_control(m,DRM_VIA_PCICMD,&replay,sizeof(replay))==-22); /* whole valid GL draw + bad tail */
    const struct { unsigned bank,reg;uint32_t value; } mutations[]={
        {0x10000,0x40,0}, {0x10000,0x10,0}, {0x10000,0x41,0x100},
        {0x20000,0,0xeffff0}, {0x20000,0x2b,0}, {0x20000,0x51,15},
        {0x10000,0x70,481}, {0x10000,0x7c,1}
    };
    for(unsigned k=0;k<sizeof(mutations)/sizeof(*mutations);k++) {
        memcpy(captured,m->captured,m->captured_bytes);replay.size=m->captured_bytes;
        unsigned bank=~0u,changed=0;
        for(unsigned i=0;i<replay.size/4;i++) {
            if(captured[i]==0xf210f110 && i+1<replay.size/4) bank=captured[++i];
            else if(bank==mutations[k].bank && captured[i]>>24==mutations[k].reg) {
                captured[i]=(mutations[k].reg<<24)|mutations[k].value;changed=1;break;
            }
        }
        assert(changed && uc_control(m,DRM_VIA_PCICMD,&replay,sizeof(replay))==-22);
    }
    uint32_t stream[]={0xf210f110u,0x10000,0x40000000,0xdeadbeef};
    drm_via_cmdbuffer_t b={(char *)stream,sizeof(stream)};
    assert(uc_control(m,DRM_VIA_PCICMD,&b,sizeof(b))==-22);
    uint32_t video[]={0xfe050000,0x80000000,0x00f60000,0};
    b=(drm_via_cmdbuffer_t){(char *)video,sizeof(video)};
    assert(uc_control(m,DRM_VIA_PCICMD,&b,sizeof(b))==-22); /* wrapped 2*count */
    uint32_t stipple[34]={0xf210f110,0x14030000};
    b=(drm_via_cmdbuffer_t){(char *)stipple,sizeof(stipple)-4};
    assert(uc_control(m,DRM_VIA_PCICMD,&b,sizeof(b))==-22);
    b=(drm_via_cmdbuffer_t){(char *)stream,sizeof(stream)};
    stream[3]=0xf0000000;assert(uc_control(m,DRM_VIA_PCICMD,&b,sizeof(b))==-22); /* truncated header1 */
    b.size=3;assert(uc_control(m,DRM_VIA_PCICMD,&b,sizeof(b))==-22);
    stream[0]=0xf0000000u|0xa4;stream[1]=0; b.size=8; /* scanout register */
    assert(uc_control(m,DRM_VIA_PCICMD,&b,sizeof(b))==-22);
    stream[0]=0xf210f110u;stream[1]=0x20000;stream[2]=0x7b000003;b.size=12;
    assert(uc_control(m,DRM_VIA_PCICMD,&b,sizeof(b))==-22);
    uint32_t zero_width[]={0xf210f110,0,0xec000000,0xee000000,0,0};
    b=(drm_via_cmdbuffer_t){(char *)zero_width,sizeof(zero_width)};
    assert(uc_control(m,DRM_VIA_PCICMD,&b,sizeof(b))==-22);
    assert(m->submits==submits);
    assert(m->rejected==17);
    /* A qualified owner restores its own register baseline after every call.
     * Replay a Linux-style delta containing vertices only: cached private
     * state must reach hardware again before this draw. */
    unsigned start=0,end=m->captured_bytes/4;
    for(unsigned i=0;i+1<end;i++) if(m->captured[i]==0xf210f110 && !m->captured[i+1]) { start=i;break; }
    assert(start);
    for(unsigned i=start+2;i<end;i++) if(m->captured[i]==0xf210f110) { end=i;break; }
    memcpy(captured,m->captured+start,(end-start)*4);
    replay=(drm_via_cmdbuffer_t){(char *)captured,(end-start)*4};
    memset(m->state,0,sizeof(m->state));unsigned draws=m->triangles;
    assert(!uc_control(m,DRM_VIA_PCICMD,&replay,sizeof(replay)) && m->triangles==draws+1);
    assert(m->state[0][0x40]==uc_layout().back && m->state[0][0x42]==0x90a00);
    stipple[2]=0xf210f110;stipple[33]=0xf0000000;b.size=sizeof(stipple);
    b.buf=(char *)stipple;assert(!uc_control(m,DRM_VIA_PCICMD,&b,sizeof(b)));
    puts("VIA verifier: valid GL draw + bad tail, private color/depth/high address/texture footprint/pitch/height/clip/offset, truncation, alignment, scanout, AGP texture, zero vertex width emit no prefix PASS");
}
int main(int argc,char **argv) {
    setbuf(stdout,NULL);struct uc_mock m={.units=1};struct uc_mesa_config c=uc_layout();
    if(argc>1) c.chipset=(uint32_t)strtoul(argv[1],NULL,0);
    if(argc>2) { c.depth_bits=16;c.depth_pitch=1280; }
    struct uc_mesa_host h={&m,uc_allocate,uc_deallocate,uc_submit};
    m.drm=uc_mesa_create(&h,&c);assert(m.drm);
    drm_via_mem_t allocations[512]={0};
    for(unsigned i=0;i<512;i++) {
        allocations[i].size=16;
        assert(!uc_control(&m,DRM_VIA_ALLOCMEM,&allocations[i],sizeof(allocations[i])));
        assert(allocations[i].index==i+1 && allocations[i].offset==c.texture+i*16);
    }
    for(unsigned i=0;i<512;i+=2) assert(!uc_control(&m,DRM_VIA_FREEMEM,&allocations[i],sizeof(allocations[i])));
    drm_via_mem_t reused={.size=16};
    assert(!uc_control(&m,DRM_VIA_ALLOCMEM,&reused,sizeof(reused)) && reused.index==1 && reused.offset==c.texture);
    assert(!uc_control(&m,DRM_VIA_FREEMEM,&reused,sizeof(reused)));
    for(unsigned i=1;i<512;i+=2) assert(!uc_control(&m,DRM_VIA_FREEMEM,&allocations[i],sizeof(allocations[i])));
    drm_via_mem_t holes[4]={{.size=64},{.size=16},{.size=32},{.size=16}},best={.size=32};
    for(unsigned i=0;i<4;i++) assert(!uc_control(&m,DRM_VIA_ALLOCMEM,&holes[i],sizeof(holes[i])));
    assert(!uc_control(&m,DRM_VIA_FREEMEM,&holes[0],sizeof(holes[0])));
    assert(!uc_control(&m,DRM_VIA_FREEMEM,&holes[2],sizeof(holes[2])));
    assert(!uc_control(&m,DRM_VIA_ALLOCMEM,&best,sizeof(best)) && best.offset==c.texture+80);
    assert(!uc_control(&m,DRM_VIA_FREEMEM,&best,sizeof(best)));
    assert(!uc_control(&m,DRM_VIA_FREEMEM,&holes[1],sizeof(holes[1])));
    assert(!uc_control(&m,DRM_VIA_FREEMEM,&holes[3],sizeof(holes[3])));
    unsigned char *fb=calloc(1,0x1000000),*aperture=calloc(1,8192u*480*5);assert(fb && aperture);
    struct cm_display d={.driver=5,.chipset=c.chipset,.width=640,.height=480,.color_bits=32,.depth_bits=c.depth_bits,
        .double_buffer=1,.alpha_bits=8,.stencil_bits=c.depth_bits==24?8:0,.front=c.front,.back=c.back,.depth=c.depth,
        .color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,.texture=c.texture,.texture_bytes=c.texture_bytes,
        .framebuffer=fb,.aperture=aperture,.framebuffer_bytes=0x1000000,.aperture_bytes=8192u*480*5,
        .aperture_pitch=8192,.opaque=&m,.ioctl=control};
    struct cm_context *ctx=cm_create(&d,NULL);assert(ctx);
    if(argc>3) {
        struct via_context *v=VIA_CONTEXT(_mesa_get_current_context());
        if(!strcmp(argv[3],"recovery-abort")) {
            fail_recovery=1;v->useAgp=1;
            glViewport(0,0,640,480);glClear(GL_COLOR_BUFFER_BIT);triangle();glFlush();
            fputs("ERROR: failed recovery returned\n",stderr);abort();
        }
        v->lastDma=0;v->lastBreadcrumbWrite=2;v->lastBreadcrumbRead=1;fail_idle=1;
        viaWaitIdle(v,GL_FALSE);fputs("ERROR: failed idle returned\n",stderr);abort();
    }
    glViewport(0,0,640,480);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    GLuint textures[2];glGenTextures(2,textures);
    for(unsigned unit=0;unit<2;unit++) {
        unsigned side=unit?8:512;uint32_t *data=malloc(side*side*4);assert(data);
        memset(data,255,side*side*4);glActiveTextureARB(GL_TEXTURE0_ARB+unit);
        glBindTexture(GL_TEXTURE_2D,textures[unit]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP);
        glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,side,side,0,GL_RGBA,GL_UNSIGNED_BYTE,data);glEnable(GL_TEXTURE_2D);free(data);
    }
    triangle();glFinish();assert(glGetError()==GL_NO_ERROR);
    struct cm_cost cost;cm_get_cost(ctx,&cost);
    printf("VIA cost: error=%d fallback=%x spans=%llu submits=%llu triangles=%u\n",cost.error,cost.fallback_mask,(unsigned long long)cost.software_spans,(unsigned long long)cost.submissions,m.triangles);
    assert(!cost.error && !cost.fallback_mask && !cost.software_spans && cost.draws && m.triangles==1);
    assert(m.state[0][0x15]==0x30000); /* LEQUAL */
    assert((m.state[0][0x34]&0x3f0)==0x20 && (m.state[0][0x35]&0xfc)==0x48); /* Asrc / 1-Asrc */
    for(unsigned unit=0;unit<2;unit++) {
        assert((m.state[unit+1][0x78]&0xfcf0)==0x2490); /* magnification/minification LINEAR in S and T */
        assert((m.state[unit+1][0x79]&0x3f0000)==0xa0000); /* S REPEAT, T CLAMP */
        assert((m.state[unit+1][0x4b]&15)==(unit?3:9) && (m.state[unit+1][0x51]&15)==(unit?3:9));
        uint32_t diffuse=0x80604020,texture=0xc0204080,current=0x40808040;
        assert(uc_mock_combine(&m,unit,diffuse,texture,unit?current:diffuse)==modulate(unit?current:diffuse,texture));
    }
    glBlendFunc(GL_ONE,GL_ONE);triangle();glFinish();assert(m.triangles==2);
    assert((m.state[0][0x34]&0x3f0)==0x150 && (m.state[0][0x35]&0xfc)==0x54);
    assert(!cm_swap(ctx));assert(m.blits);
    fuzz(&m,&c);
    rejections(&m);
    glDeleteTextures(2,textures);cm_destroy(ctx);uc_mesa_destroy(m.drm);free(fb);free(aperture);
    puts("Mesa UniChrome Q3 states, two texture units, blend pairs, LEQUAL, LINEAR, REPEAT/CLAMP, MODULATE PASS");return 0;
}
