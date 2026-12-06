/* SPDX-License-Identifier: MIT
 * fx-glwindow: the desktop's GPU-owned window regions (the X.Org DRI1
 * drawable model) through the production protocol and compositor, against
 * a recording W32_DISPLAY_DRAWABLE transport that also plays the kernel's
 * windowed swap (it paints the published boxes on the scanout):
 *   - DESK_GPU_WINDOW request, first swap, release; refusals; replies;
 *   - the published boxes follow cover/uncover, raise, minimise, move,
 *     resize and a software pointer; unchanged frames publish nothing;
 *   - RAM presents never overwrite the swapped boxes, and do repaint what
 *     the GPU no longer owns (a covering window, a released region);
 *   - a dropped client destroys its drawable;
 * on the CPU upload presenter and the 2D engine presenter. */
#define main desktop_accel_regression_main
#include "accel_test.c"
#undef main
#include <ciuki/present_abi.h>

#define GPU_COLOUR 0x00abcdefu
static struct ciuki_present_drawable published;
static unsigned publishes, destroys, live_drawables;
static uint32_t drawable_handle, drawable_stamp, drawable_pid;
static int drawable_error;
static int fake_drawable(struct desktop *dp, struct ciuki_w32_display_args *a, struct ciuki_present_drawable *r)
{
    assert(dp==&d && a->header.operation==W32_DISPLAY && a->action==W32_DISPLAY_DRAWABLE && a->pid);
    assert(ciuki_w32_display_record_valid(&(struct ciuki_w32_display_args){.header=a->header,.action=a->action,
        .pid=a->pid,.token=a->token,.generation=a->generation,.first=a->first,.address=r ? 0x1000 : 0}));
    if (a->first==CIUKI_DRAWABLE_DESTROY) {
        assert(!r && a->token==drawable_handle && live_drawables==1);
        destroys++; live_drawables=0; return 0;
    }
    assert(r && a->generation==expected_generation && !r->stamp);
    assert(!ciuki_present_drawable_valid(r,d.width,d.height));
    if (drawable_error) { int e=drawable_error; drawable_error=0; return e; }
    if (!a->token) { assert(!live_drawables); live_drawables=1; drawable_handle+=11; drawable_pid=a->pid; }
    assert(a->token==0 || a->token==drawable_handle);
    assert(a->pid==drawable_pid);
    published=*r; publishes++;
    a->token=drawable_handle; a->count=++drawable_stamp;
    return 0;
}
/* The kernel's windowed swap (display_drawable.c): the frame only in the
 * published boxes. */
