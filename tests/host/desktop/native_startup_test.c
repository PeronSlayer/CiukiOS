/* SPDX-License-Identifier: MIT
 * Production native launch through first DAMAGE and completed composition.
 * OS seams are the same read-only surface/channel replay as resize tests. */
#include "replay_base.h"
#include "resize_transport.h"
#include "fake_vfs.h"
#include "../../../apps/files/app.h"
#include "../../../apps/libdeskui/clipboard.h"
#include <assert.h>
#include <ciuki/surface.h>

static struct desktop desktop;
static struct files_app app;
static struct du_ui ui;
static struct du_window window;
static unsigned first_frames, presents;
static uint32_t *scanout;
static uint64_t now(void)
{
    struct timespec t;
    assert(!clock_gettime(CLOCK_MONOTONIC,&t));
    return (uint64_t)t.tv_sec*1000000000ull+(unsigned)t.tv_nsec;
}
static int present(int fd,int surface,const struct ciuki_rect *r)
{
    (void)fd; (void)surface;
    for (unsigned y=0;y<r->height;y++)
        memcpy(scanout+(size_t)(r->dst_y+y)*desktop.width+r->dst_x,
            desktop.pixels+(size_t)(r->src_y+y)*desktop.width+r->src_x,r->width*4);
    presents++; return 0;
}
static void first_frame(struct desktop *d,const struct desk_client *c,uint64_t t)
{
    assert(c->damage_ns && t>=c->damage_ns);
    first_frames++;
    printf("STARTUP compositor_us=%llu present_us=%llu damage_to_screen_us=%llu presents=%u\n",
        (unsigned long long)(d->frame_stats.composite_ns/1000),
        (unsigned long long)(d->frame_stats.present_ns/1000),
        (unsigned long long)((t-c->damage_ns)/1000),presents);
}
static void exchange(int client)
{
    struct ciuki_message m;
    while (rt_pop(&m)) { desktop.now_ns=now(); desk_receive(&desktop,client,&m); }
    desk_flush(&desktop,client);
}
static int clipboard(void *ctx,struct desk_clip_wire *q,const void *data,struct desk_clip_wire *r,void **out)
{ (void)ctx;(void)q;(void)data;*r=(struct desk_clip_wire){.sequence=1};*out=NULL;return 0; }
int main(void)
{
    rt_reset(); fake_image_tree();
    struct desk_ops ops=rt_ops; ops.present=present;
    desk_init(&desktop,&ops,1024,768); desktop.time_ns=now; desktop.first_frame=first_frame;
    desktop.mouse_x=desktop.mouse_y=0;
    desktop.output=ciuki_surface_create(1024,768,CIUKI_SURFACE_XRGB8888);
    struct ciuki_surface_info info; assert(!ciuki_surface_info(desktop.output,&info));
    desktop.pixels=ciuki_surface_map(desktop.output,PROT_READ|PROT_WRITE);
    scanout=calloc(1024*768,4); assert(scanout);
    assert(!desk_redraw(&desktop)); presents=0;
    uint64_t begin=now();
    assert(!du_window_open_resizable(&window,&ui,3,760,520,"Files",600,360));
    printf("STARTUP identity pid=%u window=%p\n",(unsigned)getpid(),(void *)&ui);
    uint64_t opened=now();
    int client=desk_add_client(&desktop,3); assert(client>=0);
    desktop.clients[client].awaiting_frame=1; desktop.clients[client].launched_ns=begin;
    exchange(client);
    app.test=1;
    assert(!files_setup(&app,&ui,&fake_vfs,"/"));
    assert(app.ciuki && !memcmp(app.ciuki16,du_icon_argb(DU_ICON_CIUKI,16),sizeof(app.ciuki16)));
    assert(!memcmp(app.ciuki32,du_icon_argb(DU_ICON_CIUKI,32),sizeof(app.ciuki32)));
    uint64_t setup=now();
    du_clip_bind(clipboard,NULL);
    assert(du_window_turn(&window,now())>0);
    uint64_t rendered=now();
    exchange(client);
    assert(!desk_redraw(&desktop) && first_frames==1);
    uint64_t completed=now();
    struct desk_box content=desk_content(&desktop.clients[client]);
    for (int y=0;y<520;y++)
        assert(!memcmp(scanout+(size_t)(content.y+y)*1024+content.x,window.pixels+(size_t)y*760,760*4));
    struct du_icon_stats stats; du_icon_snapshot(&stats);
    assert(stats.read_requests==5 && !stats.portrait_bytes && !stats.decoded);
    printf("STARTUP open_us=%llu setup_us=%llu render_copy_submit_us=%llu service_composite_present_us=%llu total_us=%llu icon_reads=%llu icon_bytes=%llu\n",
        (unsigned long long)((opened-begin)/1000),(unsigned long long)((setup-opened)/1000),
        (unsigned long long)((rendered-setup)/1000),(unsigned long long)((completed-rendered)/1000),
        (unsigned long long)((completed-begin)/1000),(unsigned long long)stats.read_requests,
        (unsigned long long)(stats.store_bytes+stats.portrait_bytes));
    files_destroy(&app); du_window_destroy(&window); desk_drop_client(&desktop,client);
    /* Drain CLOSE before dropping the channel and its borrowed descriptors. */
    rt_close(3);
    rt_unmap(desktop.pixels,info.allocation_bytes); rt_close(desktop.output);
    desk_render_release(&desktop); free(scanout);
    assert(!rt_surfaces() && !rt_handles() && !rt_mappings());
    puts("PASS native startup: production Files, first frame pixels and completed presentation");
    return 0;
}
