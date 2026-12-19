/* SPDX-License-Identifier: MIT
 * fx-mesanv: the complete Mesa 7.11.2 nouveau_vieux driver with the complete
 * libdrm 2.4.33 libdrm_nouveau, through the CiukiOS DRI2/libdrm personality
 * (sdk/mesa/drivers/nouveau), for every NV04-NV2x class Mesa selects. The
 * kernel side is the Linux v3.3 nouveau DRM 0.0.16 stand-in of
 * mesa_nouveau_mock.h; every pushed range is decoded. Gate per chipset and
 * format: context creation through the original screen/context code, no GL
 * error, no software rasterization fallback, hardware draw methods on the
 * chip's 3D class, object classes admitted by the Linux class table, BO
 * coherence (texture upload, ReadPixels read-back) and one swap per frame.
 * fx-drmrender: the capability (read_only) screen on a render client: the
 * stand-in answers only what Linux v6.1.100 drm_ioctl_permit admits for a
 * render-node file (tests/host/drm_render_allow.h: nouveau_drm.c
 * nouveau_ioctls[], whose ABI16 entries are the requests of libdrm 2.4.33,
 * and drm_ioctl.c drm_ioctls[]). The kernel side of this family (nv2d,
 * Linux 3.3 nouveau) has no render minor yet: this proves the SDK side. */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include "ciuki_mesa.h"
#include "mesa_nouveau_mock.h"
#include <ciuki/abi.h>
#include "drm_render_allow.h"
struct chip { uint32_t chipset,device;const char *name;uint32_t tri_class; };
static const struct chip chips[]={
    {0x04,0x0020,"RIVA TNT (NV04)",0x55},{0x05,0x0028,"RIVA TNT2 (NV05)",0x55},
    {0x10,0x0100,"GeForce 256 (NV10)",0x56},{0x11,0x0110,"GeForce2 MX (NV11)",0x96},
    {0x15,0x0150,"GeForce2 GTS (NV15)",0x96},{0x17,0x0170,"GeForce4 MX (NV17)",0x99},
    {0x18,0x0181,"GeForce4 MX AGP8x (NV18)",0x99},{0x20,0x0200,"GeForce3 (NV20)",0x97},
    {0x25,0x0250,"GeForce4 Ti (NV25)",0x597},{0x28,0x0280,"GeForce4 Ti AGP8x (NV28)",0x597}};
