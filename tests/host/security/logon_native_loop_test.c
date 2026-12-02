/* SPDX-License-Identifier: MIT -- production native loop/presenter regressions. */
#define _DEFAULT_SOURCE 1
#include "../desktop/present_stub.h"
#include "../desktop/replay_base.h"
#define main unused_logon_native_main
#define LUI_ACCOUNT_PICTURE_SOURCE NULL   /* the harness does not link the picture catalogue */
#include "../../../apps/logon/ui_main.c"
#undef main
#include <assert.h>
static unsigned upload_count,position_reads,batch_fail,move_fail;
static unsigned display_width=640,display_height=480,display_fail,surface_creates;
static int shared_x=100,shared_y=110;
static uint64_t clock_ms=1000;
static uint64_t test_now(void *ctx){(void)ctx;return clock_ms;}
const struct lgn_client_sys lgn_client_ciuki={.now_ms=test_now};
/* fx-logon-latency: every record fits one DEBUG_WRITE (240 bytes, the
 * kernel refuses longer lines); frame records are counted and kept. */
static unsigned frame_records,detail_records;static char last_frame[256],last_detail[256];
void lgn_log_ciuki(const char *s)
{
    assert(strlen(s)<=CIUKI_DEBUG_WRITE_MAX);
    if(!strncmp(s,"[logon-ui] frame ",17)){frame_records++;snprintf(last_frame,sizeof(last_frame),"%s",s);}
    if(!strncmp(s,"[logon-ui] frame-detail ",24)){detail_records++;snprintf(last_detail,sizeof(last_detail),"%s",s);}
}
int ciuki_display_info(int fd,struct ciuki_framebuffer_info *out)
{
    (void)fd;
    if(display_fail){display_fail--;errno=EBUSY;return -1;}
    *out=(struct ciuki_framebuffer_info){.width=display_width,.height=display_height,.bpp=32,.generation=9};return 0;
}
int ciuki_surface_create(uint32_t w,uint32_t h,uint32_t fmt)
{
    assert(w==display_width&&h==display_height&&fmt==CIUKI_SURFACE_XRGB8888);
    surface_creates++;int fd=open("/dev/null",O_RDONLY);assert(fd>=0);return fd;
}
void *ciuki_surface_map(int fd,int prot)
{
    assert(fd==N.surface);
    return mmap(NULL,N.mapped,prot,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
}
static int position(struct desktop *d,int publish)
{
    if(publish){shared_x=d->mouse_x;shared_y=d->mouse_y;}
    else{d->mouse_x=shared_x;d->mouse_y=shared_y;position_reads++;}
    return 0;
}
static int upload(int fd,int surface,const struct ciuki_rect *r)
{(void)fd;(void)surface;(void)r;upload_count++;return 0;}
static int accel(int fd,const struct ciuki_accel_request *q)
{
    (void)fd;
    if(q->operation==CIUKI_ACCEL_QUERY)return 3;
    if(q->operation==CIUKI_ACCEL_CURSOR_MOVE&&move_fail){move_fail--;return -EIO;}
    return 0;
}
static int commands(int fd,uint32_t generation,struct ciuki_command_info *out)
{
    (void)fd;(void)generation;
    *out=(struct ciuki_command_info){.size=sizeof(*out),.version=1,.capabilities=CIUKI_CAP_STRETCH,
        .native_commands=1u<<CIUKI_CMD_SCALED};return 0;
}
static int batch(int fd,const void *blob,uint32_t bytes,struct ciuki_batch_reply *out)
{
    (void)fd;(void)bytes;
    const struct ciuki_batch_header *h=blob;
    const struct ciuki_batch_record *r=(const void *)((const char *)blob+h->records_offset);
    assert(h->record_count&&r[0].opcode==CIUKI_CMD_SCALED);
    *out=(struct ciuki_batch_reply){0};
    if(batch_fail){batch_fail--;return -EIO;}return 0;
}
static int fence(int fd,uint64_t id,uint16_t op,uint32_t ms,struct ciuki_batch_reply *out)
{(void)fd;(void)id;(void)op;(void)ms;(void)out;assert(!"unexpected fence");return -EIO;}
static int query(void *ctx,unsigned service,uint32_t op,const void *body,size_t n,void *reply,size_t cap,size_t *used,int *status)
{
    (void)ctx;(void)service;(void)body;(void)n;
    assert(op==LGN_OP_UI_STATE&&cap==LGN_UI_STATE_BYTES);
    struct lgn_state state={.mode=LGN_MODE_LOCKED,.console=2,.generation=2};
    assert(!lgn_state_encode(&state,reply,cap));*used=LGN_UI_STATE_BYTES;*status=0;return 0;
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    static const struct lui_host test_host={.now_ms=test_now,.call=query};
    du_screen_init(&screen,640,480);
    N.mapped=640*480*4;N.surface=open("/dev/null",O_RDONLY);assert(N.surface>=0);
    screen.pixels=ciuki_surface_map(N.surface,PROT_READ|PROT_WRITE);assert(screen.pixels!=MAP_FAILED);
    N.pixels=screen.pixels;N.width=640;N.height=480;
    screen.accel_generation=9;screen.accel=accel;screen.ops.present=upload;screen.pointer_position=position;
    screen.commands=commands;screen.batch=batch;screen.fence=fence;
    lui_init(&ui,&test_host,NULL,DU_LAYOUT_US);ui.state_valid=1;ui.state.mode=LGN_MODE_LOCKED;ui.state.console=2;
    /* Failure originates in the real native batch path without errno. */
    batch_fail=1;errno=0;
    int e=present();assert(e<0&&batch_fail==0);
    lui_presented(&ui,e);assert(!ui.input_ready);
    assert(!present());lui_presented(&ui,0);assert(ui.input_ready);
    /* A cursor move failure schedules software recovery; no trusted input
     * until that recovery frame, even after a previously successful frame. */
    screen.now_ns=clock_ms*1000000ull+2000000000ull;screen.hw_cursor_retry_ns=0;
    move_fail=1;desk_cursor_motion(&screen);errno=0;
    e=present();assert(e<0&&move_fail==0);lui_presented(&ui,e);assert(!ui.input_ready);
    assert(!present());lui_presented(&ui,0);assert(ui.input_ready);
    puts("native presenter: errno=0 batch/cursor failures keep trusted controls disabled until recovery PASS");
    ui.visible=0;ui.state.mode=LGN_MODE_HIDDEN;ui.next_query=0;
    shared_x=100;shared_y=110;unsigned reads=position_reads;
    const struct ciuki_input_event events[]={{.type=CIUKI_INPUT_RESYNC},
        {.type=CIUKI_INPUT_MOTION,.value=17,.value2=23}};
    (void)step(events,2,0);
    assert(ui.visible&&screen.mouse_x==117&&screen.mouse_y==133);
    assert(position_reads==reads+1&&shared_x==117&&shared_y==133);
    assert(ui.input_ready&&upload_count);
    puts("native hidden-to-lock RESYNC plus motion: one restore, fresh hotspot published PASS");

    /* The session grew the display while LOGON_UI was hidden. The restored
     * hotspot is outside the old 640x480 bounds; motion must use 1024x768. */
    ui.visible=0;ui.state.mode=LGN_MODE_HIDDEN;ui.next_query=0;
    display_width=1024;display_height=768;shared_x=900;shared_y=650;reads=position_reads;
    const struct ciuki_input_event resize_events[]={{.type=CIUKI_INPUT_RESYNC},
        {.type=CIUKI_INPUT_MOTION,.value=1,.value2=1}};
    assert(!step(resize_events,2,0));
    assert(screen.width==1024&&screen.height==768&&surface_creates==1);
    assert(ui.visible&&ui.input_ready&&screen.mouse_x==901&&screen.mouse_y==651);
    assert(position_reads==reads+1&&shared_x==901&&shared_y==651);
    puts("native activation after 640x480 to 1024x768: (900,650)+(1,1) publishes (901,651) PASS");
    /* fx-logon-latency: the first frame after the RESYNC is recorded with
     * every stage and the mode it ran at; the detail line follows it. */
    assert(frame_records>=1&&detail_records==frame_records);
    assert(strstr(last_frame,"mode=locked view=password reason=resync wait_ms=")&&strstr(last_frame," compose_us=")&&
           strstr(last_frame," present_us=")&&strstr(last_frame," total_us="));
    assert(strstr(last_detail,"full=1")&&strstr(last_detail,"screen=1024x768"));
    printf("%s\n%s\n",last_frame,last_detail);
    /* A motion that changes nothing on the locked screen records nothing new. */
    unsigned records=frame_records;
    const struct ciuki_input_event still[]={{.type=CIUKI_INPUT_MOTION,.value=1,.value2=0}};
    (void)step(still,1,0);
    assert(frame_records==records&&!ui.dirty);
    puts("native frame records: per-stage costs after RESYNC, within DEBUG_WRITE_MAX, none for an idle motion PASS");

    /* ATTENTION follows the same path, including a smaller mode's clamp. */
    display_width=640;display_height=480;shared_x=630;shared_y=470;reads=position_reads;
    const struct ciuki_input_event shrink_events[]={{.type=CIUKI_INPUT_ATTENTION},
        {.type=CIUKI_INPUT_MOTION,.value=100,.value2=100}};
    assert(!step(shrink_events,2,0));
    assert(screen.width==640&&screen.height==480&&surface_creates==2);
    assert(position_reads==reads+1&&shared_x==639&&shared_y==479&&ui.input_ready);

    /* A refused geometry refresh must not clamp or publish against the old
     * mode. The next motion retries geometry/GET before applying its delta. */
    display_width=1024;display_height=768;display_fail=3;
    shared_x=900;shared_y=650;reads=position_reads;
    assert(step(resize_events,2,0));
    assert(!display_fail&&screen.pointer_resync&&!ui.input_ready);
    assert(position_reads==reads&&shared_x==900&&shared_y==650&&surface_creates==2);
    assert(!step(resize_events+1,1,1));
    assert(screen.width==1024&&screen.height==768&&surface_creates==3);
    assert(position_reads==reads+1&&shared_x==901&&shared_y==651&&ui.input_ready);
    puts("native ATTENTION shrink and refused activation geometry: safe clamp/retry PASS");
    desk_pointer_release(&screen);surface_close();
    return 0;
}
