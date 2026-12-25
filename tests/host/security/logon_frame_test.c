/* SPDX-License-Identifier: MIT
 * Production toolkit/compositor/presenter, independent artwork overlay oracle. */
#include "../desktop/present_stub.h"
#include "../../../apps/logon/frame.h"
#include "../../../apps/desktop/firstboot.h"
#include "../../../apps/desktop/firstboot_frame.h"
#include "../../../assets/cursors/cursors.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct desktop d;
static struct lui ui;
static struct lui_frame frame;
static uint32_t *scanout, *bare, *expected;
static int caps, active=1, shared_x=321, shared_y=241, shown, busy_hide;
static unsigned sets, hides, uploads, fills, copies;
static int hx, hy;
static uint32_t mask[32], image[32];
static uint32_t argb[32*32];
static unsigned argb_mode, argb_sets, hot_x, hot_y;
static unsigned stretches,native_mode;
int render_batch_authorized(int);
static int commands(int display,uint32_t generation,struct ciuki_command_info *info)
{
    (void)display;assert(generation==9);
    *info=(struct ciuki_command_info){.size=sizeof(*info),.version=1,
        .capabilities=(native_mode?CIUKI_CAP_STRETCH:0)|(argb_mode?CIUKI_CAP_CURSOR_ARGB:0),
        .native_commands=native_mode?1u<<CIUKI_CMD_SCALED:0,.cursor_width=32,.cursor_height=32};
    return 0;
}
static int fence(int display,uint64_t id,uint16_t op,uint32_t ms,struct ciuki_batch_reply *reply)
{ (void)display;(void)id;(void)op;(void)ms;(void)reply;assert(!"unexpected fence");return -EIO; }
static int batch(int display,const void *blob,uint32_t bytes,struct ciuki_batch_reply *reply)
{
    (void)display;
    const struct ciuki_batch_header *h=blob;
    assert(h->total_bytes==bytes);
    const struct ciuki_batch_record *r=(const void *)((const char *)blob+h->records_offset);
    *reply=(struct ciuki_batch_reply){0};
    int error=render_batch_authorized(active);
    if(error)return error;
    for(unsigned i=0;i<h->record_count;i++)switch(r[i].opcode) {
    case CIUKI_CMD_SCALED:
        assert(r[i].sh==1&&r[i].sw==r[i].dw);
        for(unsigned y=0;y<r[i].dh;y++)memmove(scanout+(size_t)(r[i].dy+y)*d.width+r[i].dx,
            scanout+(size_t)r[i].sy*d.width+r[i].sx,r[i].dw*4);
        stretches++;break;
    case CIUKI_CMD_CURSOR_ARGB_SET:
        assert(r[i].dw<=32&&r[i].dh<=32&&r[i].data_bytes==r[i].dw*r[i].dh*4);
        memset(argb,0,sizeof(argb));
        for(unsigned y=0;y<r[i].dh;y++)memcpy(argb+y*32,(const char *)blob+r[i].data_offset+y*r[i].stride,r[i].dw*4);
        hot_x=(unsigned)r[i].origin_x;hot_y=(unsigned)r[i].origin_y;
        argb_sets++;shown=0;break;
    case CIUKI_CMD_CURSOR_MOVE:hx=r[i].dx-(int)hot_x;hy=r[i].dy-(int)hot_y;break;
    case CIUKI_CMD_CURSOR_SHOW:
        if(!(r[i].flags&CIUKI_CMD_SHOW)&&busy_hide){busy_hide--;return -EBUSY;}
        shown=!!(r[i].flags&CIUKI_CMD_SHOW);if(!shown)hides++;break;
    default:return -EOPNOTSUPP;
    }
    return 0;
}
static int position(struct desktop *s,int publish)
{
    if (!active) return -EBUSY;
    if (publish) { shared_x=s->mouse_x; shared_y=s->mouse_y; }
    else { s->mouse_x=shared_x; s->mouse_y=shared_y; }
    return 0;
}
static int upload(int display,int surface,const struct ciuki_rect *r)
{
    (void)display; (void)surface;
    if (!active) { errno=EBUSY; return -1; }
    for (unsigned y=0;y<r->height;y++)
        memcpy(scanout+(size_t)(r->dst_y+y)*d.width+r->dst_x,
               d.pixels+(size_t)(r->src_y+y)*d.width+r->src_x,r->width*4);
    uploads++;
    return 0;
}
static int accel(int display,const struct ciuki_accel_request *q)
{
    (void)display;
    assert(q->size==sizeof(*q) && q->generation==9);
    if (!active) return -EBUSY;
    switch(q->operation) {
    case CIUKI_ACCEL_FILL:
        for(unsigned y=0;y<q->rect.height;y++)for(unsigned x=0;x<q->rect.width;x++)
            scanout[(size_t)(q->rect.dst_y+y)*d.width+q->rect.dst_x+x]=q->colour;
        fills++;return 0;
    case CIUKI_ACCEL_COPY:
        for(unsigned n=0;n<q->rect.height;n++) {
            unsigned y=q->rect.dst_y>q->rect.src_y?q->rect.height-1-n:n;
            memmove(scanout+(size_t)(q->rect.dst_y+y)*d.width+q->rect.dst_x,
                    scanout+(size_t)(q->rect.src_y+y)*d.width+q->rect.src_x,q->rect.width*4);
        }
        copies++;return 0;
    case CIUKI_ACCEL_QUERY: return caps;
    case CIUKI_ACCEL_OFFSCREEN: case CIUKI_ACCEL_CACHE_EPOCH: return 0;
    case CIUKI_ACCEL_CURSOR_SET:
        if (!(caps&2)) return -EOPNOTSUPP;
        memcpy(mask,q->cursor_mask,sizeof(mask)); memcpy(image,q->cursor_image,sizeof(image));
        sets++; shown=0; return 0;
    case CIUKI_ACCEL_CURSOR_MOVE:
        hx=q->rect.dst_x; hy=q->rect.dst_y; return caps&2 ? 0 : -EOPNOTSUPP;
    case CIUKI_ACCEL_CURSOR_SHOW:
        if (!q->colour && busy_hide) { busy_hide--; return -EBUSY; }
        if (!q->colour) { shown=0; hides++; return 0; }
        if (!(caps&2)) return -EOPNOTSUPP;
        shown=1; return 0;
    default: return -EOPNOTSUPP;
    }
}
static void settle(void)
{
    for (unsigned i=0;i<8;i++) {
        d.now_ns+=1000000000ull;
        assert(desk_redraw(&d)>=0);
        if (!d.damage.count && !d.present_damage.count && !d.cursor_dirty) return;
    }
    assert(!"frame never settled");
}
static void oracle(unsigned shape,int hardware)
{
    struct desk_cursor_raster r=desk_cursors[shape];
    size_t bytes=(size_t)d.width*d.height*4;
    memcpy(expected,bare,bytes);
    for(unsigned y=0;y<r.height;y++) for(unsigned x=0;x<r.width;x++) {
        int px=d.mouse_x-(int)r.hot_x+(int)x,py=d.mouse_y-(int)r.hot_y+(int)y;
        if(px<0 || py<0 || px>=(int)d.width || py>=(int)d.height) continue;
        uint32_t *p=expected+(size_t)py*d.width+px,bit=0x80000000u>>x;
        if(r.mask[y]&bit) *p=r.image[y]&bit ? 0xffffff : 0;
        else if(hardware!=1 && r.shadow) {
            unsigned inv=255-r.shadow[y*32+x]; uint32_t c=*p;
            *p=(((((c>>16)&255)*inv+127)/255)<<16)|(((((c>>8)&255)*inv+127)/255)<<8)|(((c&255)*inv+127)/255);
        }
    }
    if(hardware) {
        if(!shown || hx!=d.mouse_x-(int)r.hot_x || hy!=d.mouse_y-(int)r.hot_y)
            fprintf(stderr,"shape=%u hw=%d shown=%d pos=%d,%d expected=%d,%d loaded=%u\n",shape,d.hw_cursor,shown,hx,hy,d.mouse_x-(int)r.hot_x,d.mouse_y-(int)r.hot_y,d.cursor_loaded);
        assert(shown && hx==d.mouse_x-(int)r.hot_x && hy==d.mouse_y-(int)r.hot_y);
        if(hardware==1) assert(!memcmp(mask,r.mask,sizeof(mask)) && !memcmp(image,r.image,sizeof(image)));
        else assert(hot_x==r.hot_x && hot_y==r.hot_y);
        assert(!memcmp(scanout,bare,bytes)); /* no second software pointer */
        memcpy(d.pixels,scanout,bytes);
        for(unsigned y=0;y<32;y++)for(unsigned x=0;x<32;x++) {
            int px=hx+(int)x,py=hy+(int)y;uint32_t bit=0x80000000u>>x;
            if(px<0||py<0||px>=(int)d.width||py>=(int)d.height)continue;
            uint32_t *dst=d.pixels+(size_t)py*d.width+px;
            if(hardware==1) { if(mask[y]&bit)*dst=image[y]&bit?0xffffff:0; }
            else {
                uint32_t colour=argb[y*32+x],under=*dst;unsigned a=colour>>24,inv=255-a;
                *dst=(((((colour>>16)&255)*a+((under>>16)&255)*inv+127)/255)<<16)|
                     (((((colour>>8)&255)*a+((under>>8)&255)*inv+127)/255)<<8)|
                     (((colour&255)*a+(under&255)*inv+127)/255);
            }
        }
        assert(!memcmp(d.pixels,expected,bytes));
        /* RAM backing must stay pointer-free for hardware. */
        memcpy(d.pixels,scanout,bytes);
    } else { assert(!shown); assert(!memcmp(scanout,expected,bytes)); }
}
static void setup(unsigned w,unsigned h)
{
    du_screen_init(&d,w,h);
    d.pixels=calloc((size_t)w*h,4);scanout=calloc((size_t)w*h,4);
    bare=calloc((size_t)w*h,4);expected=calloc((size_t)w*h,4);
    assert(d.pixels&&scanout&&bare&&expected);
    d.ops.present=upload; d.accel=accel; d.accel_generation=9;
    d.pointer_position=position;
    d.commands=commands;d.batch=batch;d.fence=fence;
    memset(&ui,0,sizeof(ui));ui.visible=ui.state_valid=1;ui.selected=-1;
}
static void cleanup(void)
{ desk_render_release(&d);desk_pointer_release(&d);free(d.pixels);free(scanout);free(bare);free(expected); }
static void bare_frame(void)
{
    uint32_t *saved=d.pixels;d.pixels=bare;
    d.system_paint(&d,(struct desk_box){0,0,(int)d.width,(int)d.height});
    d.pixels=saved;
}
static void reachable_controls(void)
{
    /* Every required action and field must have its full box in the
     * physical viewport, and its visible centre must hit that same item. */
    for(unsigned i=0;i<ui.item_count;i++) {
        struct du_rect b=ui.items[i].box;
        unsigned rows=0,cols=0;int px=-1,py=-1;
        d.mouse_x=(int)d.width/2;
        for(unsigned y=0;y<d.height;y++) {
            d.mouse_y=(int)y;lui_frame_pointer(&d,&ui);
            if(ui.mouse_y>=b.y&&ui.mouse_y<b.y+b.h)rows++;
            if(ui.mouse_y==b.y+b.h/2)py=(int)y;
        }
        assert(rows>=(unsigned)b.h&&py>=0);
        d.mouse_y=py;
        for(unsigned x=0;x<d.width;x++) {
            d.mouse_x=(int)x;lui_frame_pointer(&d,&ui);
            if(ui.mouse_x>=b.x&&ui.mouse_x<b.x+b.w)cols++;
            if(ui.mouse_x==b.x+b.w/2)px=(int)x;
        }
        assert(cols>=(unsigned)b.w&&px>=0);
        d.mouse_x=px;lui_frame_pointer(&d,&ui);
        assert(du_contains(b,ui.mouse_x,ui.mouse_y));
        /* The mapped hit pixel is also painted from this design box. */
        assert(bare[(size_t)py*d.width+px]==frame.design[(size_t)ui.mouse_y*LUI_W+ui.mouse_x]);
    }
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    /* This fails on the old view: its private triangle contaminates the
     * scene whenever the mouse moves, even on a progress-only screen. */
    setup(640,480);ui.state.mode=LGN_MODE_LOADING;
    struct du_canvas c={bare,640,480,{0,0,640,480}};
    ui.mouse_x=10;ui.mouse_y=100;lui_paint(&ui,&c);
    c.pixels=expected;ui.mouse_x=40;ui.mouse_y=140;lui_paint(&ui,&c);
    assert(!memcmp(bare,expected,640*480*4));cleanup();
    static const struct {unsigned mode,view,flags,shape;const char *name;} cases[]={
        {LGN_MODE_STARTING,0,0,DESK_CURSOR_BUSY,"starting"},
        {LGN_MODE_WELCOME,LUI_VIEW_LIST,0,DESK_CURSOR_ARROW,"welcome"},
        {LGN_MODE_WELCOME,LUI_VIEW_TYPED,0,DESK_CURSOR_ARROW,"typed/password"},
        {LGN_MODE_WELCOME,LUI_VIEW_PASSWORD,0,DESK_CURSOR_ARROW,"tile-password"},
        {LGN_MODE_LOADING,0,0,DESK_CURSOR_BUSY,"welcome-loading"},
        {LGN_MODE_LOCKED,0,0,DESK_CURSOR_ARROW,"locked"},
        {LGN_MODE_LOCKED,LUI_VIEW_OVERRIDE,0,DESK_CURSOR_ARROW,"lock-override"},
        {LGN_MODE_SECURITY,LUI_VIEW_MENU,0,DESK_CURSOR_ARROW,"security"},
        {LGN_MODE_SECURITY,LUI_VIEW_BLANK_LOCK,LGN_STATE_BLANK,DESK_CURSOR_ARROW,"blank-lock"},
        {LGN_MODE_SECURITY,LUI_VIEW_CONFIRM_LOGOFF,0,DESK_CURSOR_ARROW,"confirm-logoff"},
        {LGN_MODE_ENDING,0,0,DESK_CURSOR_BUSY,"logging-off"},
        {LGN_MODE_WELCOME,LUI_VIEW_CONFIRM_POWER,0,DESK_CURSOR_ARROW,"confirm-power"},
        {LGN_MODE_POWER,0,0,DESK_CURSOR_BUSY,"shutdown"},
        {LGN_MODE_POWER,0,LGN_STATE_RESTART,DESK_CURSOR_BUSY,"restart"},
        {LGN_MODE_POWER,0,LGN_STATE_POWER_STOPPED,DESK_CURSOR_ARROW,"safe-to-power-off"},
        {LGN_MODE_POWER,0,LGN_STATE_POWER_UNCERTAIN,DESK_CURSOR_ARROW,"power-failed"},
        {LGN_MODE_ENROLL,LUI_VIEW_ENROLL_PLAN,0,DESK_CURSOR_ARROW,"first-account"},
        {LGN_MODE_ENROLL,LUI_VIEW_ENROLL_PASSWORD,0,DESK_CURSOR_ARROW,"change-password"},
        {LGN_MODE_UNAVAILABLE,0,0,DESK_CURSOR_ARROW,"unavailable"},
    };
    for(unsigned hw=0;hw<3;hw++)for(unsigned size=0;size<2;size++) {
        caps=hw==1?3:0;argb_mode=hw==2;native_mode=hw==1&&size;shown=0;setup(size?1024:640,size?768:480);
        for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
            ui.state.mode=cases[i].mode;ui.state.flags=cases[i].flags;ui.view=cases[i].view;
            ui.state.console=1;ui.source_valid=1;
            ui.count=1;ui.selected=0;strcpy(ui.accounts[0].name,"CiukiUser");
            d.mouse_x=100;d.mouse_y=350;d.pointer_resync=0;
            desk_cursor_motion(&d);
            lui_frame_bind(&d,&frame,&ui);bare_frame();settle();
            assert(d.cursor_shape==cases[i].shape);oracle(cases[i].shape,hw);
            printf("system frame %s %ux%u pointer=%s PASS\n",cases[i].name,d.width,d.height,hw==2?"argb":hw?"mono":"sw");
            /* Move and clip at all screen corners: the old save-under and
             * shadow footprint must disappear from the next scanout. */
            for(unsigned corner=0;corner<4;corner++) {
                d.mouse_x=corner&1?(int)d.width-1:0;d.mouse_y=corner&2?(int)d.height-1:0;
                desk_cursor_motion(&d);settle();oracle(cases[i].shape,hw);
            }
        }
        ui.state.mode=LGN_MODE_WELCOME;ui.state.flags=0;ui.view=LUI_VIEW_TYPED;
        lui_frame_bind(&d,&frame,&ui);
        int found=0;
        for(unsigned i=0;i<ui.item_count;i++)if(ui.items[i].action==LUI_FIELD_PASSWORD) {
            d.mouse_x=ui.items[i].box.x+4+((int)d.width-LUI_W)/2;
            d.mouse_y=ui.items[i].box.y+4+((int)d.height-LUI_H)/2;found=1;
        }
        assert(found);lui_frame_pointer(&d,&ui);assert(d.cursor_shape==DESK_CURSOR_TEXT);
        bare_frame();settle();oracle(DESK_CURSOR_TEXT,hw);
        /* First-boot wizard also goes through the real toolkit scene seam. */
        struct firstboot first={0};
        struct fb_frame fb={.view=&first,.canvas=frame.design,.dpi=96};
        fb_frame_update(&fb,NULL);d.system_paint=fb_frame_paint;d.system_context=&fb;
        d.cursor_shape=DESK_CURSOR_ARROW;d.cursor_dirty=1;du_screen_damage(&d);
        bare_frame();settle();oracle(DESK_CURSOR_ARROW,hw);
        /* Hand-over preserves the last visible hotspot; inactive domains
         * cannot read/publish/paint. Activation starts with a foreign cursor. */
        int x=shared_x,y=shared_y;active=0;du_screen_resync(&d);
        unsigned before=uploads;assert(desk_redraw(&d)<0&&errno==EBUSY&&uploads==before);
        assert(shared_x==x&&shared_y==y);
        active=1;shared_x=77;shared_y=88;shown=hw;busy_hide=hw;
        settle();assert(d.mouse_x==77&&d.mouse_y==88);oracle(DESK_CURSOR_ARROW,hw);
        cleanup();
    }
    /* Saved machine theme/fonts and toolkit logical-to-physical DPI. */
    argb_mode=0;caps=0;shown=0;setup(1024,768);d.pointer_resync=0;
    struct appearance a;ap_default(&a,5);a.dpi=120;
    assert(!desk_theme_use("Platinum"));desk_appearance_apply(&a);
    ui.state.mode=LGN_MODE_WELCOME;ui.view=LUI_VIEW_TYPED;
    lui_frame_bind(&d,&frame,&ui);
    for(unsigned i=0;i<ui.item_count;i++)if(ui.items[i].action==LUI_FIELD_PASSWORD) {
        d.mouse_x=(ui.items[i].box.x+4+(1024*96/120-LUI_W)/2)*120/96;
        d.mouse_y=(ui.items[i].box.y+4+(768*96/120-LUI_H)/2)*120/96;
    }
    lui_frame_pointer(&d,&ui);assert(d.cursor_shape==DESK_CURSOR_TEXT);
    bare_frame();desk_cursor_motion(&d);settle();oracle(DESK_CURSOR_TEXT,0);
    struct firstboot first={0};struct fb_frame fb={.view=&first,.canvas=frame.design,.dpi=120};
    fb_frame_update(&fb,NULL);d.system_paint=fb_frame_paint;d.system_context=&fb;
    d.cursor_shape=DESK_CURSOR_ARROW;d.cursor_dirty=1;du_screen_damage(&d);
    bare_frame();settle();oracle(DESK_CURSOR_ARROW,0);cleanup();
    puts("system frame Platinum theme/fonts at 120 DPI: logon text hit and firstboot PASS");
    for(unsigned size=0;size<2;size++)for(unsigned dpi=120;dpi<=192;dpi+=24) {
        setup(size?800:640,size?600:480);d.pointer_resync=0;
        a.dpi=dpi;desk_appearance_apply(&a);
        ui.state.mode=LGN_MODE_ENROLL;ui.source_valid=1;ui.first_admin=-1;
        ui.view=LUI_VIEW_ENROLL_PLAN;
        lui_frame_bind(&d,&frame,&ui);bare_frame();reachable_controls();
        /* Populated import plan, including the low rename field. */
        ui.source.count=1;ui.first_admin=0;strcpy(ui.labels[0],"CiukiUser");
        lui_frame_bind(&d,&frame,&ui);bare_frame();reachable_controls();
        ui.view=LUI_VIEW_ENROLL_PASSWORD;ui.enroll_record=0;
        lui_frame_bind(&d,&frame,&ui);bare_frame();reachable_controls();
        struct firstboot first={0};struct fb_frame fb={.view=&first,.canvas=frame.design,.dpi=du_screen_dpi(&d,640,480)};
        int ox,oy;fb_frame_origin(&d,&fb,&ox,&oy);
        assert(ox>=0&&oy>=0&&ox+(640*(int)fb.dpi+48)/96<=(int)d.width&&
            oy+(480*(int)fb.dpi+48)/96<=(int)d.height);
        cleanup();
    }
    puts("minimum-resolution enlarged DPI: enrollment fields/actions fully visible, painted and hit-testable; firstboot fits PASS");
    printf("shared presenter operations: sets=%u argb=%u hides=%u fills=%u copies=%u\n",sets,argb_sets,hides,fills,copies);
    assert(sets&&hides&&argb_sets&&fills&&copies&&stretches);
    printf("real trusted-grant batches: native stretches=%u, ARGB uploads=%u PASS\n",stretches,argb_sets);
    puts("logon shared frames: artwork, hotspot, text/busy, corners, trails, firstboot, ownership hand-over PASS");
    return 0;
}