static GLuint texture(unsigned size,uint32_t pixel) {
    GLuint id;glGenTextures(1,&id);glBindTexture(GL_TEXTURE_2D,id);
    uint32_t *data=malloc(size*size*4);assert(data);
    for(unsigned level=0,s=size;;level++,s/=2) {
        for(unsigned i=0;i<s*s;i++) data[i]=pixel^((i&1)?0x00202020u:0);
        glTexImage2D(GL_TEXTURE_2D,level,GL_RGBA,s,s,0,GL_RGBA,GL_UNSIGNED_BYTE,data);
        if(s==1) break;
    }
    free(data);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    return id;
}
static void quad(float z,float s) {
    glBegin(GL_QUADS);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,0);glVertex3f(-s,-s,z);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,0);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,0);glVertex3f(s,-s,z);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,1);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,1);glVertex3f(s,s,z);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,1);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,1);glVertex3f(-s,s,z);
    glEnd();
}
static void frame(unsigned n,GLuint t0,GLuint t1,int stencil) {
    glClearColor(.1f*(float)(n%5),.2f,.3f,1);glClearDepth(1);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT|(stencil?GL_STENCIL_BUFFER_BIT:0));
    glMatrixMode(GL_PROJECTION);glLoadIdentity();glFrustum(-1,1,-1,1,1,10);
    glMatrixMode(GL_MODELVIEW);glLoadIdentity();glTranslatef(0,0,-2);glRotatef((float)n*7,0,0,1);
    glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);
    /* untextured smooth triangle strip */
    glDisable(GL_TEXTURE_2D);glShadeModel(GL_SMOOTH);
    glBegin(GL_TRIANGLE_STRIP);
    for(int i=0;i<8;i++) { glColor3f((float)i/8,1-(float)i/8,.5f);glVertex3f(-1+(float)i/4,(i&1)?.5f:-.5f,-1); }
    glEnd();
    /* two-unit modulate with blending and alpha test */
    glActiveTextureARB(GL_TEXTURE0_ARB);glEnable(GL_TEXTURE_2D);glBindTexture(GL_TEXTURE_2D,t0);
    glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    glActiveTextureARB(GL_TEXTURE1_ARB);glEnable(GL_TEXTURE_2D);glBindTexture(GL_TEXTURE_2D,t1);
    glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_ALPHA_TEST);glAlphaFunc(GL_GREATER,.1f);
    glColor4f(1,1,1,.75f);quad(-.5f,.6f);
    glActiveTextureARB(GL_TEXTURE1_ARB);glDisable(GL_TEXTURE_2D);glActiveTextureARB(GL_TEXTURE0_ARB);
    glDisable(GL_ALPHA_TEST);
    /* fog, additive blend, lines */
    glEnable(GL_FOG);glFogi(GL_FOG_MODE,GL_LINEAR);glFogf(GL_FOG_START,1);glFogf(GL_FOG_END,5);
    glBlendFunc(GL_ONE,GL_ONE);quad(-.8f,.3f);glDisable(GL_FOG);glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glBegin(GL_LINES);glColor3f(1,1,0);glVertex3f(-1,-1,-1);glVertex3f(1,1,-1);glEnd();
    if(stencil) {
        glEnable(GL_STENCIL_TEST);glStencilFunc(GL_ALWAYS,1,0xff);glStencilOp(GL_KEEP,GL_KEEP,GL_REPLACE);
        quad(-.3f,.2f);glStencilFunc(GL_EQUAL,1,0xff);glStencilOp(GL_KEEP,GL_KEEP,GL_KEEP);
        glColor3f(0,1,0);quad(-.2f,.5f);glDisable(GL_STENCIL_TEST);
    }
    /* vertex arrays and glDrawElements */
    static const GLfloat v[]={-.9f,-.9f,-1.5f, -.7f,-.9f,-1.5f, -.8f,-.7f,-1.5f, -.6f,-.7f,-1.5f};
    static const GLubyte c[]={255,0,0,255, 0,255,0,255, 0,0,255,255, 255,255,255,255};
    static const GLushort idx[]={0,1,2,2,1,3};
    glEnableClientState(GL_VERTEX_ARRAY);glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3,GL_FLOAT,0,v);glColorPointer(4,GL_UNSIGNED_BYTE,0,c);
    glDrawElements(GL_TRIANGLES,6,GL_UNSIGNED_SHORT,idx);
    glDisableClientState(GL_VERTEX_ARRAY);glDisableClientState(GL_COLOR_ARRAY);
}
static void run(const struct chip *chip,int bits,unsigned depth) {
    const unsigned w=160,h=120,cpp=bits/8,zbits=depth?depth:bits==16?16:24;
    struct nouveau_mock m;nvm_init(&m,chip->chipset,chip->device,w,h,cpp,zbits==16?2:4);
    int stencil=zbits==24;
    struct cm_display d={.driver=CM_NOUVEAU_DRIVER_ID,.chipset=chip->device,.width=w,.height=h,
        .color_bits=bits,.depth_bits=zbits,.double_buffer=1,.alpha_bits=bits==32?8:0,.stencil_bits=stencil?8:0,
        .color_pitch=(w*cpp+63u)&~63u,.depth_pitch=(w*(zbits==16?2:4)+63u)&~63u,.opaque=&m,.ioctl=nouveau_mock_request};
    struct cm_context *ctx=cm_create(&d,NULL);
    if(!ctx) { fprintf(stderr,"%s %d-bit: context creation failed (refused %u)\n",chip->name,bits,m.refused);abort(); }
    assert(m.channels_live==1 && !m.refused);
    const char *renderer=(const char *)glGetString(GL_RENDERER),*ext=(const char *)glGetString(GL_EXTENSIONS);
    assert(renderer && ext && strstr(ext,"GL_ARB_multitexture"));
    GLuint t0=texture(64,0xff8040c0u),t1=texture(32,0x80ffffffu);
    unsigned before_upload=m.bo_writes;
    for(unsigned n=0;n<4;n++) {
        frame(n,t0,t1,stencil);
        assert(glGetError()==GL_NO_ERROR);
        assert(cm_swap(ctx)==0);
    }
    /* texture update between frames, then a read-back through the CPU path */
    uint32_t sub[16*16];for(unsigned i=0;i<256;i++) sub[i]=0xff00ff00u;
    glBindTexture(GL_TEXTURE_2D,t0);glTexSubImage2D(GL_TEXTURE_2D,0,8,8,16,16,GL_RGBA,GL_UNSIGNED_BYTE,sub);
    frame(4,t0,t1,stencil);
    glFinish();
    unsigned reads=m.bo_reads;uint32_t px[4]={0};
    glReadPixels(0,0,2,2,GL_RGBA,GL_UNSIGNED_BYTE,px);
    assert(glGetError()==GL_NO_ERROR && m.bo_reads>reads);
    assert(cm_swap(ctx)==0);
    struct cm_cost cost;cm_get_cost(ctx,&cost);
    if(cost.error || cost.fallback_mask>=2 || !m.draws || !m.class_methods[chip->tri_class] || m.swaps!=5 || !m.moves || !m.relocs ||
       m.bo_writes<=before_upload || m.cpu_preps==0) {
        fprintf(stderr,"%s %d-bit: error %d fallback %u draws %u 3d-methods %u swaps %u writes %u preps %u\n",chip->name,bits,
                cost.error,cost.fallback_mask,m.draws,m.class_methods[chip->tri_class],m.swaps,m.bo_writes,m.cpu_preps);
        abort();
    }
    printf("%s %d-bit Z%u: %s; %u pushbufs, %u ranges, %u methods (%u on class %04x), %u draws, %u relocs after %u moves, %u binds, "
           "%u swaps, %u BO writes (%llu B), %u BO reads, fallback %u, NV04 software methods %d PASS\n",
           chip->name,bits,zbits,renderer,m.pushbufs,m.pushes,m.methods,m.class_methods[chip->tri_class],chip->tri_class,
           m.draws,m.relocs,m.moves,m.binds,m.swaps,m.bo_writes,(unsigned long long)m.write_bytes,m.bo_reads,cost.fallback_mask,m.sw_methods);
    glDeleteTextures(1,&t0);glDeleteTextures(1,&t1);
    cm_destroy(ctx);
    assert(!m.channels_live); /* nouveau_channel_free reached CHANNEL_FREE */
    nvm_free(&m);
}
static void shared(void) {
    struct nouveau_mock m;nvm_init(&m,0x11,0x0110,64,64,4,4);
    struct cm_display d={.driver=CM_NOUVEAU_DRIVER_ID,.chipset=0x0110,.width=64,.height=64,.color_bits=32,.depth_bits=24,
        .double_buffer=1,.color_pitch=256,.depth_pitch=256,.opaque=&m,.ioctl=nouveau_mock_request};
    struct cm_context *a=cm_create(&d,NULL);assert(a);
    GLuint t=texture(16,0xffffffffu);
    /* A second context of the share group: same DRI screen (one GEM handle
     * space, as all DRI2 clients of one X screen), its own channel. */
    struct cm_context *b=cm_create(&d,a);
    assert(b && m.channels_live==2 && glIsTexture(t));
    frame(1,t,t,0);assert(glGetError()==GL_NO_ERROR && cm_swap(b)==0);
    assert(cm_make_current(a) && glIsTexture(t));
    frame(0,t,t,0);assert(glGetError()==GL_NO_ERROR && cm_swap(a)==0);
    cm_destroy(b);
    assert(m.channels_live==1 && cm_make_current(a) && glIsTexture(t));
    frame(2,t,t,0);assert(glGetError()==GL_NO_ERROR && cm_swap(a)==0);
    cm_destroy(a);assert(!m.channels_live);nvm_free(&m);
    puts("nouveau share group: two channels on one DRI screen, shared texture survives the peer's destruction PASS");
}
typedef int (*test_exchange)(void *,struct ciuki_w32_render3d_args *,void *); /* sdk/mesa/device.h cm_exchange */
extern int cm_nouveau_wire_control(void *,test_exchange,unsigned,void *,size_t);
static unsigned exchanged;
static int count_exchange(void *o,struct ciuki_w32_render3d_args *a,void *data) {
    (void)o;(void)data;exchanged++;
    return a->kind==CIUKI_DRM_CONTROL && a->resource==DRM_NOUVEAU_GETPARAM?0:-22;
}
static void wire(void) {
    /* fx-q3cpu round 5: the encoder takes the adapter's cm_nouveau_request. */
    struct { struct cm_nouveau_wire h; struct drm_nouveau_getparam g; } r={{CM_NOUVEAU_WIRE_VERSION,DRM_NOUVEAU_GETPARAM,sizeof(r.g),0},{0,0}};
    struct cm_nouveau_request q={&r.h,NULL,0};
    assert(!cm_nouveau_wire_control(NULL,count_exchange,DRM_NOUVEAU_GETPARAM,&q,sizeof(q)) && exchanged==1);
    r.h.version=2;assert(cm_nouveau_wire_control(NULL,count_exchange,DRM_NOUVEAU_GETPARAM,&q,sizeof(q))==-22);
    r.h.version=CM_NOUVEAU_WIRE_VERSION;r.h.bytes=CM_NOUVEAU_WIRE_LIMIT;assert(cm_nouveau_wire_control(NULL,count_exchange,DRM_NOUVEAU_GETPARAM,&q,sizeof(q))==-22);
    r.h.bytes=sizeof(r.g);assert(cm_nouveau_wire_control(NULL,count_exchange,DRM_NOUVEAU_SETPARAM,&q,sizeof(q))==-22);
    assert(cm_nouveau_wire_control(NULL,count_exchange,DRM_NOUVEAU_GETPARAM,&q,sizeof(q)+1)==-22);
    assert(cm_nouveau_wire_control(NULL,count_exchange,DRM_NOUVEAU_GETPARAM,NULL,sizeof(q))==-22);
    q.data_bytes=4;assert(cm_nouveau_wire_control(NULL,count_exchange,DRM_NOUVEAU_GETPARAM,&q,sizeof(q))==-22); /* data without a pointer */
    assert(exchanged==1);
    puts("nouveau wire: version, length, command and size bounds refused before any exchange PASS");
}
/* fx-drmrender: the wire's command indices (wire.h) as the Linux v6.1.100
 * requests they stand for, under the render-node permission. */