static void gpu_swap(void)
{
    for (unsigned k=0;k<published.count;k++) {
        const struct ciuki_drawable_box *b=&published.boxes[k];
        for (int y=b->y1;y<b->y2;y++) for (int x=b->x1;x<b->x2;x++) scanout[(size_t)y*d.width+(unsigned)x]=GPU_COLOUR;
    }
}
static int in_published(int x, int y)
{
    for (unsigned k=0;k<published.count;k++) {
        const struct ciuki_drawable_box *b=&published.boxes[k];
        if (x>=b->x1 && x<b->x2 && y>=b->y1 && y<b->y2) return 1;
    }
    return 0;
}
static uint64_t published_area(void)
{
    uint64_t n=0;
    for (unsigned k=0;k<published.count;k++)
        n+=(uint64_t)(published.boxes[k].x2-published.boxes[k].x1)*(uint64_t)(published.boxes[k].y2-published.boxes[k].y1);
    return n;
}
static int window(int ch,int surf,unsigned w,unsigned h,int x,int y)
{
    fake_channel(ch);int i=desk_add_client(&d,ch);assert(i>=0);struct ciuki_message msg;
    desk_message(&msg,DESK_HELLO,4);msg.data[0]=2;msg.sender_pid=42+i;desk_receive(&d,i,&msg);
    fake_surface(surf,w,h,0x123456);desk_message(&msg,DESK_CREATE_WINDOW,20);
    msg.data[0]=2;msg.sender_pid=42+i;msg.fd_count=1;msg.fds[0]=surf;
    desk_put32(msg.data+4,w);desk_put32(msg.data+8,h);desk_put32(msg.data+12,4);memcpy(msg.data+16,"Test",4);
    desk_receive(&d,i,&msg);assert(d.clients[i].window);desk_move(&d,i,x,y);
    uint32_t *p=(uint32_t *)d.clients[i].pixels;
    for (unsigned row=0;row<h;row++) for (unsigned col=0;col<w;col++) p[row*w+col]=((row+1)*92761u+col*817u+(unsigned)i)&0xffffff;
    return i;
}
static void native_damage(int i, unsigned x, unsigned y, unsigned w, unsigned h)
{
    struct ciuki_message m; desk_message(&m,DESK_DAMAGE,20); m.sender_pid=d.clients[i].pid;
    m.data[0]=d.clients[i].version; m.data[2]=d.clients[i].minor;
    desk_put32(m.data+4,x); desk_put32(m.data+8,y); desk_put32(m.data+12,w); desk_put32(m.data+16,h);
    desk_receive(&d,i,&m);
    assert(d.clients[i].window);
}
static uint32_t gpu_serial;
static void gpu_message(int i, unsigned action, int x, int y, unsigned w, unsigned h)
{
    struct ciuki_message m; desk_message(&m,DESK_GPU_WINDOW,28); m.data[0]=2; m.sender_pid=d.clients[i].pid;
    desk_put32(m.data+4,++gpu_serial); desk_put32(m.data+8,action);
    desk_put32(m.data+12,(uint32_t)x); desk_put32(m.data+16,(uint32_t)y); desk_put32(m.data+20,w); desk_put32(m.data+24,h);
    desk_receive(&d,i,&m);
    assert(d.clients[i].window);
}
/* The last GPU_WINDOW_EVENT sent since `from`, parsed as the client does. */
static int gpu_event(unsigned from, struct desk_packet *p)
{
    for (int k=0;k<DESK_CLIENTS;k++) if (d.clients[k].channel>=0) desk_flush(&d,k);
    int found=0;
    for (unsigned k=from;k<fake_sent;k++)
        if (fake_messages[k].data[1]==DESK_GPU_WINDOW_EVENT) { assert(desk_parse(&fake_messages[k],0,NULL,p)); found=1; }
    return found;
}
static void frame_only(void) { assert(!desk_redraw(&d)); }
static uint32_t surface_pixel(int i, int x, int y)
{
    const struct desk_client *c=&d.clients[i]; struct desk_box b=desk_content(c);
    return c->pixels[(size_t)(y-b.y)*c->info.width+(unsigned)(x-b.x)]&0xffffffu;
}
static void begin_gpu(int engine)
{
    fake_reset(); struct desk_ops ops=fake_ops; ops.present=upload;
    desk_init(&d,&ops,640,480); d.display=7; d.mouse_x=600; d.mouse_y=460;
    d.pixels=calloc((size_t)d.width*d.height,4); display_row=0; scanout=calloc((size_t)d.width*(d.height+2),4);
    assert(d.pixels && scanout);
    caps=0; shown=fail_copy=fail_cursor=fail_fill=fail_write=0; vram_first=vram_end=0;
    if (engine) { caps=3; d.accel=service; desk_accel_reset(&d,55); assert(d.hw_cursor); }
    else d.accel_generation=55;
    d.drawable=fake_drawable;
    publishes=destroys=live_drawables=0; published=(struct ciuki_present_drawable){0};
}
static void end_gpu(void)
{
    for (int k=0;k<DESK_CLIENTS;k++) desk_drop_client(&d,k);
    desk_render_release(&d); free(d.pixels); free(scanout);
    assert(!fake_live() && !live_drawables && !d.gpu_windows);
}
static void protocol_rules(void)
{
    struct ciuki_surface_info s={24,300,200,1200,1,(300*200*4+4095)&~4095u};
    struct desk_packet p; struct ciuki_message m;
    desk_message(&m,DESK_GPU_WINDOW,28); desk_put32(m.data+4,1); desk_put32(m.data+8,1);
    desk_put32(m.data+12,20); desk_put32(m.data+16,30); desk_put32(m.data+20,160); desk_put32(m.data+24,120);
    assert(desk_parse(&m,1,&s,&p) && p.opcode==DESK_GPU_WINDOW && p.flags==1 && p.x==20 && p.width==160 && p.serial==1);
    struct ciuki_message bad=m; desk_put32(bad.data+20,281); assert(!desk_parse(&bad,1,&s,&p));   /* past the surface */
    bad=m; desk_put32(bad.data+4,0); assert(!desk_parse(&bad,1,&s,&p));                          /* no serial */
    bad=m; desk_put32(bad.data+8,3); assert(!desk_parse(&bad,1,&s,&p));                          /* action */
    bad=m; desk_put32(bad.data+8,2); assert(!desk_parse(&bad,1,&s,&p));                          /* box with action 2 */
    bad=m; desk_put32(bad.data+20,0); assert(!desk_parse(&bad,1,&s,&p));                         /* empty box */
    assert(!desk_parse(&m,0,&s,&p));                                                              /* client only */
    desk_message(&m,DESK_GPU_WINDOW_EVENT,32); desk_put32(m.data+4,1); desk_put32(m.data+8,1);
    desk_put32(m.data+12,33); desk_put32(m.data+16,55); desk_put32(m.data+20,160); desk_put32(m.data+24,120);
    assert(desk_parse(&m,0,NULL,&p) && p.flags==1 && p.index==33 && p.values[0]==55 && p.height==120 && !p.result);
    bad=m; desk_put32(bad.data+12,0); assert(!desk_parse(&bad,0,NULL,&p));                       /* granted, no handle */
    desk_message(&m,DESK_GPU_WINDOW_EVENT,32); desk_put32(m.data+8,0); desk_put32(m.data+28,(uint32_t)-EOPNOTSUPP);
    assert(desk_parse(&m,0,NULL,&p) && !p.flags && p.result==-EOPNOTSUPP);
    /* v3 (Win32 USER): the same payload after the v3 header. */
    desk_v3_message(&m,DESK_GPU_WINDOW,20,9,4,1);
    desk_put32(m.data+16,1); desk_put32(m.data+20,0); desk_put32(m.data+24,0); desk_put32(m.data+28,64); desk_put32(m.data+32,48);
    assert(desk_parse(&m,1,&s,&p) && p.request==9 && p.window_id==4 && p.flags==1 && p.width==64);
    desk_put32(m.data+4,0); assert(!desk_parse(&m,1,&s,&p));
}
static void scenario_gpu(int engine)
{
    begin_gpu(engine);
    int g=window(10,20,300,200,100,100);
    frame_only();
    struct desk_box content=desk_content(&d.clients[g]);
    /* 1. Request: the drawable exists with no box; RAM still shows the region. */
    unsigned sent=fake_sent; struct desk_packet ev;
    gpu_message(g,1,20,30,160,120);
    assert(publishes==1 && !published.count && d.clients[g].gpu_state==1 && d.gpu_windows==1);
    assert(published.x==content.x+20 && published.y==content.y+30 && published.width==160 && published.height==120);
    assert(gpu_event(sent,&ev) && ev.flags==1 && ev.index==drawable_handle && ev.values[0]==55 && ev.width==160 && ev.height==120);
    native_damage(g,0,0,300,200); frame_only();
    int cx=content.x+100, cy=content.y+90;
    assert(scanout[(size_t)cy*d.width+(unsigned)cx]==surface_pixel(g,cx,cy));
    /* 2. First GPU swap: the visible boxes are published; the swap is shown. */
    gpu_message(g,2,0,0,0,0);
    assert(publishes==2 && published.count==1 && d.clients[g].gpu_state==2);
    assert(published.boxes[0].x1==content.x+20 && published.boxes[0].y1==content.y+30 &&
        published.boxes[0].x2==content.x+180 && published.boxes[0].y2==content.y+150);
    gpu_swap();
    /* 3. A whole-window client update is presented around, never over, the swap. */
    native_damage(g,0,0,300,200); frame_only();
    for (int y=content.y;y<content.y+content.h;y++) for (int x=content.x;x<content.x+content.w;x++) {
        uint32_t got=scanout[(size_t)y*d.width+(unsigned)x];
        if (in_published(x,y)) assert(got==GPU_COLOUR);
        else assert(got==surface_pixel(g,x,y));
    }
    unsigned before=publishes; frame_only(); assert(publishes==before);   /* unchanged: no publish */
    /* 4. A window over part of the region: the boxes exclude it (shadow
     * included) and its own pixels reach the screen over the old GPU area. */
    int top=window(11,21,200,150,content.x+100,content.y+60);
    frame_only();
    assert(publishes==before+1 && published.count>=1);
    struct desk_box outer=desk_outer(&d.clients[top]), cover;
    for (unsigned k=0;k<published.count;k++) {
        struct ciuki_drawable_box b=published.boxes[k];
        assert(!desk_intersect((struct desk_box){b.x1,b.y1,b.x2-b.x1,b.y2-b.y1},outer,&cover));
    }
    struct desk_box region={content.x+20,content.y+30,160,120};
    assert(desk_intersect(region,outer,&cover) && published_area()==(uint64_t)160*120-(uint64_t)cover.w*cover.h);
    struct desk_box tc=desk_content(&d.clients[top]);
    for (int y=tc.y;y<tc.y+20;y++) for (int x=tc.x;x<tc.x+20;x++) assert(scanout[(size_t)y*d.width+(unsigned)x]==surface_pixel(top,x,y));
    gpu_swap();
    for (int y=tc.y;y<tc.y+20;y++) for (int x=tc.x;x<tc.x+20;x++) assert(scanout[(size_t)y*d.width+(unsigned)x]==surface_pixel(top,x,y));
    /* 5. Raised again: the whole region (the kernel repaints the last frame). */
    desk_focus(&d,g); frame_only();
    assert(published.count==1 && published_area()==160u*120u);
    gpu_swap();
    /* 6. Minimised: nothing visible; restored: visible again. */
    d.clients[g].minimized=1; desk_damage_add(&d.damage,desk_outer(&d.clients[g]),d.width,d.height); frame_only();
    assert(!published.count);
    d.clients[g].minimized=0; desk_damage_add(&d.damage,desk_outer(&d.clients[g]),d.width,d.height); frame_only();
    assert(published.count==1);
    /* 7. Moved: the boxes follow the window. */
    desk_move(&d,g,40,60); frame_only();
    content=desk_content(&d.clients[g]);
    assert(published.x==content.x+20 && published.y==content.y+30);
    for (unsigned k=0;k<published.count;k++) assert(published.boxes[k].x1>=content.x+20 && published.boxes[k].y1>=content.y+30);
    gpu_swap();
    /* 8. Region resize inside the window (client layout). */
    gpu_message(g,1,10,10,200,150);
    assert(d.clients[g].gpu_state==2 && published.width==200 && published.height==150 && published.x==content.x+10);
    gpu_swap();
    /* 9. A software pointer is never under a swap (its save-under is RAM). */
    if (!engine) {
        int px=content.x+60, py=content.y+60;
        d.mouse_x=px; d.mouse_y=py; d.cursor_dirty=1; frame_only();
        assert(published.count>1 && !in_published(px,py) && !in_published(px+5,py+5));
        d.mouse_x=600; d.mouse_y=460; d.cursor_dirty=1; frame_only();
    }
    /* 10. Release: destroyed, and the RAM composition shows the region again. */
    gpu_message(g,0,0,0,0,0);
    assert(destroys==1 && !d.clients[g].gpu_state && !d.gpu_windows && !d.clients[g].gpu_published);
    frame_only();
    content=desk_content(&d.clients[g]);
    for (int y=content.y+10;y<content.y+160;y++) for (int x=content.x+10;x<content.x+210;x++)
        if (!desk_contains(desk_outer(&d.clients[top]),x,y)) assert(scanout[(size_t)y*d.width+(unsigned)x]==surface_pixel(g,x,y));
    /* 11. Refusals: no kernel transport, a kernel refusal; replies say so. */
    d.drawable=NULL; sent=fake_sent; gpu_message(g,1,0,0,64,64);
    assert(gpu_event(sent,&ev) && !ev.flags && ev.result==-EOPNOTSUPP && !d.clients[g].gpu_state && !d.gpu_windows);
    d.drawable=fake_drawable; drawable_error=-ENOSPC; sent=fake_sent; gpu_message(g,1,0,0,64,64);
    assert(gpu_event(sent,&ev) && !ev.flags && ev.result==-ENOSPC && !d.clients[g].gpu_state && !d.gpu_windows);
    /* 12. A client that goes destroys its drawable. */
    sent=fake_sent; gpu_message(g,1,0,0,64,64); gpu_message(g,2,0,0,0,0);
    assert(gpu_event(sent,&ev) && ev.flags==1 && live_drawables && d.clients[g].gpu_state==2);
    unsigned destroyed=destroys;
    desk_drop_client(&d,g);
    assert(destroys==destroyed+1 && !live_drawables && !d.gpu_windows);
    end_gpu();
}
/* fx-animhw2 round 10: the display mode is set again at the same
 * resolution (another colour depth or refresh rate: a new generation,
 * desktop.c display_poll) while a GL window owns part of the screen. The
 * kernel confirms the mode only on one present call of the whole
 * framebuffer (src/kernel/proc/grants.c grant_present, full_frame;
 * src/kernel/core/display.c display_frame_complete) and restores the
 * previous mode after 10 s without one. The generation's first frame is
 * that call, over the GL window's boxes too: the new framebuffer has none
 * of its frames. The program draws again (its drawable is republished for
 * the new generation), and from its next swap the boxes are its own again. */
