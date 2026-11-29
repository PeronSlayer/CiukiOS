/* Production GL/GDI/wire to the independent VIA PCI engine model, selected
 * by KERNEL_FAMILIES['unichrome'] (GL_KERNEL_FAMILY_UNICHROME) through the
 * shared kernel_engine.c/quake3.c family harness. Scenarios: complete,
 * complete-multipass and an opengl32 refusal (fogged models).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "../../unichrome3d_fake.h"
#include "../../../../src/kernel/drivers/video/render3d_transport.h"
#include "../../../../sdk/win32/opengl32/backend.h"
#include "../../../../sdk/win32/opengl32/encode.h"
#define CHECK(x) assert(x)
static struct render3d_service scratch3d;
const struct fb_device *fbdev_get(void) { return &uc_framebuffer; }
static const struct render3d_family family={.status=R3D_UNQUALIFIED,.backend=uc3d_backend};
static const struct display_driver driver={.render3d=&family};
const struct display_driver *display_driver_bound(void) { return &driver; }
/* fx-gpuhist round 25: render3d_native.c brackets every owner call with the display-driver
 * entry (KM10.3); this harness binds the owner statically, so the entry is the identity token
 * of tests/host/matrox3d_service_test.c (no module is being removed here). */
bool display_driver_enter(struct display_binding_ref *ref) { *ref=(struct display_binding_ref){0}; return true; }
void display_driver_leave(const struct display_binding_ref *ref) { (void)ref; }
int uc3d_owner_attach(struct render3d_service *s,const struct render3d_host *h,uint32_t generation)
{
    if (!uc3d_backend()->qualified(&uc_device,generation)) return -ENODEV;
    if (uc_device.consumer) return -EBUSY;
    render3d_init(s,h,generation,uc3d_backend(),&uc_device,uc_device.heap); uc_device.consumer=s; return 0;
}
static unsigned wire_pid=7, lease_token, lease_generation, wire_presented;
static uint32_t frame_pixels[1024*768];
static unsigned mode_width=640,mode_height=480;
static unsigned work_submissions,work_vertices[2],work_refusals;
static uint64_t work_peak,work_total;
void gl_kernel_work_reset(void) {
    work_submissions=work_refusals=0; work_peak=work_total=0;
    memset(work_vertices,0,sizeof(work_vertices));
}
void gl_kernel_work_check(unsigned w,unsigned h) {
    CHECK(work_submissions==2 && work_vertices[0]==12 && work_vertices[1]==3);
    CHECK(!work_refusals && work_peak==4*(uint64_t)w*h && work_total==5*(uint64_t)w*h);
    printf("PASS production pixel-work split: %ux%u five full-target boxes, batches=4+1, peak=%llu total=%llu, zero wire refusals\n",
        w,h,(unsigned long long)work_peak,(unsigned long long)work_total);
}
void gl_kernel_mode(unsigned w,unsigned h) { mode_width=w; mode_height=h; }
uint64_t gl_kernel_fragments(void) { return uc_fake.fragments; }
static int present_wire(void *ctx,uint32_t pid,const struct ciuki_w32_render3d_args *a,
                        const void *data,uint32_t bytes)
{
    (void)ctx;
    if (pid!=7 || a->token!=lease_token || a->generation!=lease_generation) return -EACCES;
    memcpy(frame_pixels,data,bytes); wire_presented++; return 0;
}
void gl_kernel_setup(int qualified)
{
    uc_prepare(mode_width,mode_height);
    uc_framebuffer.present=true;
    if (qualified) {
        struct render3d_host host={&uc_fake,uc_alloc,uc_free,uc_clock,0};
        int error=uc3d_probe(&uc_device,&host);
        if (error) fprintf(stderr,"VIA GL probe error=%d phase=%u actual=%x expected=%x lost=%d\n",error,uc_device.precision_phase,uc_device.actual,uc_device.expected,uc_device.lost);
        CHECK(!error);
    }
    struct render3d_host host={&uc_fake,uc_alloc,uc_free,uc_clock,0};
    render3d_init(&scratch3d,&host,42,uc3d_backend(),&uc_device,uc_device.heap);
    uc_device.consumer=&scratch3d; wire_pid=7;
    lease_token=1234; lease_generation=42; wire_presented=0;
}
void gl_kernel_teardown(void)
{
    CHECK(!render3d_close(&scratch3d)); uc_device.consumer=0; uc_finish();
}
void gl_kernel_revoke(void) { lease_token++; }
void gl_kernel_process_exit(void) { render3d_process_exit(&scratch3d,7); }
unsigned gl_kernel_draws(void) { return uc_fake.draws; }
unsigned gl_kernel_copies(void) { return uc_fake.copies; }
unsigned gl_kernel_writes(void) { return uc_fake.writes; }
unsigned gl_kernel_presents(void) { return wire_presented; }
const uint32_t *gl_kernel_pixels(void) { return frame_pixels; }
int w32_render3d_host_exchange(struct ciuki_w32_render3d_args *a,void *payload)
{
    /* Independent RAM snapshot is the syscall staging seam. No process
     * pointer reaches the service; READ/QUERY publish only on success. */
    struct ciuki_w32_render3d_args copied=*a;
    void *data=copied.bytes ? calloc(1,copied.bytes) : 0;
    bool output=a->action==CIUKI_R3D_QUERY || a->action==CIUKI_R3D_READ;
    if (copied.bytes && !data) return -ENOMEM;
    if (copied.bytes && !output && a->action!=CIUKI_R3D_PRESENT) {
        CHECK(payload); memcpy(data,payload,copied.bytes);
    }
    struct render3d_transport t={&scratch3d,0,present_wire};
    int e=render3d_transport_dispatch(&t,wire_pid,&copied,data,copied.bytes);
    if (a->action==CIUKI_R3D_SUBMIT) {
        const struct render3d_request *q=data;
        if (e) work_refusals++;
        if (!e && q->count) {
            uint64_t work=0;
            for (unsigned i=0;i<q->count;i+=3) {
                int xmin=q->vertices[i].x,xmax=xmin,ymin=q->vertices[i].y,ymax=ymin;
                for (unsigned j=i+1;j<i+3;j++) {
                    int x=q->vertices[j].x,y=q->vertices[j].y;
                    if (x<xmin) xmin=x;
                    if (x>xmax) xmax=x;
                    if (y<ymin) ymin=y;
                    if (y>ymax) ymax=y;
                }
                work+=(uint64_t)((xmax-xmin+65535)>>16)*((ymax-ymin+65535)>>16);
            }
            if (work_submissions<2) work_vertices[work_submissions]=q->count;
            work_submissions++; work_total+=work;
            if (work>work_peak) work_peak=work;
        }
    }
    if (!e && output) memcpy(payload,data,copied.bytes);
    if (!e) *a=copied;
    free(data); return e;
}