static unsigned render_refused;
static unsigned long linux_request(unsigned command) {
    if(command<=0x06u || (command>=0x40u && command<=0x44u)) return ('d'<<8)|(0x40u+command);   /* DRM_NOUVEAU_* */
    switch(command) {
    case CM_NOUVEAU_GEM_CLOSE: return ('d'<<8)|0x09u;   /* DRM_IOCTL_GEM_CLOSE */
    case CM_NOUVEAU_GEM_FLINK: return ('d'<<8)|0x0au;   /* DRM_IOCTL_GEM_FLINK */
    case CM_NOUVEAU_GEM_OPEN: return ('d'<<8)|0x0bu;    /* DRM_IOCTL_GEM_OPEN */
    /* The CPU's access to the file's own objects (a Linux client maps them). */
    case CM_NOUVEAU_BO_WRITE: case CM_NOUVEAU_BO_READ: return CIUKI_DRM_IOCTL_MAP;
    default: return CIUKI_DRM_IOCTL_PRESENT;            /* SWAP, ADMISSION: the lease holder's */
    }
}
static int render_request(void *opaque,unsigned command,void *data,size_t bytes) {
    int permit=dra_render_permit(&dra_nouveau_table,linux_request(command));
    if(permit) { render_refused++;fprintf(stderr,"render client: command %#x refused %d\n",command,permit);return permit; }
    return nouveau_mock_request(opaque,command,data,bytes);
}
static void probe(const struct chip *chip,GLint texture_size,GLint units) {
    struct nouveau_mock m;nvm_init(&m,chip->chipset,chip->device,64,64,4,4);
    struct cm_display d={.driver=CM_NOUVEAU_DRIVER_ID,.chipset=chip->device,.width=64,.height=64,.color_bits=32,.depth_bits=24,
        .double_buffer=1,.alpha_bits=8,.stencil_bits=8,.color_pitch=256,.depth_pitch=256,.read_only=1,.render=1,.opaque=&m,
        .ioctl=render_request};
    render_refused=0;
    struct cm_context *ctx=cm_create(&d,NULL);
    if(!ctx) { fprintf(stderr,"%s: capability screen refused (%u render refusals, %u stand-in refusals)\n",chip->name,render_refused,m.refused);abort(); }
    char renderer[128],expect[16];
    snprintf(renderer,sizeof(renderer),"%s",(const char *)glGetString(GL_RENDERER));
    snprintf(expect,sizeof(expect),"Mesa DRI nv%02X",chip->chipset);
    const char *vendor=(const char *)glGetString(GL_VENDOR);
    GLint max_texture=0,max_units=0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE,&max_texture);glGetIntegerv(GL_MAX_TEXTURE_UNITS,&max_units);
    assert(glGetError()==GL_NO_ERROR);
    if(strncmp(renderer,expect,strlen(expect)) || !vendor || strcmp(vendor,"Nouveau") || max_texture!=texture_size ||
       max_units!=units || render_refused || m.refused || m.channels_live!=1 || m.swaps) {
        fprintf(stderr,"%s capability screen: \"%s\" / \"%s\", max texture %d units %d, %u render refusals, %u stand-in "
                "refusals, %u channels, %u swaps\n",chip->name,renderer,vendor?vendor:"-",max_texture,max_units,render_refused,
                m.refused,m.channels_live,m.swaps);
        abort();
    }
    unsigned live=0;
    for(unsigned i=0;i<NVM_BOS;i++) live+=m.bos[i].live;
    assert(live>=3+3);   /* the kernel's three DRI2 buffers and the adapter's own three */
    printf("%s capability screen on a render client: %s / %s, max texture %d, %d texture units; every request DRM_RENDER_ALLOW "
           "(no GEM_OPEN/FLINK of the lease holder's names), the adapter's own three buffers, no swap PASS\n",
           chip->name,renderer,vendor,max_texture,max_units);
    cm_destroy(ctx);
    assert(!m.channels_live && !render_refused);
    live=0;
    for(unsigned i=0;i<NVM_BOS;i++) live+=m.bos[i].live;
    assert(live==3);     /* the adapter closed its own buffers with the device; the kernel's three remain */
    nvm_free(&m);
}
static void refusals(void) {
    struct nouveau_mock m;nvm_init(&m,0x10,0x0100,64,64,4,4);
    struct cm_display d={.driver=CM_NOUVEAU_DRIVER_ID,.chipset=0x0100,.width=64,.height=64,.color_bits=16,.depth_bits=24,
        .double_buffer=1,.color_pitch=128,.depth_pitch=256,.opaque=&m,.ioctl=nouveau_mock_request};
    d.stencil_bits=8;d.depth_bits=16;d.depth_pitch=128;assert(!cm_create(&d,NULL)); /* stencil only with Z24S8 */
    d.stencil_bits=0;d.alpha_bits=8;assert(!cm_create(&d,NULL)); /* alpha only with ARGB8888 */
    d.alpha_bits=0;d.color_bits=32;d.color_pitch=200;assert(!cm_create(&d,NULL)); /* 64-byte pitch alignment */
    d.color_pitch=256;d.read_only=1;assert(!cm_create(&d,NULL));
    nvm_free(&m);
    puts("nouveau display refusals: stencil without Z24, alpha without ARGB8888, unaligned pitch, capability context PASS");
}
int main(void) {
    setvbuf(stdout,NULL,_IOLBF,0);
    for(unsigned i=0;i<sizeof(chips)/sizeof(chips[0]);i++) { run(&chips[i],32,0);run(&chips[i],16,0); }
    run(&chips[0],32,16);run(&chips[2],32,16);run(&chips[7],32,16); /* XRGB8888 + Z16 (nouveau_get_configs) */
    shared();
    wire();
    refusals();
    /* fx-drmrender: NV04, NV11, NV20 and NV25. nv04_context.c 191-194 (11 levels, 2 units), nv10_context.c
     * 445-448 (12 levels, 2 units), nv20_context.c 459-461 (4 units; its levels stay Mesa's default
     * MAX_TEXTURE_LEVELS 15 of main/config.h 104, context.c 560: 16384). */
    probe(&chips[0],1024,2);probe(&chips[3],2048,2);probe(&chips[7],16384,4);probe(&chips[8],16384,4);
    puts("mesa nouveau: complete Mesa 7.11.2 nouveau_vieux + libdrm 2.4.33 on NV04-NV2x PASS");
    return 0;
}