static void generation_frame(int engine)
{
    begin_gpu(engine);
    int g=window(10,20,300,200,100,100);
    frame_only();
    gpu_message(g,1,20,30,160,120); gpu_message(g,2,0,0,0,0);
    assert(d.clients[g].gpu_state==2 && published.count==1);
    gpu_swap(); native_damage(g,0,0,300,200); frame_only();
    struct desk_box content=desk_content(&d.clients[g]);
    assert(scanout[(size_t)(content.y+90)*d.width+(unsigned)(content.x+100)]==GPU_COLOUR);
    for (size_t k=0;k<(size_t)d.width*d.height;k++) scanout[k]=0x00ff00ffu;   /* the new mode's framebuffer shows nothing of the desktop */
    expected_generation=56; unsigned before=publishes, uploaded=uploads; full_uploads=0;
    desk_accel_reset(&d,56);
    frame_only();
    if (full_uploads!=1) fprintf(stderr,"round10 GL window (%s presenter): the first frame of the new generation has %u whole-output calls in %u\n",engine ? "engine" : "CPU",full_uploads,uploads-uploaded);
    assert(full_uploads==1 && uploads==uploaded+1);
    for (size_t k=0;k<(size_t)d.width*d.height;k++) assert(scanout[k]!=0x00ff00ffu);
    assert(publishes>before && d.clients[g].gpu_state==2 && published.count==1);   /* republished for the new generation */
    /* the program's next swap, then a whole-window client update: around the swap as before */
    gpu_swap(); native_damage(g,0,0,300,200); frame_only();
    for (int y=content.y;y<content.y+content.h;y++) for (int x=content.x;x<content.x+content.w;x++) {
        uint32_t got=scanout[(size_t)y*d.width+(unsigned)x];
        if (in_published(x,y)) assert(got==GPU_COLOUR);
        else assert(got==surface_pixel(g,x,y));
    }
    desk_drop_client(&d,g);
    end_gpu(); expected_generation=55;
}
int main(void)
{
    protocol_rules();
    scenario_gpu(0);
    scenario_gpu(1);
    generation_frame(0);
    generation_frame(1);
    puts("PASS fx-animhw2 round 10: a new display generation's first frame is one whole present call over a GL window's boxes (CPU and engine presenters)");
    puts("PASS fx-glwindow desktop GPU window regions");
    return 0;
}