/* H1 measurements run after the real per-boot fake-silicon qualification. */
static unsigned admission_live,admission_class,admission_scope;
static uint64_t admission_downloads;
unsigned gl_kernel_h1_scenarios(void) { return 3; }
void gl_savage_scope(unsigned s) { admission_scope=s; }
static uint64_t admission_gpu,admission_cpu,admission_world,admission_entities;
static uint64_t admission_world_ok,admission_entities_ok,admission_refused[6];
static unsigned admission_switches,admission_previous;
void gl_savage_class(unsigned which) { admission_class=which; }
void gl_savage_begin(void) {
    admission_live=1; admission_gpu=admission_cpu=admission_world=admission_entities=0;
    admission_world_ok=admission_entities_ok=admission_switches=admission_previous=0;
    memset(admission_refused,0,sizeof(admission_refused));
    admission_downloads=uc_device.downloads;
}
void gl_host_draw(const struct sw_state *s,const struct sw_vertex *v,int hardware) {
    if (!admission_live) return;
    static struct gl_hw_command g;
    static struct render3d_request q;
    struct ciuki_r3d_caps caps; uc3d_backend()->query_caps(&uc_device,&caps);
    g=(struct gl_hw_command){.state=*s,.count=3}; memcpy(g.vertices,v,3*sizeof(*v));
    bool eligible=!gl_hw_encode(&caps,&g,1,2,0,&q);
    if (admission_class==1) { admission_world++; admission_world_ok+=eligible; }
    if (admission_class==2) { admission_entities++; admission_entities_ok+=eligible; }
    if (!eligible) {
        unsigned reason=s->alpha_test ? 0 : s->blend && (s->sfactor==GL_DST_COLOR || s->dfactor==GL_DST_COLOR) ? 1 :
            s->fog ? 2 : s->offset ? 3 : 4;
        admission_refused[reason]++;
    } else if (!hardware) admission_refused[5]++; /* context already software */
    if (hardware) admission_gpu++; else admission_cpu++;
    unsigned current=hardware ? 1 : 2;
    if (admission_previous && current!=admission_previous) admission_switches++;
    admission_previous=current;
}
void gl_savage_end(unsigned w,unsigned h,unsigned frame,unsigned gpu_draws,uint64_t gpu_fragments,
                   uint64_t cpu_draws,uint64_t cpu_fragments) {
    admission_live=0;
    static const char *const scopes[]={"complete","complete-multipass","refusal"};
    uint64_t downloads=uc_device.downloads-admission_downloads;
    printf("GL_UNICHROME_H1 scope=%s width=%u height=%u frame=%u gpu_draws=%u gpu_fragments=%llu cpu_draws=%llu cpu_fragments=%llu "
        "eligible_world=%llu/%llu eligible_entities=%llu/%llu queued_gpu=%llu direct_cpu=%llu switches=%u queued_switches=%u "
        "refused_alpha=%llu refused_blend=%llu refused_fog=%llu refused_offset=%llu refused_numeric=%llu context_software=%llu downloads=%llu\n",
        scopes[admission_scope],w,h,frame,gpu_draws,(unsigned long long)gpu_fragments,(unsigned long long)cpu_draws,(unsigned long long)cpu_fragments,
        (unsigned long long)admission_world_ok,(unsigned long long)admission_world,
        (unsigned long long)admission_entities_ok,(unsigned long long)admission_entities,
        (unsigned long long)admission_gpu,(unsigned long long)admission_cpu,gpu_draws ? admission_switches : 0,admission_switches,
        (unsigned long long)admission_refused[0],(unsigned long long)admission_refused[1],
        (unsigned long long)admission_refused[2],(unsigned long long)admission_refused[3],
        (unsigned long long)admission_refused[4],(unsigned long long)admission_refused[5],(unsigned long long)downloads);
    CHECK(admission_world && admission_entities);
    if (admission_scope==2) {
        /* fx-gl-fallback: opengl32 draws only the 600 fogged model triangles
         * on the CPU, over a synchronised (downloaded) copy of the targets;
         * the context stays on the engine for the other 2400 in every frame. */
        CHECK(gpu_draws==2400 && gpu_fragments && cpu_draws==600 && admission_refused[2]==600 && downloads);
        CHECK(!admission_refused[0] && !admission_refused[1] && !admission_refused[3] && !admission_refused[4]);
        CHECK(admission_gpu==2400 && !admission_refused[5] && admission_switches==2);
        return;
    }
    CHECK(admission_world_ok*100>=95*admission_world && admission_entities_ok*100>=95*admission_entities);
    CHECK(admission_switches<=1);
    CHECK(gpu_draws==(admission_scope ? 4600u : 3000u) && gpu_fragments && !cpu_draws && !admission_switches);
    for (unsigned i=0;i<6;i++) CHECK(!admission_refused[i]);
}
