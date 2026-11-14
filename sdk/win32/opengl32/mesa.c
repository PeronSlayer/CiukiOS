/* SPDX-License-Identifier: MIT
 * Shared WGL-to-static-Mesa bridge. Device nomination and all chip code are
 * behind the copied device protocol and sdk/mesa's adapter registry. */
#include "internal.h"
#include "mesa.h"
#if defined(W32_HOST_MODEL) && !defined(CIUKI_MESA_HOST)
/* Existing provider fixtures supply their own simulated GL driver. The real
 * Mesa/DRM fixture opts into the production bridge with CIUKI_MESA_HOST. */
int gl_mesa_bind(struct gl_context *c) { (void)c; return 0; }
void gl_mesa_unbind(struct gl_context *c) { (void)c; }
void gl_mesa_close(struct gl_context *c) { (void)c; }
int gl_mesa_dispatch(struct gl_context *c,unsigned i,const union gl_arg *a,union gl_arg *r) { (void)c;(void)i;(void)a;(void)r;return 0; }
int gl_mesa_present(struct gl_context *c,int front) { (void)c;(void)front;return -1; }
void *gl_mesa_context(struct gl_context *c) { (void)c; return 0; }
int gl_mesa_share(struct gl_context *s,struct gl_context *d) { (void)s;(void)d;return 1; }
int gl_mesa_extension(const char *name) { (void)name;return 1; }
void gl_mesa_shutdown(void) {}
#else
#include "../../mesa/device.h"
struct shared_device { struct cm_device *device; unsigned refs; };
struct mesa_state { struct shared_device *shared; struct cm_context *context; struct cm_cost previous; unsigned frames; };
static struct shared_device *shared;
static int exchange(void *unused,struct ciuki_w32_render3d_args *a,void *payload) {
    (void)unused;
    a->result=a->error=0;
#ifdef W32_HOST_MODEL
    extern int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *,void *);
    return gl_mesa_host_exchange(a,payload);
#else
    extern DWORD w32r_gate(DWORD,DWORD,DWORD,DWORD);
    a->address=(uint32_t)(uintptr_t)payload;
    int e=(int32_t)w32r_gate(CIUKI_SYS_W32,(DWORD)(uintptr_t)a,sizeof(*a),0);
    return e<0?e:a->error?-(int)a->error:a->result?0:-5;
#endif
}
void *gl_mesa_context(struct gl_context *c) {
    struct mesa_state *m=c->mesa_private; return m?m->context:0;
}
int gl_mesa_bind(struct gl_context *c) {
    struct ciuki_w32_render3d_args a={0};
    struct mesa_state *m=c->mesa_private;
    if(!m && c->mesa_selected) return 0;
    c->mesa_selected=1;
    if(!gl_mesa_lease(c,&a)) return m?-1:0;
    if(m) return cm_device_matches(m->shared->device,&a) && cm_make_current(m->context)?1:-1;
    if(shared && !cm_device_matches(shared->device,&a)) return 0;
    int fresh=!shared;
    if(fresh) {
        gl_hw_coherent(c); gl_hw_close(c);
        struct cm_device *device=cm_device_open(exchange,0,&a);
        if(!device) return 0;
        shared=gl_alloc(sizeof(*shared));
        if(!shared) { cm_device_close(device); return 0; }
        shared->device=device;
    }
    m=gl_alloc(sizeof(*m));
    if(m) {
        m->context=cm_device_context(shared->device,gl_mesa_share_peer(c),c->doublebuffer,c->alpha_bits,c->stencil_bits);
        m->shared=shared;
    }
    if(!m || !m->context) {
        gl_dealloc(m);
        if(fresh) { cm_device_close(shared->device); gl_dealloc(shared); shared=0; }
        return 0;
    }
    shared->refs++; c->mesa_private=m;
    gl_mesa_gamma_block(c);
    gl_hw_close(c);
    if(!c->doublebuffer) {
        ((void (*)(unsigned))cm_get_proc("glDrawBuffer"))(GL_FRONT);
        ((void (*)(unsigned))cm_get_proc("glReadBuffer"))(GL_FRONT);
    }
    c->path_hardware=1; c->path_reason="mesa";
    return 1;
}
void gl_mesa_close(struct gl_context *c) {
    struct mesa_state *m=c->mesa_private; if(!m) return;
    cm_destroy(m->context); c->mesa_private=0;
    if(!--m->shared->refs) {
        cm_device_close(m->shared->device); gl_dealloc(m->shared); shared=0;
    }
    gl_dealloc(m);
}
void gl_mesa_unbind(struct gl_context *c) {
    struct mesa_state *m=c->mesa_private;
    if(m) { (void)cm_finish(m->context); (void)cm_make_current(NULL); }
}
int gl_mesa_share(struct gl_context *s,struct gl_context *d) {
    struct mesa_state *src=s->mesa_private,*dst=d->mesa_private;
    if(!dst) return 1;
    return src && src->shared==dst->shared && cm_share(dst->context,src->context);
}
int gl_mesa_extension(const char *name) { return cm_get_proc(name)!=0; }
int gl_mesa_dispatch(struct gl_context *c,unsigned id,const union gl_arg *a,union gl_arg *result) {
    if(!c->mesa_private) return 0;
    struct mesa_state *m=c->mesa_private;
    if(!cm_make_current(m->context)) { gl_error(c,GL_INVALID_OPERATION); return 1; }
    if(id==ID_glGetError && c->error) { result->i=c->error; c->error=0; return 1; }
    switch(id) {
#include "mesa_dispatch.inc"
    default: cm_error(GL_INVALID_OPERATION); break;
    }
    struct cm_cost cost; cm_get_cost(m->context,&cost);
    if(cost.error) cm_error(GL_INVALID_OPERATION);
    if(id==ID_glFlush || id==ID_glFinish) {
        int buffer=GL_BACK;
        ((void (*)(unsigned,int *))cm_get_proc("glGetIntegerv"))(GL_DRAW_BUFFER,&buffer);
        if((buffer==GL_FRONT || buffer==GL_FRONT_AND_BACK) && !gl_mesa_present(c,1)) cm_error(GL_INVALID_OPERATION);
    }
    return 1;
}
static void text(char *line,unsigned *at,const char *s) {
    while(*s && *at<245) line[(*at)++]=*s++;
}
static void number(char *line,unsigned *at,const char *key,uint64_t n) {
    text(line,at,key); char digits[24]; unsigned count=0;
    do { digits[count++]=(char)('0'+n%10); n/=10; } while(n);
    while(count && *at<245) line[(*at)++]=digits[--count];
}
int gl_mesa_present(struct gl_context *c,int front) {
    struct mesa_state *m=c->mesa_private; if(!m) return -1;
    struct ciuki_w32_render3d_args lease={0};
    if(!gl_mesa_lease(c,&lease) || !cm_device_matches(m->shared->device,&lease)) return 0;
    int e=(front || !c->doublebuffer)?cm_finish(m->context):cm_swap(m->context);
    if(!e) e=cm_device_present(m->shared->device);
    struct cm_cost now; cm_get_cost(m->context,&now);
    if(e || now.error) return 0;
    c->hardware_draws+=now.draws-m->previous.draws;
    c->software_draws+=now.software_spans-m->previous.software_spans;
    m->frames++;
    /* fx-q3mesa2: the owner's hardware runs need the software-fallback and
     * batching figures without setting CIUKI_GL_CENSUS: frames 1 and 60 and
     * every 600th go to the kernel log by default (one bounded line; the
     * figures are for that one frame). The census keeps its 60-frame rate. */
    if(m->frames==1 || m->frames==60 || m->frames%600==0 || (c->census && m->frames%60==0)) {
        char line[256]; unsigned at=0;
        text(line,&at,c->census?"MESA_FRAME":"[gl] mesa");
        number(line,&at," frame=",m->frames);
        number(line,&at," submissions=",now.submissions-m->previous.submissions);
        number(line,&at," draws=",now.draws-m->previous.draws);
        number(line,&at," software_spans=",now.software_spans-m->previous.software_spans);
        number(line,&at," command_bytes=",now.command_bytes-m->previous.command_bytes);
        number(line,&at," vertex_bytes=",now.vertex_bytes-m->previous.vertex_bytes);
        number(line,&at," upload_bytes=",now.upload_bytes-m->previous.upload_bytes);
        number(line,&at," fallback=",now.fallback_mask);
        text(line,&at,"\n"); gl_debug_write(line,at);
    }
    m->previous=now;
    return 1;
}
void gl_mesa_shutdown(void) { cm_platform_shutdown(); }
#endif
