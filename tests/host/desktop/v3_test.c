#include "../fullscreen_model_client.h"
/* SPDX-License-Identifier: MIT
 * Production protocol/server with fake kernel surfaces. No guest evidence. */
#include "fake.h"
#include "../../../apps/desktop/help_request.h"
#include "../../../apps/desktop/pointer_position.h"   /* fx-phantomclick: desk_lease_route_session */
#include "../../../apps/libdeskui/v3.h"
#include "../../../apps/desktop/appearance_spi.h"   /* fx-xprocwin round 5 */
#include "../../../assets/cursors/hourglass.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
static struct desktop d;
void fslife_desktop_frame(void)
{ if(fslife_client_frame && d.pixels)fslife_client_frame(d.pixels,d.width,d.height,d.width*4,32); }
/* fx-hlreturn round 7: the black holds asked of the kernel (W32_DISPLAY_BLACK). */
static unsigned present_blacks;
static int test_present_pause(struct desktop *p, int pause)
{ assert(p==&d && p->v3_lease_state==1 && pause<=2); if (pause==W32_DISPLAY_BLACK) present_blacks++; return 0; }
static uint32_t token;
static uint32_t portrait[256*256];
static void msg(struct ciuki_message *m, unsigned op, unsigned n, unsigned id, unsigned gen)
{ desk_v3_message(m,op,n,++token,id,gen); m->sender_pid=42; }
static void check_packet(struct ciuki_message *m, int direction, const struct ciuki_surface_info *s)
{
    struct desk_packet p; if (!desk_parse(m,direction,s,&p)) fprintf(stderr,"bad fixture opcode=%u length=%u dir=%d\n",m->data[1],m->length,direction); assert(desk_parse(m,direction,s,&p));
    struct ciuki_message bad=*m;
    bad.length--; assert(!desk_parse(&bad,direction,s,&p));
    bad=*m; bad.length++; assert(!desk_parse(&bad,direction,s,&p));
    bad=*m; bad.data[2]=2; assert(!desk_parse(&bad,direction,s,&p));
    bad=*m; bad.data[3]=1; assert(!desk_parse(&bad,direction,s,&p));
    bad=*m; bad.sender_tid=123; assert(desk_parse(&bad,direction,s,&p));
    bad=*m; bad.data[255]=1; assert(!desk_parse(&bad,direction,s,&p));
    bad=*m; bad.fd_count++; assert(!desk_parse(&bad,direction,s,&p));
    bad=*m; bad.fds[3]=99; assert(!desk_parse(&bad,direction,s,&p));
    bad=*m; bad.data[1]=255; assert(!desk_parse(&bad,direction,s,&p));
    if (m->data[1]!=DESK_PING && m->data[1]!=DESK_PONG && m->data[1]!=DESK_V3_ACTIVATE) assert(!desk_parse(m,!direction,s,&p));
}
static void protocol(void)
{
    struct ciuki_surface_info s={24,32,32,128,1,4096}; struct ciuki_message m;
    desk_v3_message(&m,DESK_HELLO,0,0,0,0); check_packet(&m,1,&s);
    desk_v3_message(&m,DESK_V3_CONTRAST,8,0,0,0);
    desk_put32(m.data+16,0x7f); desk_put32(m.data+20,3); check_packet(&m,0,NULL);
    struct desk_packet state;
    desk_put32(m.data+20,HC_COUNT); assert(!desk_parse(&m,0,NULL,&state));
    desk_put32(m.data+20,0); desk_put32(m.data+16,0x80); assert(!desk_parse(&m,0,NULL,&state));
    desk_put32(m.data+16,0x7f); desk_put32(m.data+4,1); assert(!desk_parse(&m,0,NULL,&state));
    desk_put32(m.data+4,0); desk_put32(m.data+8,1); desk_put32(m.data+12,1); assert(!desk_parse(&m,0,NULL,&state));
    const unsigned ops[]={DESK_CREATE_WINDOW,DESK_DAMAGE,DESK_V3_RESIZE,DESK_V3_PLACE,DESK_SET_TITLE,
        DESK_SET_CURSOR,DESK_V3_CURSOR_BITMAP,DESK_V3_POINTER,DESK_V3_WARP,DESK_V3_LEASE,
        DESK_V3_CRASH,DESK_V3_RESTART,DESK_CLOSE,DESK_CLOSED,DESK_CLOSE_REQUEST,DESK_PING,DESK_PONG,
        DESK_CONFIGURE,DESK_V3_RESULT,DESK_V3_ACTIVATE,DESK_V3_LEASE_EVENT,DESK_KEY,DESK_MOTION,DESK_BUTTON,
        DESK_V3_RELATIVE_EVENT,DESK_V3_POINTER_STATE,DESK_CLOSE_ACK,DESK_V3_WINDOW_ORDER,DESK_V3_WIN32_HWND,
        DESK_V3_HELP,DESK_V3_SOUND,DESK_V3_LAUNCH};
    for (unsigned k=0;k<sizeof(ops)/sizeof(*ops);k++) {
        unsigned op=ops[k], n=0; int direction=1;
        msg(&m,op,0,1,1); uint8_t *b=m.data+16;
        switch (op) {
        case DESK_CREATE_WINDOW: n=37; desk_put32(b+20,32); desk_put32(b+24,32); desk_put32(b+28,1); desk_put32(b+32,1); b[36]='W'; m.fd_count=1; m.fds[0]=9; break;
        case DESK_V3_PLACE: n=28; desk_put32(b+8,32); desk_put32(b+12,32); desk_put32(b+16,1); break;
        case DESK_V3_RESIZE: n=12; desk_put32(b,32); desk_put32(b+4,32); desk_put32(b+8,1); m.fd_count=1; m.fds[0]=9; break;
        case DESK_DAMAGE: n=16; desk_put32(b+8,32); desk_put32(b+12,32); break;
        case DESK_SET_TITLE: n=5; desk_put32(b,1); b[4]='W'; break;
        case DESK_SET_CURSOR: n=12; break;
        case DESK_V3_CURSOR_BITMAP: n=12; desk_put32(b,1); m.fd_count=1; m.fds[0]=9; break;
        case DESK_V3_POINTER: n=20; break;
        case DESK_V3_WARP: n=8; break;
        case DESK_V3_LEASE: n=16; break;
        case DESK_V3_LAUNCH: {
            const char title[]="control", argument[]="--set-wallpaper=/Documents/photo.png";
            n=8+sizeof(title)-1+sizeof(argument)-1;
            desk_put32(b,sizeof(title)-1); memcpy(b+4,title,sizeof(title)-1);
            desk_put32(b+4+sizeof(title)-1,sizeof(argument)-1);
            memcpy(b+8+sizeof(title)-1,argument,sizeof(argument)-1);
            break;
        }
        case DESK_V3_CRASH: n=13; desk_put32(b,0xc0000005); desk_put32(b+8,1); b[12]='M'; break;
        case DESK_V3_RESTART: case DESK_CLOSE_ACK: n=4; break;
        case DESK_V3_WIN32_HWND: n=4;desk_put32(b,100);break;
        case DESK_V3_SOUND: n=4;desk_put32(b,9);break;
        case DESK_V3_WINDOW_ORDER: n=20; desk_put32(b,DESK_V3_ORDER_Z|DESK_V3_ORDER_OWNER); desk_put32(b+4,2); desk_put32(b+8,1); desk_put32(b+12,3); desk_put32(b+16,1); break;
        case DESK_V3_POINTER_STATE: n=4; direction=0; break;
        case DESK_CONFIGURE: n=32; direction=0; desk_put32(b,32); desk_put32(b+4,32); desk_put32(b+8,1); desk_put32(b+12,1); break;
        case DESK_V3_RESULT: n=8; direction=0; desk_put32(b,DESK_DAMAGE); break;
        case DESK_V3_ACTIVATE: n=8; direction=0; break;
        case DESK_V3_LEASE_EVENT: n=20; direction=0; desk_put32(b+4,1); desk_put32(b+8,320); desk_put32(b+12,200); desk_put32(b+16,8); break;
        case DESK_PING: case DESK_PONG: n=4; break;
        case DESK_CLOSED: case DESK_CLOSE_REQUEST: case DESK_V3_HELP: direction=0; break;   /* G15: HELP is server to client, empty */
        case DESK_KEY: case DESK_MOTION: case DESK_BUTTON: case DESK_V3_RELATIVE_EVENT:
            n=40; direction=0;
            desk_put32(b+12,op==DESK_KEY ? CIUKI_INPUT_KEY : op==DESK_BUTTON ? CIUKI_INPUT_BUTTON : CIUKI_INPUT_MOTION);
            if (op==DESK_BUTTON) desk_put32(b+24,1);
            break;
        default: break;
        }
        m.length=16+n; check_packet(&m,direction,&s);
    }
    const uint8_t good[]={0xe7,0x8a,0xac,0x20,0xc3,0xa8}; assert(desk_utf8_valid(good,sizeof(good)));
    const uint8_t bad[][4]={{0xc0,0x80,0,0},{0xed,0xa0,0x80,0},{0xf4,0x90,0x80,0x80},{0x80,0,0,0}};
    assert(!desk_utf8_valid(bad[0],2)); assert(!desk_utf8_valid(bad[1],3)); assert(!desk_utf8_valid(bad[2],4)); assert(!desk_utf8_valid(bad[3],1));
    assert(!desk_utf8_valid(good,2));
    msg(&m,DESK_SET_TITLE,4,1,1); struct desk_packet p; assert(desk_parse(&m,1,&s,&p) && !p.title[0]);
    msg(&m,DESK_CREATE_WINDOW,36,1,1); m.fd_count=1; m.fds[0]=9;
    desk_put32(m.data+36,32); desk_put32(m.data+40,32); desk_put32(m.data+44,1);
    assert(desk_parse(&m,1,&s,&p) && !p.title[0]);
    /* Versioned initial state; old CREATE above remains initially shown. */
    assert(!p.flags);
    m.length+=8;
    desk_put32(m.data+52,DESK_V3_CREATE_STATE_VERSION);
    for (unsigned state=0;state<=3;state++) {
        desk_put32(m.data+56,state);
        check_packet(&m,1,&s);
        assert(desk_parse(&m,1,&s,&p) && p.flags==state);
    }
    desk_put32(m.data+56,4); assert(!desk_parse(&m,1,&s,&p));
    desk_put32(m.data+56,2); desk_put32(m.data+52,2); assert(!desk_parse(&m,1,&s,&p));
    /* G15: the context-help style bit is accepted, unknown style bits are not; HELP has no payload. */
    msg(&m,DESK_CREATE_WINDOW,36,1,1); m.fd_count=1; m.fds[0]=9;
    desk_put32(m.data+16,DESK_V3_CONTEXTHELP); desk_put32(m.data+36,32); desk_put32(m.data+40,32); desk_put32(m.data+44,1); desk_put32(m.data+48,0);
    assert(desk_parse(&m,1,&s,&p) && p.style==DESK_V3_CONTEXTHELP);
    desk_put32(m.data+16,DESK_V3_POPUP|DESK_V3_DESKTOP);check_packet(&m,1,&s);
    desk_put32(m.data+16,DESK_V3_DESKTOP);assert(!desk_parse(&m,1,&s,&p));
    desk_put32(m.data+16,DESK_V3_POPUP|DESK_V3_DESKTOP|DESK_V3_TOPMOST);assert(!desk_parse(&m,1,&s,&p));
    desk_put32(m.data+16,DESK_V3_STYLES+1); assert(!desk_parse(&m,1,&s,&p));   /* hidden-at-create is the versioned state tail, not a style bit */
    /* fx-bc-w32q round 6: captionless frames and NOTASK belong to POPUP only, never with DESKTOP. */
    desk_put32(m.data+16,DESK_V3_POPUP|DESK_V3_BORDER|DESK_V3_DLGFRAME|DESK_V3_NOTASK); check_packet(&m,1,&s);
    desk_put32(m.data+16,DESK_V3_OVERLAPPED|DESK_V3_BORDER); assert(!desk_parse(&m,1,&s,&p));
    desk_put32(m.data+16,DESK_V3_TOOL|DESK_V3_NOTASK); assert(!desk_parse(&m,1,&s,&p));
    desk_put32(m.data+16,DESK_V3_POPUP|DESK_V3_DESKTOP|DESK_V3_DLGFRAME); assert(!desk_parse(&m,1,&s,&p));
    msg(&m,DESK_V3_PLACE,28,1,1); desk_put32(m.data+24,32); desk_put32(m.data+28,32); desk_put32(m.data+32,1); desk_put32(m.data+40,DESK_V3_CONTEXTHELP|DESK_V3_TOPMOST);
    assert(desk_parse(&m,1,&s,&p) && p.style==(DESK_V3_CONTEXTHELP|DESK_V3_TOPMOST));
    desk_v3_message(&m,DESK_V3_HELP,0,0,1,1); assert(desk_parse(&m,0,&s,&p) && p.opcode==DESK_V3_HELP && !desk_parse(&m,1,&s,&p));
    desk_v3_message(&m,DESK_V3_HELP,4,0,1,1); assert(!desk_parse(&m,0,&s,&p));
    /* fx-aboutui round 4: ABOUT_CLOSED is server to client, empty, connection-scoped and names the request it answers. */
    desk_v3_message(&m,DESK_V3_ABOUT_CLOSED,0,77,0,0);
    assert(desk_parse(&m,0,&s,&p) && p.opcode==DESK_V3_ABOUT_CLOSED && p.request==77 && !desk_parse(&m,1,&s,&p));
    desk_v3_message(&m,DESK_V3_ABOUT_CLOSED,0,0,0,0); assert(!desk_parse(&m,0,&s,&p));
    desk_v3_message(&m,DESK_V3_ABOUT_CLOSED,0,77,1,1); assert(!desk_parse(&m,0,&s,&p));
    desk_v3_message(&m,DESK_V3_ABOUT_CLOSED,4,77,0,0); assert(!desk_parse(&m,0,&s,&p));
    desk_v3_message(&m,DESK_V3_ABOUT_CLOSED,0,77,0,0); m.fd_count=1; m.fds[0]=9; assert(!desk_parse(&m,0,&s,&p));
    puts("PASS every v3 message: direction, length, reserved bytes, descriptors, UTF-8");
}
static int peer(int fd, unsigned pid)
{
    fake_channel(fd); int root=desk_add_client(&d,fd); assert(root>=0);
    struct ciuki_message m; desk_v3_message(&m,DESK_HELLO,0,0,0,0); m.sender_pid=pid;
    assert(!desk_v3_receive(&d,root,&m)); return root;
}
static int create_size(int root, int fd, unsigned id, unsigned generation, unsigned style, unsigned owner,
                       unsigned width, unsigned height)
{
    fake_surface(fd,width,height,0x7498b0);
    struct ciuki_message m; msg(&m,DESK_CREATE_WINDOW,40,id,generation); m.sender_pid=d.clients[root].pid;
    m.fd_count=1; m.fds[0]=fd;
    desk_put32(m.data+16,style); desk_put32(m.data+20,owner); desk_put32(m.data+24,owner ? 1 : 0);
    desk_put32(m.data+28,80+id*20); desk_put32(m.data+32,100+id*24);
    desk_put32(m.data+36,width); desk_put32(m.data+40,height); desk_put32(m.data+44,1); desk_put32(m.data+48,4); memcpy(m.data+52,"Test",4);
    assert(!desk_v3_receive(&d,root,&m));
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].v3_peer==(unsigned)root+1 && d.clients[i].v3_id==id) return i;
    assert(0); return -1;
}
/* fx-hiddencreate CREATE with the versioned initial-state tail (2 = hidden). */
static int create_state_size(int root, int fd, unsigned id, unsigned generation, unsigned style, unsigned owner, unsigned state,
                             unsigned width, unsigned height)
{
    fake_surface(fd,width,height,0x7498b0);
    struct ciuki_message m; msg(&m,DESK_CREATE_WINDOW,48,id,generation); m.sender_pid=d.clients[root].pid;
    m.fd_count=1; m.fds[0]=fd;
    desk_put32(m.data+16,style); desk_put32(m.data+20,owner); desk_put32(m.data+24,owner ? 1 : 0);
    desk_put32(m.data+28,80+id*20); desk_put32(m.data+32,100+id*24);
    desk_put32(m.data+36,width); desk_put32(m.data+40,height); desk_put32(m.data+44,1); desk_put32(m.data+48,4); memcpy(m.data+52,"Test",4);
    desk_put32(m.data+56,DESK_V3_CREATE_STATE_VERSION); desk_put32(m.data+60,state);
    assert(!desk_v3_receive(&d,root,&m));
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].v3_peer==(unsigned)root+1 && d.clients[i].v3_id==id) return i;
    assert(0); return -1;
}
static int create_state(int root, int fd, unsigned id, unsigned generation, unsigned style, unsigned owner, unsigned state)
{ return create_state_size(root,fd,id,generation,style,owner,state,200,100); }
static int create(int root, int fd, unsigned id, unsigned generation, unsigned style, unsigned owner)
{ return create_size(root,fd,id,generation,style,owner,200,100); }
static void setup(void)
{
    fake_reset(); desk_init(&d,&fake_ops,800,600); d.portrait=portrait;
    d.v3_present_pause=test_present_pause;
    fake_surface(1,800,600,0); d.output=1; d.pixels=fake_ops.map(1,PROT_READ); assert(d.pixels);
    desk_shell_enable(&d); token=0;
    /* Geometry fixtures supply pixel distances. Exercise their linear input
     * mode explicitly; mouse_ballistics below covers the accelerated mode. */
    assert(d.sh.cfg.mouse_acceleration==1);
    d.sh.cfg.mouse_acceleration=0;
}
static void cleanup(void)
{
    for (int i=0;i<DESK_CLIENTS;i++) desk_drop_client(&d,i);
    desk_render_release(&d); fake_ops.unmap(d.pixels,(800*600*4+4095)&~4095u); fake_ops.close(1);
    sh_icons_free(&d); free(d.sh.wall); free(d.sh.background); free(d.v3_links);   /* fx-bigfolders: the icons own their strings */
    free(d.sh.autoplay.workspace); d.sh.autoplay.workspace=NULL; /* desk_shell_enable allocates it for the process lifetime */
    assert(!fake_live());
}
static void stfiles_first_paints(void)
{
    setup();d.now_ns=1000000000ull;
    int root=peer(10,42);
    d.clients[root].awaiting_frame=1;d.clients[root].launched_ns=d.now_ns;
    int first=create_state(root,20,1,1,DESK_V3_OVERLAPPED,0,2);
    struct ciuki_message m;msg(&m,DESK_DAMAGE,16,1,1);
    desk_put32(m.data+24,32);desk_put32(m.data+28,32);
    d.now_ns+=1000000ull;assert(!desk_v3_receive(&d,root,&m));
    assert(d.clients[first].damage_ns && !d.clients[root].awaiting_frame);
    int next=create(root,21,2,1,DESK_V3_OVERLAPPED,0);
    assert(!d.clients[next].damage_ns);
    msg(&m,DESK_DAMAGE,16,2,1);desk_put32(m.data+24,32);desk_put32(m.data+28,32);
    d.now_ns+=1000000ull;assert(!desk_v3_receive(&d,root,&m));
    assert(d.clients[next].launched_ns && d.clients[next].damage_ns>=d.clients[next].launched_ns);
    assert(d.clients[next].damages==1);
    /* The self-test's Switch To is ordinary activation: it can bring its
     * window above AutoPlay without dismissing or clicking that prompt. */
    int prompt=desk_internal_notice(&d,DESK_INTERNAL_AUTOPLAY);assert(prompt>=0);
    d.clients[prompt].frame=d.clients[next].frame;desk_focus(&d,prompt);
    struct desk_box point=desk_content(&d.clients[next]);
    assert(desk_hit(&d,point.x+10,point.y+10)==prompt);
    assert(!desk_task_switch(&d,d.clients[next].window_id));
    assert(desk_hit(&d,point.x+10,point.y+10)==next && d.clients[prompt].window);
    cleanup();puts("PASS fx-stfiles every V3 window records its actual first paint after launch feedback is consumed");
}
static void mouse_ballistics(void)
{
    setup(); int root=peer(10,42); struct ciuki_message m;
    msg(&m,DESK_INPUT_SETTINGS,20,0,0);
    desk_put32(m.data+16,DESK_INPUT_MOUSE_THRESHOLD1); desk_put32(m.data+20,6);
    desk_put32(m.data+24,3); desk_put32(m.data+28,10); desk_put32(m.data+32,2);
    assert(!desk_v3_receive(&d,root,&m));
    assert(d.sh.cfg.mouse_threshold1==6 && d.sh.cfg.mouse_threshold2==10 && d.sh.cfg.mouse_acceleration==2);
    assert(d.sh.want_save && (d.mouse_registry_dirty&7)==7 && !d.input_volatile_mask);
    desk_put32(m.data+20,4); desk_put32(m.data+28,UINT32_MAX); desk_put32(m.data+32,0);
    assert(desk_v3_receive(&d,root,&m)==-EINVAL);
    assert(d.sh.cfg.mouse_threshold1==6 && d.sh.cfg.mouse_threshold2==10 && d.sh.cfg.mouse_acceleration==2);
    d.mouse_x=300; d.mouse_y=300;
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=7,.value2=11};
    desk_input(&d,&e);assert(d.mouse_x==314 && d.mouse_y==344);
    cleanup();
    puts("PASS fx-mouseaccel desktop: atomic three-value settings, invalid tuple rollback, accelerated relative cursor");
}
static void mouse_volatile_repaint(void)
{
    setup(); d.sh.cfg.mouse_acceleration=1;
    int root=peer(10,42); struct ciuki_message m;
    msg(&m,DESK_INPUT_SETTINGS,20,0,0);
    desk_put32(m.data+16,DESK_INPUT_MOUSE_THRESHOLD1); desk_put32(m.data+20,4);
    desk_put32(m.data+24,0); desk_put32(m.data+28,9); desk_put32(m.data+32,2);
    assert(!desk_v3_receive(&d,root,&m));
    msg(&m,DESK_INPUT_SETTINGS,12,0,0);
    desk_put32(m.data+16,DESK_INPUT_MOUSE_SPEED); desk_put32(m.data+20,3);
    assert(!desk_v3_receive(&d,root,&m));
    uint64_t mask=d.input_volatile_mask; assert(mask && !d.mouse_registry_dirty);
    strcpy(d.sh.cfg.theme,"platinum"); desk_shell_apply(&d);
    assert(d.input_volatile_mask==mask);
    desk_display_relayout(&d,800,600);
    assert(d.input_volatile_mask==mask);
    static struct ciuki_settings durable;
    desk_preferences_persistent(&d,&durable);
    assert(d.sh.cfg.mouse_threshold1==4 && d.sh.cfg.mouse_threshold2==9 &&
           d.sh.cfg.mouse_acceleration==2 && d.sh.cfg.mouse_spi_speed==3);
    assert(durable.mouse_threshold1==6 && durable.mouse_threshold2==10 &&
           durable.mouse_acceleration==1 && durable.mouse_spi_speed==10);
    /* Persist only acceleration: the other three values remain volatile. */
    msg(&m,DESK_INPUT_SETTINGS,12,0,0);
    desk_put32(m.data+16,DESK_INPUT_MOUSE_ACCELERATION); desk_put32(m.data+20,0); desk_put32(m.data+24,1);
    assert(!desk_v3_receive(&d,root,&m));
    desk_shell_apply(&d); desk_preferences_persistent(&d,&durable);
    assert(durable.mouse_acceleration==0 && durable.mouse_threshold1==6 &&
           durable.mouse_threshold2==10 && durable.mouse_spi_speed==10);
    cleanup();
    puts("PASS fx-mouseaccel volatile mouse tuple/speed survive theme and display relayout, selective persistence keeps other fields volatile");
}
static void mouse_motion_sources(void)
{
    setup(); d.sh.cfg.mouse_acceleration=2;
    for(unsigned power=0;power<2;power++) {
        d.power.state=power;
        d.mouse_x=300; d.mouse_y=300;
        struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=7,.value2=-11};
        desk_input(&d,&e); assert(d.mouse_x==314 && d.mouse_y==256);
        d.mouse_x=300; d.mouse_y=300;
        d.sh.cfg.mouse_spi_speed=3; d.sh.motion_rx=3; d.sh.motion_ry=-2;
        e.source=DESK_ACCESS_SOURCE;
        desk_input(&d,&e); assert(d.mouse_x==307 && d.mouse_y==289);
        assert(d.sh.motion_rx==3 && d.sh.motion_ry==-2);
        e.source=3; e.type=CIUKI_INPUT_ABSOLUTE; e.value=65535; e.value2=0;
        desk_input(&d,&e); assert(d.mouse_x==799 && d.mouse_y==0);
        assert(d.sh.motion_rx==3 && d.sh.motion_ry==-2);
        d.sh.cfg.mouse_spi_speed=10; d.sh.motion_rx=d.sh.motion_ry=0;
    }
    d.power.state=0; cleanup();
    puts("PASS fx-mouseaccel normal/shutdown motion: hardware accelerates, MouseKeys pixels and absolute tablets bypass ballistics and preserve fractions");
}
static void mouse_gate_motion(void)
{
    setup();
    static const int x[]={307,314,314}, y[]={289,278,256};
    for(int gate=1;gate<=2;gate++) for(unsigned acceleration=0;acceleration<3;acceleration++) {
        d.sh.user_gate=gate; d.sh.cfg.mouse_acceleration=(int)acceleration;
        d.sh.cfg.mouse_spi_speed=10; d.sh.motion_rx=d.sh.motion_ry=0;
        d.mouse_x=d.mouse_y=300;
        struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=7,.value2=-11};
        desk_input(&d,&e); assert(d.mouse_x==x[acceleration] && d.mouse_y==y[acceleration]);
        d.mouse_x=d.mouse_y=300; d.sh.cfg.mouse_spi_speed=3;
        d.sh.motion_rx=3; d.sh.motion_ry=-2; e.source=DESK_ACCESS_SOURCE;
        desk_input(&d,&e); assert(d.mouse_x==307 && d.mouse_y==289);
        assert(d.sh.motion_rx==3 && d.sh.motion_ry==-2);
        e.source=3; e.type=CIUKI_INPUT_ABSOLUTE; e.value=65535; e.value2=0;
        desk_input(&d,&e); assert(d.mouse_x==799 && !d.mouse_y);
        assert(d.sh.motion_rx==3 && d.sh.motion_ry==-2);
    }
    /* A suspended gate discards motion without advancing fractional carry. */
    d.sh.user_gate=-1; d.mouse_x=d.mouse_y=300;
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=7,.value2=-11};
    desk_input(&d,&e); assert(d.mouse_x==300 && d.mouse_y==300);
    assert(d.sh.motion_rx==3 && d.sh.motion_ry==-2);
    d.sh.user_gate=0; cleanup();
    puts("PASS fx-mouseaccel desktop logon/lock gate: hardware levels 0/1/2, MouseKeys pixels and absolute tablets, suspended input preserves fractions");
}
static void web_admission(void)
{
    setup();int root=peer(10,42);int focused=d.focus;
    for(unsigned attempt=0;attempt<4;attempt++) {
        int fd=20+(int)attempt;fake_surface(fd,320,240,0x123456);
        struct ciuki_message m;msg(&m,DESK_CREATE_WINDOW,49,1,1);m.fd_count=1;m.fds[0]=fd;
        desk_put32(m.data+16,DESK_V3_POPUP|DESK_V3_DESKTOP);
        desk_put32(m.data+28,160);desk_put32(m.data+32,100);desk_put32(m.data+36,320);desk_put32(m.data+40,240);desk_put32(m.data+44,1);
        desk_put32(m.data+48,13);memcpy(m.data+52,"Desktop Web 1",13);
        int e=desk_v3_receive(&d,root,&m);
        if(attempt<3)assert(e==-EPERM);else assert(!e);
        if(attempt==0)strcpy(d.clients[root].application,"netsurf");
        if(attempt==1)d.sh.cfg.web_enabled=1;
        if(attempt==2)strcpy(d.sh.cfg.web[0].url,"file:///Documents/Desktop.html");
    }
    int web=-1;for(int i=0;i<DESK_CLIENTS;i++)if(d.clients[i].web_slot==1)web=i;
    assert(web>=0 && !desk_task_visible(&d.clients[web]) && d.focus==focused);
    assert(!desk_minimize_all(&d) && !d.clients[web].minimized);
    cleanup();puts("PASS Web admission: launched NetSurf identity, enabled/configured slot, no focus or task button, Show Desktop preserves content");
}
static void flush(void)
{ for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i); }
static struct desk_packet tray_event(unsigned op)
{
    struct desk_packet p;
    for (unsigned k=fake_sent;k;k--) if (fake_messages[k-1].data[1]==op) {
        assert(desk_parse(&fake_messages[k-1],0,NULL,&p)); return p;
    }
    assert(0); return (struct desk_packet){0};
}
static void native_session(void)
{
    for (unsigned action=1;action<=3;action++) {
        setup(); fake_channel(10); int root=desk_add_client(&d,10); assert(root>=0);
        struct ciuki_message m; desk_v3_message(&m,DESK_HELLO,0,0,0,0);
        m.sender_pid=42; m.data[2]=DESK_V3_SESSION_MINOR;
        check_packet(&m,1,NULL); assert(!desk_v3_receive(&d,root,&m)); flush();
        assert(!tray_event(DESK_V3_SHELL_READY).window_id);
        int w=create_state(root,20,1,1,DESK_V3_OVERLAPPED,0,2);
        assert(d.clients[w].minor==DESK_V3_SESSION_MINOR && d.clients[w].minimized);
        msg(&m,DESK_SESSION_ANSWER,8,1,1); desk_put32(m.data+20,DESK_SESSION_AGREE);
        check_packet(&m,1,NULL); assert(!desk_v3_receive(&d,root,&m)); assert(d.clients[w].session_aware);
        desk_session_begin(&d,(int)action); flush();
        struct desk_packet q=tray_event(DESK_QUERY_END_SESSION);
        assert(q.serial && q.flags==(action==3 ? DESK_ENDSESSION_LOGOFF : 0));
        msg(&m,DESK_SESSION_ANSWER,8,1,1); desk_put32(m.data+16,q.serial+1); desk_put32(m.data+20,DESK_SESSION_AGREE);
        assert(!desk_v3_receive(&d,root,&m)); assert(d.session.state==DESK_SESSION_QUERY && !d.power.state);
        desk_put32(m.data+16,q.serial); desk_put32(m.data+20,DESK_SESSION_ASKING);
        assert(!desk_v3_receive(&d,root,&m)); desk_session_cancel(&d); flush();
        struct desk_packet end=tray_event(DESK_END_SESSION);
        assert(!end.focused && !d.clients[w].closing && !d.power.state);
        uint32_t cancelled=q.serial;
        desk_session_begin(&d,(int)action); flush(); q=tray_event(DESK_QUERY_END_SESSION);
        assert(q.serial!=cancelled);
        msg(&m,DESK_SESSION_ANSWER,8,1,1); desk_put32(m.data+16,cancelled); desk_put32(m.data+20,DESK_SESSION_AGREE);
        assert(!desk_v3_receive(&d,root,&m)); assert(d.session.state==DESK_SESSION_QUERY && !d.power.state);
        msg(&m,DESK_SESSION_ANSWER,8,1,1); desk_put32(m.data+16,q.serial); desk_put32(m.data+20,DESK_SESSION_AGREE);
        assert(!desk_v3_receive(&d,root,&m)); flush(); end=tray_event(DESK_END_SESSION);
        assert(end.focused && end.flags==q.flags && d.clients[w].closing);
        cleanup();
        setup(); root=peer(10,42); d.clients[root].minor=DESK_V3_SESSION_MINOR;
        w=create_state(root,20,1,1,DESK_V3_OVERLAPPED,0,2);
        desk_session_begin(&d,(int)action); flush();
        struct desk_packet close=tray_event(DESK_CLOSE_REQUEST);
        assert(close.index==action && close.flags==(action==3 ? DESK_ENDSESSION_LOGOFF : 0));
        cleanup();
    }
    for (unsigned ending=0;ending<2;ending++) {
        setup(); int root=peer(10,42); d.clients[root].minor=DESK_V3_SESSION_MINOR;
        struct ciuki_message m;
        for (unsigned id=1;id<=2;id++) {
            create_state(root,19+(int)id,id,1,0,0,2);
            msg(&m,DESK_SESSION_ANSWER,8,id,1); desk_put32(m.data+20,DESK_SESSION_AGREE);
            assert(!desk_v3_receive(&d,root,&m));
        }
        desk_session_begin(&d,3); uint32_t serials[3]={0};
        for (unsigned turn=0;turn<2;turn++) {
            flush(); struct desk_packet q=tray_event(DESK_QUERY_END_SESSION); serials[q.window_id]=q.serial;
            msg(&m,DESK_SESSION_ANSWER,8,q.window_id,q.generation);
            desk_put32(m.data+16,q.serial); desk_put32(m.data+20,!ending && turn==1 ? DESK_SESSION_ASKING : DESK_SESSION_AGREE);
            assert(!desk_v3_receive(&d,root,&m));
        }
        if (!ending) desk_session_cancel(&d);
        flush(); unsigned ends=0;
        for (unsigned k=0;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_END_SESSION) {
            struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p));
            assert(p.window_id<=2 && p.serial==serials[p.window_id] && p.focused==ending); ends++;
        }
        assert(ends==2); cleanup();
    }
    setup(); int root=peer(10,42); d.clients[root].minor=DESK_V3_SESSION_MINOR;
    int ordinary=create_state(root,20,1,1,0,0,2); desk_request_close(&d,ordinary); flush();
    assert(tray_event(DESK_CLOSE_REQUEST).index==DESK_CLOSE_USER); cleanup();
    setup(); fake_channel(10); root=desk_add_client(&d,10);
    struct ciuki_message m; desk_v3_message(&m,DESK_HELLO,0,0,0,0);
    m.sender_pid=42; m.data[2]=DESK_V3_SESSION_MINOR;
    assert(!desk_v3_receive(&d,root,&m)); flush(); (void)tray_event(DESK_V3_SHELL_READY);
    int w=create_state(root,20,1,1,0,0,2);
    msg(&m,DESK_V3_TRAY_ICON,24,1,1);
    desk_put32(m.data+16,0); desk_put32(m.data+20,7); desk_put32(m.data+24,5);
    desk_put32(m.data+28,0x400); desk_put32(m.data+32,4); memcpy(m.data+36,"Tray",4);
    assert(!desk_v3_receive(&d,root,&m)); assert(d.clients[w].minimized); cleanup();
    puts("PASS native tray session: hidden query, stale answer, cancel, orderly logoff/shutdown/restart, close reasons, new-shell tray re-add");
}
/* fx-bc-w32q round 4: at least 256 top-level windows (Windows 98 keeps
 * hundreds). The desktop closes each window surface's descriptor once it is
 * mapped (the mapping holds the surface), so one program's windows cost its
 * one channel; the client table's descriptors bound programs, not windows,
 * and a program refused for descriptors leaves the Task Manager's reserve.
 * Idle slots allocate no transmit ring, cursor or icon buffers. */
static void many_windows(void)
{
    setup(); int root=peer(FAKE_SLOT_CHANNEL(0),42);
    assert(DESK_CLIENT_SLOTS>=257+DESK_SYSTEM_SLOTS);
    int slots[256];
    for (unsigned k=0;k<256;k++) {
        slots[k]=create_size(root,FAKE_SLOT_SURFACE(k),k+1,1,DESK_V3_POPUP,0,16,16);
        assert(d.clients[slots[k]].window && d.clients[slots[k]].surface<0 && d.clients[slots[k]].pixels);
        assert(!d.clients[slots[k]].tx && !d.clients[slots[k]].v3_cursor_pixels && !d.clients[slots[k]].v3_icon16);
    }
    assert(desk_client_descriptors(&d)==1);
    for (unsigned k=0;k<256;k++) assert(!fake_fd_free(FAKE_SLOT_SURFACE(k)));   /* still mapped */
    /* A resize replaces the surface the same way. */
    struct desk_client *c=&d.clients[slots[0]]; struct desk_box b=desk_content(c);
    c->resize_serial=7; fake_surface(FAKE_SLOT_SURFACE(300),(unsigned)b.w,(unsigned)b.h,0);
    struct ciuki_message m; msg(&m,DESK_V3_RESIZE,12,c->v3_id,c->v3_generation); m.fds[0]=FAKE_SLOT_SURFACE(300); m.fd_count=1;
    desk_put32(m.data+16,(unsigned)b.w); desk_put32(m.data+20,(unsigned)b.h); desk_put32(m.data+24,7);
    assert(!desk_v3_receive(&d,root,&m) && c->surface<0 && fake_fd_free(FAKE_SLOT_SURFACE(0)));
    flush();
    assert(d.clients[root].tx && desk_client_descriptors(&d)==1);
    cleanup();
    /* Connections are bounded by descriptors: DESK_CLIENT_DESCRIPTORS less
     * the Task Manager's reserve, two per admission (a DOS window keeps its
     * surface). Task Manager still connects. */
    setup(); (void)peer(FAKE_SLOT_CHANNEL(0),42);
    unsigned extra=0; int last=-1;
    for (unsigned k=1;k<DESK_CLIENTS-1 && desk_free_slots(&d)>DESK_SYSTEM_SLOTS;k++) {
        fake_channel(FAKE_SLOT_CHANNEL(k));
        last=desk_add_client(&d,FAKE_SLOT_CHANNEL(k));
        if (last<0) { fake_ops.close(FAKE_SLOT_CHANNEL(k)); break; }
        extra++;
    }
    assert(last<0 && 1+extra==DESK_CLIENT_DESCRIPTORS-DESK_TASKMAN_DESCRIPTORS-1);
    fake_channel(FAKE_SLOT_CHANNEL(DESK_CLIENTS-1));
    assert(desk_add_client_tier(&d,FAKE_SLOT_CHANNEL(DESK_CLIENTS-1),DESK_SLOT_TASKMAN)>=0);
    assert(desk_client_descriptors(&d)<=DESK_CLIENT_DESCRIPTORS);
    cleanup();
    puts("PASS 256 top-level windows on one channel: no surface descriptor per window, programs bounded by descriptors");
}
static void appearance_snapshots(void)
{
    setup();int root=peer(10,42);struct ciuki_message m;struct desk_packet p;
    ap_default(&d.sh.cfg.appearance,0);d.sh.cfg.appearance.dpi=144;d.sh.cfg.appearance_set=1;
    unsigned before=fake_sent;
    msg(&m,DESK_INPUT_SETTINGS,12,0,0);
    assert(!desk_v3_receive(&d,root,&m));flush();
    unsigned states=0;
    for(unsigned k=before;k<fake_sent;k++)if(fake_messages[k].data[1]==DESK_INPUT_STATE) {
        assert(fake_messages[k].length==16+DESK_INPUT_LEGACY_VALUES*4+8 && desk_parse(&fake_messages[k],0,NULL,&p) && !p.appearance_serial);states++;
    }
    assert(states==1 && !d.clients[root].v3_appearance); /* existing V3 clients */
    before=fake_sent;msg(&m,DESK_INPUT_SETTINGS,12,0,0);desk_put32(m.data+24,DESK_INPUT_APPEARANCE|DESK_INPUT_ACCESS|DESK_INPUT_MOUSE);
    assert(desk_parse(&m,1,NULL,&p));
    struct ciuki_message bad=m;desk_put32(bad.data+16,1);assert(!desk_parse(&bad,1,NULL,&p));
    bad=m;desk_put32(bad.data+24,16);assert(!desk_parse(&bad,1,NULL,&p));
    assert(!desk_v3_receive(&d,root,&m));flush();
    /* fx-syscolor: the record is desk_win32_appearance's: the saved appearance. Round 3 (lead decision 2): the
     * customised caption is keyed on the title size differing from the skin's, so this saved appearance, whose
     * title is the skin's own 24 px, keeps iCaptionHeight 20 (SM_CYCAPTION 21); a title size the user changed
     * reaches USER unchanged (30: iCaptionHeight 30, SM_CYCAPTION 31 as on Windows). */
    static struct appearance sent;
    {
        struct appearance changed=d.sh.cfg.appearance;
        assert(changed.item[AP_ACTIVE_TITLE].size==20);   /* fx-xprocwin round 6: iCaptionHeight in every record */
        changed.item[AP_ACTIVE_TITLE].size=changed.item[AP_INACTIVE_TITLE].size=30;
        desk_win32_appearance(&sent,d.sh.cfg.theme,&changed,1,NULL);
        assert(sent.item[AP_ACTIVE_TITLE].size==30 && sent.item[AP_INACTIVE_TITLE].size==30);
    }
    desk_win32_appearance(&sent,d.sh.cfg.theme,&d.sh.cfg.appearance,1,NULL);
    assert(sent.dpi==144 && sent.item[AP_ACTIVE_TITLE].size==20 && sent.item[AP_INACTIVE_TITLE].size==20);
    states=0;uint32_t serial=0;char encoded[AP_HEX_BYTES+1];ap_encode(&sent,encoded);
    for(unsigned k=before;k<fake_sent;k++)if(fake_messages[k].data[1]==DESK_INPUT_STATE) {
        if(fake_messages[k].length==16+DESK_INPUT_VALUES*4+8) {
            assert(desk_parse(&fake_messages[k],0,NULL,&p) && p.count==DESK_INPUT_VALUES && !p.appearance_serial);
            assert(p.input_settings[DESK_INPUT_MOUSE_THRESHOLD1-1]==6); continue;
        }
        assert(fake_messages[k].length==16+DESK_INPUT_V2_VALUES*4+16+DESK_APPEARANCE_PART_BYTES && desk_parse(&fake_messages[k],0,NULL,&p));
        assert(p.appearance_part==states && p.appearance_serial && (!serial || serial==p.appearance_serial));serial=p.appearance_serial;
        for(unsigned b=0;b<DESK_APPEARANCE_PART_BYTES;b++) {
            uint32_t byte;assert(ap_unhex(encoded+2*(states*DESK_APPEARANCE_PART_BYTES+b),2,&byte));assert(p.appearance[b]==byte);
        }
        states++;
    }
    assert(states==DESK_APPEARANCE_PARTS && d.clients[root].v3_appearance);
    create(root,20,1,1,0,0);flush();before=fake_sent;desk_preferences_changed(&d);flush();states=0;
    for(unsigned k=before;k<fake_sent;k++)if(fake_messages[k].data[1]==DESK_INPUT_STATE) {
        if(fake_messages[k].length==16+DESK_INPUT_VALUES*4+8) {
            assert(desk_parse(&fake_messages[k],0,NULL,&p) && p.count==DESK_INPUT_VALUES && !p.appearance_serial);
            assert(p.input_settings[DESK_INPUT_MOUSE_THRESHOLD1-1]==6); continue;
        }
        assert(fake_messages[k].length==16+DESK_INPUT_V2_VALUES*4+16+DESK_APPEARANCE_PART_BYTES && desk_parse(&fake_messages[k],0,NULL,&p));states++;
    }
    assert(states==DESK_APPEARANCE_PARTS); /* window inherits its transport's negotiation */
    before=fake_sent;msg(&m,DESK_INPUT_SETTINGS,12,0,0);assert(!desk_v3_receive(&d,root,&m));flush();states=0;
    for(unsigned k=before;k<fake_sent;k++)if(fake_messages[k].data[1]==DESK_INPUT_STATE) {
        assert(fake_messages[k].length==16+DESK_INPUT_LEGACY_VALUES*4+8 && desk_parse(&fake_messages[k],0,NULL,&p) && !p.appearance_serial);states++;
    }
    assert(states==1 && !d.clients[root].v3_appearance);
    /* fx-syscolor: a fresh profile (no saved appearance) sends the skin's own scheme, never an empty record
     * (USER answered Windows Standard's colours from one). */
    d.sh.cfg.appearance_set=0;ap_default(&d.sh.cfg.appearance,0);
    before=fake_sent;msg(&m,DESK_INPUT_SETTINGS,12,0,0);desk_put32(m.data+24,DESK_INPUT_APPEARANCE|DESK_INPUT_ACCESS|DESK_INPUT_MOUSE);
    assert(!desk_v3_receive(&d,root,&m));flush();
    desk_win32_appearance(&sent,d.sh.cfg.theme,&d.sh.cfg.appearance,0,NULL);ap_encode(&sent,encoded);
    const struct desk_theme *skin=desk_theme_named(d.sh.cfg.theme);
    assert(skin && sent.item[AP_WINDOW].colour==skin->window && sent.item[AP_3D].colour==skin->face && sent.item[AP_SELECTED].colour==skin->select);
    /* The skin default keeps the Windows figure: its 24 px band is iCaptionHeight 20 (SM_CYCAPTION 21) inside
     * USER's 3 px frame. */
    assert(sent.item[AP_ACTIVE_TITLE].size==20 && sent.item[AP_INACTIVE_TITLE].size==20);
    states=0;
    for(unsigned k=before;k<fake_sent;k++)if(fake_messages[k].data[1]==DESK_INPUT_STATE) {
        assert(desk_parse(&fake_messages[k],0,NULL,&p));
        if(!p.appearance_serial) {assert(p.count==DESK_INPUT_VALUES);continue;}
        assert(p.appearance_part==states);
        int any=0;
        for(unsigned b=0;b<DESK_APPEARANCE_PART_BYTES;b++) {
            uint32_t byte;assert(ap_unhex(encoded+2*(states*DESK_APPEARANCE_PART_BYTES+b),2,&byte));assert(p.appearance[b]==byte);any|=byte!=0;
        }
        assert(any);states++;
    }
    assert(states==DESK_APPEARANCE_PARTS);
    cleanup();puts("PASS fx-q3resp resident desktop snapshots: legacy extent, opt-in, four bounded parts, per-window updates, opt-out");
}
/* fx-gap61 w32r3: a Win32 program's SetLocaleInfo reaches the desktop that owns desktop.cfg: the value is
 * checked, applied to the resident settings (so its next save keeps it), saved, answered, and announced. */
static void regional_request(void)
{
    setup(); int root=peer(10,42); struct ciuki_message m; struct desk_packet p;
    unsigned before=fake_sent;
    uint8_t value[52]; memset(value,0,sizeof(value));
    #define REGIONAL_MSG(field,text) do { memset(value,0,sizeof(value)); desk_put32(value,(field)); strcpy((char *)value+4,(text)); \
        msg(&m,DESK_REGIONAL,52,0,0); memcpy(m.data+16,value,52); } while (0)
    REGIONAL_MSG(REG_LIST,"|"); assert(desk_parse(&m,1,NULL,&p) && p.index==REG_LIST && !strcmp(p.title,"|") && p.request);
    /* A malformed request is no packet: no window, a short or long body, a field past the model, text that is not
     * NUL-terminated printable ASCII or has bytes after its NUL. */
    struct ciuki_message bad=m; bad.length--; assert(!desk_parse(&bad,1,NULL,&p));
    bad=m; desk_put32(bad.data+8,5); assert(!desk_parse(&bad,1,NULL,&p));
    bad=m; desk_put32(bad.data+16,REG_FIELDS); assert(!desk_parse(&bad,1,NULL,&p));
    bad=m; memset(bad.data+20,'x',48); assert(!desk_parse(&bad,1,NULL,&p));
    bad=m; bad.data[20+10]='x'; assert(!desk_parse(&bad,1,NULL,&p));
    bad=m; bad.data[20]=0x7f; assert(!desk_parse(&bad,1,NULL,&p));
    bad=m; bad.data[20]=0xe9; assert(!desk_parse(&bad,1,NULL,&p));
    bad=m; bad.data[4]=bad.data[5]=bad.data[6]=bad.data[7]=0; assert(!desk_parse(&bad,1,NULL,&p));   /* no request token */
    assert(!desk_parse(&m,0,NULL,&p));                                                                /* client-only */
    /* Accepted: applied, flagged for the settings save, answered with DESK_V3_RESULT 0, announced to the connection. */
    d.sh.want_save=0; assert(!strcmp(d.sh.cfg.regional.value[REG_LIST],","));
    assert(!desk_v3_receive(&d,root,&m)); flush();
    assert(!strcmp(d.sh.cfg.regional.value[REG_LIST],"|") && d.sh.want_save);
    unsigned results=0,changed=0;
    for(unsigned k=before;k<fake_sent;k++) {
        if(fake_messages[k].data[1]==DESK_V3_RESULT) { assert(desk_parse(&fake_messages[k],0,NULL,&p) && p.index==DESK_REGIONAL && !p.result); results++; }
        if(fake_messages[k].data[1]==DESK_REGIONAL_CHANGED) { assert(desk_parse(&fake_messages[k],0,NULL,&p) && p.index==REG_LIST); changed++; }
    }
    assert(results==1 && changed==1);
    /* Refused: invalid value, a decimal symbol equal to the thousands separator; nothing changes, nothing is announced. */
    before=fake_sent; d.sh.want_save=0;
    REGIONAL_MSG(REG_DECIMAL,"x"); assert(desk_v3_receive(&d,root,&m)==-EINVAL); flush();
    REGIONAL_MSG(REG_DECIMAL,","); assert(desk_v3_receive(&d,root,&m)==-EINVAL); flush();
    assert(!strcmp(d.sh.cfg.regional.value[REG_DECIMAL],".") && !d.sh.want_save);
    results=changed=0;
    for(unsigned k=before;k<fake_sent;k++) {
        if(fake_messages[k].data[1]==DESK_V3_RESULT) { assert(desk_parse(&fake_messages[k],0,NULL,&p) && p.index==DESK_REGIONAL && p.result==-EINVAL); results++; }
        changed+=fake_messages[k].data[1]==DESK_REGIONAL_CHANGED;
    }
    assert(results==2 && !changed);
    /* The saved text carries the value: the next save cannot revert it. */
    static char text[CFG_TEXT_MAX]; size_t n=cfg_format(&d.sh.cfg,text,sizeof(text)); assert(n && strstr(text,"regional_list=|\n"));
    #undef REGIONAL_MSG
    cleanup(); puts("PASS fx-gap61 w32r3 DESK_REGIONAL: parse bounds, applied and saved by the desktop, result and change announcement");
}
/* fx-sshchk round 5: WM_SETTINGCHANGE "ShellState". Files' Folder Options
 * wrote HKCU\...\Explorer\Advanced and ask the desktop (DESK_SETTINGS
 * SHELLSTATE) to announce it: every Win32 process hears SETTING_CHANGED
 * (USER32 turns it into WM_SETTINGCHANGE) and every native window too
 * (libdeskui counts it, keeps the value for its dialogs); the first reading
 * of the store goes to the native windows as their current value only. */
static int native_window(int fd, unsigned pid, unsigned program)
{
    fake_channel(fd); int i=desk_add_client(&d,fd); assert(i>=0);
    struct desk_client *c=&d.clients[i];
    c->pid=pid; c->hello=1; c->version=DESK_SHELL_VERSION; c->minor=DESK_RESIZE_MINOR; c->window=1; c->program=program;
    return i;
}
/* SETTING_CHANGED records sent to channel since from: count, last flags and value. */
static unsigned setting_sent(unsigned from, int channel, uint32_t *flags, uint32_t *value)
{
    unsigned n=0;
    for (unsigned k=from;k<fake_sent;k++) if (fake_destinations[k]==channel && fake_messages[k].data[1]==DESK_SETTING_CHANGED) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p) && p.index==DESK_SETTING_SHELLSTATE);
        if (flags) *flags=p.flags;
        if (value) *value=p.values[0];
        n++;
    }
    return n;
}
/* fx-sshchk round 7: the SETTING_CHANGED records of another topic sent to channel since from. */
static unsigned topic_sent(unsigned from, int channel, unsigned section, uint32_t *value)
{
    unsigned n=0;
    for (unsigned k=from;k<fake_sent;k++) if (fake_destinations[k]==channel && fake_messages[k].data[1]==DESK_SETTING_CHANGED) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p) && p.flags==DESK_SETTING_NOTIFY);
        if (p.index!=section) continue;
        if (value) *value=p.values[0];
        n++;
    }
    return n;
}
static void setting_changed(void)
{
    struct ciuki_message m; struct desk_packet p;
    /* v3 (desktop to a Win32 process): changes only, no window, 12 bytes. */
    desk_v3_message(&m,DESK_SETTING_CHANGED,12,0,0,0);
    desk_put32(m.data+16,DESK_SETTING_SHELLSTATE); desk_put32(m.data+20,DESK_SETTING_NOTIFY);
    desk_put32(m.data+24,DESK_SHELLSTATE_KNOWN|DESK_SHELLSTATE_SHOW_HIDDEN);
    check_packet(&m,0,NULL);
    assert(desk_parse(&m,0,NULL,&p) && p.index==DESK_SETTING_SHELLSTATE && p.flags==DESK_SETTING_NOTIFY &&
           p.values[0]==(DESK_SHELLSTATE_KNOWN|DESK_SHELLSTATE_SHOW_HIDDEN));
    struct ciuki_message bad=m; desk_put32(bad.data+20,0); assert(!desk_parse(&bad,0,NULL,&p));          /* v3 hears changes only */
    bad=m; desk_put32(bad.data+16,0); assert(!desk_parse(&bad,0,NULL,&p));
    bad=m; desk_put32(bad.data+16,DESK_SETTING_LAST+1); assert(!desk_parse(&bad,0,NULL,&p));
    bad=m; desk_put32(bad.data+24,0x80); assert(!desk_parse(&bad,0,NULL,&p));                            /* unknown value bits (0x40 is PLAIN_NTFS since fx-uismall) */
    desk_v3_message(&bad,DESK_SETTING_CHANGED,12,0,1,1); memcpy(bad.data+16,m.data+16,12); assert(!desk_parse(&bad,0,NULL,&p));   /* no window */
    /* v2 (desktop to a native window): 16 bytes, flags NOTIFY or 0 (the current value). */
    desk_message(&m,DESK_SETTING_CHANGED,16); m.data[0]=DESK_SHELL_VERSION;
    desk_put32(m.data+4,DESK_SETTING_SHELLSTATE); desk_put32(m.data+8,0); desk_put32(m.data+12,DESK_SHELLSTATE_KNOWN|0x3fu);
    assert(desk_parse(&m,0,NULL,&p) && p.index==DESK_SETTING_SHELLSTATE && !p.flags && p.values[0]==(DESK_SHELLSTATE_KNOWN|0x3fu));
    assert(!desk_parse(&m,1,NULL,&p));                                                                      /* desktop to program only */
    bad=m; bad.length=15; assert(!desk_parse(&bad,0,NULL,&p));
    bad=m; bad.data[0]=DESK_VERSION; assert(!desk_parse(&bad,0,NULL,&p));
    bad=m; desk_put32(bad.data+8,2); assert(!desk_parse(&bad,0,NULL,&p));
    bad=m; desk_put32(bad.data+4,2); assert(!desk_parse(&bad,0,NULL,&p));
    bad=m; desk_put32(bad.data+12,0x100); assert(!desk_parse(&bad,0,NULL,&p));
    bad=m; bad.fd_count=1; bad.fds[0]=9; assert(!desk_parse(&bad,0,NULL,&p));

    setup();
    int win32=peer(10,42), files=native_window(12,900,DESK_APP_FILES), notepad=native_window(13,901,0);
    flush(); unsigned from=fake_sent;
    /* The folder poll's first reading: the native windows get it as their current value, Win32 hears nothing. */
    uint32_t flags=9,value=0, known=DESK_SHELLSTATE_KNOWN|DESK_SHELLSTATE_HIDE_SYSTEM;
    desk_shell_state_read(&d,known); flush();
    assert(setting_sent(from,12,&flags,&value)==1 && !flags && value==known);
    assert(setting_sent(from,13,NULL,NULL)==1 && !setting_sent(from,10,NULL,NULL));
    from=fake_sent; desk_shell_state_read(&d,known); flush();
    assert(!setting_sent(from,12,NULL,NULL) && !setting_sent(from,13,NULL,NULL));                          /* the same reading: nothing */
    /* A later different reading is a change: every program hears it. */
    uint32_t shown=DESK_SHELLSTATE_KNOWN|DESK_SHELLSTATE_SHOW_HIDDEN;
    from=fake_sent; desk_shell_state_read(&d,shown); flush();
    assert(setting_sent(from,10,&flags,&value)==1 && flags==DESK_SETTING_NOTIFY && value==shown);
    assert(setting_sent(from,12,&flags,NULL)==1 && flags==DESK_SETTING_NOTIFY && setting_sent(from,13,NULL,NULL)==1);
    /* Files' announcement request: no folder poll here, so the desktop announces at once. */
    desk_message(&m,DESK_SETTINGS,24); m.data[0]=DESK_SHELL_VERSION; m.data[2]=DESK_RESIZE_MINOR; m.sender_pid=900;
    desk_put32(m.data+4,7); desk_put32(m.data+8,DESK_SETTINGS_SHELLSTATE);
    assert(desk_parse(&m,1,NULL,&p) && p.request==DESK_SETTINGS_SHELLSTATE);
    bad=m; desk_put32(bad.data+12,1); assert(!desk_parse(&bad,1,NULL,&p));                                   /* values are zero */
    from=fake_sent; desk_receive(&d,files,&m); flush();
    assert(setting_sent(from,10,&flags,&value)==1 && flags==DESK_SETTING_NOTIFY && value==shown);
    assert(setting_sent(from,13,&flags,NULL)==1 && flags==DESK_SETTING_NOTIFY);
    /* Another program may not ask for it. */
    from=fake_sent; m.sender_pid=901; desk_receive(&d,notepad,&m); flush();
    assert(!setting_sent(from,10,NULL,NULL) && !setting_sent(from,12,NULL,NULL) && !setting_sent(from,13,NULL,NULL));
    assert(d.clients[notepad].channel>=0 && d.clients[files].channel>=0);   /* refused, not dropped */
    /* fx-sshchk round 6: a Win32 program broadcast WM_SETTINGCHANGE "ShellState" (HWND_BROADCAST) and its
     * USER32 forwards it as a v3 request: the native windows hear the change, the Win32 processes do not
     * (their top-level windows had the broadcast already), and the program gets V3_RESULT 0. */
    desk_v3_message(&m,DESK_SETTING_CHANGED,12,77,0,0); m.sender_pid=42;
    desk_put32(m.data+16,DESK_SETTING_SHELLSTATE); desk_put32(m.data+20,DESK_SETTING_NOTIFY); desk_put32(m.data+24,0);
    check_packet(&m,1,NULL);
    assert(desk_parse(&m,1,NULL,&p) && p.request==77 && p.index==DESK_SETTING_SHELLSTATE && p.flags==DESK_SETTING_NOTIFY && !p.values[0]);
    bad=m; desk_put32(bad.data+24,DESK_SHELLSTATE_KNOWN); assert(!desk_parse(&bad,1,NULL,&p));   /* the program names no value */
    bad=m; desk_put32(bad.data+4,0); assert(!desk_parse(&bad,1,NULL,&p));                       /* a request */
    bad=m; desk_put32(bad.data+20,0); assert(!desk_parse(&bad,1,NULL,&p));
    bad=m; desk_put32(bad.data+16,DESK_SETTING_LAST+1); assert(!desk_parse(&bad,1,NULL,&p));
    from=fake_sent; desk_v3_receive(&d,win32,&m); flush();
    assert(setting_sent(from,12,&flags,NULL)==1 && flags==DESK_SETTING_NOTIFY && setting_sent(from,13,NULL,NULL)==1);
    assert(!setting_sent(from,10,NULL,NULL));
    unsigned results=0;
    for (unsigned k=from;k<fake_sent;k++) if (fake_destinations[k]==10 && fake_messages[k].data[1]==DESK_V3_RESULT) {
        assert(desk_parse(&fake_messages[k],0,NULL,&p) && p.request==77 && p.index==DESK_SETTING_CHANGED && !p.result); results++;
    }
    assert(results==1 && d.clients[win32].channel>=0);
    /* With a folder poll, the reading that follows the request goes to the native windows only; one that
     * follows Files' request (or both) goes to every program. */
    uint32_t hidden=DESK_SHELLSTATE_KNOWN|DESK_SHELLSTATE_HIDE_SYSTEM;
    d.shell_state_announce=2; from=fake_sent; desk_shell_state_read(&d,hidden); flush();
    assert(setting_sent(from,12,&flags,&value)==1 && flags==DESK_SETTING_NOTIFY && value==hidden && !setting_sent(from,10,NULL,NULL));
    d.shell_state_announce=3; from=fake_sent; desk_shell_state_read(&d,shown); flush();
    assert(setting_sent(from,12,NULL,NULL)==1 && setting_sent(from,10,&flags,&value)==1 && value==shown);
    assert(!d.shell_state_announce);
    /* fx-sshchk round 7: the other topics a Win32 program broadcasts ("intl", "Environment", "Policy" with wParam,
     * "WindowMetrics", WM_SYSCOLORCHANGE, an SPI action) reach the native windows only, with their value; an
     * appearance topic makes the theme poll re-read desktop.cfg at once. Values are checked per topic. */
    static const struct { unsigned section; uint32_t value; int reread; } topics[]={
        {DESK_SETTING_INTL,0,0},{DESK_SETTING_ENVIRONMENT,0,0},{DESK_SETTING_POLICY,1,0},{DESK_SETTING_POLICY,0,0},
        {DESK_SETTING_METRICS,0,1},{DESK_SETTING_COLORS,0,1},{DESK_SETTING_SPI,DESK_SPI_SETDESKWALLPAPER,0},
        {DESK_SETTING_SPI,42 /* SPI_SETNONCLIENTMETRICS */,1},{DESK_SETTING_SPI,0x2001,0}};
    for (unsigned i=0;i<sizeof(topics)/sizeof(topics[0]);i++) {
        desk_v3_message(&m,DESK_SETTING_CHANGED,12,80+i,0,0); m.sender_pid=42;
        desk_put32(m.data+16,topics[i].section); desk_put32(m.data+20,DESK_SETTING_NOTIFY); desk_put32(m.data+24,topics[i].value);
        check_packet(&m,1,NULL);
        assert(desk_parse(&m,1,NULL,&p) && p.index==topics[i].section && p.values[0]==topics[i].value);
        d.theme_reread=0; from=fake_sent; assert(!desk_v3_receive(&d,win32,&m)); flush();
        uint32_t got=0xdead;
        assert(topic_sent(from,12,topics[i].section,&got)==1 && got==topics[i].value);
        assert(topic_sent(from,13,topics[i].section,NULL)==1 && !topic_sent(from,10,topics[i].section,NULL));
        assert(d.theme_reread==topics[i].reread);
    }
    static const struct { unsigned section; uint32_t value; } refused[]={
        {DESK_SETTING_INTL,1},{DESK_SETTING_ENVIRONMENT,5},{DESK_SETTING_POLICY,2},{DESK_SETTING_METRICS,1},
        {DESK_SETTING_COLORS,1},{DESK_SETTING_SPI,0},{DESK_SETTING_SPI,0x10000},{DESK_SETTING_LAST+1,0}};
    for (unsigned i=0;i<sizeof(refused)/sizeof(refused[0]);i++) {
        desk_v3_message(&bad,DESK_SETTING_CHANGED,12,90,0,0);
        desk_put32(bad.data+16,refused[i].section); desk_put32(bad.data+20,DESK_SETTING_NOTIFY); desk_put32(bad.data+24,refused[i].value);
        assert(!desk_parse(&bad,1,NULL,&p) && !desk_parse(&bad,0,NULL,&p));
    }
    desk_message(&bad,DESK_SETTING_CHANGED,16); bad.data[0]=DESK_SHELL_VERSION;   /* v2: the same rule */
    desk_put32(bad.data+4,DESK_SETTING_SPI); desk_put32(bad.data+8,DESK_SETTING_NOTIFY); desk_put32(bad.data+12,DESK_SPI_SETDESKPATTERN);
    assert(desk_parse(&bad,0,NULL,&p) && p.index==DESK_SETTING_SPI && p.values[0]==DESK_SPI_SETDESKPATTERN);
    desk_put32(bad.data+12,0); assert(!desk_parse(&bad,0,NULL,&p));
    /* A change made on the native side (the desktop's reload of Regional Settings or the wallpaper) reaches every
     * program: the Win32 process (USER32 sends the topic) and the native windows. */
    from=fake_sent; desk_setting_announce(&d,DESK_SETTING_INTL,0,0); desk_setting_announce(&d,DESK_SETTING_SPI,DESK_SPI_SETDESKWALLPAPER,0); flush();
    uint32_t got=0;
    assert(topic_sent(from,10,DESK_SETTING_INTL,NULL)==1 && topic_sent(from,12,DESK_SETTING_INTL,NULL)==1 && topic_sent(from,13,DESK_SETTING_INTL,NULL)==1);
    assert(topic_sent(from,10,DESK_SETTING_SPI,&got)==1 && got==DESK_SPI_SETDESKWALLPAPER && topic_sent(from,13,DESK_SETTING_SPI,NULL)==1);
    from=fake_sent; desk_setting_announce(&d,DESK_SETTING_SPI,0,0); desk_setting_announce(&d,DESK_SETTING_SHELLSTATE,0,0); flush();
    assert(!topic_sent(from,10,DESK_SETTING_SPI,NULL) && !topic_sent(from,12,DESK_SETTING_SPI,NULL) && !topic_sent(from,12,DESK_SETTING_SHELLSTATE,NULL));
    /* A Win32 program's SetLocaleInfo (DESK_REGIONAL): Win32 processes hear REGIONAL_CHANGED, the native windows "intl". */
    uint8_t value_bytes[52]; memset(value_bytes,0,sizeof(value_bytes)); desk_put32(value_bytes,REG_LIST); strcpy((char *)value_bytes+4,"|");
    desk_v3_message(&m,DESK_REGIONAL,52,91,0,0); memcpy(m.data+16,value_bytes,52); m.sender_pid=42;
    from=fake_sent; assert(!desk_v3_receive(&d,win32,&m)); flush();
    unsigned regional=0;
    for (unsigned k=from;k<fake_sent;k++) regional+=fake_destinations[k]==10 && fake_messages[k].data[1]==DESK_REGIONAL_CHANGED;
    assert(regional==1 && topic_sent(from,12,DESK_SETTING_INTL,NULL)==1 && topic_sent(from,13,DESK_SETTING_INTL,NULL)==1 &&
           !topic_sent(from,10,DESK_SETTING_INTL,NULL));
    cleanup();
    puts("PASS fx-sshchk round 5 SETTING_CHANGED: v2/v3 bounds, first reading to native windows, change to every program, Files only");
    puts("PASS fx-sshchk round 6 SETTING_CHANGED from a Win32 broadcast: native windows only, V3_RESULT, bounds");
    puts("PASS fx-sshchk round 7 SETTING_CHANGED topics: intl, Environment, Policy, WindowMetrics, colours, SPI both ways, per-topic values");
}
/* fx-sshchk round 8: SetSysColors for the whole session (DESK_SYSCOLORS). The last overlay event sent to
 * channel since from: count, mask and values (COLORREF). */
static unsigned syscolors_sent(unsigned from, int channel, uint32_t *mask, uint32_t values[DESK_SYSCOLORS_COUNT])
{
    unsigned n=0;
    for (unsigned k=from;k<fake_sent;k++) if (fake_destinations[k]==channel && fake_messages[k].data[1]==DESK_SYSCOLORS) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p) && !p.request && !p.index);
        if (mask) *mask=p.flags;
        if (values) for (unsigned i=0;i<DESK_SYSCOLORS_COUNT;i++) values[i]=p.input_settings[i];
        n++;
    }
    return n;
}
static void syscolors_msg(struct ciuki_message *m, uint32_t set, uint32_t clear, const uint32_t *values, unsigned pid)
{
    msg(m,DESK_SYSCOLORS,DESK_SYSCOLORS_BYTES,0,0); m->sender_pid=pid;
    desk_put32(m->data+16,set); desk_put32(m->data+20,clear);
    for (unsigned k=0;k<DESK_SYSCOLORS_COUNT;k++) desk_put32(m->data+24+4*k,(set&(1u<<k)) ? values[k] : 0);
}
static unsigned syscolors_results(unsigned from, int channel, int expected)
{
    unsigned n=0;
    for (unsigned k=from;k<fake_sent;k++) if (fake_destinations[k]==channel && fake_messages[k].data[1]==DESK_V3_RESULT) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p) && p.index==DESK_SYSCOLORS && p.result==expected); n++;
    }
    return n;
}
static uint32_t rgb_of(uint32_t colorref) { return ((colorref&255u)<<16)|(colorref&0xff00u)|((colorref>>16)&255u); }
static void syscolors_session(void)
{
    /* The record: every COLOR_* index has its own slot (ap_set_colour changes that index only). */
    for (int n=0;n<29;n++) {
        struct appearance a; ap_default(&a,0); struct appearance before=a;
        uint32_t fresh=0x123456u+(uint32_t)n; if (fresh==ap_colour(&a,n)) fresh^=0x010101u;
        ap_set_colour(&a,n,fresh); assert(ap_colour(&a,n)==fresh);
        for (int k=0;k<29;k++) if (k!=n) assert(ap_colour(&a,k)==ap_colour(&before,k));
        ap_set_colour(&a,n,ap_colour(&before,n)); assert(!memcmp(&a,&before,sizeof(a)));
    }
    assert(!ap_colour(NULL,29) && !ap_colour(NULL,-1));
    /* Bounds: masks within the 29 indices and disjoint, a value only for a set index and at most 0xffffff, a
     * request from the program, an event (clear 0, no request) from the desktop, never a window. */
    struct ciuki_message m, bad; struct desk_packet p;
    uint32_t values[DESK_SYSCOLORS_COUNT]={0};
    values[5]=0x0000ffu; values[1]=0x00ff00u;
    syscolors_msg(&m,(1u<<5)|(1u<<1),1u<<15,values,42);
    check_packet(&m,1,NULL);
    assert(desk_parse(&m,1,NULL,&p) && p.request && p.flags==((1u<<5)|(1u<<1)) && p.index==(1u<<15) &&
           p.input_settings[5]==0x0000ffu && p.input_settings[1]==0x00ff00u && !p.input_settings[15]);
    bad=m; desk_put32(bad.data+16,1u<<29); assert(!desk_parse(&bad,1,NULL,&p));
    bad=m; desk_put32(bad.data+20,1u<<5); assert(!desk_parse(&bad,1,NULL,&p));               /* set and clear */
    bad=m; desk_put32(bad.data+24+4*15,1); assert(!desk_parse(&bad,1,NULL,&p));               /* value of a cleared index */
    bad=m; desk_put32(bad.data+24+4*5,0x1000000u); assert(!desk_parse(&bad,1,NULL,&p));
    bad=m; desk_put32(bad.data+4,0); assert(!desk_parse(&bad,1,NULL,&p));                     /* no request token */
    bad=m; desk_put32(bad.data+8,3); desk_put32(bad.data+12,1); assert(!desk_parse(&bad,1,NULL,&p));   /* a window */
    desk_v3_message(&bad,DESK_SYSCOLORS,DESK_SYSCOLORS_BYTES,0,0,0); memcpy(bad.data+16,m.data+16,DESK_SYSCOLORS_BYTES);
    assert(!desk_parse(&bad,0,NULL,&p));                                                      /* an event clears nothing */
    desk_put32(bad.data+20,0); check_packet(&bad,0,NULL);

    setup();
    int a=peer(10,42), b=peer(11,43), files=native_window(12,900,DESK_APP_FILES); (void)files;
    flush();
    /* A fresh profile: no appearance record, the skin draws, no overlay: HELLO sends none (USER32 starts empty). */
    assert(!d.sh.cfg.appearance_set && !d.syscolor_mask && !syscolors_sent(0,10,NULL,NULL) && !syscolors_sent(0,11,NULL,NULL));
    static struct ciuki_settings durable_before, durable_after; desk_preferences_persistent(&d,&durable_before);
    uint32_t skin_window=desk_appearance_active ? desk_appearance.item[AP_WINDOW].colour : 0, skin_background=desk_background_colour(&d);
    (void)skin_window;
    /* Process A sets COLOR_WINDOW and COLOR_DESKTOP: the desktop draws them, every Win32 process hears the overlay
     * (B included), the native windows hear COLORS, A gets its result, nothing is saved. */
    unsigned from=fake_sent; d.sh.want_save=0;
    syscolors_msg(&m,(1u<<5)|(1u<<1),0,values,42);
    assert(!desk_v3_receive(&d,a,&m)); flush();
    uint32_t mask=0, got[DESK_SYSCOLORS_COUNT];
    assert(syscolors_results(from,10,0)==1);
    assert(syscolors_sent(from,10,&mask,got)>=1 && mask==((1u<<5)|(1u<<1)) && got[5]==0x0000ffu && got[1]==0x00ff00u && !got[15]);
    assert(syscolors_sent(from,11,&mask,got)>=1 && mask==((1u<<5)|(1u<<1)) && got[5]==0x0000ffu);
    assert(!syscolors_sent(from,12,NULL,NULL));
    assert(topic_sent(from,12,DESK_SETTING_COLORS,NULL)==1 && !topic_sent(from,10,DESK_SETTING_COLORS,NULL) && !topic_sent(from,11,DESK_SETTING_COLORS,NULL));
    assert(desk_appearance_active && desk_appearance.item[AP_WINDOW].colour==rgb_of(0x0000ffu) && desk_theme->desktop==rgb_of(0x00ff00u));
    assert(desk_background_colour(&d)==0x00ff00u && desk_background_colour(&d)!=skin_background);
    assert(!d.sh.want_save && !d.sh.cfg.appearance_set);
    desk_preferences_persistent(&d,&durable_after);
    assert(!memcmp(&durable_before.appearance,&durable_after.appearance,sizeof(durable_after.appearance)) &&
           durable_before.appearance_set==durable_after.appearance_set && durable_before.desktop_color==durable_after.desktop_color);
    static char text[CFG_TEXT_MAX]; size_t n=cfg_format(&durable_after,text,sizeof(text)); assert(n && !strstr(text,"appearance="));
    /* A program started later hears the session's overlay after its HELLO. */
    from=fake_sent; int c=peer(14,44); flush();
    assert(syscolors_sent(from,14,&mask,got)==1 && mask==((1u<<5)|(1u<<1)) && got[1]==0x00ff00u);
    /* Process B restores COLOR_WINDOW (USER32 clears an index set back to the durable colour): the overlay keeps
     * COLOR_DESKTOP only; everyone hears it; the window colour is the skin's again. */
    from=fake_sent; syscolors_msg(&m,0,1u<<5,values,43);
    assert(!desk_v3_receive(&d,b,&m)); flush();
    assert(syscolors_results(from,11,0)==1 && d.syscolor_mask==(1u<<1) && !d.syscolor[5]);
    assert(syscolors_sent(from,10,&mask,NULL)>=1 && mask==(1u<<1) && syscolors_sent(from,14,&mask,NULL)>=1 && mask==(1u<<1));
    assert(desk_appearance.item[AP_WINDOW].colour!=rgb_of(0x0000ffu));
    /* During a session gate or a power transition the request is refused and nothing changes. */
    d.sh.gate=1; from=fake_sent; syscolors_msg(&m,1u<<13,0,(uint32_t[DESK_SYSCOLORS_COUNT]){[13]=0x112233u},42);
    assert(desk_v3_receive(&d,a,&m)==-EPERM); flush();
    assert(syscolors_results(from,10,-EPERM)==1 && d.syscolor_mask==(1u<<1) && !syscolors_sent(from,11,NULL,NULL));
    d.sh.gate=0;
    /* A durable change (Display Properties chose another desktop colour) ends the overlay for everyone. */
    from=fake_sent; d.sh.cfg.desktop_color=0x336699u; desk_syscolors_check(&d); flush();
    assert(!d.syscolor_mask && syscolors_sent(from,10,&mask,NULL)>=1 && !mask && syscolors_sent(from,11,&mask,NULL)>=1 && !mask);
    assert(desk_background_colour(&d)==0x336699u);
    /* So does high contrast, through the theme change that applies it. */
    syscolors_msg(&m,1u<<5,0,values,42); assert(!desk_v3_receive(&d,a,&m)); flush(); assert(d.syscolor_mask==(1u<<5));
    from=fake_sent; d.sh.cfg.access.contrast|=ACC_ON; desk_appearance_use(&d); desk_theme_changed(&d); flush();
    assert(!d.syscolor_mask && syscolors_sent(from,14,&mask,NULL)>=1 && !mask);
    d.sh.cfg.access.contrast&=~ACC_ON;
    /* A new session (settings_load) starts without the overlay. */
    syscolors_msg(&m,1u<<5,0,values,42); assert(!desk_v3_receive(&d,a,&m)); flush(); assert(d.syscolor_mask);
    desk_syscolors_end(&d); assert(!d.syscolor_mask && !d.syscolor[5]);
    (void)c;
    cleanup();
    puts("PASS fx-sshchk round 8 SYSCOLORS: bounds, session overlay drawn and sent to every Win32 process and new ones, natives hear COLORS, never saved, restore, gate, durable change, high contrast and new session end it");
}
static void key(int code, int value)
{ struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=value}; desk_input(&d,&e); }
/* fx-gap61 w32r4: RegisterHotKey/UnregisterHotKey (DESK_HOTKEY, DESK_HOTKEY_PRESSED). */
static void hotkey_msg(struct ciuki_message *m, unsigned op, unsigned window, unsigned id, unsigned mods, unsigned vk, unsigned tid)
{
    msg(m,DESK_HOTKEY,24,0,0);
    desk_put32(m->data+16,op); desk_put32(m->data+20,window); desk_put32(m->data+24,id);
    desk_put32(m->data+28,mods); desk_put32(m->data+32,vk); desk_put32(m->data+36,tid);
}
static int hotkey_result(unsigned from)
{
    int result=1; struct desk_packet p;
    for (unsigned k=from;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_V3_RESULT) {
        assert(desk_parse(&fake_messages[k],0,NULL,&p) && p.index==DESK_HOTKEY); result=p.result;
    }
    return result;
}
static void hotkey_request(void)
{
    setup(); int root=peer(10,42), other=peer(11,43); struct ciuki_message m; struct desk_packet p;
    int window=create(other,12,1,1,DESK_V3_OVERLAPPED,0); desk_focus(&d,window); flush();
    hotkey_msg(&m,1,0x1234,7,2|4,'K',99);
    assert(desk_parse(&m,1,NULL,&p) && p.flags==1 && p.index==0x1234 && p.values[0]==7 && p.values[1]==6 && p.values[2]=='K' && p.count==99);
    struct ciuki_message bad=m; bad.length--; assert(!desk_parse(&bad,1,NULL,&p));
    hotkey_msg(&bad,1,0,1,0x10,'K',99); assert(!desk_parse(&bad,1,NULL,&p));   /* unknown modifier */
    hotkey_msg(&bad,1,0,1,2,0,99); assert(!desk_parse(&bad,1,NULL,&p));       /* no key */
    hotkey_msg(&bad,1,0,1,2,255,99); assert(!desk_parse(&bad,1,NULL,&p));
    hotkey_msg(&bad,1,0,1,2,'K',0); assert(!desk_parse(&bad,1,NULL,&p));      /* no thread */
    hotkey_msg(&bad,2,0,1,2,'K',9); assert(!desk_parse(&bad,1,NULL,&p));      /* unknown operation */
    assert(!desk_parse(&m,0,NULL,&p));                                         /* client to desktop only */
    unsigned from=fake_sent;
    assert(!desk_v3_receive(&d,root,&m)); flush(); assert(hotkey_result(from)==0);
    /* Another registration of the same key and modifiers fails, even from the same window and id. */
    from=fake_sent; hotkey_msg(&m,1,0x99,1,6,'K',100); m.sender_pid=43; assert(desk_v3_receive(&d,other,&m)==-EEXIST); flush(); assert(hotkey_result(from)==-EEXIST);
    hotkey_msg(&m,1,0x1234,7,6,'K',99); assert(desk_v3_receive(&d,root,&m)==-EEXIST);
    hotkey_msg(&m,1,0,3,2,'K',100); m.sender_pid=43; assert(!desk_v3_receive(&d,other,&m));    /* Ctrl+K differs from Ctrl+Shift+K */
    /* Ctrl+Shift+K: the press and autorepeat become HOTKEY_PRESSED for the registering connection; the release reaches the window. */
    from=fake_sent;
    key(0x1d,1); key(0x2a,1); key(0x25,1); key(0x25,2); key(0x25,0); key(0x2a,0); key(0x1d,0); flush();
    unsigned pressed=0,k_down=0,k_up=0;
    for (unsigned k=from;k<fake_sent;k++) {
        assert(desk_parse(&fake_messages[k],0,NULL,&p));
        if (p.opcode==DESK_HOTKEY_PRESSED) {
            assert(fake_destinations[k]==10 && p.index==0x1234 && p.values[0]==7 && p.values[1]==(6u|('K'<<16)) && p.count==99);
            pressed++;
        }
        if (p.opcode==DESK_KEY && p.event.type==CIUKI_INPUT_KEY && p.event.code==0x25) { if (p.event.value) k_down++; else k_up++; }
    }
    assert(pressed==2 && !k_down && k_up==1);
    /* MOD_NOREPEAT: the press only. Replacing a registration (same window, id and thread) keeps one entry. */
    hotkey_msg(&m,1,0x1234,7,6|0x4000,'L',99); assert(!desk_v3_receive(&d,root,&m));
    from=fake_sent; key(0x1d,1); key(0x2a,1); key(0x25,1); key(0x25,0); key(0x26,1); key(0x26,2); key(0x26,2); key(0x26,0); key(0x2a,0); key(0x1d,0); flush();
    pressed=0; k_down=0;
    for (unsigned k=from;k<fake_sent;k++) {
        assert(desk_parse(&fake_messages[k],0,NULL,&p));
        if (p.opcode==DESK_HOTKEY_PRESSED) { assert(p.values[1]==(6u|('L'<<16))); pressed++; }
        if (p.opcode==DESK_KEY && p.event.type==CIUKI_INPUT_KEY && p.event.code==0x25 && p.event.value) k_down++;
    }
    assert(pressed==1 && k_down==1); /* Ctrl+Shift+K is no hot key any more */
    /* Unregister: once, then ERROR_HOTKEY_NOT_REGISTERED. */
    from=fake_sent; hotkey_msg(&m,0,0x1234,7,0,0,99); assert(!desk_v3_receive(&d,root,&m)); flush(); assert(hotkey_result(from)==0);
    assert(desk_v3_receive(&d,root,&m)==-ENOENT);
    /* A connection's hot keys go with it. */
    hotkey_msg(&m,1,0x1234,8,1,'M',99); assert(!desk_v3_receive(&d,root,&m));
    desk_drop_client(&d,root);
    hotkey_msg(&m,1,0,4,1,'M',100); m.sender_pid=43; assert(!desk_v3_receive(&d,other,&m));
    unsigned used=0; for (unsigned k=0;k<DESK_HOTKEYS;k++) used+=!!d.win32_hotkeys[k].anchor;
    assert(used==2);
    cleanup(); puts("PASS fx-gap61 w32r4 DESK_HOTKEY: parse bounds, conflicts, replacement, press/autorepeat/MOD_NOREPEAT, release routed, unregister, connection teardown");
}
static void creation_typeahead(void)
{
    setup(); int root=peer(10,42);
    int old=create(root,11,1,1,DESK_V3_OVERLAPPED,0);
    key(0x2d,1); key(0x2d,0);
    d.now_ns=1000000000ull;
    int next=create(root,12,2,1,DESK_V3_OVERLAPPED|DESK_V3_MODAL,1);
    assert(d.focus==next);
    fake_block=1;
    struct ciuki_message ping; desk_message(&ping,DESK_PING,8);
    while (d.clients[root].tx_count<DESK_TX_MAX) desk_queue(&d,next,&ping);
    const unsigned ms[]={0,50,200};
    for (unsigned k=0;k<3;k++) {
        d.now_ns=1000000000ull+(uint64_t)ms[k]*1000000;
        struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=0x1e +(int)k,
            .value=1,.monotonic_ns=d.now_ns};
        desk_input(&d,&e); e.value=0; desk_input(&d,&e);
    }
    desk_focus(&d,old); assert(d.focus==next); /* the modal owns its parent's focus */
    fake_block=0; for (unsigned k=0;k<4;k++) flush();
    unsigned seen=0,previous=0;
    for (unsigned k=0;k<fake_sent;k++) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p));
        if (p.opcode==DESK_V3_ACTIVATE && p.focused)
            assert(!!(fake_send_flags[k]&CIUKI_CHANNEL_FOCUS)==(p.window_id==2));
        if (p.opcode==DESK_V3_ACTIVATE) assert(!(fake_send_flags[k]&CIUKI_CHANNEL_UNFOCUS));
        if (p.opcode!=DESK_KEY || p.event.type!=CIUKI_INPUT_KEY) continue;
        if (p.window_id==1) { assert(p.event.code==0x2d); previous++; continue; }
        assert(p.window_id==2 && p.generation==1 && seen<6);
        assert(p.event.code==0x1e +(int)(seen/2) && p.event.value==(seen%2==0));
        assert(p.event.monotonic_ns==1000000000ull+(uint64_t)ms[seen/2]*1000000);
        seen++;
    }
    assert(previous==2 && seen==6 && !d.clients[root].v3_over_lost);
    unsigned sent=fake_sent; desk_focus(&d,-1); flush();
    unsigned unfocused=0;
    for (unsigned k=sent;k<fake_sent;k++) unfocused+=!!(fake_send_flags[k]&CIUKI_CHANNEL_UNFOCUS);
    assert(unfocused==1);
    cleanup(); puts("PASS fx-inputlat v3: modal focus, typeahead at 0/50/200 ms before first frame, backpressure FIFO");
}
static void high_contrast_snapshot(void)
{
    setup(); int root=peer(10,42);
    struct desk_client *c=&d.clients[root];
    /* The initial snapshot and theme transitions use the same real desktop
     * transport, with neither a file save nor a client key event needed. */
    assert(c->tx_count==1);
    struct desk_packet state;
    assert(desk_parse(&c->tx[c->tx_head],0,NULL,&state));
    assert(state.opcode==DESK_V3_CONTRAST && state.flags==0x7e && !state.index);
    c->tx_head=c->tx_count=0;
    d.sh.cfg.access.contrast&=~ACC_CONFIRM;
    for(unsigned on=1;on<3;on++) {
        d.sh.cfg.access.contrast^=ACC_ON; d.sh.want_save=1; desk_theme_changed(&d);
        assert(c->tx_count==1);
        assert(desk_parse(&c->tx[c->tx_head],0,NULL,&state));
        assert(state.opcode==DESK_V3_CONTRAST && !!(state.flags&ACC_ON)==(on==1));
        assert(state.flags==d.sh.cfg.access.contrast && d.sh.want_save);
        c->tx_head=c->tx_count=0;
    }
    cleanup(); puts("PASS fx-hicontrast initial snapshot and theme notifications before persistence");
}
static unsigned leases, revokes, revoke_calls, restart_count, terminated;
static int lease_error;
static uint64_t lease_clock;
static uint64_t lease_time(void) { return lease_clock; }
#ifdef DESKTOP_ADAPTER_FIXTURE
static unsigned restore_callbacks;
static void restored_first_frame(struct desktop *p,const struct desk_client *c,uint64_t now)
{
    (void)c; (void)now;
    char watchdog[160];
    assert(p==&d && !d.v3_restoring);
    assert(!desk_v3_restore_watchdog(p,(uint32_t)(d.now_ns/1000000)+2001,watchdog,sizeof(watchdog)));
    restore_callbacks++;
}
#endif
static int lease(struct desktop *p,uint32_t pid,int acquire,uint32_t w,uint32_t h,uint32_t bpp,uint32_t gen)
{ assert(p==&d && (pid==42 || pid==84) && w==320 && h==200 && bpp==8 && gen); if (!acquire) revoke_calls++; if (lease_error) return lease_error; if(fslife_client_mode)fslife_client_mode(acquire); if (acquire) {leases++;p->v3_lease_tuple=(struct desk_lease_tuple){.token=leases,.generation=gen,.mode=0x112,.scale=2,
    .surface={320,200,320,64000,CIUKI_PRESENT_INDEX8},.native_width=640,.native_height=400,.native_bpp=32};} else revokes++; return 0; }
static int restart(struct desktop *p,uint32_t pid,uint32_t flags)
{ assert(p==&d && pid==42 && flags==2); restart_count++; return 0; }
static int terminate(uint32_t pid,int signal)
{ assert(pid==42 && signal==SIGKILL); terminated++; return 0; }
static void request_lease(int root,unsigned id)
{
    struct ciuki_message m; msg(&m,DESK_V3_LEASE,16,id,1);
    m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,1); desk_put32(m.data+20,320); desk_put32(m.data+24,200); desk_put32(m.data+28,8);
    assert(!desk_v3_receive(&d,root,&m));
}
#ifdef DESKTOP_ADAPTER_FIXTURE
int ciuki_win32_presenter_lease(struct desktop *,uint32_t,int,int,uint32_t,uint32_t,uint32_t,uint32_t);
void desk_w32_presenter_poll(struct desktop *);
void presenter_adapter_init(void),presenter_adapter_failure(int),presenter_adapter_timeout(void),presenter_adapter_frame(void);
void presenter_adapter_advance(unsigned);
unsigned presenter_adapter_mode_calls(void);
int presenter_desktop_info(int,struct ciuki_framebuffer_info *),presenter_adapter_suspended(void);
static int real_lease(struct desktop *p,uint32_t pid,int acquire,uint32_t w,uint32_t h,uint32_t bpp,uint32_t gen)
{
    p->v3_lease_tuple.native_width=640;p->v3_lease_tuple.native_height=480;p->v3_lease_tuple.native_bpp=32;
    return ciuki_win32_presenter_lease(p,pid,acquire,0x111,w,h,bpp,gen);
}
static int ordered_present(int display,int surface,const struct ciuki_rect *r)
{assert(!presenter_adapter_suspended());return fake_ops.present(display,surface,r);}
static void production_lease_replay(void)
{
    /* fx-q3lease: USER's captionless WS_EX_TOOLWINDOW carrier is a popup
     * with NOTASK, rather than the old captioned TOOL representation. */
    /* fx-hlvideo: path 5, CDS while another window of the same program is
     * active, is granted (the application is active); path 6, while another
     * program is active, stays BUSY. */
    for (unsigned path=0;path<7;path++) {
        setup();presenter_adapter_init();int root=peer(10,42);
        int game=create_size(root,20,1,1,DESK_V3_POPUP,0,640,480);
        unsigned style=path==1 ? DESK_V3_TOOL : DESK_V3_POPUP|DESK_V3_NOTASK|DESK_V3_FRAME_EXACT;
        if (path==2) style=DESK_V3_POPUP;
        if (path==3) style=DESK_V3_OVERLAPPED;
        int carrier=create_size(root,21,2,1,style,path==4 ? 1 : 0,32,32);
        int foreign=path==6 ? create(peer(11,84),30,1,1,0,0) : -1;
        desk_focus(&d,path==5 ? game : path==6 ? foreign : carrier);
        d.v3_lease=real_lease;d.ops.present=ordered_present;
        struct ciuki_message m;msg(&m,DESK_V3_LEASE,16,2,1);
        desk_put32(m.data+16,DESK_V3_LEASE_CARRIER);desk_put32(m.data+20,640);
        desk_put32(m.data+24,480);desk_put32(m.data+28,16);
        int error=desk_v3_receive(&d,root,&m);
        if (path>=2 && path!=5) {
            assert(error==(path==6 ? -EBUSY : -EINVAL));
            assert(!d.v3_lease_state && !presenter_adapter_suspended());
        } else {
            assert(!error && d.v3_lease_state==1 && presenter_adapter_suspended());
            uint32_t held=d.v3_lease_tuple.token;
            assert(held && d.v3_lease_tuple.surface.format==CIUKI_PRESENT_RGB565 &&
                d.v3_lease_tuple.surface.pitch==1280 && d.v3_lease_bpp==16);
            desk_focus(&d,game);
            assert(d.v3_lease_state==1 && d.v3_lease_tuple.token==held && (path==5 || !d.v3_lease_carrier));
            presenter_adapter_frame();
            msg(&m,DESK_V3_LEASE,16,2,1); /* CDS(NULL,0) releases the carrier */
            assert(!desk_v3_receive(&d,root,&m));
            assert(d.v3_lease_state==1 && presenter_adapter_suspended() && d.v3_mode_released);
            d.time_ns=NULL;d.now_ns=d.v3_mode_hold_until;
            presenter_adapter_advance(W32_DISPLAY_GRACE_MS);desk_v3_present_update(&d);
            assert(!d.v3_lease_state && !presenter_adapter_suspended());
        }
        assert(!desk_redraw(&d));cleanup();
    }
    puts("PASS fx-q3lease: 640x480x16 CDS tool carrier, drawable handoff, first frame, restore; invalid style/owner/focus refused");
    /* HL creates a dialog while its 640x480x16 lease is active. The failed
     * restore used to retire the kernel tuple and spin EACCES forever. */
    setup();presenter_adapter_init();int hl_root=peer(10,42);
    int hl=create_size(hl_root,20,1,1,DESK_V3_POPUP,0,640,480);
    /* fx-hlmenu5: USER sends every Win32 window's HWND and GUI thread
     * (DESK_V3_WIN32_HWND) before it draws; the GDI presenter rule
     * (desk_v3_gdi_screen) applies to Win32 windows only. */
    {struct ciuki_message t;msg(&t,DESK_V3_WIN32_HWND,8,1,1);t.sender_pid=42;
     desk_put32(t.data+16,0x10020);desk_put32(t.data+20,7);assert(!desk_v3_receive(&d,hl_root,&t));}
    d.v3_lease=real_lease; d.display_info=presenter_desktop_info; d.ops.present=ordered_present;
    struct ciuki_message hl_request;msg(&hl_request,DESK_V3_LEASE,16,1,1);
    desk_put32(hl_request.data+16,1);desk_put32(hl_request.data+20,640);
    desk_put32(hl_request.data+24,480);desk_put32(hl_request.data+28,16);
    assert(!desk_v3_receive(&d,hl_root,&hl_request) && d.v3_lease_state==1);
    presenter_adapter_failure(1);
    /* fx-hlvideo: the launcher's own dialog keeps the lease (same
     * application); another program's window takes it. */
    int own=create(hl_root,22,3,1,DESK_V3_OVERLAPPED,0);
    {struct ciuki_message t;msg(&t,DESK_V3_WIN32_HWND,8,3,1);t.sender_pid=42;
     desk_put32(t.data+16,0x10024);desk_put32(t.data+20,7);assert(!desk_v3_receive(&d,hl_root,&t));}
    desk_focus(&d,own);
    /* fx-hlblack3: and stays direct: the holder's USER presents that dialog
     * on the leased screen (16-bit, not a CDS mode); the desktop does not
     * compose it (fx-u13glerror did, upd13c..upd13g: a black screen on the
     * trial machine, "turn-cost ... frames=0"). */
    assert(d.v3_lease_state==1 && !d.v3_lease_composed && presenter_adapter_suspended());
    int prompt=create(peer(11,84),21,2,1,DESK_V3_OVERLAPPED,0);desk_focus(&d,prompt);
    assert(d.v3_lease_state==2 && presenter_adapter_suspended());
    unsigned calls=presenter_adapter_mode_calls();
    for(unsigned n=0;n<4000;n++)desk_v3_revoke(&d);
    assert(presenter_adapter_mode_calls()==calls && !desk_redraw(&d));
    presenter_adapter_advance(50);d.now_ns+=50000000ull;desk_v3_revoke(&d);
    assert(!d.v3_lease_state && !presenter_adapter_suspended() && presenter_adapter_mode_calls()==calls+1);
    assert(!desk_redraw(&d) && !d.v3_restoring && d.clients[hl].window);
    cleanup();
    puts("PASS fx-hlhang production desktop/presenter: 640x480x16 lease, dialog focus, failed restore, 4000 bounded turns, same-tuple recovery and desktop repaint");
    for(unsigned path=0;path<11;path++) {
        setup();presenter_adapter_init();int root=peer(10,42),a=create(root,20,1,1,0,0);
        create(root,21,2,1,0,0);desk_focus(&d,a);flush();
        d.ops.present=ordered_present;d.display_info=presenter_desktop_info;d.v3_lease=real_lease;
        d.v3_lease_poll=desk_w32_presenter_poll;d.now_ns=1000000000ull;
        request_lease(root,1);assert(d.v3_lease_state==1 && presenter_adapter_suspended());flush();
        struct desk_packet p;int tuple=0;
        for(unsigned k=0;k<fake_sent;k++)if(fake_messages[k].data[1]==DESK_V3_LEASE_EVENT) {
            assert(desk_parse(&fake_messages[k],0,NULL,&p));
            if(p.flags==1){assert(p.lease.token && p.lease.generation && p.lease.scale==2 && p.lease.surface.size==64000);tuple++;}
        }assert(tuple==1);
        assert(!desk_redraw(&d));
        switch(path) {
        case 0:key(0x38,1);key(0x0f,1);break; /* Alt+Tab */
        case 1:key(0x1d,1);key(1,1);break; /* Ctrl+Esc */
        case 2:key(0x15b,1);key(0x15b,0);break; /* Windows */
        case 3:key(0x1d,1);key(0x38,1);key(0x153,1);break;
        case 4: {struct desk_box start=desk_start_button(&d);d.mouse_x=start.x+start.w/2;d.mouse_y=start.y+start.h/2;
            desk_shell_button(&d,CIUKI_BUTTON_LEFT,1);desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);break;}
        case 5:desk_shell_message(&d,"Fixture","System modal",0);break;
        case 6: {struct ciuki_message m;msg(&m,DESK_V3_LEASE,16,1,1);assert(!desk_v3_receive(&d,root,&m));break;}
        case 7:desk_drop_client(&d,root);break;
        case 8:presenter_adapter_timeout();d.now_ns+=10000000000ull;desk_w32_presenter_poll(&d);assert(d.v3_lease_error==-ETIMEDOUT);break;
        case 9: {
            fake_channel(12);int dos=desk_add_client(&d,12);assert(dos>=0);
            struct desk_client *c=&d.clients[dos];c->pid=84;c->hello=c->window=c->dosbox=1;
            c->version=DESK_SHELL_VERSION;c->window_id=99;c->surface=22;
            fake_surface(22,200,100,0);assert(!fake_ops.info(22,&c->info));c->pixels=fake_ops.map(22,PROT_READ);
            c->frame=desk_frame(200,100,20,80);d.sh.levels=1;
            d.sh.menus[0]=(struct sh_menu){.count=1,.hot=0,.items={{.action=SH_ACT_DOS_FULLSCREEN,.arg=dos}}};
            key(DU_KEY_ENTER,1);key(DU_KEY_ENTER,0);break;
        }
        case 10:key(0x38,1);key(0x1c,1);break;
        }
        /* fx-hlvideo: under the lease the Start button is not on screen; the
         * click lands in the program's window, which keeps its
         * application active and the lease held. */
        if(path==4) {assert(d.v3_lease_state==1 && d.focus>=0 && d.clients[d.focus].pid==42);d.clients[a].v3_lease_wanted=0;desk_v3_revoke(&d);}
        if(path==6) {
            assert(d.v3_lease_state==1 && presenter_adapter_suspended() && d.v3_mode_released);
            d.time_ns=NULL;d.now_ns=d.v3_mode_hold_until;
            presenter_adapter_advance(W32_DISPLAY_GRACE_MS);desk_v3_present_update(&d);
        }
        assert(!d.v3_lease_state && !presenter_adapter_suspended());
        if(path==0) {
            /* fx-hlvideo: the switcher commits to the program's other
             * window; that reactivates the application and its mode. */
            uint32_t old=d.v3_lease_tuple.token;fake_fail_present=1;key(0x0f,0);key(0x38,0);flush();
            assert(d.focus>=0 && d.focus!=a && d.clients[d.focus].pid==42);
            assert(!d.v3_lease_state && d.v3_reactivate_pending==d.focus+1);
            fake_fail_present=0;assert(!desk_redraw(&d));desk_heartbeat(&d,d.now_ns);
            assert(d.v3_lease_state==1 && d.v3_lease_tuple.token>old);
            desk_v3_revoke(&d);d.clients[a].v3_lease_wanted=0;
        }
        d.first_frame=restored_first_frame; restore_callbacks=0;
        unsigned restore_clients=0;
        for (unsigned i=0;i<DESK_CLIENTS;i++) if (d.clients[i].window) {
            d.clients[i].launch_frame_pending=1;
            restore_clients+=!d.clients[i].minimized && !d.clients[i].collapsed;
        }
        assert(!desk_redraw(&d));
        assert(!restore_clients || restore_callbacks);
        /* fx-gllost: an animated window can post its next damage before
         * heartbeat. The completed restore frame must already disarm the
         * independent watchdog, even if heartbeat is delayed past 2 s. */
        desk_damage_add(&d.damage,(struct desk_box){10,10,20,20},d.width,d.height);
        char restored[160];
        assert(!desk_v3_restore_watchdog(&d,(uint32_t)(d.now_ns/1000000)+2001,restored,sizeof(restored)));
        d.now_ns+=1000000;desk_heartbeat(&d,d.now_ns);
        assert(!d.v3_restoring && d.v3_restore_reported && !d.v3_lease_state);cleanup();
    }
    int root;
    for (unsigned path=0;path<7;path++) {
        setup();presenter_adapter_init();root=peer(10,42);
        int first=create(root,20,1,1,DESK_V3_TOOL,0);d.v3_lease=real_lease;
        d.ops.present=ordered_present;
        desk_focus(&d,first);
        struct ciuki_message m;msg(&m,DESK_V3_LEASE,16,1,1);
        desk_put32(m.data+16,path==6 ? 1 : DESK_V3_LEASE_CARRIER);desk_put32(m.data+20,320);
        desk_put32(m.data+24,200);desk_put32(m.data+28,8);
        assert(!desk_v3_receive(&d,root,&m));
        uint32_t held=d.v3_lease_tuple.token;
        if (path>=2 && path<6) {
            int drawable=create_size(root,21,2,1,DESK_V3_POPUP,0,320,200);desk_focus(&d,drawable);
            assert(d.v3_lease_state==1 && d.v3_lease_tuple.token==held && presenter_adapter_suspended());
            presenter_adapter_frame();presenter_adapter_timeout();
            assert(d.v3_lease_state==1 && presenter_adapter_suspended());
        }
        /* Modal prompts/error consoles before or after the first frame, a
         * second mode-sized popup, and a foreign process all restore composition. */
        unsigned style=path==0 || path==2 ? DESK_V3_MODAL : path==4 || path==6 ? DESK_V3_POPUP : 0;
        unsigned owner=style==DESK_V3_MODAL ? (path>=2 ? 2 : 1) : 0;
        int target_root=path==5 ? peer(11,84) : root;
        int other=create_size(target_root,22,3,1,style,owner,320,200);desk_focus(&d,other);
        if (path==5) {
            assert(!d.v3_lease_state && !presenter_adapter_suspended());
        } else {
            /* The mode remains held. Once a drawable exists, its higher
             * GDI peer is composed with desktop presentation authority. */
            assert(d.v3_lease_state==1 && d.v3_lease_tuple.token==held);
            assert(d.v3_lease_composed==(unsigned)(path>=2) && presenter_adapter_suspended()==(path<2));
            desk_v3_revoke(&d);
            assert(!d.v3_lease_state && !presenter_adapter_suspended());
        }
        assert(!desk_redraw(&d));cleanup();
    }
    puts("PASS fx-q3hang review 1 focus: one CDS carrier handoff; same-application modal/error/popup keeps the lease (fx-hlvideo), another program restores composition");
    setup();presenter_adapter_init();root=peer(10,42);create(root,20,1,1,0,0);d.v3_lease=real_lease;
    struct ciuki_message failure;msg(&failure,DESK_V3_LEASE,16,1,1);
    desk_put32(failure.data+16,1);desk_put32(failure.data+20,320);desk_put32(failure.data+24,200);desk_put32(failure.data+28,8);
    presenter_adapter_failure(1);assert(desk_v3_receive(&d,root,&failure)==-EIO);assert(!d.v3_lease_state && !presenter_adapter_suspended());
    assert(!desk_redraw(&d));presenter_adapter_failure(2);failure.data[4]++;
    assert(desk_v3_receive(&d,root,&failure)==-EPERM);
    assert(!d.v3_lease_state && !presenter_adapter_suspended());cleanup();
    char watchdog[160];
    __atomic_store_n(&d.v3_restore_watchdog_ms,0xfffffff0u,__ATOMIC_RELEASE);
    __atomic_store_n(&d.v3_restore_watchdog_pending,1,__ATOMIC_RELEASE);
    __atomic_store_n(&d.v3_restore_watchdog_reported,0,__ATOMIC_RELEASE);
    assert(!desk_v3_restore_watchdog(&d,0xffffffefu,watchdog,sizeof(watchdog)));
    assert(!desk_v3_restore_watchdog(&d,0xfffffff0u+1999u,watchdog,sizeof(watchdog)));
    assert(desk_v3_restore_watchdog(&d,0xfffffff0u+2000u,watchdog,sizeof(watchdog))>0 && strstr(watchdog,"result=-110"));
    assert(!desk_v3_restore_watchdog(&d,0xfffffff0u+2100u,watchdog,sizeof(watchdog)));
    puts("PASS production desktop/presenter replay: tuple, synchronous hotkey/modal/release/death/DOS hook, regrant, first-frame timeout, refusal/rollback, repaint after revoke, restore <= 2 s");
}
#endif
/* fx-bc-w32q round 6: a captionless pop-up's frame (1, 3 or 4 pixels) is
 * drawn by the desktop around its content, and a tool pop-up (NOTASK) stays
 * off the taskbar even unowned (Windows 98 WS_BORDER/WS_DLGFRAME/
 * WS_THICKFRAME without WS_CAPTION; WS_EX_TOOLWINDOW). */
static void captionless_popups(void)
{
    setup(); int root=peer(10,42);
    static const unsigned styles[4]={DESK_V3_BORDER,DESK_V3_DLGFRAME,DESK_V3_BORDER|DESK_V3_DLGFRAME,0};
    static const int widths[4]={1,3,4,0};
    int idx[4];
    for (int k=0;k<4;k++) {
        idx[k]=create(root,20+k,1+(unsigned)k,1,DESK_V3_POPUP|styles[k],0);
        const struct desk_client *c=&d.clients[idx[k]];
        struct desk_box f=c->frame, b=desk_content(c); int w=widths[k];
        assert(b.x==f.x+w && b.y==f.y+w && b.w==200 && b.h==100 && f.w==200+2*w && f.h==100+2*w);
        assert(!memcmp(&f,&(struct desk_box){desk_outer(c).x,desk_outer(c).y,desk_outer(c).w,desk_outer(c).h},sizeof(f)));
        assert(desk_task_visible(c));
    }
    int tool=create(root,24,5,1,DESK_V3_POPUP|DESK_V3_BORDER|DESK_V3_NOTASK,0);
    assert(!desk_task_visible(&d.clients[tool]) && !desk_minimizable(&d,tool));
    flush();
    /* The thin frame is drawn: the outline colour on the frame's left edge. */
    uint32_t *screen=d.pixels, *drawn=calloc(800*600,4); assert(drawn);
    d.pixels=drawn; desk_composite(&d,(struct desk_box){0,0,800,600}); d.pixels=screen;
    struct desk_box f=d.clients[idx[0]].frame;
    assert(drawn[(size_t)(f.y+f.h/2)*800+(size_t)f.x]==desk_theme->outline);
    free(drawn);
    /* fx-sfix-r7 (review P2): the 4-pixel WS_THICKFRAME frame sizes the
     * pop-up (Wine handle_nc_hit_test: HTLEFT..HTBOTTOMRIGHT, corners
     * SM_CXSIZE long); the 1- and 3-pixel frames do not. */
    struct desk_client *thick=&d.clients[idx[2]]; desk_focus(&d,idx[2]); flush();
    f=thick->frame;
    assert(desk_resize_hit(thick,f.x,f.y+f.h/2)==DESK_EDGE_LEFT && desk_resize_hit(thick,f.x+f.w-1,f.y+f.h/2)==DESK_EDGE_RIGHT);
    assert(desk_resize_hit(thick,f.x+f.w/2,f.y+1)==DESK_EDGE_TOP && desk_resize_hit(thick,f.x+f.w/2,f.y+f.h-2)==DESK_EDGE_BOTTOM);
    assert(desk_resize_hit(thick,f.x+10,f.y)==(DESK_EDGE_TOP|DESK_EDGE_LEFT));
    assert(desk_resize_hit(thick,f.x+f.w-1,f.y+f.h-10)==(DESK_EDGE_RIGHT|DESK_EDGE_BOTTOM));
    assert(!desk_resize_hit(thick,f.x+4,f.y+f.h/2) && !desk_resize_hit(thick,f.x-1,f.y+f.h/2));
    struct desk_box thin=d.clients[idx[0]].frame, dlg=d.clients[idx[1]].frame;
    assert(!desk_resize_hit(&d.clients[idx[0]],thin.x,thin.y+thin.h/2) && !desk_resize_hit(&d.clients[idx[1]],dlg.x,dlg.y+dlg.h/2));
    struct ciuki_input_event move={.type=CIUKI_INPUT_MOTION}, down={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1}, up=down; up.value=0;
    move.value=f.x+f.w-2-d.mouse_x; move.value2=f.y+f.h/2-d.mouse_y; desk_input(&d,&move);
    desk_input(&d,&down); assert(d.drag==idx[2] && d.resize_edges==DESK_EDGE_RIGHT);
    move.value=30; move.value2=7; desk_input(&d,&move); desk_input(&d,&up);
    struct desk_box b=desk_content(thick);
    assert(d.drag<0 && thick->frame.x==f.x && thick->frame.w==f.w+30 && thick->frame.h==f.h && b.w==230 && b.h==100);
    /* The left edge keeps the right one where it was. */
    f=thick->frame;
    move.value=f.x+1-d.mouse_x; move.value2=f.y+f.h/2-d.mouse_y; desk_input(&d,&move);
    desk_input(&d,&down); assert(d.drag==idx[2] && d.resize_edges==DESK_EDGE_LEFT);
    move.value=20; move.value2=0; desk_input(&d,&move); desk_input(&d,&up);
    assert(thick->frame.x==f.x+20 && thick->frame.x+thick->frame.w==f.x+f.w && desk_content(thick).w==210);
    cleanup(); puts("PASS captionless pop-up frames (1/3/4 px), the 4-pixel sizing frame drags, tool pop-ups off the taskbar");
}
static void ownership(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0), b=create(root,21,2,1,DESK_V3_POPUP,0);
    /* fx-bc-w32q round 4: the two surface descriptors are closed once mapped; the channel stays. */
    flush(); assert(d.clients[a].channel==d.clients[b].channel && fake_closed==2 && !fake_fd_free(20) && !fake_fd_free(21));
    struct ciuki_message m; msg(&m,DESK_CLOSE,0,1,1); assert(!desk_v3_receive(&d,root,&m)); flush();
    assert(!d.clients[a].window && d.clients[b].window && d.clients[root].channel==10);
    fake_surface(22,200,100,0); msg(&m,DESK_CREATE_WINDOW,40,1,1); m.fd_count=1; m.fds[0]=22;
    desk_put32(m.data+36,200); desk_put32(m.data+40,100); desk_put32(m.data+44,1); desk_put32(m.data+48,4); memcpy(m.data+52,"Test",4);
    assert(desk_v3_receive(&d,root,&m)==-ENOENT); flush();
    a=create(root,23,1,2,DESK_V3_TOPMOST,0); assert(d.clients[a].order>d.clients[b].order);
    desk_focus(&d,b); assert(d.clients[a].order>d.clients[b].order);
    int other=peer(11,84); msg(&m,DESK_CLOSE,0,2,1); m.sender_pid=84;
    assert(desk_v3_receive(&d,other,&m)==-ENOENT); assert(d.clients[b].window);
    msg(&m,DESK_DAMAGE,16,2,1); m.sender_pid=84;
    assert(desk_v3_receive(&d,root,&m)==-EINVAL); assert(d.clients[root].channel<0 && !d.clients[b].window);
    cleanup();
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); b=create(root,21,2,1,DESK_V3_TOOL|DESK_V3_MODAL,1);
    assert(desk_modal_target(&d,a)==b);
    /* A blocked V3 owner cannot override the arrow with a bitmap or hidden state,
     * even if it still owns the explicit pointer. The modal retains its own cursor. */
    d.clients[a].frame=(struct desk_box){40,60,400,300};
    d.clients[b].frame=(struct desk_box){240,180,180,120};
    d.mouse_x=100; d.mouse_y=120;
    for (int explicit_owner=0; explicit_owner<2; explicit_owner++) {
        d.v3_pointer_window=explicit_owner ? a+1 : 0;
        for (int hidden=0; hidden<3; hidden++) {
            d.clients[a].v3_cursor=1;
            d.clients[a].v3_visibility=hidden==1 ? -1 : 0;
            d.clients[a].v3_pointer=hidden==2 ? DESK_V3_HIDDEN : 0;
            desk_cursor_update(&d);
            assert(d.cursor_shape==DESK_CURSOR_ARROW && !d.v3_cursor_id && !d.v3_cursor_hidden);
        }
    }
    d.v3_pointer_window=0; d.mouse_x=280; d.mouse_y=230;
    d.clients[b].cursor=DESK_CURSOR_TEXT; d.clients[b].v3_cursor=2;
    desk_cursor_update(&d); assert(d.cursor_shape==DESK_CURSOR_TEXT && d.v3_cursor_id==2 && d.v3_cursor_slot==(unsigned)b);
    d.clients[b].v3_visibility=-1; desk_cursor_update(&d); assert(d.v3_cursor_hidden);
    /* Restoring eligibility restores the owner's requested custom/hidden feedback. */
    d.mouse_x=100; d.mouse_y=120; d.clients[b].v3_style &= ~DESK_V3_MODAL;
    desk_cursor_update(&d); assert(d.v3_cursor_id==1 && d.v3_cursor_hidden);
    desk_drop_client(&d,a); assert(!d.clients[b].window); cleanup();
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); flush();
    fake_block=1;
    for (unsigned k=0;k<DESK_TX_MAX+1;k++) { msg(&m,DESK_PING,4,1,1); desk_put32(m.data+16,k); (void)desk_v3_receive(&d,root,&m); }
    /* f2-91: a full ring no longer fails the channel inside the silence deadline. */
    assert(!d.clients[root].v3_failed && d.clients[root].v3_over_count>=1); fake_block=0; flush(); assert(d.clients[a].window); cleanup();
    puts("PASS v3 multiwindow: ownership, generations, topmost, modal owner death, transport loss and backpressure");
}
/* fx-acc1 (acceptance run c634b7c6, Quake III installer): Installer VISE's
 * pages are DialogBox prompts, created hidden (CREATE, then a hiding PLACE),
 * titled in WM_INITDIALOG and shown afterwards. The hiding PLACE gave the
 * focus back to the disabled owner, and the page, shown without an
 * activation request, stayed inactive with its owner's caption active over
 * it ("focus ... window=4 titled=0", then "focus ... window=3"). A modal
 * prompt shown while its owner holds the focus takes it, as Windows
 * activates a dialog box over its disabled owner; other windows do not. */
static void place_window(int root, unsigned id, int index, unsigned show, unsigned style)
{
    struct ciuki_message m; msg(&m,DESK_V3_PLACE,28,id,d.clients[index].v3_generation); m.sender_pid=42;
    desk_put32(m.data+16,d.clients[index].frame.x); desk_put32(m.data+20,d.clients[index].frame.y);
    desk_put32(m.data+24,200); desk_put32(m.data+28,100); desk_put32(m.data+32,1);
    desk_put32(m.data+36,show); desk_put32(m.data+40,style);
    assert(!desk_v3_receive(&d,root,&m));
}
static void modal_page_shown(void)
{
    setup(); int root=peer(10,42), owner=create(root,20,1,1,0,0); assert(d.focus==owner);
    int hidden=create_state(root,26,6,1,0,0,2);
    assert(d.clients[hidden].minimized==2 && d.focus==owner);
    assert(!strcmp(desk_window_state(&d,hidden),"hidden"));
    desk_heartbeat(&d,1000000000ull);flush();
    desk_heartbeat(&d,7000000000ull);flush();
    assert(!d.clients[hidden].ping_pending && !d.clients[hidden].unresponsive && d.focus==owner);
    puts("PASS fx-q3shortcut hidden first CREATE retains focus");
    cleanup();
    setup(); root=peer(10,42);owner=create(root,20,1,1,0,0);
    int page=create(root,21,2,1,DESK_V3_MODAL,1); assert(d.focus==page);
    place_window(root,2,page,2,DESK_V3_MODAL); assert(d.clients[page].minimized==2 && d.focus==owner);
    struct ciuki_message m; msg(&m,DESK_SET_TITLE,11,2,1); desk_put32(m.data+16,7); memcpy(m.data+20,"Welcome",7);
    assert(!desk_v3_receive(&d,root,&m)); assert(!strcmp(d.clients[page].title,"Welcome") && d.focus==owner);
    place_window(root,2,page,0,DESK_V3_MODAL); assert(!d.clients[page].minimized && d.focus==page);
    assert(desk_modal_target(&d,owner)==page && !strcmp(desk_window_state(&d,page),"shown"));
    /* The next page: the owner is activated while the old page closes, the
     * new one is created, hidden, titled and shown: it holds the focus. */
    msg(&m,DESK_CLOSE,0,2,1); assert(!desk_v3_receive(&d,root,&m)); flush(); assert(d.focus==owner);
    int next=create(root,22,2,2,DESK_V3_MODAL,1); assert(d.focus==next);
    place_window(root,2,next,2,DESK_V3_MODAL); assert(d.focus==owner);
    place_window(root,2,next,0,DESK_V3_MODAL); assert(d.focus==next && !strcmp(desk_window_state(&d,next),"shown"));
    /* An owned window that is not a modal prompt, shown again, leaves the focus alone. */
    int tool=create(root,23,3,1,DESK_V3_TOOL,0); place_window(root,3,tool,2,DESK_V3_TOOL);
    desk_focus(&d,next); place_window(root,3,tool,0,DESK_V3_TOOL); assert(d.focus==next);
    /* A modal prompt of another window shown again leaves this focus alone. */
    int other=create(root,24,4,1,0,0); int prompt=create(root,25,5,1,DESK_V3_MODAL,4);
    place_window(root,5,prompt,2,DESK_V3_MODAL); desk_focus(&d,next);
    place_window(root,5,prompt,0,DESK_V3_MODAL); assert(d.focus==next && other>=0);
    assert(!strcmp(desk_window_state(&d,prompt),"shown"));
    flush(); cleanup();
    puts("PASS v3 modal prompt shown after a hiding PLACE takes the focus from its owner (Installer VISE pages); other windows keep it");
}
/* fx-deskmotion2: an owned Win32 dialog (DialogBox, MessageBox, property
 * sheets) unrolls like a sheet from its owner's title bar each time it is
 * shown, created visible or shown after a hiding PLACE, and rolls back up
 * into it when EndDialog hides it; the owner, owned tool windows and every
 * window in Safe Mode appear at once. */
static void owned_dialog_sheets(void)
{
    setup(); d.now_ns=5000000000ull;
    int root=peer(10,42), owner=create(root,20,1,1,DESK_V3_OVERLAPPED,0);
    assert(!d.animation.active && !d.clients[owner].animated);
    assert(!desk_redraw(&d));   /* fx-deskopen: a sheet unrolls from a presented frame (the hold keeps it) */
    int dlg=create(root,21,2,1,DESK_V3_OVERLAPPED|DESK_V3_MODAL,1);
    struct desk_box f=d.clients[dlg].frame;
    assert(d.animation.active && d.animation.kind==DESK_ANIM_SHEET && d.clients[dlg].animated && d.clients[dlg].v3_shown);
    assert(d.animation.from.x==f.x && d.animation.from.w==f.w && d.animation.from.h==4 && !memcmp(&d.animation.to,&f,sizeof(f)));
    desk_animation_finish(&d); assert(!d.animation.active);
    place_window(root,2,dlg,2,DESK_V3_MODAL);   /* EndDialog: hidden before DestroyWindow */
    assert(d.animation.active && d.animation.kind==DESK_ANIM_SHEET && d.animation.to.h==4 && !d.clients[dlg].animated);
    desk_animation_finish(&d);
    place_window(root,2,dlg,0,DESK_V3_MODAL);   /* shown again: unrolls again */
    assert(d.animation.active && d.animation.kind==DESK_ANIM_SHEET && d.clients[dlg].animated);
    desk_animation_finish(&d);
    int tool=create(root,23,3,1,DESK_V3_TOOL,1);
    assert(!d.animation.active && !d.clients[tool].animated);
    d.safe_mode=1;
    place_window(root,2,dlg,2,DESK_V3_MODAL); place_window(root,2,dlg,0,DESK_V3_MODAL);
    assert(!d.animation.active);
    flush(); cleanup();
    puts("PASS fx-deskmotion2 owned Win32 dialogs unroll as sheets from the owner's title bar on show and roll back on hide; tool windows and Safe Mode at once");
}
/* q3exec2/q3exec3: a per-window message that arrives after its window's
 * DESK_CLOSE or names window 0 (a PING answer included), or a frame update
 * whose rectangle no longer fits the window's surface, is refused alone;
 * the program keeps its connection and its other windows. A packet no live
 * window could make valid, or one from another sender, still ends it. */
static void stale_updates(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0), b=create(root,21,2,1,0,0); flush();
    struct ciuki_message m; msg(&m,DESK_CLOSE,0,1,1); assert(!desk_v3_receive(&d,root,&m)); flush();
    assert(!d.clients[a].window && d.clients[b].window);
    msg(&m,DESK_DAMAGE,16,1,1); desk_put32(m.data+24,200); desk_put32(m.data+28,100);
    assert(desk_v3_receive(&d,root,&m)==-ENOENT); flush();
    assert(d.clients[root].channel==10 && d.clients[b].window);
    msg(&m,DESK_V3_PRESENT,16,1,1); desk_put32(m.data+24,10); desk_put32(m.data+28,10);
    assert(desk_v3_receive(&d,root,&m)==-ENOENT); flush();
    msg(&m,DESK_DAMAGE,16,2,1); desk_put32(m.data+16,150); desk_put32(m.data+24,100); desk_put32(m.data+28,10);
    assert(desk_v3_receive(&d,root,&m)==-EINVAL); flush();
    assert(d.clients[root].channel==10 && d.clients[b].window && d.v3_stale_updates==3);
    msg(&m,DESK_DAMAGE,16,2,1); desk_put32(m.data+24,200); desk_put32(m.data+28,100);
    assert(!desk_v3_receive(&d,root,&m)); flush();
    /* q3exec3: the PING answer of a window whose wire id the program
     * already cleared (window 0) or that the desktop closed, and a request
     * naming no window, are refused alone; a RESULT must name a window, so
     * a request naming none gets no answer. */
    desk_v3_message(&m,DESK_PONG,4,0,0,3); m.sender_pid=42; desk_put32(m.data+16,7);
    assert(desk_v3_receive(&d,root,&m)==-ENOENT); flush();
    desk_v3_message(&m,DESK_PONG,4,0,1,1); m.sender_pid=42; desk_put32(m.data+16,7);
    assert(desk_v3_receive(&d,root,&m)==-ENOENT); flush();
    desk_v3_message(&m,DESK_PONG,4,0,2,0); m.sender_pid=42; desk_put32(m.data+16,7);
    assert(desk_v3_receive(&d,root,&m)==-ENOENT); flush();
    unsigned sent=fake_sent;
    desk_v3_message(&m,DESK_SET_TITLE,8,++token,0,0); m.sender_pid=42; desk_put32(m.data+16,4); memcpy(m.data+20,"Gone",4);
    assert(desk_v3_receive(&d,root,&m)==-ENOENT); flush(); assert(fake_sent==sent);
    msg(&m,DESK_SET_TITLE,8,0,3); desk_put32(m.data+16,4); memcpy(m.data+20,"Gone",4);
    assert(desk_v3_receive(&d,root,&m)==-ENOENT); flush(); assert(fake_sent==sent);
    assert(d.clients[root].channel==10 && d.clients[b].window && d.v3_stale_updates==7);
    desk_v3_message(&m,DESK_PONG,4,0,2,1); m.sender_pid=42; desk_put32(m.data+16,7);
    assert(!desk_v3_receive(&d,root,&m)); flush();
    msg(&m,DESK_PONG,8,0,3); m.sender_pid=42;
    assert(desk_v3_receive(&d,root,&m)==-EINVAL); assert(d.clients[root].channel<0 && !d.clients[b].window);
    cleanup();
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); b=create(root,21,2,1,0,0); flush();
    msg(&m,DESK_CLOSE,0,1,1); assert(!desk_v3_receive(&d,root,&m)); flush();
    msg(&m,DESK_DAMAGE,16,1,1); m.sender_pid=84;
    assert(desk_v3_receive(&d,root,&m)==-EINVAL); assert(d.clients[root].channel<0 && !d.clients[b].window);
    cleanup();
    setup(); root=peer(10,42); b=create(root,21,2,1,0,0); flush();
    msg(&m,DESK_DAMAGE,16,2,1); m.data[2]=1;
    assert(desk_v3_receive(&d,root,&m)==-EINVAL); assert(d.clients[root].channel<0 && !d.clients[b].window);
    cleanup();
    setup(); root=peer(10,42); b=create(root,21,2,1,0,0); flush();
    msg(&m,DESK_DAMAGE,16,2,1); desk_put32(m.data+16,0x80000000u);
    assert(desk_v3_receive(&d,root,&m)==-EINVAL); assert(d.clients[root].channel<0 && !d.clients[b].window);
    cleanup();
    puts("PASS v3 stale window messages: closed or zero window (PONG included) and outside rectangle refused alone, malformed still drops");
}
static void slow_client_storm(void)
{
    struct ciuki_message m; unsigned keys=0, buttons=0, last_motion=0, motions=0, sent0;
    setup(); int root=peer(10,42); int a=create(root,20,1,1,0,0); flush(); d.focus=a;
    d.now_ns=1000000000ull; sent0=fake_sent; fake_block=1;
    for (unsigned k=1;k<=2000;k++) {
        struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=(int)k,.value2=(int)k};
        desk_event_message(&m,DESK_MOTION,&e); desk_queue(&d,a,&m);
        if (k%500==0) { struct ciuki_input_event b={.type=CIUKI_INPUT_BUTTON,.code=1,.value=(int)(k/500&1)}; desk_event_message(&m,DESK_BUTTON,&b); desk_queue(&d,a,&m); }
        if (k%700==0) { struct ciuki_input_event kk={.type=CIUKI_INPUT_KEY,.code=0x1e,.value=(int)(k/700&1)}; desk_event_message(&m,DESK_KEY,&kk); desk_queue(&d,a,&m); }
        d.now_ns+=1000000ull;
    }
    struct desk_client *r=&d.clients[root];
    assert(!r->v3_failed && d.clients[a].window && d.clients[a].channel>=0);   /* 2 s < deadline */
    /* fx-t23logs D1 (Windows IsHungAppWindow): a backlog is not "not
     * responding" until the transport has taken nothing for 5 s. */
    assert(r->v3_busy && !d.clients[a].unresponsive);                         /* busy, not hung */
    assert(r->v3_over_count>0 && r->v3_over_count<DESK_V3_OVER_MAX && !r->v3_over_lost);
    uint64_t due=desk_busy_deadline(&d,r);
    assert(due==r->v3_progress_ns+DESK_HUNG_NS);
    desk_heartbeat(&d,due-1); assert(!d.clients[a].unresponsive);
    desk_heartbeat(&d,due); assert(d.clients[a].unresponsive && d.clients[a].v3_busy_mark && r->v3_hung);   /* busy path */
    assert(desk_busy_deadline(&d,r)==UINT64_MAX);
    fake_block=0; for (int n=0;n<8;n++) flush();
    assert(!r->tx_count && !r->v3_over_count && !r->v3_busy && !d.clients[a].unresponsive);
    for (unsigned k=sent0;k<fake_sent;k++) {
        const struct ciuki_message *q=&fake_messages[k]; if (q->data[0]!=DESK_V3_VERSION) continue;
        unsigned type=desk_get32(q->data+28);
        if (q->data[1]==DESK_MOTION && type==CIUKI_INPUT_MOTION) { unsigned v=desk_get32(q->data+44); assert(v>last_motion); last_motion=v; motions++; }
        if (q->data[1]==DESK_BUTTON) buttons++;
        if (q->data[1]==DESK_KEY) keys++;
    }
    assert(last_motion==2000 && motions<2000 && motions>=DESK_TX_MAX && buttons==4 && keys==2);
    cleanup();
    /* ordering of keys/buttons relative to motion is preserved: K B K B pattern with merges between. */
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); flush(); d.focus=a; d.now_ns=1000000000ull; sent0=fake_sent; fake_block=1;
    for (unsigned k=0;k<DESK_TX_MAX;k++) { struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=1}; desk_event_message(&m,DESK_MOTION,&e); desk_queue(&d,a,&m); }
    unsigned seq[]={DESK_MOTION,DESK_KEY,DESK_MOTION,DESK_MOTION,DESK_BUTTON,DESK_MOTION,DESK_KEY};
    for (unsigned k=0;k<sizeof(seq)/sizeof(*seq);k++) {
        struct ciuki_input_event e={.type=seq[k]==DESK_MOTION?CIUKI_INPUT_MOTION:seq[k]==DESK_KEY?CIUKI_INPUT_KEY:CIUKI_INPUT_BUTTON,.code=seq[k]==DESK_MOTION?0:1,.value=seq[k]==DESK_MOTION?(int)(100+k):1};
        desk_event_message(&m,seq[k],&e); desk_queue(&d,a,&m);
    }
    r=&d.clients[root]; assert(r->v3_over_count==5);   /* K M B M K after the first M merged into the ring tail */
    fake_block=0; for (int n=0;n<4;n++) flush();
    unsigned got[8], ng=0, vals[8];
    for (unsigned k=sent0+DESK_TX_MAX;k<fake_sent;k++) { got[ng]=fake_messages[k].data[1]; vals[ng++]=desk_get32(fake_messages[k].data+44); }
    assert(ng==5 && got[0]==DESK_KEY && got[1]==DESK_MOTION && got[2]==DESK_BUTTON && got[3]==DESK_MOTION && got[4]==DESK_KEY);
    assert(vals[1]==103);   /* last of the two merged motions wins */
    cleanup();
    /* fx-ghl: a client whose overflow still holds input is busy, not lost:
     * past the deadline it keeps its windows, the key edge that found no
     * room is owed a RESYNC, delivered behind everything once it reads. */
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); flush(); d.focus=a; d.now_ns=1000000000ull; fake_block=1;
    for (unsigned k=0;k<DESK_TX_MAX+DESK_V3_OVER_MAX;k++) { struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=0x1e,.value=(int)(k&1)}; desk_event_message(&m,DESK_KEY,&e); desk_queue(&d,a,&m); }
    r=&d.clients[root]; assert(!r->v3_failed && r->tx_count==DESK_TX_MAX && r->v3_over_count==DESK_V3_OVER_MAX);
    d.now_ns+=4900000000ull; { struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=0x1e,.value=1}; desk_event_message(&m,DESK_KEY,&e); desk_queue(&d,a,&m); }
    assert(!r->v3_failed && r->key_resync_slot==(unsigned)a+1);
    d.now_ns+=60000000000ull; desk_heartbeat(&d,d.now_ns); flush();
    assert(!r->v3_failed && d.clients[a].window && d.clients[a].channel>=0);
    sent0=fake_sent; fake_block=0; for (int n=0;n<8;n++) flush();
    assert(!r->tx_count && !r->v3_over_count && !r->key_resync_slot && fake_sent-sent0==DESK_TX_MAX+DESK_V3_OVER_MAX+1);
    assert(fake_messages[fake_sent-1].data[1]==DESK_KEY && desk_get32(fake_messages[fake_sent-1].data+28)==CIUKI_INPUT_RESYNC);
    cleanup();
    /* The drop only for an overflow of control messages, after the
     * deadline, with the record: nothing in it can give way. */
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); flush(); d.focus=a; d.now_ns=1000000000ull; fake_block=1;
    for (unsigned k=0;k<DESK_TX_MAX+DESK_V3_OVER_MAX;k++) { desk_message(&m,DESK_PING,8); desk_put32(m.data+4,k+100); desk_queue(&d,a,&m); }
    r=&d.clients[root]; assert(!r->v3_failed && r->tx_count==DESK_TX_MAX && r->v3_over_count==DESK_V3_OVER_MAX);
    d.now_ns+=4900000000ull; desk_message(&m,DESK_PING,8); desk_put32(m.data+4,999); desk_queue(&d,a,&m);
    assert(!r->v3_failed);
    d.now_ns+=200000000ull; desk_heartbeat(&d,d.now_ns);
    assert(r->v3_failed); desk_flush(&d,root); fake_block=0; assert(!d.clients[a].window);
    cleanup();
    puts("PASS v3 slow client: merged motion, ordered keys/buttons, busy mark, a busy client is never dropped, control-only overflow dropped after the deadline");
}

/* A busy unpacker can paint progress without reading its message queue.
 * Its one-way DAMAGE packets must not build an unread RESULT backlog. */
static void progress_notifications(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0); flush();
    struct ciuki_message m;
    struct desk_client *r=&d.clients[root];
    unsigned before=fake_sent;
    fake_block=1;
    for(unsigned k=0;k<1024;k++) {
        desk_v3_message(&m,DESK_DAMAGE,16,0,1,1); m.sender_pid=42;
        desk_put32(m.data+24,1); desk_put32(m.data+28,1);
        assert(!desk_v3_receive(&d,root,&m));
        d.now_ns+=10000000ull;
        assert(!r->tx_count && !r->v3_over_count && !r->v3_failed);
    }
    assert(d.clients[a].window && fake_sent==before);
    /* Ordinary requests still get exactly their matching RESULT. */
    msg(&m,DESK_SET_TITLE,5,1,1); desk_put32(m.data+16,1); m.data[20]='P';
    assert(!desk_v3_receive(&d,root,&m));
    fake_block=0; flush();
    assert(fake_sent==before+1);
    struct desk_packet p;
    assert(desk_parse(&fake_messages[before],0,NULL,&p) && p.opcode==DESK_V3_RESULT &&
           p.request==desk_get32(m.data+4) && !p.result);
    cleanup();
    puts("PASS fx-instmore progress notifications: 1024 paints without reads, no RESULT backlog, synchronous reply preserved");
}

/* fx-phantomclick: a slow client (Quake III on the trial laptop stalls for
 * hundreds of milliseconds at a time) must neither miss a button edge nor see
 * its raw mouse deltas pile up in the transport. */
static void phantom_slow_client(void)
{
    struct ciuki_message m; unsigned sent0;
    setup(); int root=peer(10,42); int a=create(root,20,1,1,0,0); flush(); d.focus=a;
    d.now_ns=1000000000ull; sent0=fake_sent; fake_block=1;
    /* The ring and the overflow behind it are full of messages that cannot merge (wheel steps). */
    for (unsigned k=0;k<DESK_TX_MAX+DESK_V3_OVER_MAX;k++) {
        struct ciuki_input_event e={.type=CIUKI_INPUT_WHEEL,.value=1}; desk_event_message(&m,DESK_MOTION,&e); desk_queue(&d,a,&m);
    }
    struct desk_client *r=&d.clients[root];
    assert(r->tx_count==DESK_TX_MAX && r->v3_over_count==DESK_V3_OVER_MAX && !r->v3_over_lost);
    /* A click arrives behind the full queue: both edges survive, two waiting wheel steps give way. */
    struct ciuki_input_event press={.type=CIUKI_INPUT_BUTTON,.code=1,.value=1}, release={.type=CIUKI_INPUT_BUTTON,.code=1,.value=0};
    desk_event_message(&m,DESK_BUTTON,&press); desk_queue(&d,a,&m);
    desk_event_message(&m,DESK_BUTTON,&release); desk_queue(&d,a,&m);
    assert(r->v3_over_count==DESK_V3_OVER_MAX && r->v3_over_lost==2);
    fake_block=0; for (int n=0;n<8;n++) flush();
    unsigned downs=0, ups=0, wheels=0;
    for (unsigned k=sent0;k<fake_sent;k++) {
        const struct ciuki_message *q=&fake_messages[k]; if (q->data[0]!=DESK_V3_VERSION) continue;
        if (q->data[1]==DESK_BUTTON) { if (desk_get32(q->data+44)) { assert(!downs && !ups); downs++; } else { assert(downs==1 && !ups); ups++; } }
        if (q->data[1]==DESK_MOTION && desk_get32(q->data+28)==CIUKI_INPUT_WHEEL) wheels++;
    }
    assert(downs==1 && ups==1 && wheels==DESK_TX_MAX+DESK_V3_OVER_MAX-2);
    cleanup();
    /* Raw deltas that wait for the client are one delta with the exact sum. */
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); flush(); d.focus=a; d.now_ns=1000000000ull; sent0=fake_sent; fake_block=1;
    for (unsigned k=0;k<DESK_TX_MAX;k++) {
        struct ciuki_input_event e={.type=CIUKI_INPUT_WHEEL,.value=1}; desk_event_message(&m,DESK_MOTION,&e); desk_queue(&d,a,&m);
    }
    int64_t sum=0;
    for (int k=1;k<=300;k++) {
        struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=k,.value2=-k}; desk_event_message(&m,DESK_V3_RELATIVE_EVENT,&e); desk_queue(&d,a,&m);
        sum+=k;
    }
    r=&d.clients[root]; assert(r->v3_over_count==1 && !r->v3_over_lost);
    fake_block=0; for (int n=0;n<8;n++) flush();
    unsigned deltas=0;
    for (unsigned k=sent0;k<fake_sent;k++) {
        const struct ciuki_message *q=&fake_messages[k];
        if (q->data[0]==DESK_V3_VERSION && q->data[1]==DESK_V3_RELATIVE_EVENT) {
            assert((int32_t)desk_get32(q->data+44)==sum && (int32_t)desk_get32(q->data+48)==-sum); deltas++;
        }
    }
    assert(deltas==1);
    cleanup();
    puts("PASS fx-phantomclick v3 slow client: button/key edges survive a full transport, raw deltas merge with an exact sum");
}
/* fx-gamekeys: Quake III stops reading its channel (a level load, a long
 * frame) while a key is held. The transport used to fill with KEY+TEXT
 * autorepeat pairs in about two seconds and then discard the newest message,
 * the release: the game read a burst of repeats and kept the key held. */
static void gamekeys_send(int a, int type, int code, int value)
{
    struct ciuki_message m; struct ciuki_input_event e={.type=(uint32_t)type,.code=code,.value=value};
    desk_event_message(&m,DESK_KEY,&e); desk_queue(&d,a,&m);
}
/* fx-bksp (owner 2026-11-23, StarCraft's CD-key dialog): the kernel's TEXT
 * for Backspace, Tab and Enter ('\b' '\t' '\r') reached a Win32 window as
 * 0 after the desktop's layout pass (fx-layouts): no table holds a
 * character for those keys. They keep the kernel's character; letters
 * still get the layout's (Italian here), and a key with no character in
 * either sends nothing new. */
static void bksp_text_routing(void)
{
    setup(); int root=peer(10,42); int a=create(root,20,1,1,DESK_V3_OVERLAPPED,0); flush();
    desk_focus(&d,a); assert(d.focus==a); flush();
    d.sh.cfg.keyboard=1;   /* Italian, the trial machine's layout */
    static const struct { int scan; int ch; int expect; } keys[]={
        {0x0e,'\b',8},{0x0f,'\t',9},{0x1c,'\r',13},{0x1a,'[',0xe8},{0x1e,'a','a'},{0x0e,'\b',8}};
    unsigned sent0=fake_sent;
    for (unsigned k=0;k<sizeof(keys)/sizeof(keys[0]);k++) {
        struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=keys[k].scan,.value=1,.monotonic_ns=1000000000ull+k*50000000ull};
        desk_input(&d,&e);
        struct ciuki_input_event t={.type=CIUKI_INPUT_TEXT,.code=keys[k].ch,.monotonic_ns=e.monotonic_ns};
        desk_input(&d,&t);
        e.value=0; desk_input(&d,&e);
    }
    flush();
    unsigned n=0; int codes[16];
    for (unsigned k=sent0;k<fake_sent;k++) {
        struct desk_packet p; if (!desk_parse(&fake_messages[k],0,NULL,&p) || p.opcode!=DESK_KEY) continue;
        if (p.event.type!=CIUKI_INPUT_TEXT) continue;
        assert(p.window_id==1 && n<16); codes[n++]=p.event.code;
    }
    if (n!=sizeof(keys)/sizeof(keys[0])) fprintf(stderr,"fx-bksp: %u TEXT events\n",n);
    assert(n==sizeof(keys)/sizeof(keys[0]));
    for (unsigned k=0;k<n;k++) {
        if (codes[k]!=keys[k].expect) fprintf(stderr,"fx-bksp: TEXT %u = %d, expected %d\n",k,codes[k],keys[k].expect);
        assert(codes[k]==keys[k].expect);
    }
    cleanup();
    puts("PASS fx-bksp desktop TEXT routing: Backspace/Tab/Enter keep the kernel's control character for a Win32 window, letters take the layout's");
}
static void gamekeys_slow_client(void)
{
    setup(); int root=peer(10,42); int a=create(root,20,1,1,0,0); flush(); d.focus=a;
    d.now_ns=1000000000ull; unsigned sent0=fake_sent; fake_block=1;
    gamekeys_send(a,CIUKI_INPUT_KEY,0x1e,1); gamekeys_send(a,CIUKI_INPUT_TEXT,'a',0);
    for (unsigned k=0;k<300;k++) { gamekeys_send(a,CIUKI_INPUT_KEY,0x1e,2); gamekeys_send(a,CIUKI_INPUT_TEXT,'a',0); d.now_ns+=33000000ull; }
    gamekeys_send(a,CIUKI_INPUT_KEY,0x1e,0);
    struct desk_client *r=&d.clients[root];
    assert(!r->v3_over_lost && !r->key_resync_slot && d.gamekeys.folded==299);
    fake_block=0; for (int n=0;n<8;n++) flush();
    unsigned n=0, kinds[8]; int32_t values[8], counts[8];
    for (unsigned k=sent0;k<fake_sent;k++) {
        const struct ciuki_message *q=&fake_messages[k];
        if (q->data[0]!=DESK_V3_VERSION || q->data[1]!=DESK_KEY) continue;
        if (n<8) { kinds[n]=desk_get32(q->data+28); values[n]=(int32_t)desk_get32(q->data+44); counts[n]=(int32_t)desk_get32(q->data+48); }
        n++;
    }
    assert(n==5);
    assert(kinds[0]==CIUKI_INPUT_KEY && values[0]==1 && kinds[1]==CIUKI_INPUT_TEXT);
    assert(kinds[2]==CIUKI_INPUT_KEY && values[2]==2 && counts[2]==299 && kinds[3]==CIUKI_INPUT_TEXT);
    assert(kinds[4]==CIUKI_INPUT_KEY && values[4]==0);
    /* A client that keeps up gets every autorepeat on its own. */
    unsigned folded=(unsigned)d.gamekeys.folded; sent0=fake_sent;
    gamekeys_send(a,CIUKI_INPUT_KEY,0x1e,1); flush();
    for (unsigned k=0;k<5;k++) { gamekeys_send(a,CIUKI_INPUT_KEY,0x1e,2); gamekeys_send(a,CIUKI_INPUT_TEXT,'a',0); flush(); }
    gamekeys_send(a,CIUKI_INPUT_KEY,0x1e,0); flush();
    assert(d.gamekeys.folded==folded && fake_sent-sent0==12);
    cleanup();
    /* Typed characters fill the transport; a release takes the oldest one's
     * slot instead of being the message discarded. */
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); flush(); d.focus=a; d.now_ns=1000000000ull; sent0=fake_sent; fake_block=1;
    gamekeys_send(a,CIUKI_INPUT_KEY,0x11,1);
    for (unsigned k=0;k<DESK_TX_MAX+DESK_V3_OVER_MAX-1;k++) gamekeys_send(a,CIUKI_INPUT_TEXT,'w',0);
    r=&d.clients[root]; assert(r->tx_count==DESK_TX_MAX && r->v3_over_count==DESK_V3_OVER_MAX);
    gamekeys_send(a,CIUKI_INPUT_KEY,0x11,0);
    assert(d.gamekeys.evicted==1 && r->v3_over_lost==1 && !r->key_resync_slot);
    fake_block=0; for (int k=0;k<8;k++) flush();
    const struct ciuki_message *last=&fake_messages[fake_sent-1];
    assert(last->data[1]==DESK_KEY && desk_get32(last->data+28)==CIUKI_INPUT_KEY && !desk_get32(last->data+44));
    cleanup();
    /* Nothing to give up (only key edges waiting): the release cannot be
     * kept, so the window is owed a RESYNC behind everything it was sent. */
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); flush(); d.focus=a; d.now_ns=1000000000ull; sent0=fake_sent; fake_block=1;
    for (unsigned k=0;k<DESK_TX_MAX+DESK_V3_OVER_MAX;k++) gamekeys_send(a,CIUKI_INPUT_KEY,0x10+(int)(k%40),(int)((k/40+1)&1));
    r=&d.clients[root];
    gamekeys_send(a,CIUKI_INPUT_KEY,0x11,0);
    assert(r->v3_over_lost==1 && r->key_resync_slot==(unsigned)a+1 && d.gamekeys.resynced==1);
    fake_block=0; for (int k=0;k<8;k++) flush();
    last=&fake_messages[fake_sent-1];
    assert(last->data[1]==DESK_KEY && desk_get32(last->data+28)==CIUKI_INPUT_RESYNC && !r->key_resync_slot);
    assert(desk_get32(last->data+8)==d.clients[a].v3_id);
    cleanup();
    puts("PASS fx-gamekeys v3 slow client: held key's autorepeats fold into one counted repeat, the release always arrives (evicts a character, or a RESYNC is owed)");
}
/* fx-q3keys (upd12o boot 63, Quake III pid 113): the kernel counted 46 key
 * presses, 46 releases and 25 autorepeats for the lease and the desktop's
 * transport lost nothing, yet keys stayed held in the game. An Alt shortcut
 * used before the game (Alt+Tab, Alt+F4) left the shell's alt_used set, and
 * the shell then swallowed the release of Space, S, M, Tab, Esc, F4 and F6
 * (Quake III: +moveup, +back, +scores) although their presses had reached
 * the program. Counted per key on the window's own transport. */
struct q3keys_seen { unsigned presses, repeats, releases; int down; };
static void q3keys_count(unsigned from, unsigned window, struct q3keys_seen *seen)
{
    for (unsigned k=from;k<fake_sent;k++) {
        const struct ciuki_message *q=&fake_messages[k];
        if (q->data[0]!=DESK_V3_VERSION || q->data[1]!=DESK_KEY || desk_get32(q->data+8)!=window ||
            desk_get32(q->data+28)!=CIUKI_INPUT_KEY) continue;
        uint32_t code=desk_get32(q->data+40), value=desk_get32(q->data+44);
        assert(code<=0x200);
        if (value==1) { seen[code].presses++; seen[code].down=1; }
        else if (value==2) { seen[code].repeats++; assert(seen[code].down); }
        else { seen[code].releases++; seen[code].down=0; }
    }
}
static void cxkeys_focus_release(void)
{
    static const int keys[]={0x1f,0x32,0x39,0x40,DU_KEY_F4,DU_KEY_ESC,DU_KEY_TAB};
    for (unsigned k=0;k<sizeof(keys)/sizeof(*keys);k++) for (int alt_held=0;alt_held<2;alt_held++) {
        setup(); int root=peer(10,42), a=create(root,20,1,1,0,0);
        int other=peer(11,43), b=create(other,21,2,1,0,0);
        desk_focus(&d,a); desk_focus(&d,b); desk_focus(&d,a); flush();
        key(keys[k],1); flush();
        int shortcut=keys[k]==DU_KEY_TAB ? DU_KEY_ESC : DU_KEY_TAB;
        key(0x38,1); key(shortcut,1); key(shortcut,0); key(0x38,0); flush();
        assert(d.focus==b && !d.keys[keys[k]] && d.sh.alt_used);
        if (alt_held) key(0x38,1);
        unsigned before=fake_sent;
        key(keys[k],0); flush();
        struct q3keys_seen seen[0x201]; memset(seen,0,sizeof(seen));
        q3keys_count(before,d.clients[b].v3_id,seen);
        if (seen[keys[k]].releases!=1) fprintf(stderr,"fx-cxkeys focus release missing: key=%#x alt=%d\n",keys[k],alt_held);
        assert(seen[keys[k]].releases==1 && !seen[keys[k]].presses);
        assert(!seen[shortcut].presses && !seen[shortcut].releases);
        if (alt_held) key(0x38,0);
        cleanup();
    }
    puts("PASS fx-cxkeys focus release: held keys reach the new focus, shortcut releases stay with shell");
}
static void q3keys_stale_alt(void)
{
    cxkeys_focus_release();
    /* Quake III demo default.cfg: arrows/WASD move, Space +moveup, C +movedown,
     * Ctrl +attack, Shift +speed, Tab +scores, M as typed by a player. */
    static const int keys[]={0x11,0x1f,0x1e,0x20,0x39,0x1d,0x2a,0x0f,0x148,0x150,0x14b,0x14d,0x2e,0x32};
    const unsigned n=sizeof(keys)/sizeof(keys[0]);
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0), other=peer(11,43), b=create(other,21,2,1,0,0);
    struct ciuki_message hwnd; msg(&hwnd,DESK_V3_WIN32_HWND,8,1,1); hwnd.sender_pid=42;
    desk_put32(hwnd.data+16,0x7c50); desk_put32(hwnd.data+20,167);   /* a Win32 window (Alt+Space is USER's) */
    assert(!desk_v3_receive(&d,root,&hwnd) && d.clients[a].v3_win32_hwnd);
    desk_focus(&d,a); desk_focus(&d,b); flush();
    /* Before the game: Alt+Tab from another program's window to the game's. */
    key(0x38,1); key(0x0f,1); key(0x0f,0); key(0x38,0); flush();
    assert(d.focus==a && d.sh.alt_used);
    d.v3_lease=lease; request_lease(root,1); assert(d.v3_lease_state==1); flush();
    unsigned before=fake_sent, presses=0, repeats=0;
    /* The trial's figures: 46 presses, 46 releases, 25 autorepeats, with a
     * movement key held while another is tapped (W held, S tapped, ...). */
    for (unsigned k=0;presses<46;k++) {
        int held=keys[k%n], tapped=keys[(k*5+3)%n];
        if (tapped==held) tapped=keys[(k+1)%n];
        key(held,1); presses++; flush();
        key(tapped,1); presses++; flush();
        if (repeats<25) { key(tapped,2); repeats++; flush(); }
        if (repeats<25 && k<2) { key(held,2); repeats++; flush(); }
        key(tapped,0); flush();
        key(held,0); flush();
    }
    assert(presses==46 && repeats==25 && d.focus==a && d.v3_lease_state==1);
    struct q3keys_seen seen[0x201]; memset(seen,0,sizeof(seen));
    q3keys_count(before,d.clients[a].v3_id,seen);
    unsigned total_presses=0,total_releases=0,total_repeats=0;
    unsigned stuck=0;
    for (unsigned c=0;c<=0x200;c++) {
        if (seen[c].presses!=seen[c].releases || seen[c].down) {
            fprintf(stderr,"fx-q3keys: key %#x presses=%u releases=%u left down\n",c,seen[c].presses,seen[c].releases);
            stuck++;
        }
        total_presses+=seen[c].presses; total_releases+=seen[c].releases; total_repeats+=seen[c].repeats;
    }
    assert(!stuck && total_presses==46 && total_releases==46 && total_repeats==25);
    for (unsigned c=0;c<=0x200;c++) assert(!d.keys[c]);
    /* Alt held for +strafe, Alt+F6 (no other window of the program: nothing
     * moves) marks the chord, then S pressed and released with Alt still
     * held: the release reaches the game. */
    before=fake_sent; memset(seen,0,sizeof(seen));
    key(0x38,1); key(0x40,1); key(0x40,0); key(0x1f,1); key(0x1f,0); key(0x39,1); key(0x39,0); key(0x38,0); flush();
    assert(d.focus==a);
    q3keys_count(before,d.clients[a].v3_id,seen);
    if (!(seen[0x1f].presses==1 && seen[0x1f].releases==1 && seen[0x39].presses==1 && seen[0x39].releases==1))
        fprintf(stderr,"fx-q3keys: S %u/%u Space %u/%u Alt %u/%u menus=%d\n",seen[0x1f].presses,seen[0x1f].releases,
                seen[0x39].presses,seen[0x39].releases,seen[0x38].presses,seen[0x38].releases,d.sh.levels);
    assert(seen[0x1f].presses==1 && seen[0x1f].releases==1 && seen[0x39].presses==1 && seen[0x39].releases==1);
    assert(!seen[0x40].presses && !seen[0x40].releases);   /* the shortcut's own key never reaches the program */
    /* An Alt+Tab chord whose Alt goes up first: the Tab release the program
     * never saw pressed is still not delivered. */
    desk_v3_revoke(&d); d.clients[a].v3_lease_wanted=0; flush();
    before=fake_sent; memset(seen,0,sizeof(seen));
    key(0x38,1); key(0x0f,1); key(0x38,0); key(0x0f,0); flush();
    assert(d.focus==b);
    q3keys_count(before,d.clients[b].v3_id,seen);
    assert(!seen[0x0f].presses && !seen[0x0f].releases);
    cleanup();
    /* The class: a shell consumer that takes a release (here the Start menu
     * opened with Ctrl+Esc while W is held) never keeps it from the program
     * that received the press. */
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); desk_focus(&d,a); flush();
    before=fake_sent; memset(seen,0,sizeof(seen));
    uint64_t owed=d.gamekeys.owed;
    key(0x11,1); key(0x1d,1); key(0x01,1); assert(d.sh.levels>0);
    key(0x01,0); key(0x11,0); key(0x1d,0); flush();
    q3keys_count(before,d.clients[a].v3_id,seen);
    for (unsigned c=0;c<=0x200;c++) assert(seen[c].presses==seen[c].releases && !seen[c].down && !d.keys[c]);
    assert(seen[0x11].presses==1 && seen[0x1d].presses==1 && !seen[0x01].presses);
    assert(d.gamekeys.owed==owed);   /* the menu already passes it on */
    /* A consumer that takes every key (the display recovery text, like the
     * power card) used to keep the release of a key the program holds. */
    desk_menu_close(&d); flush();
    if (d.focus!=a || d.sh.levels || d.sh.held_count)
        fprintf(stderr,"fx-q3keys: focus=%d menus=%d held=%u\n",d.focus,d.sh.levels,d.sh.held_count);
    assert(d.focus==a && !d.sh.levels && !d.sh.held_count);
    before=fake_sent; memset(seen,0,sizeof(seen));
    key(0x11,1); d.display_recovery_state=CIUKI_DISPLAY_RECOVERY_TEXT;
    key(0x11,0); key(0x1e,1); key(0x1e,0);
    d.display_recovery_state=CIUKI_DISPLAY_RECOVERY_NORMAL; flush();
    q3keys_count(before,d.clients[a].v3_id,seen);
    assert(seen[0x11].presses==1 && seen[0x11].releases==1 && !seen[0x1e].presses && !seen[0x1e].releases);
    assert(d.gamekeys.owed==owed+1 && !d.keys[0x11]);
    cleanup();
    puts("PASS fx-q3keys stale Alt chord: every key press the game received gets its release (46 presses, 46 releases, 25 repeats after an Alt+Tab; S and Space with Alt held after Alt+F6); a shortcut's own key stays with the shell; a consumer that takes a release the program is owed delivers it (owed)");
}
/* fx-ghl: Half-Life's launcher plays its intro with `play media\\sierra.avi
 * wait` (hl.exe strings, docs/validation/area3d.md): its UI thread reads
 * nothing for 16 s while it holds the display lease, and the user presses
 * keys, clicks and moves the mouse. T23 upd12j (and the 16 and 18 November
 * boots): "[desktop] client_drop window=0 pending=128 silent_ms=12937", the
 * lease revoked, every window of the program closed, the menu it created
 * next never shown ("desktop-connection-lost"). */
static void ghl_busy_program(void)
{
    struct ciuki_message m;
    setup(); int root=peer(10,42);
    int launcher=create(root,20,1,1,DESK_V3_POPUP|DESK_V3_TOPMOST,0);
    d.v3_lease=lease; leases=revokes=revoke_calls=0; lease_error=0;
    desk_focus(&d,launcher); request_lease(root,1); flush();
    assert(d.v3_lease_state==1 && leases==1);
    d.now_ns=1000000000ull; unsigned sent0=fake_sent; fake_block=1;
    for (unsigned ms=0;ms<16000;ms+=10) {
        struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=(int)(ms%300),.value2=(int)(ms%200)};
        desk_event_message(&m,DESK_MOTION,&e); desk_queue(&d,launcher,&m);
        if (ms%250==0) {
            gamekeys_send(launcher,CIUKI_INPUT_KEY,0x39,1); gamekeys_send(launcher,CIUKI_INPUT_TEXT,' ',0);
            gamekeys_send(launcher,CIUKI_INPUT_KEY,0x39,0);
        }
        if (ms%1000==500) {
            struct ciuki_input_event b={.type=CIUKI_INPUT_BUTTON,.code=1,.value=1};
            desk_event_message(&m,DESK_BUTTON,&b); desk_queue(&d,launcher,&m);
            b.value=0; desk_event_message(&m,DESK_BUTTON,&b); desk_queue(&d,launcher,&m);
        }
        d.now_ns+=10000000ull;
        if (ms%100==0) desk_heartbeat(&d,d.now_ns);
        flush();
    }
    struct desk_client *r=&d.clients[root];
    assert(d.clients[launcher].window && d.clients[launcher].channel>=0 && r->channel>=0 && !r->v3_failed);
    assert(d.v3_lease_state==1 && !revokes);
    /* The video ends: the launcher reads again and gets, in order, the input
     * the transport could hold; every press it gets has its release (or the
     * window is told to release what it holds). */
    fake_block=0; for (int n=0;n<16;n++) flush();
    assert(!r->tx_count && !r->v3_over_count && !r->v3_busy);
    int downs=0, ups=0, buttons=0, resync=0;
    for (unsigned k=sent0;k<fake_sent;k++) {
        const struct ciuki_message *q=&fake_messages[k]; if (q->data[0]!=DESK_V3_VERSION) continue;
        if (q->data[1]==DESK_BUTTON) buttons++;
        if (q->data[1]!=DESK_KEY) continue;
        unsigned type=desk_get32(q->data+28); int value=(int32_t)desk_get32(q->data+44);
        if (type==CIUKI_INPUT_RESYNC) resync++;
        else if (type==CIUKI_INPUT_KEY && value==1) { assert(downs==ups); downs++; }
        else if (type==CIUKI_INPUT_KEY && !value) { assert(downs==ups+1); ups++; }
    }
    assert(downs>0 && (downs==ups || resync) && buttons%2==0);
    d.clients[launcher].v3_lease_wanted=0; desk_v3_revoke(&d); flush(); cleanup();
    leases=revokes=revoke_calls=0;
    /* A control message behind an overflow of input (key edges only) is
     * kept: the oldest edge gives way and its window is owed a RESYNC. */
    setup(); root=peer(10,42); int a=create(root,20,1,1,0,0); flush(); d.focus=a; d.now_ns=1000000000ull; fake_block=1;
    for (unsigned k=0;k<DESK_TX_MAX+DESK_V3_OVER_MAX;k++) gamekeys_send(a,CIUKI_INPUT_KEY,0x10+(int)(k%40),(int)((k/40+1)&1));
    r=&d.clients[root]; assert(r->v3_over_count==DESK_V3_OVER_MAX && !r->v3_over_lost);
    desk_message(&m,DESK_PING,8); desk_put32(m.data+4,0x7777); desk_queue(&d,a,&m);
    assert(r->v3_over_count==DESK_V3_OVER_MAX && r->v3_over_lost==1 && r->key_resync_slot==(unsigned)a+1);
    d.now_ns+=30000000000ull; desk_heartbeat(&d,d.now_ns); flush(); assert(!r->v3_failed && d.clients[a].window);
    sent0=fake_sent; fake_block=0; for (int n=0;n<8;n++) flush();
    int pinged=0;
    for (unsigned k=sent0;k<fake_sent;k++)
        if (fake_messages[k].data[1]==DESK_PING && desk_get32(fake_messages[k].data+16)==0x7777) pinged++;
    assert(pinged==1 && fake_messages[fake_sent-1].data[1]==DESK_KEY &&
           desk_get32(fake_messages[fake_sent-1].data+28)==CIUKI_INPUT_RESYNC &&
           desk_get32(fake_messages[fake_sent-1].data+8)==d.clients[a].v3_id);
    cleanup();
    puts("PASS fx-ghl: a program that reads nothing for 16 s under input keeps its windows and lease; control messages are never the ones lost; lost edges end in a RESYNC");
}
static void exclusive_liveness_test(void)
{
    setup();
    int root=peer(10,42),a=create(root,20,1,1,0,0),b=create(root,21,2,1,0,0);
    int other=peer(11,43),c=create(other,22,1,1,0,0);
    desk_focus(&d,a);flush();d.now_ns=1000000000ull;d.v3_lease=lease;
    d.clients[a].unresponsive=d.clients[a].v3_busy_mark=1;
    d.clients[a].ping_pending=1;
    request_lease(root,1);flush();
    assert(d.v3_lease_state==1 && !d.clients[a].unresponsive && !d.clients[a].ping_pending);
    assert(!desk_ping_tracked(&d,&d.clients[a]) && !desk_ping_tracked(&d,&d.clients[b]));
    assert(desk_ping_tracked(&d,&d.clients[c]));
    fake_block=1;
    struct ciuki_message m;
    for(unsigned k=0;k<DESK_TX_MAX+4;k++) {
        struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=0x1e,.value=(int)(k&1)};
        desk_event_message(&m,DESK_KEY,&e);desk_queue(&d,a,&m);
    }
    assert(d.clients[root].v3_busy && d.clients[root].v3_over_count);
    desk_heartbeat(&d,11000000000ull);
    assert(!d.clients[a].unresponsive && !d.clients[b].unresponsive);
    assert(!d.clients[a].ping_pending && !d.clients[b].ping_pending && d.clients[c].ping_pending);
    assert(d.clients[a].window && !d.clients[root].v3_failed);
    /* A pending revoke still owns scanout. Resume ordinary PINGs only
     * after completion, with a new one-second deadline. */
    lease_error=-EBUSY;desk_v3_revoke(&d);assert(d.v3_lease_state==2);
    assert(!desk_ping_tracked(&d,&d.clients[a]));
    d.now_ns+=50000000ull;lease_error=0;desk_v3_revoke(&d);assert(!d.v3_lease_state);
    assert(desk_ping_tracked(&d,&d.clients[a]) && d.clients[a].next_ping_ns==12050000000ull);
    fake_block=0;for(unsigned k=0;k<8;k++)flush();
    assert(!d.clients[root].v3_busy && !d.clients[root].tx_count && !d.clients[root].v3_over_count);
    desk_heartbeat(&d,11999000000ull);assert(!d.clients[a].ping_pending);
    desk_heartbeat(&d,12050000000ull);assert(d.clients[a].ping_pending);
    /* Delivery backlog becomes a normal window's liveness signal again,
     * after 5 s without progress (fx-t23logs D1). */
    fake_block=1;
    for(unsigned k=0;k<DESK_TX_MAX+4;k++)desk_queue(&d,a,&m);
    assert(d.clients[root].v3_busy && !d.clients[a].unresponsive && !d.clients[b].unresponsive);
    desk_heartbeat(&d,desk_busy_deadline(&d,&d.clients[root]));
    assert(d.clients[a].unresponsive && d.clients[b].unresponsive);
    fake_block=0;flush();cleanup();
    puts("PASS fx-t23q3 exclusive lease: process-wide ping/busy exemption, ordered delivery retained, pending revoke, fresh normal liveness after release");
}
static void order_msg(struct ciuki_message *m, unsigned id, unsigned flags, unsigned after,
                      unsigned after_gen, unsigned owner, unsigned owner_gen)
{
    msg(m,DESK_V3_WINDOW_ORDER,20,id,1); uint8_t *b=m->data+16;
    desk_put32(b,flags); desk_put32(b+4,after); desk_put32(b+8,after_gen);
    desk_put32(b+12,owner); desk_put32(b+16,owner_gen);
}
static int order(int root, unsigned id, unsigned flags, unsigned after, unsigned owner)
{
    struct ciuki_message m;
    order_msg(&m,id,flags,after,after && after<DESK_V3_ORDER_NOTOPMOST ? 1 : 0,owner,owner ? 1 : 0);
    return desk_v3_receive(&d,root,&m);
}
#define BELOW(x,y) (d.clients[x].order<d.clients[y].order)
#define TOPMOST(x) (d.clients[x].v3_style&DESK_V3_TOPMOST)
static void window_order(void)
{
    /* Malformed payloads: protocol violations, never interpreted. */
    struct ciuki_surface_info s={24,32,32,128,1,4096}; struct desk_packet p; struct ciuki_message m;
    const unsigned Z=DESK_V3_ORDER_Z, O=DESK_V3_ORDER_OWNER;
    const unsigned bad[][5]={{0,0,0,0,0},{4,0,0,0,0},{Z|4,0,0,0,0},{O,5,1,0,0},{Z,0,0,3,1},
        {O,0,0,3,0},{O,0,0,0,1},{Z,3,0,0,0},{Z,DESK_V3_ORDER_BOTTOM,1,0,0},{Z,DESK_V3_ORDER_TOPMOST,1,0,0},
        {Z,DESK_V3_ORDER_NOTOPMOST,7,0,0},{Z,0,1,0,0}};
    for (unsigned k=0;k<sizeof(bad)/sizeof(*bad);k++) {
        order_msg(&m,1,bad[k][0],bad[k][1],bad[k][2],bad[k][3],bad[k][4]); assert(!desk_parse(&m,1,&s,&p));
    }
    order_msg(&m,1,Z,DESK_V3_ORDER_BOTTOM,0,0,0); assert(desk_parse(&m,1,&s,&p) && p.index==DESK_V3_ORDER_BOTTOM);
    m.length=16+16; assert(!desk_parse(&m,1,&s,&p));
    order_msg(&m,1,Z,0,0,0,0); assert(!desk_parse(&m,0,&s,&p));
    order_msg(&m,1,Z,0,0,0,0); m.fd_count=1; m.fds[0]=9; assert(!desk_parse(&m,1,&s,&p));

    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0), b=create(root,21,2,1,0,0), c=create(root,22,3,1,0,0);
    assert(BELOW(a,b) && BELOW(b,c));
    /* hWndInsertAfter: the positioned window goes directly below the sibling. */
    assert(!order(root,3,Z,1,0)); assert(BELOW(c,a) && BELOW(a,b));
    assert(!order(root,1,Z,DESK_V3_ORDER_BOTTOM,0)); assert(BELOW(a,c) && BELOW(c,b));
    assert(!order(root,2,Z,DESK_V3_ORDER_TOPMOST,0)); assert(TOPMOST(b) && BELOW(c,b));
    assert(!order(root,1,Z,DESK_V3_ORDER_TOP,0)); assert(!TOPMOST(a) && BELOW(c,a) && BELOW(a,b));
    /* Inserted behind a topmost window: it joins the topmost band. */
    assert(!order(root,3,Z,2,0)); assert(TOPMOST(c) && BELOW(a,c) && BELOW(c,b));
    assert(!order(root,2,Z,DESK_V3_ORDER_NOTOPMOST,0)); assert(!TOPMOST(b) && TOPMOST(c) && BELOW(b,c));
    /* Owner change: owned windows stay above their owner; cycles refused. */
    assert(!order(root,1,O,0,2)); assert(d.clients[a].owner_id==d.clients[b].window_id && BELOW(b,a));
    assert(order(root,2,O,0,1)==-EINVAL && !d.clients[b].owner_id);
    assert(order(root,1,Z,1,0)==-EINVAL);
    order_msg(&m,1,Z,9,1,0,0); assert(desk_v3_receive(&d,root,&m)==-ENOENT);
    order_msg(&m,1,Z,2,2,0,0); assert(desk_v3_receive(&d,root,&m)==-ENOENT);
    order_msg(&m,1,O,0,0,9,1); assert(desk_v3_receive(&d,root,&m)==-ENOENT);
    /* A topmost owner lifts its owned windows; leaving the band takes them along. */
    assert(!order(root,2,Z,DESK_V3_ORDER_TOPMOST,0)); assert(TOPMOST(b) && TOPMOST(a) && BELOW(b,a));
    assert(!order(root,2,Z,DESK_V3_ORDER_NOTOPMOST,0)); assert(!TOPMOST(b) && !TOPMOST(a));
    assert(!order(root,1,Z|O,DESK_V3_ORDER_BOTTOM,0)); assert(!d.clients[a].owner_id && BELOW(a,b));
    int e=create(root,23,4,1,DESK_V3_TOOL|DESK_V3_MODAL,1);
    assert(order(root,4,O,0,0)==-EINVAL && d.clients[e].owner_id==d.clients[a].window_id);
    /* Authority: ids name only the sender's own windows. */
    int other=peer(11,84), f=create(other,24,5,1,0,0);
    order_msg(&m,5,Z,2,1,0,0); m.sender_pid=84; assert(desk_v3_receive(&d,other,&m)==-ENOENT);
    order_msg(&m,1,Z,DESK_V3_ORDER_BOTTOM,0,0,0); m.sender_pid=84; assert(desk_v3_receive(&d,other,&m)==-ENOENT);
    order_msg(&m,5,O,0,0,1,1); m.sender_pid=84; assert(desk_v3_receive(&d,other,&m)==-ENOENT && !d.clients[f].owner_id);
    assert(!order(root,1,Z,DESK_V3_ORDER_TOP,0) && d.clients[root].channel==10 && d.clients[other].channel==11);
    flush(); cleanup();
    puts("PASS v3 WINDOW_ORDER: insert-after, bottom, topmost bands, owner change, cycles, malformed payloads, authority");
}
/* fx-aboutui round 4: ShellAbout returns when the About window closes. The v3 request (window-scoped or, with hWnd NULL,
 * connection-scoped, the latter carrying hIcon as a 32 x 32 surface) is answered at once; DESK_V3_ABOUT_CLOSED
 * (request = its token, no window) follows once, when the window closes for any reason, to that connection only. */
static int about_send(int root, unsigned id, unsigned generation, const char *argument, int icon_fd)
{
    struct ciuki_message m; size_t n=strlen(argument);
    msg(&m,DESK_LAUNCH,4+(unsigned)n,id,generation); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,(uint32_t)n); memcpy(m.data+20,argument,n);
    if (icon_fd>=0) { fake_surface(icon_fd,32,32,0xff7498b0u); m.fd_count=1; m.fds[0]=icon_fd; }
    return desk_v3_receive(&d,root,&m);
}
static unsigned about_closed_to(unsigned from, int channel, uint32_t request)
{
    unsigned found=0;
    for (unsigned k=from;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_V3_ABOUT_CLOSED && fake_destinations[k]==channel) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p) && !p.window_id && !p.generation);
        if (!request || p.request==request) found++;
    }
    return found;
}
static void about_closed(void)
{
    setup();
    int root=peer(10,42), win=create(root,20,1,1,0,0), other=peer(11,43);
    flush(); unsigned mark=fake_sent;
    /* A window's request: answered, About open and owned by the window, the connection waits. */
    assert(!about_send(root,1,1,"ciukiabout:First\nText",-1)); uint32_t first=token;
    assert(d.about>=0 && d.clients[d.about].owner_id==d.clients[win].window_id && d.sh.about_wait_peer==(unsigned)root+1 && d.sh.about_wait_token==first);
    flush(); assert(about_closed_to(mark,10,0)==0);   /* open: nothing yet */
    for (unsigned k=mark;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_V3_RESULT) assert(desk_get32(fake_messages[k].data+4)==first);
    desk_request_close(&d,d.about); flush();
    assert(d.about<0 && d.sh.about_wait_peer==0 && about_closed_to(mark,10,first)==1 && about_closed_to(mark,11,0)==0);
    /* The RESULT came before the notification. */
    unsigned result_at=0,closed_at=0;
    for (unsigned k=mark;k<fake_sent;k++) {
        if (fake_messages[k].data[1]==DESK_V3_RESULT && desk_get32(fake_messages[k].data+4)==first && fake_destinations[k]==10) result_at=k;
        if (fake_messages[k].data[1]==DESK_V3_ABOUT_CLOSED) closed_at=k;
    }
    assert(result_at && closed_at>result_at);
    /* hWnd NULL: connection-scoped, unowned, the hIcon rides the request; the attachment is consumed. */
    mark=fake_sent;
    assert(!about_send(other,0,0,"ciukiabout:Orphan",30));
    uint32_t second=token;
    assert(d.about>=0 && !d.clients[d.about].owner_id && d.sh.about_app.has_pixels && (d.sh.about_app.pixels[3]&0xffffffu)==0x7498b0u &&
           !d.sh.about_pending.valid && d.sh.about_wait_peer==(unsigned)other+1 && d.sh.about_wait_token==second && fake_fd_free(30));
    /* Another program's request takes the window over: its predecessor is told at once, once. */
    assert(!about_send(root,1,1,"ciukiabout:Taker",-1)); uint32_t third=token;
    flush();
    assert(about_closed_to(mark,11,second)==1 && d.sh.about_wait_peer==(unsigned)root+1 && d.sh.about_wait_token==third && about_closed_to(mark,10,0)==0);
    /* The owner closing ends the About window and says so. */
    mark=fake_sent;
    desk_drop_client(&d,win); flush();
    assert(d.about<0 && about_closed_to(mark,10,third)==1);
    /* A connection that goes is not told: it is forgotten with the window it waited for. */
    int win2=create(root,21,2,1,0,0); (void)win2;
    assert(!about_send(root,2,1,"ciukiabout:Again",-1));
    uint32_t fourth=token; assert(d.sh.about_wait_peer==(unsigned)root+1 && d.sh.about_wait_token==fourth);
    mark=fake_sent; desk_drop_client(&d,root); flush();
    assert(d.about<0 && d.sh.about_wait_peer==0 && about_closed_to(mark,10,0)==0);
    /* A refused request leaves no waiter: unsupported while shutting down, a malformed icon surface. */
    d.power.state=1; mark=fake_sent;
    assert(about_send(other,0,0,"ciukiabout:Busy",-1)==-EBUSY); flush();
    assert(d.about<0 && d.sh.about_wait_peer==0 && about_closed_to(mark,11,0)==0);
    d.power.state=0;
    cleanup();
    puts("PASS v3 ABOUT_CLOSED: sent once after the RESULT when the About window closes, to the asking connection only; takeover, owner close, gone connection, refusal; the hIcon rides a connection-scoped request");
}
/* G15 WS_EX_CONTEXTHELP: a "?" caption button in the minimise slot, no minimise or zoom,
 * hover/press code, and a click sends HELP to the client (and only to it). */
static unsigned help_launches;
static char help_argument[161];
static int launch_help(struct desktop *p,const struct desk_program *program)
{
    assert(p==&d && !strcmp(program->name,"help")); help_launches++;
    snprintf(help_argument,sizeof(help_argument),"%s",p->launch_arg); return 900;
}
static int broker_request(int root,unsigned pid,unsigned command,const char *override)
{
    char argument[161]; assert(desk_help_encode(argument,1,command,42,"/guide.hlp",""));
    if (override) snprintf(argument,sizeof(argument),"%s",override);
    struct ciuki_message m; size_t n=strlen(argument);
    msg(&m,DESK_LAUNCH,4+(unsigned)n,0,0); m.sender_pid=pid;
    desk_put32(m.data+16,(uint32_t)n); memcpy(m.data+20,argument,n);
    return desk_v3_receive(&d,root,&m);
}
static void help_broker(void)
{
    setup(); help_launches=0; d.launch=launch_help; d.program_count=1;
    strcpy(d.programs[0].name,"help"); strcpy(d.programs[0].path,"/Programs/help");
    int first=peer(10,42),second=peer(11,43);
    assert(!broker_request(first,42,1,NULL) && help_launches==1);
    struct desk_help_request request; assert(desk_help_decode(help_argument,&request) && request.context==42);
    flush(); unsigned replies=0;
    for (unsigned i=0;i<fake_sent;i++) if (fake_messages[i].data[1]==DESK_V3_RESULT) {
        struct desk_packet packet; assert(desk_parse(&fake_messages[i],0,NULL,&packet));
        if (packet.index==DESK_LAUNCH) { assert(!packet.window_id && !packet.generation && !packet.result); replies++; }
    }
    assert(replies==1);
    fake_channel(12); int viewer=desk_add_client(&d,12); assert(viewer>=0);
    d.clients[viewer].pid=900; d.clients[viewer].hello=1; d.clients[viewer].version=DESK_SHELL_VERSION;
    strcpy(d.clients[viewer].application,"help");
    assert(!broker_request(second,43,1,NULL) && help_launches==1); flush();
    unsigned launches=0;
    for (unsigned i=0;i<fake_sent;i++) if (fake_messages[i].data[1]==DESK_LAUNCH) launches++;
    assert(launches==1);
    assert(!broker_request(first,42,2,NULL)); flush();
    unsigned after=0; for (unsigned i=0;i<fake_sent;i++) if (fake_messages[i].data[1]==DESK_LAUNCH) after++;
    assert(after==launches);  /* the other authenticated caller retains Help */
    assert(!broker_request(second,43,2,NULL)); flush();
    after=0;
    for (unsigned i=0;i<fake_sent;i++) if (fake_messages[i].data[1]==DESK_LAUNCH) {
        struct desk_packet packet; assert(desk_parse(&fake_messages[i],0,NULL,&packet));
        if (desk_help_decode(packet.argument,&request) && request.command==2) after++;
    }
    assert(after==1);
    assert(!broker_request(first,42,8,NULL)); /* popup-only use never registers */
    for (unsigned i=0;i<DESK_CLIENTS;i++) assert(!d.help_users[i]);
    assert(broker_request(first,42,1,"https://invalid/")==-EPERM && d.clients[first].channel>=0);
    assert(broker_request(first,42,1,"/Programs/terminal")==-EPERM && d.clients[first].channel>=0);
    assert(!broker_request(first,42,1,NULL));
    desk_drop_client(&d,first); for (unsigned i=0;i<DESK_CLIENTS;i++) assert(d.help_users[i]!=42);
    /* A kernel-stamped foreign PID may not reuse an authenticated channel. */
    assert(broker_request(second,99,1,NULL)==-EINVAL && d.clients[second].channel<0);
    cleanup();
    setup(); fake_channel(10); first=desk_add_client(&d,10); assert(first>=0);
    assert(broker_request(first,42,1,NULL)==-EINVAL && d.clients[first].channel<0); cleanup();
    puts("PASS fx-os-help HWND-less authenticated broker: routing, reuse, caller lifetime, popup-only use and forged PID refusal");
}
static void context_help(void)
{
    setup(); int root=peer(10,42), plain=create(root,20,1,1,0,0), helper=create(root,21,2,1,DESK_V3_CONTEXTHELP,0);
    int owned=create(root,22,3,1,DESK_V3_CONTEXTHELP,1);
    flush();
    struct desk_box hb=desk_help_box(&d.clients[helper]), min=desk_min_box(&d.clients[plain]), close=desk_close_box(&d.clients[helper]);
    assert(hb.w>0 && hb.h>0 && !desk_help_box(&d.clients[plain]).w && hb.x+hb.w<=close.x);
    assert(hb.x==min.x-(d.clients[plain].frame.x-d.clients[helper].frame.x) && hb.y==min.y-(d.clients[plain].frame.y-d.clients[helper].frame.y));   /* the minimise slot */
    assert(!desk_min_box(&d.clients[helper]).w && !desk_shade_box(&d.clients[helper]).w && close.w>0 && min.w>0);
    assert(desk_help_box(&d.clients[owned]).w>0);                                        /* dialogs are owned windows */
    d.mouse_x=hb.x+hb.w/2; d.mouse_y=hb.y+hb.h/2;
    assert(desk_title_code(&d,d.mouse_x,d.mouse_y)==helper*4+4);
    assert(desk_title_code(&d,min.x+2,min.y+2)==plain*4+2 || desk_title_code(&d,min.x+2,min.y+2)==0);
    unsigned before=fake_sent;
    struct ciuki_input_event down={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1}, up=down; up.value=0;
    desk_input(&d,&down); desk_input(&d,&up); flush();
    unsigned helps=0;
    for (unsigned k=before;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_V3_HELP) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p) && p.window_id==d.clients[helper].v3_id &&
            p.generation==d.clients[helper].v3_generation && fake_messages[k].length==16);
        helps++;
    }
    assert(helps==1 && !d.clients[helper].minimized && d.clients[helper].window);        /* it neither minimised nor closed */
    /* The same spot of an ordinary window is its minimise button: no HELP. */
    d.mouse_x=min.x+min.w/2; d.mouse_y=min.y+min.h/2; before=fake_sent;
    desk_input(&d,&down); desk_input(&d,&up); flush();
    for (unsigned k=before;k<fake_sent;k++) assert(fake_messages[k].data[1]!=DESK_V3_HELP);
    assert(d.clients[plain].minimized);
    /* A client that did not ask for the style never gets HELP, even asked directly. */
    before=fake_sent; desk_context_help(&d,plain); desk_context_help(&d,-1); desk_context_help(&d,DESK_CLIENTS); flush();
    for (unsigned k=before;k<fake_sent;k++) assert(fake_messages[k].data[1]!=DESK_V3_HELP);
    /* PLACE changes the style: the button appears and disappears with it. */
    struct ciuki_message m; msg(&m,DESK_V3_PLACE,28,1,1);
    desk_put32(m.data+16,d.clients[plain].frame.x); desk_put32(m.data+20,d.clients[plain].frame.y);
    desk_put32(m.data+24,200); desk_put32(m.data+28,100); desk_put32(m.data+32,1); desk_put32(m.data+36,0); desk_put32(m.data+40,DESK_V3_CONTEXTHELP);
    m.sender_pid=42; assert(!desk_v3_receive(&d,root,&m));
    assert(d.clients[plain].v3_style&DESK_V3_CONTEXTHELP && desk_help_box(&d.clients[plain]).w>0 && !desk_min_box(&d.clients[plain]).w);
    desk_put32(m.data+40,0); assert(!desk_v3_receive(&d,root,&m));
    assert(!desk_help_box(&d.clients[plain]).w && desk_min_box(&d.clients[plain]).w>0);
    /* lead 2026-12-10 (the owner resized and could maximise a Win32 message box): a captioned window without
     * WS_THICKFRAME/WS_MINIMIZEBOX/WS_MAXIMIZEBOX is neither sizable nor minimisable nor zoomable, as on
     * Windows 98; the plain overlapped style keeps all three. */
    assert(d.clients[plain].resizable && desk_can_zoom(&d.clients[plain]) && desk_can_minimize(&d.clients[plain]));
    desk_put32(m.data+40,DESK_V3_FIXED|DESK_V3_NOMINBOX|DESK_V3_NOMAXBOX); assert(!desk_v3_receive(&d,root,&m));
    assert(!d.clients[plain].resizable && !desk_can_zoom(&d.clients[plain]) && !desk_can_minimize(&d.clients[plain]));
    { struct desk_box mb=desk_min_box(&d.clients[plain]);
      if (mb.w>0) assert(desk_title_code(&d,mb.x+mb.w/2,mb.y+mb.h/2)!=plain*4+2); }
    desk_put32(m.data+40,DESK_V3_NOMAXBOX); assert(!desk_v3_receive(&d,root,&m));
    assert(d.clients[plain].resizable && !desk_can_zoom(&d.clients[plain]) && desk_can_minimize(&d.clients[plain]));
    desk_put32(m.data+40,0); assert(!desk_v3_receive(&d,root,&m));
    assert(d.clients[plain].resizable && desk_can_zoom(&d.clients[plain]) && desk_can_minimize(&d.clients[plain]));
    flush(); cleanup();
    puts("PASS v3 context help: ? button in the minimise slot of DESK_V3_CONTEXTHELP windows (owned dialogs too), title code, HELP to the client on a click only, style changes by PLACE; WS_THICKFRAME/WS_MINIMIZEBOX/WS_MAXIMIZEBOX follow the style");
}
/* fx-hlvideo: the trial sequence of Half-Life on real hardware (upd6). The
 * launcher window (DirectDraw cooperative window) holds 800x600x16; the
 * engine's own window, owned by it, takes the activation. Windows 98 keeps
 * exclusive mode while activation stays inside the application
 * (WM_ACTIVATEAPP), grants the mode to the active application whichever of
 * its windows asks, and CDS(NULL) of a window that holds nothing changes
 * nothing. The old rules revoked on every such move (19 grants/revokes),
 * refused the launcher's request with EBUSY while the engine or its own
 * dialog was active, and the carrier's release with EPERM. */
static void hl_application_lease(void)
{
    setup(); int root=peer(10,42);
    int launcher=create(root,20,1,1,DESK_V3_POPUP|DESK_V3_TOPMOST,0);
    int engine=create(root,21,2,1,DESK_V3_POPUP,1);
    d.v3_lease=lease; leases=revokes=revoke_calls=0;
    desk_focus(&d,launcher); request_lease(root,1);
    assert(d.v3_lease_state==1 && leases==1);
    uint32_t held=d.v3_lease_tuple.token;
    desk_focus(&d,engine);
    assert(d.focus==engine && d.v3_lease_state==1 && d.v3_lease_tuple.token==held && !revokes);
    /* The program releases and asks again from its launcher window while the
     * engine window is the active one: granted (the application is active). */
    struct ciuki_message m; msg(&m,DESK_V3_LEASE,16,1,1); m.sender_pid=42;
    assert(!desk_v3_receive(&d,root,&m) && d.v3_mode_released && !revokes);
    request_lease(root,1); assert(d.v3_lease_state==1 && leases==2);
    /* CDS(NULL) from a carrier that holds nothing: success, lease intact. */
    int carrier=create(root,22,3,1,DESK_V3_POPUP|DESK_V3_NOTASK,0); (void)carrier;
    desk_focus(&d,engine);
    msg(&m,DESK_V3_LEASE,16,3,1); m.sender_pid=42;
    assert(!desk_v3_receive(&d,root,&m) && d.v3_lease_state==1 && !revokes);
    /* The launcher's own dialog keeps the mode (USER presents it); a request
     * from the launcher window while the dialog is active is granted. */
    int dialog=create(root,23,4,1,DESK_V3_OVERLAPPED,1); desk_focus(&d,dialog);
    assert(d.focus==dialog && d.v3_lease_state==1 && !revokes);
    msg(&m,DESK_V3_LEASE,16,1,1); m.sender_pid=42; assert(!desk_v3_receive(&d,root,&m) && !revokes && d.v3_mode_released);
    request_lease(root,1); assert(d.v3_lease_state==1 && leases==3);
    /* Another program's window takes it; activating the engine window again
     * regrants the mode the launcher window still wants. */
    int other=create(peer(11,84),30,1,1,DESK_V3_OVERLAPPED,0); desk_focus(&d,other);
    assert(!d.v3_lease_state && revokes==1);
    /* fx-alttab: the deactivation minimised the DirectDraw window (the lease
     * window), and the engine window it owns went with it, as Windows hides
     * owned windows with their minimised owner. The program activates its
     * engine window again (SetForegroundWindow): the grant restores the
     * launcher window as well. */
    assert(d.clients[launcher].minimized==1 && d.clients[launcher].v3_lease_minimized && d.clients[engine].minimized);
    msg(&m,DESK_V3_ACTIVATE,8,2,1); m.sender_pid=42; desk_put32(m.data+16,1); desk_put32(m.data+20,1);
    assert(!desk_v3_receive(&d,root,&m));
    assert(d.focus==engine && !d.clients[launcher].minimized && !d.clients[engine].minimized);
    assert(d.v3_lease_state==1 && leases==4 && d.v3_lease_window==d.clients[launcher].window_id);
    d.clients[launcher].v3_lease_wanted=0; desk_v3_revoke(&d); flush(); cleanup();
    puts("PASS fx-hlvideo: lease belongs to the active application (engine window, own dialog, CDS(NULL) carrier, regrant from another window)");
}
/* fx-q3perf4: the lease record names what the desktop serves while a
 * full-screen program holds the display (messages of the holder by opcode,
 * of other clients, input events), once per sample, nothing without a lease. */
static void lease_cost_trace(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0); d.v3_lease=lease; desk_focus(&d,a);
    char line[200];
    (void)desk_lease_record_line(line,sizeof(line),2000000000ull,desk_lease_route_state(&d));           /* forget the setup */
    key(0x1e,1); key(0x1e,0);
    assert(!desk_lease_record_line(line,sizeof(line),2000000000ull,desk_lease_route_state(&d)));         /* no lease: nothing */
    request_lease(root,1); assert(d.v3_lease_state==1);
    (void)desk_lease_record_line(line,sizeof(line),2000000000ull,desk_lease_route_state(&d));
    key(0x1e,1); key(0x1e,0); key(0x1e,1); key(0x1e,0);
    struct ciuki_message m; msg(&m,DESK_V3_LEASE,16,1,1); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,1); desk_put32(m.data+20,320); desk_put32(m.data+24,200); desk_put32(m.data+28,8);
    (void)desk_v3_receive(&d,root,&m);   /* a repeated request from the holder (it may revoke) */
    int n=desk_lease_record_line(line,sizeof(line),2000000000ull,desk_lease_route_state(&d));
    char want[64]; snprintf(want,sizeof(want),"top=%u:1,",(unsigned)DESK_V3_LEASE);
    if(!n || !strstr(line,"[desktop] lease window_ms=2000 holder_msgs=1 others=0 inputs=4 ") || !strstr(line,want) ||
       !strstr(line," route=")){printf("%s",line);abort();}
    assert(!desk_lease_record_line(line,sizeof(line),2000000000ull,desk_lease_route_state(&d)));         /* counters reset */
    cleanup();
    puts("PASS fx-q3perf4 desktop: the lease record counts the holder's messages by opcode, other clients and input per sample");
}
/* fx-dinputdirect: the desktop arms the kernel's mouse route while the
 * full-screen lease holder has the pointer captured, renews it only on a
 * change of what the kernel applies, does not retry a refusal every turn,
 * and takes the kernel's final pointer state back when the route ends. */
static struct ciuki_input_lease route_calls[8];
static unsigned route_count; static int route_error;
static int fake_lease_route(struct desktop *dd, struct ciuki_input_lease *s)
{
    (void)dd; assert(route_count<8); route_calls[route_count++]=*s;
    if (route_error) return route_error;
    if (s->flags&CIUKI_INPUT_LEASE_ARM) { s->x=123; s->y=45; }
    else { s->x=321; s->y=99; s->rx=5; s->buttons=0; }
    return 0;
}
static void lease_route_tick_test(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0); desk_focus(&d,a); flush();
    d.lease_route=fake_lease_route; route_count=0; route_error=0;
    desk_lease_route_tick(&d); assert(!route_count);                  /* no lease, no capture */
    d.v3_lease=lease; request_lease(root,1); assert(d.v3_lease_state==1);
    desk_lease_route_tick(&d); assert(!route_count);                  /* no captured pointer yet */
    /* fx-hlplay: the lease record names why the route is off. */
    /* fx-scperf round 3: the 200x100 window does not cover the 320x200 leased screen. */
    assert(!strncmp(desk_lease_route_state(&d),"not-covering:",13));
    struct ciuki_message m; msg(&m,DESK_V3_POINTER,20,1,1);
    desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_CLIP|DESK_V3_RELATIVE|DESK_V3_HIDDEN);
    desk_put32(m.data+28,30); desk_put32(m.data+32,20); assert(!desk_v3_receive(&d,root,&m));
    assert(route_count==1);  /* fx-cursorshm: the clip reached the kernel before the reply */
    desk_lease_route_tick(&d);
    assert(route_count==1 && (route_calls[0].flags&CIUKI_INPUT_LEASE_ARM) && (route_calls[0].flags&CIUKI_INPUT_LEASE_RELATIVE) &&
           (route_calls[0].flags&CIUKI_INPUT_LEASE_CLIP) && route_calls[0].holder==42 &&
           route_calls[0].width==320 && route_calls[0].height==200 &&   /* q3vid: the leased screen */
           route_calls[0].speed>=1 && route_calls[0].scale>=1 && d.lease_route_arms==1);
    assert(!strcmp(desk_lease_route_state(&d),"armed"));
    desk_lease_route_tick(&d); desk_lease_route_tick(&d); assert(route_count==1);   /* armed: no call per turn */
    /* A revoke (Alt+Tab) ends the route; the kernel's final state is the desktop's. */
    key(0x38,1); key(0x0f,1); key(0x0f,0); key(0x38,0); assert(d.v3_lease_state!=1);
    desk_lease_route_tick(&d);
    assert(route_count==2 && !(route_calls[1].flags&CIUKI_INPUT_LEASE_ARM) && d.mouse_x==321 && d.mouse_y==99);
    desk_lease_route_tick(&d); assert(route_count==2);
    /* A refused arm (the kernel's authority) is not retried every turn. */
    cleanup(); setup(); root=peer(10,42); a=create(root,20,1,1,0,0); desk_focus(&d,a); flush();
    d.lease_route=fake_lease_route; route_count=0; route_error=-EPERM;
    d.v3_lease=lease; request_lease(root,1);
    msg(&m,DESK_V3_POINTER,20,1,1); desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_RELATIVE);
    assert(!desk_v3_receive(&d,root,&m));
    desk_lease_route_tick(&d); desk_lease_route_tick(&d); desk_lease_route_tick(&d);
    assert(route_count==1 && d.lease_route_errors==1);
    assert(!strcmp(desk_lease_route_state(&d),"refused:-1"));          /* -EPERM */
    route_error=0; cleanup();
    puts("PASS fx-dinputdirect desktop: route armed for the captured lease holder only, once; revoke takes the kernel's pointer back; refusals not retried");
}
/* fx-wormsupd12u: Worms Armageddon (trial upd12u) captures the mouse for its
 * match window under its topmost front-end frame; its 1024x768 match
 * releases the 640x480 lease and takes the new mode. The pointer release at
 * the end of that revoke dropped the capture (DESK_V3_POINTER_STATE without
 * CAPTURE), the route stayed off ("covered") and a motion reached a
 * front-end button: crash at wa.exe+69C09. The program's own release keeps
 * its pointer state; the desktop's revocations still release it. */
static void lease_flags(int root, unsigned id, unsigned flags);
static int window_message(unsigned from, unsigned op, unsigned id, unsigned offset, uint32_t value);
static void wormsupd12u_mode_change_capture(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0); desk_focus(&d,a); flush();
    d.lease_route=fake_lease_route; route_count=0; route_error=0;
    d.v3_lease=lease; request_lease(root,1); assert(d.v3_lease_state==1);
    struct ciuki_message m; msg(&m,DESK_V3_POINTER,20,1,1); desk_put32(m.data+16,DESK_V3_CAPTURE);
    assert(!desk_v3_receive(&d,root,&m) && d.v3_pointer_window==a+1);
    desk_lease_route_tick(&d);
    assert(route_count==1 && (route_calls[0].flags&CIUKI_INPUT_LEASE_ARM) && !(route_calls[0].flags&CIUKI_INPUT_LEASE_COVER));
    flush(); unsigned before=fake_sent, revoked=revokes;
    lease_flags(root,1,0);                       /* the program's own release: the mode changes */
    assert(d.v3_lease_state==1 && d.v3_mode_released && revokes==revoked); flush();
    printf("TRACE fx-wormsupd12u own release: pointer_window=%d capture=%u state_messages=%d\n",d.v3_pointer_window,
           d.v3_pointer_window>0 ? d.clients[d.v3_pointer_window-1].v3_pointer&DESK_V3_CAPTURE : 0u,
           window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0);
    assert(d.v3_pointer_window==a+1 && (d.clients[a].v3_pointer&DESK_V3_CAPTURE));
    assert(window_message(before,DESK_V3_POINTER_STATE,1,16,0)<0);   /* USER keeps its capture */
    desk_lease_route_tick(&d); assert(route_count==1); /* BLACK keeps the same input authority. */
    request_lease(root,1); assert(d.v3_lease_state==1);
    desk_lease_route_tick(&d);
    assert(route_count==2 && (route_calls[1].flags&CIUKI_INPUT_LEASE_ARM) && route_calls[1].holder==42 &&
           route_calls[1].window==d.clients[a].v3_id);    /* the captor's route again */
    assert(!strcmp(desk_lease_route_state(&d),"armed"));
    /* DirectInput's exclusive mouse (USER: CAPTURE|CLIP|RELATIVE|HIDDEN):
     * the mode change keeps capture, relative and hidden and resets the clip
     * (Wine's display_mode_changed: ClipCursor(NULL)); the window is told. */
    msg(&m,DESK_V3_POINTER,20,1,1);
    desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_CLIP|DESK_V3_RELATIVE|DESK_V3_HIDDEN);
    desk_put32(m.data+28,30); desk_put32(m.data+32,20); assert(!desk_v3_receive(&d,root,&m));
    flush(); before=fake_sent;
    lease_flags(root,1,0); assert(d.v3_mode_released && d.v3_lease_state==1); flush();
    printf("TRACE fx-wormsupd12u exclusive mouse after the mode change: window=%d flags=%x\n",d.v3_pointer_window,
           d.v3_pointer_window>0 ? d.clients[d.v3_pointer_window-1].v3_pointer : 0u);
    assert(d.v3_pointer_window==a+1 && d.clients[a].v3_pointer==(DESK_V3_CAPTURE|DESK_V3_RELATIVE|DESK_V3_HIDDEN));
    assert(window_message(before,DESK_V3_POINTER_STATE,1,16,DESK_V3_CAPTURE|DESK_V3_RELATIVE|DESK_V3_HIDDEN)>=0);
    assert(window_message(before,DESK_V3_POINTER_STATE,1,16,0)<0);
    request_lease(root,1); assert(d.v3_lease_state==1);
    /* A ClipCursor alone is reset by the mode change: nothing remains. */
    msg(&m,DESK_V3_POINTER,20,1,1); desk_put32(m.data+16,DESK_V3_CLIP);
    desk_put32(m.data+28,30); desk_put32(m.data+32,20); assert(!desk_v3_receive(&d,root,&m));
    flush(); before=fake_sent;
    lease_flags(root,1,0); assert(d.v3_mode_released && d.v3_lease_state==1); flush();
    assert(!d.v3_pointer_window && window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0);
    request_lease(root,1); assert(d.v3_lease_state==1);
    msg(&m,DESK_V3_POINTER,20,1,1); desk_put32(m.data+16,DESK_V3_CAPTURE);
    assert(!desk_v3_receive(&d,root,&m) && d.v3_pointer_window==a+1);
    /* The desktop's revocation (Alt+Tab) still releases it. */
    flush(); before=fake_sent;
    key(0x38,1); key(0x0f,1); assert(d.v3_lease_state!=1 && !d.v3_pointer_window); flush();
    assert(window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0);
    key(0x0f,0); key(0x38,0);
    d.clients[a].v3_lease_wanted=0; desk_v3_revoke(&d); route_error=0; cleanup();
    puts("PASS fx-wormsupd12u desktop: the holder's own lease release (a mode change) keeps its capture and its route, resets its clip; Alt+Tab releases it");
}
/* fx-deskfocus: the pointer state a program set (SetCapture, ClipCursor,
 * DirectInput's relative, hidden mouse) follows Windows across activation
 * changes. Microsoft SetCapture/ReleaseCapture/EnableWindow/WM_CANCELMODE;
 * Wine 10.0 server/queue.c set_foreground_input (the clip is reset only when
 * the foreground thread input changes; shared->capture belongs to the thread
 * input) and win32u/input.c set_active_window (WM_ACTIVATEAPP only when the
 * thread changes): kept while activation stays inside the program, released
 * (the window is told, USER sends WM_CAPTURECHANGED) when another program,
 * the desktop or the shell takes it, or a modal window disables the holder. */
#define DF_ALL (DESK_V3_CAPTURE|DESK_V3_CLIP|DESK_V3_RELATIVE|DESK_V3_HIDDEN)
static void df_pointer(int root, unsigned id, unsigned flags)
{
    struct ciuki_message m; msg(&m,DESK_V3_POINTER,20,id,1); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,flags);
    if (flags&DESK_V3_CLIP) { desk_put32(m.data+28,30); desk_put32(m.data+32,20); }
    assert(!desk_v3_receive(&d,root,&m));
}
static int df_button_to(unsigned from, unsigned id)
{
    for (unsigned k=from;k<fake_sent;k++)
        if (fake_messages[k].data[1]==DESK_BUTTON && desk_get32(fake_messages[k].data+8)==id) return 1;
    return 0;
}
#include "wormscrash_test.h"
static void deskfocus_pointer_state(void)
{
    struct ciuki_message m; unsigned before;
    /* 1. A second window of the same program takes activation: capture, clip,
     * relative and hidden are kept, nobody is told, and the captured button
     * still goes to the capturing window, not to the one that is active. */
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0), b=create(root,21,2,1,0,0);
    int root2=peer(11,84), other=create(root2,22,7,1,0,0);
    desk_focus(&d,a); flush();
    df_pointer(root,1,DF_ALL); assert(d.v3_pointer_window==a+1 && d.clients[a].v3_pointer==DF_ALL);
    d.v3_cursor_hidden=1; flush(); before=fake_sent;
    desk_focus(&d,b); flush();
    printf("TRACE fx-deskfocus same program: focus=%d pointer_window=%d flags=%x state_messages=%d\n",d.focus,
           d.v3_pointer_window,d.clients[a].v3_pointer,window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0);
    assert(d.focus==b && d.v3_pointer_window==a+1 && d.clients[a].v3_pointer==DF_ALL);
    assert(window_message(before,DESK_V3_POINTER_STATE,1,16,0)<0 && d.v3_cursor_hidden);
    assert(window_message(before,DESK_V3_ACTIVATE,1,16,0)>=0);   /* a is deactivated, the program is not */
    struct ciuki_input_event e={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1};
    d.mouse_x=d.clients[b].frame.x+20; d.mouse_y=d.clients[b].frame.y+20;
    before=fake_sent; desk_input(&d,&e); e.value=0; desk_input(&d,&e); flush();
    assert(df_button_to(before,1) && !df_button_to(before,2));
    /* ...and back to the first window, still kept. */
    desk_focus(&d,a); assert(d.v3_pointer_window==a+1 && d.clients[a].v3_pointer==DF_ALL);
    /* The holder can be the window that is not active when its program asks
     * again from another of its windows: the request replaces the state. */
    desk_focus(&d,b); flush(); before=fake_sent;
    df_pointer(root,2,DESK_V3_CAPTURE); assert(d.v3_pointer_window==b+1 && !d.clients[a].v3_pointer);
    desk_focus(&d,a); assert(d.v3_pointer_window==b+1 && d.clients[b].v3_pointer==DESK_V3_CAPTURE);
    /* 2. Another program takes activation: released, the window is told. */
    flush(); before=fake_sent; desk_focus(&d,other); flush();
    assert(!d.v3_pointer_window && !d.clients[b].v3_pointer && !d.v3_cursor_hidden);
    assert(window_message(before,DESK_V3_POINTER_STATE,2,16,0)>=0);
    /* 3. The desktop (a click on it, the taskbar) takes it. */
    desk_focus(&d,a); df_pointer(root,1,DF_ALL); flush(); before=fake_sent;
    desk_focus(&d,-1); flush();
    assert(!d.v3_pointer_window && window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0);
    /* 4. Alt+Tab. */
    desk_focus(&d,a); df_pointer(root,1,DF_ALL); flush(); before=fake_sent;
    key(0x38,1); key(0x0f,1); key(0x0f,0); key(0x38,0); flush();
    assert(!d.v3_pointer_window && window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0);
    /* 5. The Start menu (Ctrl+Esc) belongs to the taskbar, another program. */
    desk_focus(&d,a); df_pointer(root,1,DF_ALL); flush(); before=fake_sent;
    key(0x1d,1); key(0x01,1); key(0x01,0); key(0x1d,0); flush();
    assert(d.sh.levels>0 && !d.v3_pointer_window && window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0);
    key(0x01,1); key(0x01,0); assert(!d.sh.levels);
    /* 6. A modal window of the same program disables the holder (DialogBox:
     * EnableWindow(owner, FALSE) sends WM_CANCELMODE): released, though the
     * dialog is the same program's. A modal window owned by another window
     * of the program leaves the holder alone. */
    desk_focus(&d,a); df_pointer(root,1,DF_ALL); flush(); before=fake_sent;
    int dialog=create(root,23,3,1,DESK_V3_OVERLAPPED|DESK_V3_MODAL,1); flush();
    assert(d.focus==dialog && !d.v3_pointer_window && window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0);
    desk_drop_client(&d,dialog); desk_focus(&d,a);
    df_pointer(root,1,DF_ALL); flush(); before=fake_sent;
    dialog=create(root,24,4,1,DESK_V3_OVERLAPPED|DESK_V3_MODAL,2); flush();   /* owned by b, not by the holder */
    assert(d.focus==dialog && d.v3_pointer_window==a+1 && d.clients[a].v3_pointer==DF_ALL);
    assert(window_message(before,DESK_V3_POINTER_STATE,1,16,0)<0);
    desk_drop_client(&d,dialog); desk_focus(&d,a);
    /* 7. A GDI window above a leased drawable keeps its mode and gets an
     * ordinary pointer, so capture/relative/hidden cannot trap console input.
     * Non-leased same-thread capture is still tested above. */
    d.lease_route=fake_lease_route; route_count=0; route_error=0;
    d.v3_lease=lease; df_pointer(root,1,DESK_V3_CAPTURE|DESK_V3_RELATIVE|DESK_V3_HIDDEN);
    request_lease(root,1); assert(d.v3_lease_state==1 && d.v3_pointer_window==a+1);
    flush(); before=fake_sent; desk_focus(&d,b); flush();
    assert(d.v3_lease_state==1 && d.v3_lease_composed && !d.v3_pointer_window && !d.clients[a].v3_pointer);
    assert(window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0);
    flush(); before=fake_sent; desk_focus(&d,other); flush();
    assert(d.v3_lease_state!=1 && !d.v3_pointer_window);
    d.clients[a].v3_lease_wanted=0; desk_v3_revoke(&d); route_error=0;
    (void)m;
    cleanup();
    puts("PASS fx-deskfocus desktop: capture, clip, relative and hidden pointer kept across windows of the same program, released for another program, the desktop, Alt+Tab, the Start menu and a modal window that disables the holder");
}
/* fx-deskfocus round 2: the pointer state belongs to the thread input, not to
 * the process (Wine 10.0 server/queue.c thread_input, set_capture_window,
 * attach_thread_input, set_foreground_input; Microsoft SetCapture: capture is
 * per thread, AttachThreadInput shares the input state). Same thread: kept;
 * another thread of the same process: released; attached threads, also across
 * processes: kept; after DETACH: released. */
static void df_tid(int root, int slot, uint32_t hwnd, uint32_t tid)
{
    struct ciuki_message m; msg(&m,DESK_V3_WIN32_HWND,8,d.clients[slot].v3_id,d.clients[slot].v3_generation);
    m.sender_pid=d.clients[root].pid; desk_put32(m.data+16,hwnd); desk_put32(m.data+20,tid);
    assert(!desk_v3_receive(&d,root,&m));
}
static void df_thread(int root, uint32_t tid, unsigned action, uint32_t peer_tid)
{
    struct ciuki_user_input q={0}; q.version=CIUKI_USER_INPUT_VERSION; q.size=sizeof(q); q.tid=tid; q.action=action;
    q.peer_tid=peer_tid;
    struct ciuki_message m; msg(&m,DESK_V3_THREAD_INPUT,sizeof(q),0,0);
    m.sender_pid=d.clients[root].pid; m.sender_tid=tid; memcpy(m.data+16,&q,sizeof(q));
    assert(!desk_v3_receive(&d,root,&m)); flush();
}
static void deskfocus_thread_input(void)
{
    unsigned before;
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0), c=create(root,21,2,1,0,0), b=create(root,22,3,1,0,0);
    int root2=peer(11,84), x=create(root2,23,7,1,0,0);
    df_tid(root,a,101,11); df_tid(root,c,102,11); df_tid(root,b,103,12); df_tid(root2,x,201,21);
    desk_focus(&d,a); flush();
    /* 1. Two windows of one thread: kept. */
    df_pointer(root,1,DF_ALL); assert(d.v3_pointer_window==a+1);
    flush(); before=fake_sent; desk_focus(&d,c); flush();
    printf("TRACE fx-deskfocus round 2 same thread: pointer_window=%d flags=%x\n",d.v3_pointer_window,d.clients[a].v3_pointer);
    assert(d.v3_pointer_window==a+1 && d.clients[a].v3_pointer==DF_ALL);
    assert(window_message(before,DESK_V3_POINTER_STATE,1,16,0)<0);
    /* 2. A window of another thread of the same process, not attached: the
     * thread input changes, the state is released and the window told. */
    flush(); before=fake_sent; desk_focus(&d,b); flush();
    printf("TRACE fx-deskfocus round 2 other thread: pointer_window=%d state_message=%d\n",d.v3_pointer_window,
           window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0);
    assert(!d.v3_pointer_window && !d.clients[a].v3_pointer && window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0);
    /* 3. AttachThreadInput(12 -> 11): one thread input, kept in both ways. */
    df_thread(root,11,CIUKI_USER_INPUT_REGISTER,0); df_thread(root,12,CIUKI_USER_INPUT_REGISTER,0);
    df_thread(root,12,CIUKI_USER_INPUT_ATTACH,11);
    desk_focus(&d,a); df_pointer(root,1,DF_ALL); flush(); before=fake_sent; desk_focus(&d,b); flush();
    assert(d.v3_pointer_window==a+1 && d.clients[a].v3_pointer==DF_ALL);
    assert(window_message(before,DESK_V3_POINTER_STATE,1,16,0)<0);
    desk_focus(&d,a); desk_focus(&d,c); assert(d.v3_pointer_window==a+1);
    /* 4. DETACH while another thread's window has the focus: the sharing that
     * kept the state ends, so does the state. */
    desk_focus(&d,b); flush(); before=fake_sent;
    df_thread(root,12,CIUKI_USER_INPUT_DETACH,11);
    assert(!d.v3_pointer_window && window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0);
    /* A DETACH that changes nothing for the holder leaves it alone. */
    df_thread(root,12,CIUKI_USER_INPUT_ATTACH,11);
    desk_focus(&d,a); df_pointer(root,1,DF_ALL); flush(); before=fake_sent;
    df_thread(root,12,CIUKI_USER_INPUT_DETACH,11);   /* focus is a: same thread as the holder */
    assert(d.v3_pointer_window==a+1 && window_message(before,DESK_V3_POINTER_STATE,1,16,0)<0);
    /* After the detach another thread's window releases it on activation. */
    desk_focus(&d,a); df_pointer(root,1,DF_ALL); flush(); before=fake_sent; desk_focus(&d,b); flush();
    assert(!d.v3_pointer_window && window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0);
    /* 5. Attached across processes: kept; detached: released at once. */
    df_thread(root2,21,CIUKI_USER_INPUT_REGISTER,0);
    df_thread(root2,21,CIUKI_USER_INPUT_ATTACH,11);
    desk_focus(&d,a); df_pointer(root,1,DF_ALL); flush(); before=fake_sent; desk_focus(&d,x); flush();
    assert(d.focus==x && d.v3_pointer_window==a+1 && window_message(before,DESK_V3_POINTER_STATE,1,16,0)<0);
    before=fake_sent; df_thread(root2,21,CIUKI_USER_INPUT_DETACH,11);
    assert(!d.v3_pointer_window && window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0);
    /* A window without a reported thread falls back to its process. */
    struct desk_client *cc=&d.clients[c]; uint32_t saved=cc->v3_win32_tid; cc->v3_win32_tid=0;
    desk_focus(&d,a); df_pointer(root,1,DF_ALL); flush(); desk_focus(&d,c); assert(d.v3_pointer_window==a+1);
    cc->v3_win32_tid=saved;
    cleanup();
    puts("PASS fx-deskfocus round 2 desktop: the pointer state follows the thread input (same thread kept, another thread of the process released, attached threads kept also across processes, DETACH releases)");
}
/* fx-deskfocus round 3 (lead decisions 1 and 2). Wine 10.0 server/queue.c
 * set_capture_window stores the capture in the calling thread's input and
 * check_queue_input_window refuses only a window of another thread input, so a
 * SetCapture from a background input is accepted; find_hardware_message_window
 * honours a capture only through the input of the window the message is for
 * (the foreground one, or the one under the cursor). Dormant until that input
 * is the foreground one: the click that presses over one of its windows
 * activates it. dlls/win32u/input.c set_active_window sends WM_ACTIVATEAPP when
 * old_thread != new_thread (thread ids, also for attached threads), and
 * wined3d device_process_message takes it on the device's focus window, so
 * DirectDraw's exclusive mode ends when activation crosses threads. */
static void deskfocus_round3(void)
{
    unsigned before;
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0), c=create(root,21,2,1,0,0), b=create(root,22,3,1,0,0);
    int root2=peer(11,84), x=create(root2,23,7,1,0,0);
    df_tid(root,a,101,11); df_tid(root,c,102,11); df_tid(root,b,103,12); df_tid(root2,x,201,21);
    desk_focus(&d,a); flush();
    /* 1. A thread input that is not the foreground one asks for a capture
     * (and a clip, hidden pointer): accepted, answered with its state, dormant. */
    before=fake_sent;
    df_pointer(root,3,DF_ALL); flush();
    printf("TRACE fx-deskfocus round 3 dormant: pointer_window=%d flags=%x state=%d\n",d.v3_pointer_window,
           d.clients[b].v3_pointer,window_message(before,DESK_V3_POINTER_STATE,3,16,DF_ALL)>=0);
    assert(!d.v3_pointer_window && d.clients[b].v3_pointer==DF_ALL && !d.v3_cursor_hidden);
    assert(window_message(before,DESK_V3_POINTER_STATE,3,16,DF_ALL)>=0);
    /* The foreground input's windows are untouched: a click on a reaches a, not b. */
    struct ciuki_input_event e={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1};
    d.mouse_x=d.clients[a].frame.x+8; d.mouse_y=d.clients[a].frame.y+DESK_TITLE+8;
    assert(desk_hit(&d,d.mouse_x,d.mouse_y)==a);
    flush(); before=fake_sent; desk_input(&d,&e); e.value=0; desk_input(&d,&e); flush();
    assert(d.focus==a && !d.v3_pointer_window && df_button_to(before,1) && !df_button_to(before,3));
    /* 2. The input becomes the foreground one: the state takes effect, the
     * pointer is confined to its clip. */
    desk_focus(&d,b);
    struct desk_box clip=d.clients[b].v3_clip;
    printf("TRACE fx-deskfocus round 3 wake: pointer_window=%d mouse=%d,%d clip=%d,%d,%d,%d\n",d.v3_pointer_window,
           d.mouse_x,d.mouse_y,clip.x,clip.y,clip.w,clip.h);
    assert(d.v3_pointer_window==b+1 && d.clients[b].v3_pointer==DF_ALL);
    assert(d.mouse_x>=clip.x && d.mouse_x<clip.x+clip.w && d.mouse_y>=clip.y && d.mouse_y<clip.y+clip.h);
    /* 3. Leaving the input releases it as before; a later request from it
     * while another input is in front is dormant again, and an activation of a
     * third input leaves it dormant. */
    flush(); before=fake_sent; desk_focus(&d,a); flush();
    assert(!d.v3_pointer_window && !d.clients[b].v3_pointer && window_message(before,DESK_V3_POINTER_STATE,3,16,0)>=0);
    df_pointer(root,3,DESK_V3_CAPTURE); assert(!d.v3_pointer_window && d.clients[b].v3_pointer==DESK_V3_CAPTURE);
    desk_focus(&d,x); assert(!d.v3_pointer_window && d.clients[b].v3_pointer==DESK_V3_CAPTURE);
    desk_focus(&d,c); assert(!d.v3_pointer_window && d.clients[b].v3_pointer==DESK_V3_CAPTURE);
    /* 4. A press over its window (the cursor is over b) activates it and the
     * capture is effective at once. */
    d.mouse_x=d.clients[b].frame.x+d.clients[b].frame.w-8; d.mouse_y=d.clients[b].frame.y+DESK_TITLE+8;   /* clear of c and x */
    assert(desk_hit(&d,d.mouse_x,d.mouse_y)==b);
    e.value=1; flush(); before=fake_sent; desk_input(&d,&e); e.value=0; desk_input(&d,&e); flush();
    assert(d.focus==b && d.v3_pointer_window==b+1 && (d.clients[b].v3_pointer&DESK_V3_CAPTURE));
    /* 5. A program of another process in the background asks too: accepted,
     * dormant (the request is not refused any more). */
    desk_focus(&d,a); flush(); before=fake_sent;
    df_pointer(root2,7,DESK_V3_CAPTURE); flush();
    assert(!d.v3_pointer_window && d.clients[x].v3_pointer==DESK_V3_CAPTURE);
    assert(window_message(before,DESK_V3_POINTER_STATE,7,16,DESK_V3_CAPTURE)>=0);
    desk_focus(&d,x); assert(d.v3_pointer_window==x+1);
    desk_focus(&d,a); assert(!d.v3_pointer_window && !d.clients[x].v3_pointer);
    /* 6. The state is the thread input's: a second window of the same input
     * asking while dormant replaces the first one's (it is told). A release
     * request clears it and nothing wakes. */
    desk_focus(&d,b); flush();
    df_pointer(root,1,DESK_V3_CAPTURE); assert(d.clients[a].v3_pointer==DESK_V3_CAPTURE && !d.v3_pointer_window);
    flush(); before=fake_sent;
    df_pointer(root,2,DESK_V3_CAPTURE|DESK_V3_CLIP); flush();   /* c, same thread as a, also dormant */
    assert(!d.clients[a].v3_pointer && d.clients[c].v3_pointer==(DESK_V3_CAPTURE|DESK_V3_CLIP));
    assert(window_message(before,DESK_V3_POINTER_STATE,1,16,0)>=0 && !d.v3_pointer_window);
    df_pointer(root,2,0); assert(!d.clients[c].v3_pointer);
    desk_focus(&d,c); assert(!d.v3_pointer_window);
    /* 7. A dormant state of a window that a modal window disables does not wake. */
    desk_focus(&d,b); df_pointer(root,1,DESK_V3_CAPTURE); flush();
    int dialog=create(root,24,4,1,DESK_V3_OVERLAPPED|DESK_V3_MODAL,1); flush();   /* owned by a (thread 11) */
    assert(d.focus==dialog); assert(!d.v3_pointer_window);
    desk_drop_client(&d,dialog); desk_focus(&d,a); assert(d.v3_pointer_window==a+1);
    desk_focus(&d,b); df_pointer(root,3,DESK_V3_CAPTURE); df_pointer(root,1,0); assert(d.v3_pointer_window==b+1);
    /* 8. A dormant state dies with its window. */
    desk_focus(&d,x); df_pointer(root,1,DESK_V3_CAPTURE); assert(d.clients[a].v3_pointer);
    desk_drop_client(&d,a); desk_focus(&d,c); assert(!d.v3_pointer_window);
    cleanup();
    /* 9. Decision 2: WM_ACTIVATEAPP and the lease's "same application" follow
     * the window's thread, as Wine's set_active_window (old_thread !=
     * new_thread): another window of the lease holder's thread keeps the
     * mode and sends no WM_ACTIVATEAPP; a window of another thread of the same
     * process (attached or not) revokes it and the holder's ACTIVATE says the
     * application is left. Kept by fx-modeseam round 2 (review M2). */
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); c=create(root,21,2,1,0,0); b=create(root,22,3,1,0,0);
    df_tid(root,a,101,11); df_tid(root,c,102,11); df_tid(root,b,103,12);
    desk_focus(&d,a); flush();
    d.lease_route=fake_lease_route; route_count=0; route_error=0; d.v3_lease=lease;
    request_lease(root,1); assert(d.v3_lease_state==1);
    flush(); before=fake_sent; desk_focus(&d,c); flush();
    assert(d.v3_lease_state==1 && window_message(before,DESK_V3_ACTIVATE,1,20,1)>=0 &&
           window_message(before,DESK_V3_ACTIVATE,1,20,0)<0);
    flush(); before=fake_sent; desk_focus(&d,b); flush();
    printf("TRACE fx-deskfocus round 3 lease: state=%u app_left=%d\n",d.v3_lease_state,
           window_message(before,DESK_V3_ACTIVATE,2,20,0)>=0);
    assert(d.v3_lease_state!=1 && window_message(before,DESK_V3_ACTIVATE,2,20,0)>=0);   /* c was the focus */
    d.clients[a].v3_lease_wanted=0; desk_v3_revoke(&d); route_error=0;
    desk_v3_lease_restore(&d,42);   /* the deactivation minimised the lease window (DirectDraw's window policy) */
    /* Attached threads are still two threads for WM_ACTIVATEAPP (Wine compares
     * the windows' thread ids). */
    df_thread(root,11,CIUKI_USER_INPUT_REGISTER,0); df_thread(root,12,CIUKI_USER_INPUT_REGISTER,0);
    df_thread(root,12,CIUKI_USER_INPUT_ATTACH,11);
    desk_focus(&d,a); flush(); d.v3_lease=lease; request_lease(root,1); assert(d.v3_lease_state==1);
    flush(); before=fake_sent; desk_focus(&d,b); flush();
    printf("TRACE fx-deskfocus round 3 attached: state=%u app_left=%d focus=%d\n",d.v3_lease_state,window_message(before,DESK_V3_ACTIVATE,1,20,0)>=0,d.focus);
    assert(d.v3_lease_state!=1 && window_message(before,DESK_V3_ACTIVATE,1,20,0)>=0);
    d.clients[a].v3_lease_wanted=0; desk_v3_revoke(&d); route_error=0;
    desk_v3_lease_restore(&d,42);
    /* A window without a reported thread falls back to the process. */
    desk_focus(&d,a); d.clients[c].v3_win32_tid=0; flush(); d.v3_lease=lease; request_lease(root,1); assert(d.v3_lease_state==1);
    desk_focus(&d,c); assert(d.v3_lease_state==1);
    d.clients[a].v3_lease_wanted=0; desk_v3_revoke(&d); route_error=0;
    cleanup();
    puts("PASS fx-deskfocus round 3 desktop: a capture asked by a background thread input is accepted and dormant until that input is the foreground one (activation, a click over its window); one state per thread input; WM_ACTIVATEAPP and the DirectDraw lease follow the window's thread");
}
static void mouse_route_settings(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0); desk_focus(&d,a); flush();
    d.lease_route=fake_lease_route; route_count=0; route_error=0;
    d.v3_lease=lease; request_lease(root,1);
    struct ciuki_message m; msg(&m,DESK_V3_POINTER,20,1,1);
    desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_RELATIVE);
    assert(!desk_v3_receive(&d,root,&m));
    desk_lease_route_tick(&d); assert(route_count==1);
    assert(route_calls[0].threshold1==6 && route_calls[0].threshold2==10 && !route_calls[0].acceleration);
    /* Each field alone renews the active route, without waiting for a new
     * lease, geometry, speed or pointer flag. Unchanged turns remain idle. */
    const unsigned values[]={4,12,2};
    for(unsigned k=0;k<3;k++) {
        msg(&m,DESK_INPUT_SETTINGS,12,0,0);
        desk_put32(m.data+16,DESK_INPUT_MOUSE_THRESHOLD1+k);
        desk_put32(m.data+20,values[k]); desk_put32(m.data+24,0);
        assert(!desk_v3_receive(&d,root,&m));
        desk_lease_route_tick(&d); assert(route_count==k+2);
        const struct ciuki_input_lease *s=&route_calls[k+1];
        assert(s->threshold1==4 && s->threshold2==(k ? 12u : 10u) && s->acceleration==(k==2 ? 2u : 0u));
        assert(s->holder==42 && s->speed==route_calls[0].speed && s->flags==route_calls[0].flags);
        desk_lease_route_tick(&d); assert(route_count==k+2);
        flush();
    }
    /* SPI_SETMOUSE commits one complete tuple and needs one renewal. */
    msg(&m,DESK_INPUT_SETTINGS,20,0,0);
    desk_put32(m.data+16,DESK_INPUT_MOUSE_THRESHOLD1); desk_put32(m.data+20,6);
    desk_put32(m.data+24,1); desk_put32(m.data+28,10); desk_put32(m.data+32,1);
    assert(!desk_v3_receive(&d,root,&m)); desk_lease_route_tick(&d);
    assert(route_count==5 && route_calls[4].threshold1==6 && route_calls[4].threshold2==10 && route_calls[4].acceleration==1);
    desk_lease_route_tick(&d); assert(route_count==5);
    /* An invalid tuple rolls back and never renews the route. */
    desk_put32(m.data+20,3); desk_put32(m.data+32,3);
    assert(desk_v3_receive(&d,root,&m)==-EINVAL); desk_lease_route_tick(&d); assert(route_count==5);
    /* fx-cursorshm: narrow and release the clip on an existing route.
     * The client may issue its next warp before the normal end-of-turn tick. */
    msg(&m,DESK_V3_POINTER,20,1,1);
    desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_CLIP);
    desk_put32(m.data+28,30); desk_put32(m.data+32,20);
    assert(!desk_v3_receive(&d,root,&m));
    assert(route_count==6 && (route_calls[5].flags&CIUKI_INPUT_LEASE_CLIP));
    msg(&m,DESK_V3_POINTER,20,1,1); desk_put32(m.data+16,DESK_V3_CAPTURE);
    assert(!desk_v3_receive(&d,root,&m));
    assert(route_count==7 && !(route_calls[6].flags&CIUKI_INPUT_LEASE_CLIP));
    desk_lease_route_tick(&d); assert(route_count==7);
    cleanup();
    puts("PASS fx-mouseaccel live lease settings: each threshold/level and atomic SPI tuple renew once; unchanged and rejected tuples do not renew");
}
/* q3vid (T23 a92b2aa0): Quake III's vid_restart to 512x384 left the pointer
 * at the desktop's centre, outside the leased screen, where a click activated
 * the desktop and revoked the lease while the renderer opened; and the kernel
 * route, once refused (EBUSY), was never asked again for the whole game.
 * The leased mode is the screen: the pointer is confined to it at the grant,
 * on motion and on SetCursorPos; the route's screen is that mode; a refusal
 * is retried once a second and a new lease generation arms again. */
static void q3vid_lease_screen_test(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0); desk_focus(&d,a); flush();
    struct desk_box box;
    d.mouse_x=700; d.mouse_y=500; assert(!desk_lease_screen(&d,&box));
    d.v3_lease=lease; request_lease(root,1); assert(d.v3_lease_state==1);
    assert(desk_lease_screen(&d,&box) && box.x==0 && box.y==0 && box.w==320 && box.h==200);
    assert(d.mouse_x==319 && d.mouse_y==199);                          /* confined at the grant */
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=250,.value2=180}; desk_input(&d,&e);
    assert(d.mouse_x==319 && d.mouse_y==199);                          /* motion cannot leave it */
    e.value=-100; e.value2=-50; desk_input(&d,&e); assert(d.mouse_x==219 && d.mouse_y==149);
    struct ciuki_message m; msg(&m,DESK_V3_WARP,8,1,1);                /* SetCursorPos far outside */
    desk_put32(m.data+16,600); desk_put32(m.data+20,500); assert(!desk_v3_receive(&d,root,&m));
    assert(d.mouse_x<320 && d.mouse_y<200);
    /* The kernel route: refused (EBUSY), asked again after a second, armed
     * on the leased screen; a new lease generation arms it again. */
    d.now_ns=5000000000ull;
    d.lease_route=fake_lease_route; route_count=0; route_error=-EBUSY;
    msg(&m,DESK_V3_POINTER,20,1,1); desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_RELATIVE|DESK_V3_HIDDEN);
    assert(!desk_v3_receive(&d,root,&m));
    desk_lease_route_tick(&d); desk_lease_route_tick(&d); assert(route_count==1);
    assert(!strcmp(desk_lease_route_state(&d),"refused:-16"));
    route_error=0; d.now_ns+=500000000ull; desk_lease_route_tick(&d); assert(route_count==1);
    d.now_ns+=600000000ull; desk_lease_route_tick(&d);
    assert(route_count==2 && (route_calls[1].flags&CIUKI_INPUT_LEASE_ARM) && route_calls[1].width==320 &&
           route_calls[1].height==200 && route_calls[1].x<320 && route_calls[1].y<200);
    assert(!strcmp(desk_lease_route_state(&d),"armed"));
    desk_lease_route_tick(&d); assert(route_count==2);
    d.v3_lease_generation++;                                           /* revoke + regrant between two turns */
    desk_lease_route_tick(&d); assert(route_count==3 && (route_calls[2].flags&CIUKI_INPUT_LEASE_ARM));
    desk_lease_route_tick(&d); assert(route_count==3);
    /* The revoke frees the pointer: the whole desktop again. */
    desk_v3_revoke(&d); assert(!d.v3_lease_state && !desk_lease_screen(&d,&box));
    e.value=400; e.value2=300; desk_input(&d,&e); assert(d.mouse_x>320 && d.mouse_y>200);
    d.clients[a].v3_lease_wanted=0; route_error=0; cleanup();
    puts("PASS q3vid: the leased mode is the pointer's screen (grant, motion, SetCursorPos); route on that screen, refusal retried each second, re-armed for a new lease");
}
/* fx-phantomclick: the route is not armed while a button message of the
 * holder is still on its way over the desktop's channel (the kernel's next
 * transition would overtake it), and a kernel refusal for an unread button
 * record (-EAGAIN) is retried on the next turn instead of being remembered as
 * a refusal. Every interactive session desktop binds the route. */
static void lease_route_race_test(void)
{
    struct ciuki_message m;
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0); desk_focus(&d,a); flush();
    d.lease_route=fake_lease_route; route_count=0; route_error=0;
    d.v3_lease=lease; request_lease(root,1); assert(d.v3_lease_state==1);
    msg(&m,DESK_V3_POINTER,20,1,1); desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_RELATIVE);
    assert(!desk_v3_receive(&d,root,&m));
    /* A press waits in the transmit slots (the channel is full or not flushed yet). */
    fake_block=1;
    struct ciuki_input_event press={.type=CIUKI_INPUT_BUTTON,.code=1,.value=1};
    desk_event_message(&m,DESK_BUTTON,&press); desk_queue(&d,a,&m);
    assert(desk_client_button_pending(&d,a));
    for (int k=0;k<5;k++) desk_lease_route_tick(&d);
    assert(!route_count && !d.lease_route_arms);                      /* no arm while the press is queued */
    fake_block=0; for (int n=0;n<4;n++) flush();
    assert(!desk_client_button_pending(&d,a));
    desk_lease_route_tick(&d);
    assert(route_count==1 && (route_calls[0].flags&CIUKI_INPUT_LEASE_ARM) && d.lease_route_arms==1);
    cleanup();
    /* The same wait behind a slow client's overflow. */
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); desk_focus(&d,a); flush();
    d.lease_route=fake_lease_route; route_count=0; route_error=0;
    d.v3_lease=lease; request_lease(root,1);
    msg(&m,DESK_V3_POINTER,20,1,1); desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_RELATIVE); assert(!desk_v3_receive(&d,root,&m));
    flush(); fake_block=1; d.now_ns=1000000000ull;
    for (unsigned k=0;k<DESK_TX_MAX;k++) { struct ciuki_input_event w={.type=CIUKI_INPUT_WHEEL,.value=1}; desk_event_message(&m,DESK_MOTION,&w); desk_queue(&d,a,&m); }
    desk_event_message(&m,DESK_BUTTON,&press); desk_queue(&d,a,&m);
    assert(d.clients[root].v3_over_count==1 && desk_client_button_pending(&d,a));
    desk_lease_route_tick(&d); assert(!route_count);
    fake_block=0; for (int n=0;n<8;n++) flush();
    desk_lease_route_tick(&d); assert(route_count==1);
    cleanup();
    /* The kernel still holds an unread button record: asked again next turn, no refusal remembered. */
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); desk_focus(&d,a); flush();
    d.lease_route=fake_lease_route; route_count=0; route_error=-EAGAIN;
    d.v3_lease=lease; request_lease(root,1);
    msg(&m,DESK_V3_POINTER,20,1,1); desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_RELATIVE); assert(!desk_v3_receive(&d,root,&m));
    for (int k=0;k<3;k++) desk_lease_route_tick(&d);
    assert(route_count==3 && !d.lease_route_errors && d.lease_route && !d.lease_route_arms);
    route_error=0; desk_lease_route_tick(&d);
    assert(route_count==4 && (route_calls[3].flags&CIUKI_INPUT_LEASE_ARM) && d.lease_route_arms==1 && !d.lease_route_errors);
    cleanup();
    /* The binding: the logon session and the interim desktop alike; never the test modes. */
    assert(desk_lease_route_session(0,0,0));
    assert(!desk_lease_route_session(1,0,0) && !desk_lease_route_session(0,1,0) && !desk_lease_route_session(0,0,2));
    puts("PASS fx-phantomclick desktop route: no arm while a button message waits, kernel EAGAIN retried, route bound for every interactive session");
}
/* fx-scperf round 3 (lead decision 1): a full-screen program that neither
 * captures the pointer nor uses DirectInput (StarCraft, trial upd12r:
 * route=no-pointer-window) gets the kernel route when its focused window
 * covers the leased screen and nothing is stacked above it there: the arm
 * carries COVER and the window's V3 id, the window's own pointer state
 * (capture, relative, clip) renews it without changing its kind, and
 * anything that would make desk_hit find another target (a smaller focused
 * window, a window above, the bar above) ends it with a reason. */
static void lease_flags(int root, unsigned id, unsigned flags);
static void scperf_cover_route_test(void)
{
    struct ciuki_message m;
    setup(); int root=peer(10,42), g=create_at(root,20,1,DESK_V3_POPUP,0,0,320,200); desk_focus(&d,g); flush();
    d.lease_route=fake_lease_route; route_count=0; route_error=0;
    d.v3_lease=lease; request_lease(root,1); assert(d.v3_lease_state==1 && d.v3_lease_pid==42);
    struct desk_box box=desk_content(&d.clients[g]); assert(box.x==0 && box.y==0 && box.w==320 && box.h==200);
    /* The bar stays below the exclusive application, including when its
     * requested mode is smaller than the desktop (fx-fglock). */
    assert(!desk_taskbar_above(&d,g));
    desk_lease_route_tick(&d);
    assert(route_count==1 && (route_calls[0].flags&CIUKI_INPUT_LEASE_ARM) && (route_calls[0].flags&CIUKI_INPUT_LEASE_COVER) &&
           !(route_calls[0].flags&(CIUKI_INPUT_LEASE_RELATIVE|CIUKI_INPUT_LEASE_CLIP)) && route_calls[0].holder==42 &&
           route_calls[0].window==d.clients[g].v3_id && route_calls[0].window==1 &&
           route_calls[0].width==320 && route_calls[0].height==200 && !route_calls[0].origin_x && !route_calls[0].origin_y &&
           route_calls[0].scale==1 && d.lease_route_arms==1);
    assert(!strcmp(desk_lease_route_state(&d),"armed-cover"));
    desk_lease_route_tick(&d); desk_lease_route_tick(&d); assert(route_count==1);      /* armed: no call per turn */
    /* SetCapture and DirectInput's relative mode on the covering window:
     * a renewal, still COVER; ReleaseCapture: COVER without RELATIVE. */
    msg(&m,DESK_V3_POINTER,20,1,1); desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_RELATIVE); assert(!desk_v3_receive(&d,root,&m));
    desk_lease_route_tick(&d);
    assert(route_count==2 && (route_calls[1].flags&CIUKI_INPUT_LEASE_COVER) && (route_calls[1].flags&CIUKI_INPUT_LEASE_RELATIVE) &&
           route_calls[1].window==1 && d.lease_route_arms==1);
    msg(&m,DESK_V3_POINTER,20,1,1); desk_put32(m.data+16,0); assert(!desk_v3_receive(&d,root,&m));
    assert(!d.v3_pointer_window);
    desk_lease_route_tick(&d);
    assert(route_count==3 && (route_calls[2].flags&CIUKI_INPUT_LEASE_COVER) && !(route_calls[2].flags&CIUKI_INPUT_LEASE_RELATIVE));
    /* A smaller window above the drawable is now composed in the held mode:
     * the exclusive route ends and ordinary desktop input serves it. */
    int dialog=create(root,21,2,1,DESK_V3_POPUP,0); desk_focus(&d,dialog);
    assert(d.v3_lease_state==1 && d.focus==dialog);
    desk_lease_route_tick(&d);
    assert(route_count==4 && !(route_calls[3].flags&CIUKI_INPUT_LEASE_ARM));
    const char *why=desk_lease_route_state(&d);
    assert(d.v3_lease_composed && !strcmp(why,"no-lease"));
    /* Focus back on the covering window, but the dialog stays above it (a
     * topmost tool window of the program): covered. */
    desk_focus(&d,g);
    msg(&m,DESK_V3_PLACE,28,2,1); m.sender_pid=42;
    desk_put32(m.data+16,40); desk_put32(m.data+20,40); desk_put32(m.data+24,200); desk_put32(m.data+28,100);
    desk_put32(m.data+32,1); desk_put32(m.data+36,0); desk_put32(m.data+40,DESK_V3_POPUP|DESK_V3_TOPMOST);
    assert(!desk_v3_receive(&d,root,&m));
    assert(desk_layer_above(&d.clients[dialog],&d.clients[g]));
    desk_lease_route_tick(&d);
    assert(route_count==4 && d.v3_lease_composed && !strcmp(desk_lease_route_state(&d),"no-lease"));
    /* Gone: the covering window is the target again, a new arm. */
    desk_drop_client(&d,dialog); desk_focus(&d,g);
    route_count=0; desk_lease_route_tick(&d);
    assert(route_count==1 && (route_calls[0].flags&CIUKI_INPUT_LEASE_COVER) && route_calls[0].window==1 && d.lease_route_arms==2);
    d.clients[g].v3_lease_wanted=0; desk_v3_revoke(&d); cleanup();
    /* Another process's pre-existing topmost window stays below the
     * exclusive application and does not disarm its input route. */
    setup(); root=peer(10,42); g=create_at(root,20,1,DESK_V3_POPUP,0,0,320,200);
    int other_root=peer(11,84), other=create_at(other_root,22,1,DESK_V3_POPUP|DESK_V3_TOPMOST,10,10,100,80);
    desk_focus(&d,g); flush();
    d.lease_route=fake_lease_route; route_count=0; route_error=0;
    d.v3_lease=lease; request_lease(root,1);
    assert(d.v3_lease_state==1 && d.focus==g && !desk_layer_above(&d.clients[other],&d.clients[g]));
    desk_v3_present_update(&d);
    desk_lease_route_tick(&d);
    assert(route_count==1 && !d.v3_lease_composed && !strcmp(desk_lease_route_state(&d),"armed-cover"));
    d.clients[g].v3_lease_wanted=0; desk_v3_revoke(&d); cleanup();
    /* A capture held by another window of the program keeps the captured
     * route (no COVER), with that window's id and origin. */
    setup(); root=peer(10,42); g=create_at(root,20,1,DESK_V3_POPUP,0,0,320,200);
    int captor=create(root,21,2,1,0,0); desk_focus(&d,g); flush();
    d.lease_route=fake_lease_route; route_count=0; route_error=0;
    d.v3_lease=lease; request_lease(root,1); assert(d.v3_lease_state==1);
    msg(&m,DESK_V3_POINTER,20,2,1); desk_put32(m.data+16,DESK_V3_CAPTURE); assert(!desk_v3_receive(&d,root,&m));
    assert(d.v3_pointer_window==captor+1);
    desk_lease_route_tick(&d);
    struct desk_box cb=desk_content(&d.clients[captor]);
    assert(route_count==1 && (route_calls[0].flags&CIUKI_INPUT_LEASE_ARM) && !(route_calls[0].flags&CIUKI_INPUT_LEASE_COVER) &&
           route_calls[0].window==2 && route_calls[0].origin_x==cb.x && route_calls[0].origin_y==cb.y);
    assert(!strcmp(desk_lease_route_state(&d),"armed"));
    /* Hiding the cursor on another window does not capture it. The focused
     * covering window remains under the pointer, so its COVER route stays. */
    msg(&m,DESK_V3_POINTER,20,2,1); desk_put32(m.data+16,DESK_V3_HIDDEN); assert(!desk_v3_receive(&d,root,&m));
    desk_lease_route_tick(&d);
    assert(route_count==2 && (route_calls[1].flags&CIUKI_INPUT_LEASE_ARM) &&
           (route_calls[1].flags&CIUKI_INPUT_LEASE_COVER) && route_calls[1].window==1 &&
           !strcmp(desk_lease_route_state(&d),"armed-cover"));
    d.clients[g].v3_lease_wanted=0; desk_v3_revoke(&d); cleanup();
    /* CDS OpenGL (Quake III's shape): USER's carrier window holds the lease,
     * the mode-sized drawable takes the focus and covers the screen: the
     * route names the drawable. */
    setup(); root=peer(10,42);
    int carrier=create_size(root,21,2,1,DESK_V3_POPUP|DESK_V3_NOTASK|DESK_V3_FRAME_EXACT,0,32,32);
    int drawable=create_at(root,20,1,DESK_V3_POPUP,0,0,320,200);
    d.v3_lease=lease; desk_focus(&d,carrier); lease_flags(root,2,DESK_V3_LEASE_CARRIER);
    assert(d.v3_lease_state==1 && d.v3_lease_window==d.clients[carrier].window_id);
    d.lease_route=fake_lease_route; route_count=0; route_error=0;
    desk_lease_route_tick(&d);
    assert(!route_count && !strncmp(desk_lease_route_state(&d),"not-covering:",13));   /* the 32x32 carrier has the focus */
    desk_focus(&d,drawable); assert(d.v3_lease_state==1 && !d.v3_lease_carrier); flush();
    desk_lease_route_tick(&d);
    assert(route_count==1 && (route_calls[0].flags&CIUKI_INPUT_LEASE_COVER) && route_calls[0].window==d.clients[drawable].v3_id &&
           route_calls[0].window==1 && !route_calls[0].origin_x && !route_calls[0].origin_y && route_calls[0].width==320);
    d.clients[carrier].v3_lease_wanted=0; desk_v3_revoke(&d); cleanup();
    puts("PASS fx-scperf round 3 desktop: COVER route for the focused full-screen window without capture, renewals keep it, smaller/covered/other-captor cases, CDS drawable");
}
/* fx-scperf round 3: while the screen is leased a client the last poll found
 * quiet is not read; that poll is its drain proof for the PING verdict (an
 * empty queue at the poll's start time), exactly as an EAGAIN at that time. */
static int ping_receive(int fd,struct ciuki_message *m,uint32_t flags);
static unsigned ping_at,ping_count;
static void scperf_receive_skip_test(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0);
    desk_heartbeat(&d,1000000000ull); flush();
    assert(d.clients[a].ping_pending && !d.clients[a].ping_queued && d.clients[a].ping_sent_ns==1000000000ull);
    assert(!desk_receive_skip(&d,root,2000000000ull));                  /* never received: read it */
    ping_at=0; ping_count=0; d.now_ns=2000000000ull; desk_receive_turn(&d,root,ping_receive);
    assert(d.clients[root].rx_tracked && d.clients[root].rx_empty_ns==2000000000ull);
    assert(!desk_receive_skip(&d,a,3000000000ull));                     /* a window of the transport: only flushed */
    assert(!desk_receive_skip(&d,-1,0) && !desk_receive_skip(&d,DESK_CLIENTS,0));
    assert(desk_receive_skip(&d,root,5500000000ull) && d.clients[root].rx_empty_ns==5500000000ull);
    desk_heartbeat(&d,6500000000ull); assert(!d.clients[a].unresponsive);   /* empty before the 5 s: no verdict */
    assert(desk_receive_skip(&d,root,6200000000ull));
    desk_heartbeat(&d,6500000000ull); assert(d.clients[a].unresponsive);    /* empty after it: the PING expired */
    /* A turn that stopped on the 16-message budget (no EAGAIN) must read again. */
    d.clients[root].rx_empty_ns=0; assert(!desk_receive_skip(&d,root,7000000000ull));
    cleanup();
    /* The lease record carries the desktop's turns of the sample, then resets them. */
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); desk_focus(&d,a); d.v3_lease=lease; request_lease(root,1);
    char line[400];
    (void)desk_lease_record_line(line,sizeof(line),2000000000ull,"armed-cover");
    desk_lease_turns=(struct desk_lease_turns){.turns=6,.wake_input=2,.wake_ipc=3,.wake_timer=1,.receives=9,.skipped=51,
                                               .renders_skipped=4,.busy_ns=1234000};
    int n=desk_lease_record_line(line,sizeof(line),2000000000ull,"armed-cover");
    if (!n || !strstr(line," route=armed-cover turns=6 busy_us=1234 wakes=input:2,ipc:3,timer:1,other:0 receives=9 skipped=51 renders_skipped=4\n")) {
        printf("%s",line); abort();
    }
    assert(!desk_lease_turns.turns && !desk_lease_record_line(line,sizeof(line),2000000000ull,"armed-cover"));
    /* fx-q3fps30: "other" wakes are named on a second line; none: the record is one line as before. */
    assert(!strstr(line,"lease-wakes"));
    desk_lease_turns=(struct desk_lease_turns){.turns=3,.wake_other=3,.other={[DESK_LEASE_WAKE_COMPLETION]=2,[DESK_LEASE_WAKE_NET]=1}};
    n=desk_lease_record_line(line,sizeof(line),2000000000ull,"armed-cover");
    if (!n || !strstr(line,"other:3 receives=0 skipped=0 renders_skipped=0\n[desktop] lease-wakes window_ms=2000 completion=2 mixer=0 media=0 "
                           "listen=0 spool=0 session=0 net=1 links=0 misc=0\n")) { printf("%s",line); abort(); }
    char small[260]; desk_lease_turns=(struct desk_lease_turns){.turns=3,.wake_other=3,.other={[DESK_LEASE_WAKE_MISC]=3}};
    n=desk_lease_record_line(small,sizeof(small),2000000000ull,"armed-cover");   /* no room: the first line alone, terminated */
    assert(n && (size_t)n==strlen(small) && !strstr(small,"lease-wakes") && small[n-1]=='\n');
    /* The skipped no-op frame keeps desk_redraw's outcome under a lease. */
    assert(d.v3_lease_state==1 && !desk_redraw(&d));
    d.failing_since_ns=123; d.frame_error=EIO; d.watchdog_ns=7; d.present_error=EBUSY;
    desk_lease_frame_skipped(&d);
    assert(!d.failing_since_ns && !d.frame_error && !d.watchdog_ns && !d.present_error);
    d.clients[a].v3_lease_wanted=0; desk_v3_revoke(&d); cleanup();
    puts("PASS fx-scperf round 3 desktop: a quiet client's poll is its drain proof (PING verdict), lease record with turns, wakes, receives skipped, skipped frame outcome");
}
static void input_and_lease(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0), b=create(root,21,2,1,0,0); desk_focus(&d,a); flush();
    struct ciuki_message m; msg(&m,DESK_V3_POINTER,20,1,1);
    desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_CLIP|DESK_V3_RELATIVE|DESK_V3_HIDDEN);
    desk_put32(m.data+28,30); desk_put32(m.data+32,20); assert(!desk_v3_receive(&d,root,&m));
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=123,.value2=-41,.sequence=88,.source=1};
    desk_input(&d,&e); flush(); int relative=0;
    for (unsigned k=0;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_V3_RELATIVE_EVENT) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p)); assert(p.event.value==123 && p.event.value2==-41 && p.event.sequence==88); relative++;
    }
    assert(relative==1 && d.v3_cursor_hidden);
    struct desk_box clip=d.clients[a].v3_clip; assert(desk_contains(clip,d.mouse_x,d.mouse_y));
    msg(&m,DESK_V3_WARP,8,1,1); desk_put32(m.data+16,9999); assert(!desk_v3_receive(&d,root,&m)); assert(d.mouse_x==clip.x+clip.w-1);
    unsigned before=fake_sent; desk_focus(&d,b); flush(); assert(fake_sent>before);
    /* fx-deskfocus: b is a window of the same program, so the capture, clip, relative and hidden
     * pointer stay with a (Windows keeps a thread's capture while its other windows activate);
     * the rest of this test starts from a released pointer as before. */
    assert(d.v3_pointer_window==a+1 && d.v3_cursor_hidden); desk_v3_pointer_release(&d);
    assert(!d.v3_pointer_window);
    d.v3_lease=lease; desk_focus(&d,a); request_lease(root,1); assert(d.v3_lease_state==1);
    unsigned presents=fake_presents; assert(!desk_redraw(&d) && fake_presents==presents);
    key(0x38,1); key(0x0f,1); assert(!d.v3_lease_state && revokes==1); key(0x0f,0);
    /* fx-hlvideo: committing Alt+Tab to the program's other window
     * reactivates the application (WM_ACTIVATEAPP TRUE) and regrants its
     * mode; activating its DirectDraw window afterwards changes nothing. */
    before=fake_sent; key(0x38,0); assert(d.focus==b && d.v3_lease_state==1 && leases==2); flush();
    desk_focus(&d,a); assert(d.v3_lease_state==1 && leases==2 && revokes==1); flush();
    int lease_at=-1, active_at=-1;
    for (unsigned k=before;k<fake_sent;k++) {
        if (fake_messages[k].data[1]==DESK_V3_LEASE_EVENT && desk_get32(fake_messages[k].data+16)==1) lease_at=(int)k;
        if (fake_messages[k].data[1]==DESK_V3_ACTIVATE && desk_get32(fake_messages[k].data+16)==1) active_at=(int)k;
    }
    assert(lease_at>=0 && active_at>lease_at);
    key(0x38,1); key(0x1c,1); key(0x1c,0); key(0x38,0); assert(!d.v3_lease_state); flush();
    /* Reacquire, then Ctrl+Alt+Del must revoke even when tasks is absent. */
    d.clients[a].v3_lease_wanted=0; request_lease(root,1);
    key(0x1d,1); key(0x38,1); key(0x153,1); key(0x153,0); key(0x38,0); key(0x1d,0); assert(!d.v3_lease_state);
    flush(); d.clients[a].v3_lease_wanted=0;
    cleanup();
    /* fx-smallfix: Alt+F4 on a full-screen program that holds the display lease asks the program to close
     * (CLOSE_REQUEST, which user32 posts as WM_SYSCOMMAND SC_CLOSE), whether the lease holder is focused or
     * the focus was lost to the desktop; the lease is released so the program's prompt and the End Task
     * dialog stay visible. A second Alt+F4 opens End Task at once, as without a lease. */
    for (unsigned variant=0;variant<2;variant++) {
        setup(); root=peer(10,42); a=create(root,20,1,1,0,0); d.v3_lease=lease; desk_focus(&d,a);
        request_lease(root,1); assert(d.v3_lease_state==1); flush();
        if (variant) { d.focus=-1; assert(d.v3_lease_state==1); }   /* focus lost while the lease stays */
        before=fake_sent;
        key(0x38,1); key(DU_KEY_F4,1); key(DU_KEY_F4,0); key(0x38,0); flush();
        int closes=0;
        for (unsigned k=before;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_CLOSE_REQUEST) closes++;
        assert(closes==1 && d.clients[a].closing);
        /* The program did not close (a prompt, a hang): the second Alt+F4 opens End Task, and the dialog must
         * not stay hidden under the full-screen lease. */
        d.now_ns+=1000000ull; d.clients[a].unresponsive=1; d.terminate=terminate;
        key(0x38,1); key(DU_KEY_F4,1); key(DU_KEY_F4,0); key(0x38,0); flush();
        assert(d.end_task.kind && d.end_task.window>=0 && !d.v3_lease_state);
        cleanup();
    }
    puts("PASS fx-smallfix desktop: Alt+F4 under a full-screen lease sends the close request, the second one shows End Task above a released lease");
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); d.v3_lease=lease; request_lease(root,1);
    lease_error=-EBUSY; desk_v3_revoke(&d); assert(d.v3_lease_state==2 && d.v3_lease_pid==42 && !desk_redraw(&d));
    d.now_ns+=50000000ull; lease_error=0; desk_v3_revoke(&d); assert(!d.v3_lease_state && !d.v3_lease_pid && !d.v3_lease_tuple.token); cleanup();
    /* boot38's failed restore followed by a stream of EACCES results must
     * stay bounded even when thousands of event-loop turns are ready. */
    setup();root=peer(10,42);a=create(root,20,1,1,0,0);d.v3_lease=lease;request_lease(root,1);
    lease_error=-ETIMEDOUT;
    for(unsigned retry=0;retry<5;retry++) {
        desk_v3_revoke(&d);assert(d.v3_lease_state==2 && d.v3_lease_pid==42);
        d.now_ns+=200000000ull;
    }
    lease_error=-EIO;desk_v3_revoke(&d);
    assert(d.v3_lease_state==2 && d.v3_revoke_failures==1);
    d.now_ns+=200000000ull;
    lease_error=0;desk_v3_revoke(&d);assert(!d.v3_lease_state);cleanup();
    puts("PASS fx-hlmode desktop: five preparation timeouts retain the tuple, one later EIO spends only one failure, then restore");
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); d.v3_lease=lease;
    request_lease(root,1); unsigned attempts=revoke_calls;
    lease_error=-EIO; desk_v3_revoke(&d);
    for (unsigned turn=0;turn<4000;turn++) desk_v3_revoke(&d);
    assert(revoke_calls==attempts+1 && d.v3_lease_state==2 && !desk_redraw(&d));
    d.now_ns+=50000000ull; lease_error=-EACCES; desk_v3_revoke(&d);
    for (unsigned turn=0;turn<4000;turn++) desk_v3_revoke(&d);
    assert(revoke_calls==attempts+2 && d.v3_lease_state==2);
    d.now_ns+=100000000ull; desk_v3_revoke(&d);
    assert(revoke_calls==attempts+3 && d.v3_lease_state==3 && !d.clients[a].v3_lease_wanted);
    /* A terminal restore is a real driver failure. Reporting BUSY here
     * would make USER retry a state that the desktop will never retry. */
    msg(&m,DESK_V3_LEASE,16,1,1);memset(m.data+16,0,16);
    m.sender_pid=d.clients[root].pid;assert(desk_v3_receive(&d,root,&m)==-EIO);
    assert(d.v3_lease_state==3 && revoke_calls==attempts+3);
    flush();
    int terminal=0;
    for(unsigned k=0;k<fake_sent;k++)if(fake_messages[k].data[1]==DESK_V3_RESULT &&
        desk_get32(fake_messages[k].data+16)==DESK_V3_LEASE &&
        (int32_t)desk_get32(fake_messages[k].data+20)==-EIO)terminal=1;
    assert(terminal);
    for (unsigned turn=0;turn<4000;turn++) { d.now_ns+=1000000ull; desk_v3_revoke(&d); }
    assert(revoke_calls==attempts+3 && !desk_redraw(&d));
    flush(); unsigned lost=0;
    for (unsigned k=0;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_V3_LEASE_EVENT &&
        desk_get32(fake_messages[k].data+16)==3) lost++;
    assert(lost==1); lease_error=0; cleanup();
    puts("PASS fx-hlhang: EIO then EACCES across 12000 ready turns makes three timed attempts, one lost-surface event, terminal failure keeps composition fenced");
    /* fx-q3lease3 (trial log, Half-Life upd9): Ctrl+Alt+Del revoked the lease
     * in the kernel and the secure desktop owned the console for 30 s; every
     * desktop revoke got EPERM, the old code went terminal after three
     * ("restore=failed", the program's mode forgotten) and kept failing once
     * a second. EPERM is the console's owner, not the driver: one retry per
     * second, no failure spent, the restore completes when the console
     * returns and the program can take its mode again. */
    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); d.v3_lease=lease; desk_focus(&d,a);
    request_lease(root,1); assert(d.v3_lease_state==1); flush();
    attempts=revoke_calls; lease_error=-EPERM; desk_v3_revoke(&d);
    for (unsigned turn=0;turn<30000;turn++) { d.now_ns+=1000000ull; desk_v3_revoke(&d); }
    assert(d.v3_lease_state==2 && !d.v3_revoke_failures && d.clients[a].v3_lease_wanted && !desk_redraw(&d));
    assert(revoke_calls>=attempts+29 && revoke_calls<=attempts+32);
    flush(); lost=0;
    for (unsigned k=0;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_V3_LEASE_EVENT &&
        desk_get32(fake_messages[k].data+16)==3) lost++;
    assert(lost==1);
    lease_error=0; d.now_ns+=1000000000ull; desk_v3_revoke(&d);
    assert(!d.v3_lease_state && !d.v3_lease_pid && !d.v3_lease_tuple.token);
    /* Back on the desktop the program is still the active application: a
     * new request is granted. */
    d.clients[a].v3_lease_wanted=0; request_lease(root,1); assert(d.v3_lease_state==1);
    d.clients[a].v3_lease_wanted=0; desk_v3_revoke(&d); assert(!d.v3_lease_state); flush(); cleanup();
    puts("PASS fx-q3lease3: EPERM while the secure desktop owns the console waits at 1 s without failures, restores on return, mode can be retaken");
    /* Normal exit, End Task, fault, channel loss, and window destruction
     * share authoritative cleanup; another process must acquire next. */
    for (unsigned path=0;path<5;path++) {
        setup(); root=peer(10,42); a=create(root,20,1,1,0,0); d.v3_lease=lease;
        request_lease(root,1);
        msg(&m,DESK_V3_POINTER,20,1,1);
        desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_CLIP|DESK_V3_RELATIVE|DESK_V3_HIDDEN);
        desk_put32(m.data+28,30); desk_put32(m.data+32,20);
        assert(!desk_v3_receive(&d,root,&m) && d.v3_pointer_window==a+1);
        if (path<3) desk_child_exited(&d,42,path==0 ? 0 : path==1 ? 9 : 11);
        else desk_drop_client(&d,path==3 ? root : a);
        assert(!d.v3_lease_state && !d.v3_lease_pid && !d.v3_lease_window && !d.v3_lease_carrier);
        assert(!d.v3_lease_tuple.token && !d.v3_pointer_window && !d.v3_cursor_hidden);
        desk_v3_revoke(&d); /* idempotent after death */
        int next=peer(12,84), window=create(next,22,1,1,0,0);
        desk_focus(&d,window); request_lease(next,1);
        assert(d.v3_lease_state==1 && d.v3_lease_pid==84);
        cleanup();
    }
    puts("PASS fx-t23lease: normal/kill/fault/disconnect/window close clear display, capture, clip and hidden cursor; next PID acquires");
    /* The event-loop snapshot may predate slow client work. The independent
     * watchdog's deadline starts at the live revoke time and is never reset
     * by a busy retry. A failed repaint must leave it armed. */
    setup(); root=peer(10,42); create(root,20,1,1,0,0); d.v3_lease=lease;
    d.now_ns=1000000000ull; lease_clock=5000000000ull; d.time_ns=lease_time;
    request_lease(root,1); lease_error=-EBUSY; desk_v3_revoke(&d);
    assert(d.v3_restore_started==lease_clock && d.v3_lease_state==2);
    char watchdog[160];
    assert(!desk_v3_restore_watchdog(&d,6999,watchdog,sizeof(watchdog)));
    lease_clock+=1000000000ull; lease_error=0; desk_v3_revoke(&d);
    assert(d.v3_restore_started==5000000000ull && !d.v3_lease_state);
    fake_fail_present=1; assert(desk_redraw(&d)<0 && d.v3_restoring);
    lease_clock=7000000000ull;
    assert(desk_v3_restore_watchdog(&d,7000,watchdog,sizeof(watchdog))>0);
    fake_fail_present=0; assert(!desk_redraw(&d) && !d.v3_restoring);
    d.time_ns=NULL; cleanup();
    struct ciuki_display_info info={.mode_count=3,.modes={{0x111,640,480,16,1280,1,0},{0x112,640,400,32,2560,1,0},{0x113,320,200,8,320,1,0}}};
    assert(desk_v3_mode(&info,320,200,8)==0x113); info.mode_count=2; assert(desk_v3_mode(&info,320,200,8)==0x112);
    assert(desk_v3_mode(&info,4096,200,8)==-EINVAL);
    info=(struct ciuki_display_info){.mode_count=CIUKI_DISPLAY_MAX_MODES};
    info.modes[100]=(struct ciuki_display_mode){0x160,1366,768,8,1366,1,1};
    assert(desk_v3_mode(&info,1366,768,32)==0x160);
    assert(desk_v3_mode(&info,320,200,16)==0x160);
    /* fx-ddrawfix: a scaled 320x200x8 guest takes 640x480x16, not 640x480x8 (acc-indexed-ddraw-320). */
    info=(struct ciuki_display_info){.mode_count=3,.modes={{0x101,640,480,8,640,1,0},{0x111,640,480,16,1280,1,0},{0x100,640,400,8,640,1,0}}};
    assert(desk_v3_mode(&info,320,200,8)==0x111);
    info.mode_count=1; assert(desk_v3_mode(&info,320,200,8)==0x101);
    puts("PASS v3 raw deltas, scaled clipping/warp, focus release, hotkeys, lease revocation/regrant/failure rollback");
}
/* fx-acc27 (img26 [dd8] FAIL round=59): Alt+Tab from the only, exclusive
 * full-screen task deactivates it before its lease is revoked, leaves it for
 * the desktop, and the next Alt+Tab reactivates and regrants it. With two
 * tasks the holder's deactivation also precedes the revoke in its queue. */
static int first_message(unsigned from, unsigned op, uint32_t value)
{
    for (unsigned k=from;k<fake_sent;k++)
        if (fake_messages[k].data[1]==op && desk_get32(fake_messages[k].data+16)==value) return (int)k;
    return -1;
}
static void alt_tab_leaves_lease_holder(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0); desk_focus(&d,a); flush();
    d.v3_lease=lease; request_lease(root,1); assert(d.v3_lease_state==1); flush();
    unsigned before=fake_sent, revoked=revokes, granted=leases;
    key(0x38,1); key(0x0f,1);
    assert(!d.v3_lease_state && revokes==revoked+1 && d.focus==-1 && !d.sh.switcher);
    key(0x0f,0); key(0x38,0); flush();
    assert(d.focus==-1 && !d.v3_lease_state);
    int inactive=first_message(before,DESK_V3_ACTIVATE,0), lost=first_message(before,DESK_V3_LEASE_EVENT,3);
    assert(inactive>=0 && lost>inactive);
    before=fake_sent;
    key(0x38,1); key(0x0f,1); key(0x0f,0); key(0x38,0); flush();
    assert(d.focus==a && d.v3_lease_state==1 && leases==granted+1);
    int regrant=first_message(before,DESK_V3_LEASE_EVENT,1), active=first_message(before,DESK_V3_ACTIVATE,1);
    assert(regrant>=0 && active>regrant);
    desk_v3_revoke(&d); d.clients[a].v3_lease_wanted=0; flush(); cleanup();

    setup(); root=peer(10,42); a=create(root,20,1,1,0,0); int b=create(root,21,2,1,0,0);
    desk_focus(&d,b); desk_focus(&d,a); flush();
    d.v3_lease=lease; request_lease(root,1); assert(d.v3_lease_state==1); flush();
    before=fake_sent;
    key(0x38,1); key(0x0f,1); assert(!d.v3_lease_state && d.focus==-1 && d.sh.switcher);
    key(0x0f,0); key(0x38,0); flush(); assert(d.focus==b);
    inactive=first_message(before,DESK_V3_ACTIVATE,0); lost=first_message(before,DESK_V3_LEASE_EVENT,3);
    assert(inactive>=0 && lost>inactive);
    d.clients[a].v3_lease_wanted=0; cleanup();
    puts("PASS fx-acc27 Alt+Tab deactivates a full-screen lease holder before its revoke; the only task leaves for the desktop and returns with a regrant");
}
/* fx-alttab (owner, T23 upd12q, Quake III): Alt+Tab out of a full-screen
 * program left its window on the restored desktop, an 800x600 grey square
 * (the never-painted surface of a window drawn only through the lease).
 * Windows: DirectDraw minimises a deactivated exclusive-mode window and
 * restores it on reactivation, unless DDSCL_NOWINDOWCHANGES (Wine 10.0
 * wined3d swapchain.c wined3d_swapchain_activate). The desktop applies that
 * policy with the revoke to every deactivated program that still holds or
 * wants its full-screen mode (client.c desk_v3_lease_minimize). */
static int create_at(int root, int fd, unsigned id, unsigned style, int x, int y, unsigned w, unsigned h)
{
    int i=create_size(root,fd,id,1,style,0,w,h);
    struct ciuki_message m; msg(&m,DESK_V3_PLACE,28,id,1); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,(uint32_t)x); desk_put32(m.data+20,(uint32_t)y); desk_put32(m.data+24,w); desk_put32(m.data+28,h);
    desk_put32(m.data+32,1); desk_put32(m.data+36,0); desk_put32(m.data+40,style);
    assert(!desk_v3_receive(&d,root,&m)); return i;
}
static void lease_flags(int root, unsigned id, unsigned flags)
{
    struct ciuki_message m; msg(&m,DESK_V3_LEASE,16,id,1); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,flags); desk_put32(m.data+20,flags ? 320 : 0); desk_put32(m.data+24,flags ? 200 : 0);
    desk_put32(m.data+28,flags ? 8 : 0);   /* a release (0) carries no mode */
    check_packet(&m,1,NULL); assert(!desk_v3_receive(&d,root,&m));
}
/* The first OP for window ID after FROM (state word at OFFSET equal to VALUE), or -1. */
static int window_message(unsigned from, unsigned op, unsigned id, unsigned offset, uint32_t value)
{
    for (unsigned k=from;k<fake_sent;k++)
        if (fake_messages[k].data[1]==op && desk_get32(fake_messages[k].data+8)==id &&
            desk_get32(fake_messages[k].data+offset)==value) return (int)k;
    return -1;
}
#define CONFIGURE_STATE 40u   /* CONFIGURE's state word: w,h,scale,serial,x,y,state,style after the 16-byte header */
static void switch_to(int target)
{
    key(0x38,1); key(0x0f,1);
    assert(d.sh.switcher);
    for (unsigned tabs=0; d.sh.switch_list[d.sh.switch_pick]!=target; tabs++) {
        assert(tabs<(unsigned)d.sh.switch_count); key(0x0f,0); key(0x0f,1);
    }
    key(0x0f,0); key(0x38,0);
}
static uint32_t screen_at(int x, int y)
{
    d.now_ns+=DESK_FRAME_NS; assert(!desk_redraw(&d));
    return ((const uint32_t *)d.pixels)[y*800+x]&0xffffffu;
}
static void alttab_minimises_full_screen(void)
{
    /* 1. Quake III's shape: ChangeDisplaySettings(CDS_FULLSCREEN) through
     * USER's carrier (a NOTASK popup), the drawable a 320x200 popup at the
     * origin, the console a captioned window; another program is running. */
    setup(); int q3=peer(10,42), other=peer(11,84);
    int notepad=create(other,30,9,1,0,0);
    int console=create(q3,22,3,1,0,0);
    int carrier=create_size(q3,21,2,1,DESK_V3_POPUP|DESK_V3_NOTASK|DESK_V3_FRAME_EXACT,0,32,32);
    int game=create_at(q3,20,1,DESK_V3_POPUP,0,0,320,200);
    d.v3_lease=lease; desk_focus(&d,carrier); lease_flags(q3,2,DESK_V3_LEASE_CARRIER);
    assert(d.v3_lease_state==1 && d.v3_lease_carrier==d.clients[carrier].window_id && !d.clients[carrier].v3_lease_keep);
    desk_focus(&d,game); assert(d.v3_lease_state==1 && !d.v3_lease_carrier); flush();
    unsigned before=fake_sent, revoked=revokes, granted=leases;
    key(0x38,1); key(0x0f,1);
    assert(d.sh.switcher && d.focus==-1 && !d.v3_lease_state && revokes==revoked+1);
    assert(d.clients[game].minimized==1 && d.clients[game].v3_lease_minimized && desk_task_visible(&d.clients[game]));
    assert(!d.clients[carrier].minimized && !d.clients[console].minimized && !d.clients[notepad].minimized);
    assert(!desk_scene_visible(&d,&d.clients[game]));
    for (unsigned tabs=0; d.sh.switch_list[d.sh.switch_pick]!=notepad; tabs++) {
        assert(tabs<(unsigned)d.sh.switch_count); key(0x0f,0); key(0x0f,1);
    }
    key(0x0f,0); key(0x38,0); flush();
    assert(d.focus==notepad && !d.v3_lease_state && d.clients[game].minimized==1 && leases==granted);
    /* Windows order: deactivation, the loss of the mode, then the minimise. */
    int inactive=window_message(before,DESK_V3_ACTIVATE,1,16,0), lost=window_message(before,DESK_V3_LEASE_EVENT,2,16,3);
    int iconic=window_message(before,DESK_CONFIGURE,1,CONFIGURE_STATE,1);
    assert(inactive>=0 && lost>inactive && iconic>lost);
    /* No grey square: the restored desktop shows what is behind the game,
     * while a shown never-painted surface (notepad's) is composed as is. */
    struct desk_box nb=desk_content(&d.clients[notepad]);
    assert(screen_at(nb.x+nb.w/2,nb.y+nb.h/2)==0x7498b0 && screen_at(60,120)!=0x7498b0);
    /* The taskbar button gives it back: restored, activated, the mode regranted to the carrier's app. */
    before=fake_sent; desk_minimize(&d,game); flush();
    assert(d.focus==game && !d.clients[game].minimized && !d.clients[game].v3_lease_minimized);
    assert(d.v3_lease_state==1 && leases==granted+1 && d.v3_lease_window==d.clients[carrier].window_id);
    int regrant=window_message(before,DESK_V3_LEASE_EVENT,2,16,1), active=window_message(before,DESK_V3_ACTIVATE,1,16,1);
    int restored=window_message(before,DESK_CONFIGURE,1,CONFIGURE_STATE,0);
    assert(regrant>=0 && active>regrant && restored>=0);
    puts("PASS fx-alttab CDS (Quake III): Alt+Tab deactivates, revokes, then minimises the drawable (taskbar button kept, carrier and console untouched); no grey square; the taskbar button restores it and regrants");

    /* 2. Alt+Tab back to the game itself, and Esc in the switcher. */
    granted=leases; switch_to(game); flush();
    assert(d.focus==game && !d.clients[game].minimized && d.v3_lease_state==1 && leases==granted+1);
    key(0x38,1); key(0x0f,1); assert(d.clients[game].minimized==1 && !d.v3_lease_state);
    key(0x01,1); key(0x01,0); key(0x0f,0); key(0x38,0); flush();
    assert(d.focus==game && !d.clients[game].minimized && d.v3_lease_state==1 && leases==granted+2);
    /* 3. Activation inside the application keeps the lease and the window. */
    desk_focus(&d,console); assert(d.v3_lease_state==1 && !d.clients[game].minimized);
    desk_focus(&d,game); assert(d.v3_lease_state==1 && !d.clients[game].minimized);
    /* 4. Leaving for another program, then coming back through another of the
     * game's windows (its console): the grant restores the game's window. */
    desk_focus(&d,notepad); assert(!d.v3_lease_state && d.clients[game].minimized==1);
    before=fake_sent; desk_focus(&d,console); flush();
    assert(d.focus==console && d.v3_lease_state==1 && !d.clients[game].minimized && !d.clients[game].v3_lease_minimized);
    assert(window_message(before,DESK_CONFIGURE,1,CONFIGURE_STATE,0)>=0);
    desk_focus(&d,game);
    /* 5. The Start menu (Ctrl+Esc) belongs to the taskbar: it deactivates the
     * game as Alt+Tab does; closing it leaves the game on the taskbar. */
    key(0x1d,1); key(0x01,1); key(0x01,0); key(0x1d,0);
    assert(d.sh.levels && d.focus==-1 && !d.v3_lease_state && d.clients[game].minimized==1);
    key(0x01,1); key(0x01,0); assert(!d.sh.levels && d.clients[game].minimized==1 && !d.v3_lease_state);
    desk_minimize(&d,game); assert(d.focus==game && d.v3_lease_state==1);
    /* 6. A revoke without a focus change (Ctrl+Alt+Del, a notice) leaves the
     * window to the next activation change: Close Program taking the focus. */
    desk_v3_revoke(&d); assert(!d.v3_lease_state && !d.clients[game].minimized && d.focus==game);
    desk_focus(&d,notepad); assert(d.clients[game].minimized==1);
    /* 6b. A program that asks for its mode again itself after activation
     * came back through another of its windows (GLQuake's AppActivate,
     * ChangeDisplaySettings again) gets its minimised windows back too. */
    desk_minimize(&d,game); assert(d.v3_lease_state==1);
    desk_focus(&d,notepad); assert(d.clients[game].minimized==1);
    lease_flags(q3,2,0); assert(!d.clients[carrier].v3_lease_wanted);   /* CDS(NULL) on deactivation */
    desk_focus(&d,console); assert(!d.v3_lease_state && d.clients[game].minimized==1);
    lease_flags(q3,2,DESK_V3_LEASE_CARRIER);
    assert(d.v3_lease_state==1 && !d.clients[game].minimized && !d.clients[game].v3_lease_minimized);
    desk_focus(&d,game);
    /* 7. A program whose mode failed runs composed: nothing to minimise. */
    desk_v3_lease_failed(&d,-EIO); assert(!d.v3_lease_state && !d.clients[carrier].v3_lease_wanted);
    desk_focus(&d,notepad); assert(!d.clients[game].minimized);
    d.clients[carrier].v3_lease_wanted=0; flush(); cleanup();
    puts("PASS fx-alttab return paths: Alt+Tab to the game and Esc restore and regrant; same-application activation keeps both; reactivation through the console restores the window; Start menu deactivates; Close Program after a revoke minimises; a program retaking its mode gets its window back; a failed mode is left composed");

    /* 8. DirectDraw (StarCraft, Worms): the exclusive window leases the mode
     * itself; it is minimised wherever it lies. DDSCL_NOWINDOWCHANGES
     * (KEEP_WINDOW) leaves the window to the program. */
    for (unsigned keep=0;keep<2;keep++) {
        setup(); int dd=peer(10,84), shell_app=peer(11,42);
        int writer=create(shell_app,30,9,1,0,0);
        int coop=create(dd,20,1,1,DESK_V3_OVERLAPPED,0);
        desk_focus(&d,coop); d.v3_lease=lease; lease_flags(dd,1,1u|(keep ? DESK_V3_LEASE_KEEP_WINDOW : 0u));
        assert(d.v3_lease_state==1 && d.clients[coop].v3_lease_keep==keep); flush();
        before=fake_sent; key(0x38,1); key(0x0f,1);
        assert(!d.v3_lease_state && d.clients[coop].minimized==(keep ? 0 : 1) && !d.clients[writer].minimized);
        key(0x0f,0); key(0x38,0); flush(); assert(d.focus==writer);
        assert((window_message(before,DESK_CONFIGURE,1,CONFIGURE_STATE,1)>=0)==!keep);
        if (!keep) { desk_minimize(&d,coop); assert(d.focus==coop && d.v3_lease_state==1 && !d.clients[coop].minimized); }
        else { desk_focus(&d,coop); assert(d.v3_lease_state==1); }
        d.clients[coop].v3_lease_wanted=0; desk_v3_revoke(&d); flush(); cleanup();
    }
    /* 9. Round 2, Worms Armageddon with fx-wormsplay: the cooperative window
     * is a popup of the desktop's size until SetDisplayMode places it at
     * 0,0 with the mode's size. The minimise keeps that rectangle and the
     * taskbar button restores it there, the mode's rectangle, not the
     * desktop's (Wine 10.0 wined3d_swapchain_activate: the output's origin,
     * the back buffer's size); no grey square while it is away. */
    {
        setup(); int dd=peer(10,84), shell_app=peer(11,42);
        int writer=create(shell_app,30,9,1,0,0);
        int wa=create_at(dd,20,1,DESK_V3_POPUP,0,0,800,600);
        desk_focus(&d,wa); d.v3_lease=lease; lease_flags(dd,1,1u);
        assert(d.v3_lease_state==1);
        struct ciuki_message m; msg(&m,DESK_V3_PLACE,28,1,1); m.sender_pid=d.clients[dd].pid;
        desk_put32(m.data+16,0); desk_put32(m.data+20,0); desk_put32(m.data+24,320); desk_put32(m.data+28,200);
        desk_put32(m.data+32,1); desk_put32(m.data+36,0); desk_put32(m.data+40,DESK_V3_POPUP);
        assert(!desk_v3_receive(&d,dd,&m)); flush();
        struct desk_box b=desk_content(&d.clients[wa]);
        assert(b.x==0 && b.y==0 && b.w==320 && b.h==200);
        before=fake_sent; key(0x38,1); key(0x0f,1);
        assert(!d.v3_lease_state && d.clients[wa].minimized==1);
        key(0x0f,0); key(0x38,0); flush(); assert(d.focus==writer);
        int iconic=window_message(before,DESK_CONFIGURE,1,CONFIGURE_STATE,1); assert(iconic>=0);
        b=desk_content(&d.clients[wa]); assert(b.x==0 && b.y==0 && b.w==320 && b.h==200);
        assert(!desk_scene_visible(&d,&d.clients[wa]) && screen_at(60,120)!=0x7498b0);
        before=fake_sent; granted=leases; desk_minimize(&d,wa); flush();
        assert(d.focus==wa && !d.clients[wa].minimized && d.v3_lease_state==1 && leases==granted+1);
        int restored=window_message(before,DESK_CONFIGURE,1,CONFIGURE_STATE,0); assert(restored>=0);
        const uint8_t *cf=fake_messages[restored].data;   /* w,h,scale,serial,x,y after the header */
        assert(desk_get32(cf+16)==320 && desk_get32(cf+20)==200 && desk_get32(cf+32)==0 && desk_get32(cf+36)==0);
        d.clients[wa].v3_lease_wanted=0; desk_v3_revoke(&d); flush(); cleanup();
    }
    /* The bit rides on a request only (a lone or release bit is malformed). */
    {
        struct ciuki_message m; struct desk_packet p;
        unsigned bad[]={DESK_V3_LEASE_KEEP_WINDOW,DESK_V3_LEASE_CDS,DESK_V3_LEASE_KEEP_WINDOW|3u,
            16u|1u,DESK_V3_LEASE_CDS|DESK_V3_LEASE_CARRIER,DESK_V3_LEASE_CDS|DESK_V3_LEASE_BORROW};
        for (unsigned k=0;k<sizeof(bad)/sizeof(*bad);k++) {
            msg(&m,DESK_V3_LEASE,16,1,1); desk_put32(m.data+16,bad[k]);
            desk_put32(m.data+20,320); desk_put32(m.data+24,200); desk_put32(m.data+28,8);
            assert(!desk_parse(&m,1,NULL,&p));
        }
        msg(&m,DESK_V3_LEASE,16,1,1); desk_put32(m.data+16,DESK_V3_LEASE_CARRIER|DESK_V3_LEASE_KEEP_WINDOW);
        desk_put32(m.data+20,320); desk_put32(m.data+24,200); desk_put32(m.data+28,8);
        assert(desk_parse(&m,1,NULL,&p) && (p.flags&DESK_V3_LEASE_ACTION)==DESK_V3_LEASE_CARRIER);
        desk_put32(m.data+16,DESK_V3_LEASE_BORROW);
        assert(desk_parse(&m,1,NULL,&p) && p.flags==DESK_V3_LEASE_BORROW);
        desk_put32(m.data+16,1u|DESK_V3_LEASE_CDS|DESK_V3_LEASE_KEEP_WINDOW);
        assert(desk_parse(&m,1,NULL,&p) && p.flags==(1u|DESK_V3_LEASE_CDS|DESK_V3_LEASE_KEEP_WINDOW));
    }
    puts("PASS fx-alttab DirectDraw: the exclusive window is minimised on deactivation and restored by its button with the regrant; DDSCL_NOWINDOWCHANGES keeps it; KEEP_WINDOW only on a request");
    puts("PASS fx-alttab round 2 Worms: the desktop-sized window placed at 0,0 320x200 by its mode keeps that rectangle while minimised (no grey square) and is restored there with the regrant");
}
/* fx-userr7 7/21: opposite UI-thread identity is carried by the desktop,
 * and exact captionless widths do not imply sizing capability. */
static void userr7_protocol(void)
{
    setup(); int ra=peer(10,42), a=create(ra,20,1,1,0,0);
    int rb=peer(11,43), b=create(rb,21,2,1,0,0);
    struct ciuki_message m; struct desk_packet p;
    msg(&m,DESK_V3_WIN32_HWND,8,1,1); desk_put32(m.data+16,101); desk_put32(m.data+20,111);
    assert(!desk_v3_receive(&d,ra,&m));
    msg(&m,DESK_V3_WIN32_HWND,8,2,1); m.sender_pid=43;
    desk_put32(m.data+16,202); desk_put32(m.data+20,222);
    assert(!desk_v3_receive(&d,rb,&m));
    desk_focus(&d,a); flush(); unsigned before=fake_sent;
    desk_focus(&d,b); flush(); unsigned old=0,next=0;
    for(unsigned i=before;i<fake_sent;i++) {
        assert(desk_parse(&fake_messages[i],0,NULL,&p));
        if(p.opcode!=DESK_V3_ACTIVATE) continue;
        if(p.window_id==1 && !p.focused) { assert(p.index==222); old++; }
        if(p.window_id==2 && p.focused) { assert(p.index==111); next++; }
    }
    assert(old==1 && next==1);
    desk_v3_message(&m,DESK_V3_ACTIVATE,12,0,1,1); desk_put32(m.data+24,9876);
    assert(desk_parse(&m,0,NULL,&p) && p.index==9876 && !desk_parse(&m,1,NULL,&p));
    desk_v3_message(&m,DESK_V3_ACTIVATE,8,0,1,1);
    assert(desk_parse(&m,0,NULL,&p) && !p.index);
    cleanup();
    setup(); int root=peer(10,42);
    for(unsigned width=1;width<=6;width++) {
        unsigned style=DESK_V3_POPUP|DESK_V3_FRAME_EXACT|(width<<DESK_V3_FRAME_SHIFT);
        if(width==3) style|=DESK_V3_SIZING;
        int i=create(root,20+(int)width,width,1,style,0);
        struct desk_client *c=&d.clients[i]; struct desk_box f=c->frame, content=desk_content(c);
        assert(content.x==f.x+(int)width && content.y==f.y+(int)width && f.w==content.w+2*(int)width);
        assert(!!desk_resize_hit(c,f.x,f.y+f.h/2)==(width==3));
        if(width==3) {
            desk_resize(&d,i,(struct desk_box){f.x,f.y,f.w+30,f.h+10});
            content=desk_content(c); assert(content.w==230 && content.h==110);
        }
    }
    cleanup(); puts("PASS fx-userr7 desktop opposite UI threads, exact popup frame widths and independent sizing");
}
static int uninstall_probe(const char *path)
{ return !strcmp(path,"C:\\WINDOWS\\SYSTEM\\MsiExec.exe") || !strcmp(path,"C:\\WINDOWS\\RunDll32.exe"); }
static void links(void)
{
    static struct desk_launch_record r={.label="Game",.target="C:\\Games\\A game.exe",.arguments="-data \"A B\"",.directory="C:\\Games",.icon="C:\\Games\\icon.ico",.show=3,.icon_index=-2}, out;
    static uint8_t bytes[DESK_LINK_BYTES]; unsigned n=desk_link_encode(&r,bytes,sizeof(bytes)); assert(n && desk_link_decode(bytes,n,&out)); assert(!memcmp(&r,&out,sizeof(r)));
    assert(!desk_link_decode(bytes,n-1,&out));
    desk_put32(bytes+36,0x0641); assert(desk_link_decode(bytes,n,&out) && out.hotkey==0x0641);
    desk_put32(bytes+36,0x0600); assert(!desk_link_decode(bytes,n,&out)); /* modifier without key */
    desk_put32(bytes+36,0x10041); assert(desk_link_decode(bytes,n,&out) && out.hotkey==0x0041 && out.console==1); /* upper word = console mode */
    desk_put32(bytes+36,0x30041); assert(!desk_link_decode(bytes,n,&out)); /* console mode out of range */
    desk_put32(bytes+36,0x40041); assert(!desk_link_decode(bytes,n,&out)); /* bit 18 and above reserved */
    desk_put32(bytes+36,0); desk_put32(bytes+16,0xffffffff); assert(!desk_link_decode(bytes,n,&out));
    assert(desk_uninstall_command("\"C:\\Program Files\\Game\\uninstall.exe\" /remove \"A B\"",&out));
    assert(!strcmp(out.target,"C:\\Program Files\\Game\\uninstall.exe") && !strcmp(out.arguments,"/remove \"A B\""));
    assert(!desk_uninstall_command("\"C:\\bad.exe /remove",&out)); assert(!desk_uninstall_command("uninstall.exe",&out)); assert(!desk_uninstall_command("C:\\Program Files\\uninstall.exe",&out));
    puts("PASS counted links retain launch metadata; malformed links and ambiguous uninstall paths fail closed");
    /* fx-inst-msi: Windows Installer's UninstallString "MsiExec.exe /X{...}"
     * and IExpress's "RunDll32 advpack.dll,..." name bare programs that
     * CreateProcess finds in the system, then the Windows directory. */
    assert(desk_uninstall_command_in("MsiExec.exe /X{C10C1000-0029-4000-8000-000000000001}",&out,uninstall_probe));
    assert(!strcmp(out.target,"C:\\WINDOWS\\SYSTEM\\MsiExec.exe") && !strcmp(out.arguments,"/X{C10C1000-0029-4000-8000-000000000001}"));
    assert(desk_uninstall_command_in("RunDll32 advpack.dll,LaunchINFSection C:\\WINDOWS\\INF\\x.inf,Uninstall",&out,uninstall_probe));
    assert(!strcmp(out.target,"C:\\WINDOWS\\RunDll32.exe") && !strcmp(out.arguments,"advpack.dll,LaunchINFSection C:\\WINDOWS\\INF\\x.inf,Uninstall"));
    assert(!desk_uninstall_command_in("uninstall.exe",&out,uninstall_probe) && !desk_uninstall_command_in("MsiExec.exe /X",&out,NULL));
    puts("PASS fx-inst-msi bare uninstall programs resolve in SYSTEM then WINDOWS only");
}
static unsigned link_stale, link_started;
static int list_links(struct desktop *p,struct desk_link_entry *out,unsigned cap)
{
    assert(p==&d && cap==DESK_LINKS);
    out[0]=(struct desk_link_entry){.launch={.label="Installed Game",.target="C:\\Games\\game.exe",.show=1},.source="/Windows/Desktop/Game.lnk",.desktop=1};
    memset(out[0].launch.arguments,'x',300); out[1]=out[0]; out[1].desktop=0; return 2;
}
static int read_link(struct desktop *p,const char *path,struct desk_launch_record *out)
{
    assert(p==&d && !strcmp(path,"/Windows/Desktop/Game.lnk"));
    if (link_stale) return -ENOENT;
    *out=d.v3_links[0].launch; return 0;
}
static int launch_link(struct desktop *p,const struct desk_launch_record *r)
{ assert(p==&d && strlen(r->arguments)==300); link_started++; return 91; }
static void shell_links(void)
{
    setup(); d.v3_links_list=list_links; d.v3_link_read=read_link; d.v3_launch=launch_link;
    desk_links_refresh(&d); assert(d.v3_link_count==2 && d.sh.icons[d.sh.icon_count-1].action==SH_ACT_WIN32_LINK);
    assert(desk_link_launch(&d,0)==91 && link_started==1); link_stale=1;
    assert(desk_link_launch(&d,0)==-ENOENT && link_started==1);
    link_stale=0; desk_internal_open(&d,DESK_INTERNAL_PROGRAMS);
    key(0x1c,1); key(0x1c,0); assert(link_started==2);
    cleanup(); puts("PASS shell link discovery, desktop icon, long launch arguments, stale source re-read");
}
static int q3_link_read(struct desktop *p,const char *source,struct desk_launch_record *out)
{
    assert(p==&d && !strcmp(source,d.v3_links[0].source));
    *out=d.v3_links[0].launch;return 0;
}
static int q3_link_launch(struct desktop *p,const struct desk_launch_record *record)
{
    assert(p==&d && !strcmp(record->target,"c:\\Q3Ademo\\quake3.exe"));
    link_started++;return 92;
}
static void q3_personal_menu(void)
{
    setup();d.v3_links=calloc(DESK_LINKS,sizeof(*d.v3_links));assert(d.v3_links);
    strcpy(d.sh.profile.programs,"/Windows/Profiles/u000003e8/Start Menu/Programs");
    d.v3_link_count=1;
    d.v3_links[0]=(struct desk_link_entry){.source="/Windows/Profiles/u000003e8/Start Menu/Programs/Quake 3 Arena Demo/quake3.lnk",
        .launch={.label="quake3",.target="c:\\Q3Ademo\\quake3.exe",.directory="c:\\Q3Ademo",.show=1}};
    d.v3_link_read=q3_link_read;d.v3_launch=q3_link_launch;
    unsigned before=link_started;
    const int keys[]={0x1d,1,0x19,0x10,0x1c,0x10,0x1c};
    key(keys[0],1);key(keys[1],1);key(keys[1],0);key(keys[0],0);
    for(unsigned k=2;k<sizeof(keys)/sizeof(*keys);k++){key(keys[k],1);key(keys[k],0);}
    assert(link_started==before+1);
    cleanup();puts("PASS fx-acc2-q3 personal Start menu Ctrl+Esc P Q Enter Q Enter targets quake3.exe");
}
static void resize_and_cursor(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0); flush();
    struct ciuki_message m; msg(&m,DESK_V3_PLACE,28,1,1);
    desk_put32(m.data+16,200); desk_put32(m.data+20,120); desk_put32(m.data+24,240); desk_put32(m.data+28,120); desk_put32(m.data+32,2);
    assert(!desk_v3_receive(&d,root,&m)); flush(); assert(d.clients[a].info.width==200 && desk_content(&d.clients[a]).w==480);
    assert(desk_redraw(&d)>=0);
    uint32_t *back=(uint32_t *)d.clients[a].pixels;
    for (unsigned y=20;y<30;y++) for (unsigned x=100;x<110;x++) back[y*200+x]=0xff00aa;
    msg(&m,DESK_DAMAGE,16,1,1); desk_put32(m.data+16,100); desk_put32(m.data+20,20); desk_put32(m.data+24,10); desk_put32(m.data+28,10);
    assert(!desk_v3_receive(&d,root,&m)); d.now_ns+=DESK_FRAME_NS; assert(desk_redraw(&d)>=0);
    uint32_t *partial=malloc(800*600*4); assert(partial); memcpy(partial,d.pixels,800*600*4);
    desk_theme_changed(&d); d.now_ns+=DESK_FRAME_NS; assert(desk_redraw(&d)>=0); assert(!memcmp(partial,d.pixels,800*600*4)); free(partial);
    fake_surface(21,240,120,0x22aa33); msg(&m,DESK_V3_RESIZE,12,1,1); m.fd_count=1; m.fds[0]=21;
    desk_put32(m.data+16,240); desk_put32(m.data+20,120); desk_put32(m.data+24,d.clients[a].resize_serial);
    assert(!desk_v3_receive(&d,root,&m)); assert(d.clients[a].surface<0 && !fake_fd_free(21) && d.clients[a].info.width==240); flush();   /* fx-bc-w32q round 4: mapped, descriptor closed */
    fake_surface(22,240,120,0); m.fds[0]=22; assert(desk_v3_receive(&d,root,&m)==-ENOENT); flush();
    fake_surface(23,32,32,0xffef5720); msg(&m,DESK_V3_CURSOR_BITMAP,12,1,1); m.fd_count=1; m.fds[0]=23;
    desk_put32(m.data+16,1); desk_put32(m.data+20,4); desk_put32(m.data+24,7); assert(!desk_v3_receive(&d,root,&m));
    msg(&m,DESK_SET_CURSOR,12,1,1); desk_put32(m.data+20,1); assert(!desk_v3_receive(&d,root,&m));
    struct desk_box b=desk_content(&d.clients[a]); d.mouse_x=b.x+40; d.mouse_y=b.y+20; desk_cursor_update(&d);
    assert(d.v3_cursor_id==1 && d.clients[a].v3_hot_x[0]==4 && d.clients[a].v3_hot_y[0]==7);
    unsigned bytes=sizeof(desk_hourglass_ani);
    fake_surface(24,256,(bytes+1023)/1024,0);
    void *file=fake_ops.map(24,PROT_READ); assert(file);
    memcpy(file,desk_hourglass_ani,bytes);
    struct ciuki_surface_info info; assert(!fake_ops.info(24,&info)); fake_ops.unmap(file,info.allocation_bytes);
    msg(&m,DESK_V3_CURSOR_FILE,12,1,1); m.fd_count=1; m.fds[0]=24;
    desk_put32(m.data+16,2); desk_put32(m.data+20,bytes); desk_put32(m.data+24,64);
    struct desk_packet packet; assert(desk_parse(&m,1,&info,&packet));
    desk_put32(m.data+24,65); assert(!desk_parse(&m,1,&info,&packet)); desk_put32(m.data+24,64);
    desk_put32(m.data+20,(1u<<20)+1); assert(!desk_parse(&m,1,&info,&packet)); desk_put32(m.data+20,bytes);
    assert(!desk_v3_receive(&d,root,&m)); assert(d.clients[a].v3_cursor_image[1]);
    struct desk_pointer_image *saved=d.clients[a].v3_cursor_image[1];
    msg(&m,DESK_SET_CURSOR,12,1,1); desk_put32(m.data+20,2); assert(!desk_v3_receive(&d,root,&m));
    desk_cursor_update(&d); desk_pointer_tick(&d); assert(d.v3_cursor_id==2 && d.pointer_next>d.now_ns);
    /* A structurally valid transport with damaged ANI keeps the live cursor. */
    fake_surface(24,256,1,0);
    msg(&m,DESK_V3_CURSOR_FILE,12,1,1); m.fd_count=1; m.fds[0]=24;
    desk_put32(m.data+16,2); desk_put32(m.data+20,64); desk_put32(m.data+24,64);
    assert(desk_v3_receive(&d,root,&m)==-EINVAL && d.clients[a].v3_cursor_image[1]==saved);
    msg(&m,DESK_SET_CURSOR,12,1,1); desk_put32(m.data+20,1); assert(!desk_v3_receive(&d,root,&m));
    desk_cursor_update(&d); desk_pointer_tick(&d); assert(!d.pointer_next);
    msg(&m,DESK_DAMAGE,16,1,1); desk_put32(m.data+24,240); desk_put32(m.data+28,120); assert(!desk_v3_receive(&d,root,&m));
    flush(); cleanup(); puts("PASS scaled placement, atomic resize acknowledgement, stale resize, custom CUR/ANI cache, 64px file transport, atomic malformed-file refusal");
}
static struct ciuki_message bridge_wire;
static unsigned bridge_sends;
static int bridge_block;
static int bridge_send(int fd,const struct ciuki_message *m,uint32_t flags)
{ assert(fd==10 && flags==DONTWAIT); if (bridge_block) { errno=EAGAIN; return -1; } bridge_wire=*m; bridge_sends++; return 0; }
static int bridge_recv(int fd,struct ciuki_message *m,uint32_t flags)
{ assert(fd==10 && flags==DONTWAIT); *m=bridge_wire; return 1; }
static void bridge(void)
{
    struct du3_connection c; struct du3_transport ops={bridge_send,bridge_recv,fake_ops.info,fake_ops.close};
    assert(!du3_connect(&c,10,&ops)); assert(bridge_sends==1 && bridge_wire.data[1]==DESK_HELLO);
    uint8_t title[8]={0}; desk_put32(title,4); memcpy(title+4,"Test",4);
    assert(du3_request(&c,DESK_SET_TITLE,1,1,title,8,-1)==1);
    uint8_t damage[16]={0}; desk_put32(damage+8,1); desk_put32(damage+12,1);
    assert(!du3_notify(&c,DESK_DAMAGE,1,1,damage,sizeof(damage)) && !desk_get32(bridge_wire.data+4) && c.request==1);
    unsigned sent=bridge_sends;
    assert(du3_notify(&c,DESK_CREATE_WINDOW,1,1,NULL,0)<0 && errno==EINVAL && bridge_sends==sent);
    assert(du3_notify(&c,DESK_DAMAGE,0,0,damage,sizeof(damage))<0 && errno==EINVAL && bridge_sends==sent);
    bridge_block=1;
    assert(du3_notify(&c,DESK_DAMAGE,1,1,damage,sizeof(damage))<0 && errno==EAGAIN && c.request==1);
    bridge_block=0;
    uint8_t menu[16]={0}; desk_put32(menu,DESK_FG_MENU); desk_put32(menu+4,1);
    assert(!du3_notify(&c,DESK_V3_FOREGROUND,0,0,menu,sizeof(menu)) && c.request==1);
    desk_put32(menu,DESK_FG_QUERY); sent=bridge_sends;
    assert(du3_notify(&c,DESK_V3_FOREGROUND,0,0,menu,sizeof(menu))<0 && errno==EINVAL && bridge_sends==sent);
    bridge_block=1; assert(!du3_request(&c,DESK_CLOSE,1,1,NULL,0,-1) && errno==EAGAIN && c.request==1); bridge_block=0;
    unsigned before=bridge_sends;
    desk_v3_message(&bridge_wire,DESK_PING,4,0,1,1); desk_put32(bridge_wire.data+16,99);
    struct desk_packet p; assert(du3_next(&c,&p)==1 && p.serial==99 && bridge_sends==before);
    assert(!du3_ui_progress(&c,1,1,99)); assert(bridge_wire.data[1]==DESK_PONG);
    assert(du3_session_answer(&c,1,1,0,DESK_SESSION_AGREE));
    assert(bridge_wire.data[1]==DESK_SESSION_ANSWER && !desk_get32(bridge_wire.data+16));
    assert(!du3_session_answer(&c,1,1,0,DESK_SESSION_VETO) && errno==EINVAL);
    /* q3exec3: a PONG never names window or generation 0. */
    before=bridge_sends;
    assert(du3_ui_progress(&c,0,3,99)<0 && errno==EINVAL && du3_ui_progress(&c,1,0,99)<0 && bridge_sends==before);
    bridge_wire.data[255]=1; assert(du3_next(&c,&p)<0 && c.disconnected);
    puts("PASS user-mode bridge tokens, backpressure, malformed server, explicit guest UI PONG");
}
static void native_power(void)
{
    setup();int root=peer(10,42),a=create(root,20,1,1,0,0);flush();
    struct du3_connection c;struct du3_transport ops={bridge_send,bridge_recv,fake_ops.info,fake_ops.close};
    assert(!du3_connect(&c,10,&ops));
    assert(du3_power_reply(&c,1,1,0,1));bridge_wire.sender_pid=42;
    check_packet(&bridge_wire,1,NULL);assert(!desk_v3_receive(&d,root,&bridge_wire) && d.clients[a].power_aware);
    desk_power_broadcast(&d,PP_PBT_QUERYSUSPEND,1);desk_power_policy_tick(&d);flush();
    struct ciuki_message event={0};
    for(unsigned i=0;i<fake_sent;i++) if(fake_messages[i].data[1]==DESK_POWER_EVENT) event=fake_messages[i];
    check_packet(&event,0,NULL);bridge_wire=event;struct desk_packet p;
    unsigned sent=bridge_sends;assert(du3_next(&c,&p)==1 && p.index==0 && p.flags==1 && p.window_id==1 && p.generation==1 && bridge_sends==sent);
    uint32_t serial=p.serial;
    assert(du3_power_reply(&c,1,1,serial,2));bridge_wire.sender_pid=42;assert(!desk_v3_receive(&d,root,&bridge_wire));
    d.now_ns+=DESK_POWER_QUERY_NS;desk_power_policy_tick(&d);assert(d.pbt.running && d.clients[a].power_pending==2);
    assert(du3_power_reply(&c,1,1,serial,0));bridge_wire.sender_pid=42;assert(!desk_v3_receive(&d,root,&bridge_wire));
    desk_power_policy_tick(&d);assert(d.pbt.denied && !d.pbt.running);
    cleanup();puts("PASS G11B native v3 power: opt-in, window/generation binding, explicit UI dequeue and veto, no implicit I/O-thread acknowledgement");
}
/* Focused GL completion replay: production request, receive, redraw and drop.
 * No captures or guest evidence. */
static unsigned observed_client_frames;
extern void observer_bridge_begin(unsigned,unsigned,unsigned) __attribute__((weak));
extern void observer_bridge_window(unsigned,unsigned) __attribute__((weak));
extern unsigned observer_bridge_frames(void) __attribute__((weak));
extern unsigned observer_bridge_paths(void) __attribute__((weak));
static void observed_client_frame(struct desktop *desk,uint32_t pid,uint32_t sources)
{
    assert(desk==&d && pid==42);
    observed_client_frames++;
    if (observer_bridge_window) observer_bridge_window(pid,sources);
}
static void gl_completion(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0); flush();
    d.play_frame=observed_client_frame; observed_client_frames=0;
    if (observer_bridge_begin) observer_bridge_begin(2,0x100,13);
    struct du3_connection c; struct du3_transport ops={bridge_send,bridge_recv,fake_ops.info,fake_ops.close};
    assert(!du3_connect(&c,10,&ops));
    uint8_t b[16]={0};desk_put32(b+8,200);desk_put32(b+12,100);
    unsigned request=du3_request(&c,DESK_V3_PRESENT,1,1,b,16,-1);assert(request);
    bridge_wire.sender_pid=42;assert(!desk_v3_receive(&d,root,&bridge_wire));
    assert(d.clients[a].gl_present_request==request);
    fake_fail_present=1;assert(desk_redraw(&d)<0 && d.clients[a].gl_present_request==request);
    assert(!observed_client_frames);
    if (observer_bridge_frames) assert(!observer_bridge_frames() && !observer_bridge_paths());
    flush();unsigned before=fake_sent;
    fake_fail_present=0;assert(!desk_redraw(&d) && !d.clients[a].gl_present_request);flush();
    assert(observed_client_frames==1);
    if (observer_bridge_frames) assert(observer_bridge_frames()==1 && (observer_bridge_paths()&2));
    unsigned replies=0;for(unsigned i=before;i<fake_sent;i++)
        replies+=fake_messages[i].data[1]==DESK_V3_RESULT && desk_get32(fake_messages[i].data+4)==request;
    assert(replies==1);before=fake_sent;assert(!desk_redraw(&d));flush();assert(fake_sent==before);
    before=fake_presents;
    if (observer_bridge_begin) observer_bridge_begin(2,0x100,13);
    unsigned gl_frames=observer_bridge_frames ? observer_bridge_frames() : 0;
    request=du3_request(&c,DESK_V3_PRESENT,1,1,b,16,-1);bridge_wire.sender_pid=42;
    assert(request && !desk_v3_receive(&d,root,&bridge_wire));
    assert(!d.clients[a].gl_present_request && !d.damage.count);
    assert(!desk_redraw(&d) && fake_presents==before);flush();
    if (observer_bridge_frames) assert(observer_bridge_frames()==gl_frames && !observer_bridge_paths());
    unsigned observed=observed_client_frames;
    d.mouse_x++; d.cursor_dirty=1;
    assert(!desk_redraw(&d) && observed_client_frames==observed);
    puts("PASS fx-playobs completed client pixels: failed/identical/cursor-only frames give no credit");
    puts("PASS F2-98b identical visible GL PRESENT: immediate completion, zero screen writes");
    d.v3_lease=lease;desk_focus(&d,a);request_lease(root,1);flush();assert(d.v3_lease_state);
    struct ciuki_message release;msg(&release,DESK_V3_LEASE,16,1,1);
    assert(!desk_v3_receive(&d,root,&release));
    /* fx-integ13v: modeseam keeps a released primary black for handover.
     * This completion test resumes normal composition after that existing
     * deadline; exercise the real expiry/revoke path before presenting. */
    assert(d.v3_lease_state==1 && d.v3_mode_released && d.v3_mode_hold_until);
    d.time_ns=NULL;d.now_ns=d.v3_mode_hold_until;desk_v3_present_update(&d);
    assert(!d.v3_lease_state);flush();
    request=du3_request(&c,DESK_V3_PRESENT,1,1,b,16,-1);bridge_wire.sender_pid=42;
    assert(request && !desk_v3_receive(&d,root,&bridge_wire));
    assert(!desk_redraw(&d) && !d.clients[a].gl_present_request);flush();
    int cover=create(root,21,2,1,0,0);
    desk_move(&d,cover,d.clients[a].frame.x,d.clients[a].frame.y);
    assert(!desk_redraw(&d));flush();
    before=fake_sent;unsigned screen_writes=fake_presents;
    observed=observed_client_frames;
    if (observer_bridge_begin) observer_bridge_begin(2,0x100,13);
    gl_frames=observer_bridge_frames ? observer_bridge_frames() : 0;
    request=du3_request(&c,DESK_V3_PRESENT,1,1,b,16,-1);bridge_wire.sender_pid=42;
    assert(request && !desk_v3_receive(&d,root,&bridge_wire));
    assert(!d.clients[a].gl_present_request && !d.damage.count);
    assert(!desk_redraw(&d) && fake_presents==screen_writes);flush();
    assert(observed_client_frames==observed);
    if (observer_bridge_frames) assert(observer_bridge_frames()==gl_frames && !observer_bridge_paths());
    replies=0;for(unsigned i=before;i<fake_sent;i++)
        replies+=fake_messages[i].data[1]==DESK_V3_RESULT && desk_get32(fake_messages[i].data+4)==request;
    assert(replies==1);
    desk_drop_client(&d,cover);assert(!desk_redraw(&d));flush();
    puts("PASS F2-98b covered GL PRESENT: one completion, zero screen writes, exposure restores the retained surface");
    request=du3_request(&c,DESK_V3_PRESENT,1,1,b,16,-1);bridge_wire.sender_pid=42;
    assert(request && !desk_v3_receive(&d,root,&bridge_wire));
    desk_drop_client(&d,root);assert(!d.clients[a].gl_present_request);
    before=fake_sent;assert(!desk_redraw(&d));flush();assert(fake_sent==before);
    cleanup();fake_reset();
    if (observer_bridge_frames) puts("PASS fx-playobs production GL compositor-to-observer: failed/identical/covered acknowledgements add no frames");
    puts("PASS GL production transport/compositor failure retry, single completion, lease restoration and client death");
}
/* fx-q3tab (trial upd12r, games.q3.keys): Quake III creates its console
 * ("Q3 WinConsole") without WS_VISIBLE and shows it only on an error. The
 * self-test took that hidden window, the first of the process, for the game
 * and asked Switch To for it; desk_task_switch restored it as if it were
 * iconic (desk_minimize), so the desktop showed and focused the console
 * over the full-screen game (same application: no revoke, no minimise) and
 * the keys and Alt+F4 went to it; the run ended with End Task. Windows
 * activates only visible windows (Wine 10.0 win32u/window.c
 * can_activate_window), Alt+Tab lists only visible ones (Raymond Chen,
 * "Which windows appear in the Alt+Tab list?"), and a switch restores only
 * an iconic window (user32/win.c SwitchToThisWindow). */
static void place_state(int root, int i, unsigned state)
{
    struct desk_client *c=&d.clients[i]; struct desk_box b=desk_content(c); unsigned s=c->v3_scale ? c->v3_scale : 1;
    struct ciuki_message m; msg(&m,DESK_V3_PLACE,28,c->v3_id,c->v3_generation); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,(uint32_t)b.x); desk_put32(m.data+20,(uint32_t)b.y);
    desk_put32(m.data+24,(uint32_t)b.w/s); desk_put32(m.data+28,(uint32_t)b.h/s);
    desk_put32(m.data+32,s); desk_put32(m.data+36,state); desk_put32(m.data+40,c->v3_style);
    assert(!desk_v3_receive(&d,root,&m));
}
static uint32_t listed_flags(int requester, uint32_t window_id)
{
    unsigned before=fake_sent; uint32_t flags=UINT32_MAX;
    desk_task_windows(&d,requester,77); flush();
    for (unsigned k=before;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_WINDOW_INFO) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p));
        if (p.window_id==window_id) flags=p.flags;
    }
    return flags;
}
static void q3tab_hidden_console(void)
{
    for (unsigned other=0;other<2;other++) {
        /* Quake III: the hidden console first, the CDS carrier, the game popup; with or without another task. */
        setup(); int q3=peer(10,42), shell_app=peer(11,84);
        int notepad=other ? create(shell_app,30,9,1,0,0) : -1;
        int console=create_state(q3,22,3,1,0,0,2);
        int carrier=create_size(q3,21,2,1,DESK_V3_POPUP|DESK_V3_NOTASK|DESK_V3_FRAME_EXACT,0,32,32);
        int game=create_at(q3,20,1,DESK_V3_POPUP,0,0,320,200);
        d.v3_lease=lease; desk_focus(&d,carrier); lease_flags(q3,2,DESK_V3_LEASE_CARRIER); desk_focus(&d,game);
        assert(d.focus==game && d.v3_lease_state==1 && d.clients[console].minimized==2 && !desk_task_visible(&d.clients[console]));
        fake_channel(12); int tasks=desk_add_client(&d,12); assert(tasks>=0);
        d.clients[tasks].version=2; d.clients[tasks].hello=1; d.clients[tasks].pid=99;
        /* The window list tells the hidden console from an iconic window. */
        uint32_t cid=d.clients[console].window_id, gid=d.clients[game].window_id;
        assert(listed_flags(tasks,cid)==(DESK_WINDOW_MINIMIZED|DESK_WINDOW_HIDDEN));
        assert(listed_flags(tasks,gid)==DESK_WINDOW_FOCUSED);
        unsigned before=fake_sent, revoked=revokes, granted=leases;
        /* 1. The trial's request: Switch To the hidden console is refused; nothing is shown or activated. */
        assert(desk_task_switch(&d,cid)==-EACCES);
        desk_minimize(&d,console);   /* every desktop restore path ends in desk_minimize */
        flush();
        assert(d.focus==game && d.clients[console].minimized==2 && d.v3_lease_state==1 && revokes==revoked);
        assert(window_message(before,DESK_CONFIGURE,3,CONFIGURE_STATE,0)<0 && window_message(before,DESK_V3_ACTIVATE,3,16,1)<0);
        /* 2. Alt+Tab from the full-screen game: the hidden console is never in the list. The game is
         * deactivated, its mode revoked and its window minimised (fx-alttab); as the only task it leaves
         * for the desktop, otherwise the switcher shows the other task. */
        key(0x38,1); key(0x0f,1);
        assert(d.focus==-1 && !d.v3_lease_state && revokes==revoked+1 && d.clients[game].minimized==1 && d.clients[console].minimized==2);
        assert(d.sh.switcher==(int)other);
        for (int k=0;k<d.sh.switch_count;k++) assert(d.sh.switch_list[k]!=console && d.sh.switch_list[k]!=carrier);
        if (other) {
            assert(d.sh.switch_count==2);
            for (unsigned tabs=0; d.sh.switch_list[d.sh.switch_pick]!=notepad; tabs++) {
                assert(tabs<(unsigned)d.sh.switch_count); key(0x0f,0); key(0x0f,1);
            }
        }
        key(0x0f,0); key(0x38,0); flush();
        assert(d.focus==notepad && d.clients[console].minimized==2 && d.clients[game].minimized==1);
        /* 3. Back: Alt+Tab to the game restores it and regrants the mode; the console stays hidden. */
        switch_to(game); flush();
        assert(d.focus==game && !d.clients[game].minimized && d.v3_lease_state==1 && leases==granted+1);
        assert(d.clients[console].minimized==2 && window_message(before,DESK_CONFIGURE,3,CONFIGURE_STATE,0)<0);
        /* Switch To on the shown game itself still works (no change, the focus is there). */
        assert(desk_task_switch(&d,gid)==0 && d.focus==game && d.v3_lease_state==1);
        /* 4. Alt+F4 reaches the game, not its console. */
        before=fake_sent; key(0x38,1); key(DU_KEY_F4,1); key(DU_KEY_F4,0); key(0x38,0); flush();
        assert(d.clients[game].closing && !d.clients[console].closing && !d.clients[carrier].closing);
        assert(window_message(before,DESK_V3_ACTIVATE,3,16,1)<0);
        d.clients[carrier].v3_lease_wanted=0; desk_v3_revoke(&d); flush(); cleanup();
    }
    puts("PASS fx-q3tab Quake III's hidden console: listed HIDDEN, Switch To refused (-EACCES), never restored, never in Alt+Tab; Alt+Tab out (only task: desktop; else the other task) and back regrants; Alt+F4 reaches the game");

    /* 5. The other desktop paths that bring a window back: a window its
     * program hid meanwhile stays hidden (the switcher's commit, Esc's
     * origin, Undo Minimize All, an owner's restore). */
    setup(); int app=peer(10,42), other=peer(11,84);
    int a=create(app,20,1,1,0,0), b=create(other,30,9,1,0,0), h=create_state(app,22,3,1,0,0,2);
    desk_focus(&d,a); flush();
    unsigned before=fake_sent;
    /* Alt+F6 (the program's next window) and Alt+Esc (the next task) never pick A's hidden window. */
    key(0x38,1); key(0x40,1); key(0x40,0); key(0x38,0); assert(d.focus==a);
    key(0x38,1); key(0x01,1); key(0x01,0); key(0x38,0); assert(d.focus==b);
    key(0x38,1); key(0x01,1); key(0x01,0); key(0x38,0); assert(d.focus==a);
    assert(d.clients[h].minimized==2 && window_message(before,DESK_V3_ACTIVATE,3,16,1)<0 &&
           window_message(before,DESK_CONFIGURE,3,CONFIGURE_STATE,0)<0);
    before=fake_sent;
    key(0x38,1); key(0x0f,1); assert(d.sh.switcher && d.sh.switch_count==2 && d.sh.switch_list[d.sh.switch_pick]==b);
    place_state(other,b,2);   /* B hides itself while the switcher is open */
    key(0x0f,0); key(0x38,0); flush();
    assert(d.clients[b].minimized==2 && d.focus!=b && window_message(before,DESK_CONFIGURE,9,CONFIGURE_STATE,0)<0);
    place_state(other,b,0); desk_focus(&d,a); flush();
    /* Esc reactivates the full-screen origin the switcher deactivated (and
     * fx-alttab minimised); an origin its program hid meanwhile is not shown. */
    d.v3_lease=lease; request_lease(app,1); assert(d.v3_lease_state==1); flush();
    unsigned granted=leases;
    key(0x38,1); key(0x0f,1);
    assert(d.sh.switcher && d.focus==-1 && !d.v3_lease_state && d.clients[a].minimized==1 && d.sh.switch_origin==a+1);
    place_state(app,a,2); before=fake_sent;
    key(0x01,1); key(0x01,0); key(0x0f,0); key(0x38,0); flush();
    assert(d.clients[a].minimized==2 && d.focus==-1 && !d.v3_lease_state && leases==granted);
    assert(window_message(before,DESK_CONFIGURE,1,CONFIGURE_STATE,0)<0 && window_message(before,DESK_V3_ACTIVATE,1,16,1)<0);
    d.clients[a].v3_lease_wanted=0; place_state(app,a,0); desk_focus(&d,a);
    /* Undo Minimize All restores only what Minimize All made iconic. */
    assert(desk_minimize_all(&d)==2 && d.clients[a].minimized==1 && d.clients[b].minimized==1);
    place_state(other,b,2); before=fake_sent;
    assert(desk_arrange_undo(&d)==2); flush();
    assert(!d.clients[a].minimized && d.clients[b].minimized==2 && window_message(before,DESK_CONFIGURE,9,CONFIGURE_STATE,0)<0);
    assert(d.clients[h].minimized==2);
    cleanup();
    /* An owned window hidden by its program while its owner was minimised stays hidden at the restore. */
    setup(); app=peer(10,42);
    int owner=create(app,20,1,1,0,0), owned=create(app,21,2,1,0,1);
    assert(d.clients[owned].owner_id==d.clients[owner].window_id);
    desk_focus(&d,owner); desk_minimize(&d,owner); flush();
    assert(d.clients[owner].minimized==1 && d.clients[owned].minimized==1 && d.clients[owned].owner_hidden);
    place_state(app,owned,2);
    desk_minimize(&d,owner); flush();
    assert(!d.clients[owner].minimized && d.clients[owned].minimized==2 && !d.clients[owned].owner_hidden);
    cleanup();
    puts("PASS fx-q3tab activation class: Alt+F6 and Alt+Esc skip a hidden window; the switcher's commit, Esc's origin, Undo Minimize All and an owner's restore leave a window its program hid hidden");
}
static unsigned ended;
static int end_process(uint32_t pid,int sig) { assert(pid==42 && sig==SIGKILL); ended++; return 0; }
static void close_and_native_tasks(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0), b=create(root,21,2,1,0,0); flush();
    d.children[0].pid=42; desk_request_close(&d,a); assert(d.clients[a].closing && !d.children[0].close_ns);
    struct ciuki_message m; msg(&m,DESK_CLOSE_ACK,4,1,1); assert(!desk_v3_receive(&d,root,&m)); assert(!d.clients[a].closing && d.clients[b].window);
    msg(&m,DESK_SET_TITLE,7,1,1); desk_put32(m.data+16,3); memcpy(m.data+20,"A\xc3\xa8",3); assert(!desk_v3_receive(&d,root,&m));
    fake_channel(11); int tasks=desk_add_client(&d,11); assert(tasks>=0); d.clients[tasks].version=2; d.clients[tasks].hello=1; d.clients[tasks].pid=84;
    desk_task_windows(&d,tasks,123); flush(); int found=0;
    for (unsigned k=0;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_WINDOW_INFO) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p)); if (!strcmp(p.title,"A\xc3\xa8")) found++;
    }
    /* G3 (Windows 98 Close Program): End Task first asks the window to close
     * (WM_CLOSE); on a window already closing it offers "This program is not
     * responding", whose End Task kills the authenticated host process. */
    assert(found==1); d.terminate=end_process;
    assert(!desk_task_end(&d,d.clients[a].window_id,42) && !ended && d.clients[a].closing && !d.end_task.kind);
    assert(!desk_task_end(&d,d.clients[a].window_id,42) && !ended && d.end_task.kind==DESK_HANG_NOT_RESPONDING && d.end_task.pid==42);
    desk_end_task_choice(&d,1); assert(ended==1 && !d.end_task.kind);
    msg(&m,DESK_V3_LEASE,16,1,1); assert(!desk_v3_receive(&d,root,&m)); flush(); cleanup();
    puts("PASS window Close/decline without process timer, native UTF-8 task view, End Task asks then offers Not Responding (kill independent of guest UI), idempotent lease release");
}
static void frame(const char *folder,const char *theme,const char *name)
{
    desk_theme_use(theme); d.now_ns+=DESK_FRAME_NS; desk_theme_changed(&d); desk_redraw(&d);
    char path[1024]; snprintf(path,sizeof(path),"%s/%s-%s.xrgb",folder,theme,name);
    FILE *f=fopen(path,"wb"); assert(f && fwrite(d.pixels,4,800*600,f)==800*600); fclose(f);
}
static int task_launch_record(struct desktop *p,const struct desk_program *program)
{ assert(p==&d && !strcmp(program->name,"tasks")); return 90; }
static unsigned native_fault_closed;
static int native_fault_close(uint32_t pid){native_fault_closed=pid;return 0;}
/* fx-peimage round 2: the desktop's W32_REPORT_ANSWER, recorded. */
static unsigned hard_answers;static uint32_t hard_last_id,hard_last;
static int hard_answer(uint32_t id,uint32_t response){hard_answers++;hard_last_id=id;hard_last=response;return 0;}
/* fx-wormsplay: the crash dialog of the program that has the foreground
 * opens in front of it with the focus (Windows 98's fault dialog; the
 * program's thread is held at the fault). */
static void crash_notice_in_front(void)
{
    int notice=-1;
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].internal==DESK_INTERNAL_MESSAGE) notice=i;
    assert(notice>=0 && d.focus==notice && !d.clients[notice].notice_flash_ns && !d.clients[notice].owner_id);
}
static void glerror_retained_renderer(void)
{
    /* Com_Error -> CL_Shutdown -> GLimp_Shutdown early return -> Sys_Error:
     * neither drawable nor CDS helper is destroyed before Sys_ShowConsole. */
    setup(); int root=peer(10,42);
    int console=create(root,22,3,1,0,0);
    place_state(root,console,2);
    int carrier=create_size(root,21,2,1,DESK_V3_POPUP|DESK_V3_NOTASK|DESK_V3_FRAME_EXACT,0,32,32);
    int game=create_at(root,20,1,DESK_V3_POPUP|DESK_V3_TOPMOST,0,0,320,200);
    df_tid(root,game,101,101); df_tid(root,carrier,102,101); df_tid(root,console,103,202);
    d.v3_lease=lease;
#ifdef DESKTOP_ADAPTER_FIXTURE
    presenter_adapter_init(); d.v3_lease=real_lease;
    d.display_info=presenter_desktop_info; d.ops.present=ordered_present;
#endif
    /* No activation from the private helper: CDS can run with the game
     * already active, as well as with its console/launcher active. */
    desk_focus(&d,game); lease_flags(root,2,DESK_V3_LEASE_CARRIER);
    lease_flags(root,1,DESK_V3_LEASE_BORROW);
    desk_focus(&d,carrier); desk_focus(&d,game); /* consume the one-time handoff */
    assert(!d.v3_lease_carrier && d.v3_lease_cds);
    desk_v3_present_update(&d); flush();
    assert(d.v3_lease_state==1 && d.v3_lease_drawable==d.clients[game].window_id && !d.v3_lease_composed);
    uint32_t token=d.v3_lease_tuple.token;
    unsigned mode_returns=revokes;
#ifdef DESKTOP_ADAPTER_FIXTURE
    unsigned mode_sets=presenter_adapter_mode_calls();
#endif
    place_state(root,console,0); desk_focus(&d,console); flush();
    assert(d.clients[game].window && d.clients[carrier].window && d.v3_lease_tuple.token==token);
    unsigned presents=fake_presents;
    assert(d.v3_lease_composed && d.clients[console].order>d.clients[game].order);
    assert(!d.clients[game].minimized && d.v3_lease_cds);
    assert(!desk_redraw(&d) && fake_presents>presents);
    struct desk_box content=desk_content(&d.clients[console]);
    assert(d.pixels[(content.y+40)*d.width+content.x+40]==0x7498b0);
    assert(revokes==mode_returns); /* composition uses the CDS mode */
#ifdef DESKTOP_ADAPTER_FIXTURE
    assert(!presenter_adapter_suspended() && presenter_adapter_mode_calls()==mode_sets);
#endif
    unsigned before=fake_sent; key(0x1c,1); key(0x1c,0); flush();
    assert(window_message(before,DESK_KEY,3,40,0x1c)>=0);
    /* The console can go away and return without a mode switch. */
    place_state(root,console,2); desk_focus(&d,game); desk_v3_present_update(&d);
    if (d.v3_lease_composed || d.v3_lease_tuple.token!=token || revokes!=mode_returns)
        fprintf(stderr,"CDS console return: state=%u cds=%u focus=%d game_min=%d composed=%u token=%u/%u returns=%u/%u\n",
            d.v3_lease_state,d.v3_lease_cds,d.focus,d.clients[game].minimized,d.v3_lease_composed,
            d.v3_lease_tuple.token,token,revokes,mode_returns);
    assert(!d.v3_lease_composed && d.v3_lease_tuple.token==token && revokes==mode_returns);
    for (unsigned state=1;state<=2;state++) {
        unsigned presents_before=fake_presents;
        place_state(root,game,state); desk_v3_present_update(&d);
        assert(!d.v3_lease_composed && d.v3_lease_tuple.token==token);
        assert(!desk_redraw(&d) && fake_presents==presents_before);
        place_state(root,game,0); desk_focus(&d,game); desk_v3_present_update(&d);
        assert(!d.v3_lease_composed);
    }
    puts("PASS fx-fslife hidden exclusive drawable: no desktop composition, same token and mode until real app GDI or revoke");
    place_state(root,console,0); desk_focus(&d,console); flush();
    content=desk_content(&d.clients[console]);
    struct ciuki_input_event click={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1};
    d.mouse_x=content.x+40; d.mouse_y=content.y+40; before=fake_sent;
    assert(d.v3_lease_composed && d.focus==console && desk_hit(&d,d.mouse_x,d.mouse_y)==console);
    desk_input(&d,&click); click.value=0; desk_input(&d,&click); flush();
    assert(df_button_to(before,3) && !df_button_to(before,1));
    /* Quit disconnects the process: the carrier/tuple restore path runs. */
    desk_drop_client(&d,root); flush();
    assert(!d.v3_lease_state);
#ifdef DESKTOP_ADAPTER_FIXTURE
    assert(!presenter_adapter_suspended() && presenter_adapter_mode_calls()>mode_sets);
#else
    assert(revokes>mode_returns);
#endif
    cleanup();
    puts("PASS fx-u13glerror retained renderer: shown console composed and receives keyboard while CDS mode and windows survive");
}
static void glerror_hidden_and_replaced(void)
{
    setup(); int root=peer(10,42);
    int console=create(root,22,3,1,0,0);
    int carrier=create_size(root,21,2,1,DESK_V3_POPUP|DESK_V3_NOTASK|DESK_V3_FRAME_EXACT,0,32,32);
    df_tid(root,console,103,202); df_tid(root,carrier,102,101);
    d.v3_lease=lease;
#ifdef DESKTOP_ADAPTER_FIXTURE
    presenter_adapter_init(); d.v3_lease=real_lease;
    d.display_info=presenter_desktop_info; d.ops.present=ordered_present;
#endif
    desk_focus(&d,console); lease_flags(root,2,DESK_V3_LEASE_CARRIER);
    int a=create_state_size(root,20,1,1,DESK_V3_POPUP|DESK_V3_TOPMOST,0,2,320,200);
    df_tid(root,a,101,101);
    unsigned returns=revokes;
    lease_flags(root,1,DESK_V3_LEASE_BORROW); flush();
    assert(d.focus==console && d.clients[a].minimized && d.v3_lease_composed);
    assert(d.v3_lease_drawable==d.clients[a].window_id && d.v3_lease_state==1 && revokes==returns);
    uint32_t token=d.v3_lease_tuple.token, generation=d.v3_lease_tuple.generation;
    unsigned presents=fake_presents; assert(!desk_redraw(&d) && fake_presents>presents);
    struct desk_box b=desk_content(&d.clients[console]);
    assert(d.pixels[(b.y+40)*d.width+b.x+40]==0x7498b0);
    /* A second actual borrower survives destruction of the tracked,
     * background drawable. Selection must follow its recorded membership. */
    int other=create_at(root,23,4,DESK_V3_POPUP|DESK_V3_TOPMOST,0,0,320,200);
    df_tid(root,other,104,303);
    lease_flags(root,4,DESK_V3_LEASE_BORROW);
    place_state(root,a,0); desk_focus(&d,a);
    desk_focus(&d,console); flush();
    assert(d.v3_lease_composed && d.v3_lease_drawable==d.clients[a].window_id);
    struct ciuki_message m; msg(&m,DESK_CLOSE,0,1,1); m.sender_pid=42;
    assert(!desk_v3_receive(&d,root,&m)); flush();
    if (d.clients[a].window || !d.v3_lease_composed || d.v3_lease_drawable!=d.clients[other].window_id)
        fprintf(stderr,"CDS replacement: a=%u b=%u borrower=%u tracked=%u state=%u cds=%u composed=%u focus=%d orders=%llu/%llu\n",
            d.clients[a].window_id,d.clients[other].window_id,d.clients[other].v3_cds_borrower,
            d.v3_lease_drawable,d.v3_lease_state,d.v3_lease_cds,d.v3_lease_composed,d.focus,
            (unsigned long long)d.clients[console].order,(unsigned long long)d.clients[other].order);
    assert(!d.clients[a].window && d.v3_lease_composed && d.v3_lease_drawable==d.clients[other].window_id);
    assert(d.v3_lease_tuple.token==token && d.v3_lease_tuple.generation==generation && revokes==returns);
    assert(!desk_redraw(&d)); b=desk_content(&d.clients[console]);
    assert(d.pixels[(b.y+40)*d.width+b.x+40]==0x7498b0);
    place_state(root,console,2); desk_focus(&d,other); desk_v3_present_update(&d);
    assert(!d.v3_lease_composed && d.v3_lease_tuple.token==token && d.v3_lease_tuple.generation==generation);
    desk_drop_client(&d,root); flush(); assert(!d.v3_lease_state); cleanup();
    puts("PASS fx-u13glerror membership: initially hidden borrower, cross-thread console, destroyed background borrower replaced, same-tuple resume");
}
static int glerror_layout_lease(struct desktop *p,uint32_t pid,int acquire,uint32_t w,uint32_t h,uint32_t bpp,uint32_t gen)
{
    assert(p==&d && pid==42);
    if(acquire) {
        leases++;
        p->v3_lease_tuple=(struct desk_lease_tuple){.token=leases,.generation=gen,.scale=1,
            .surface={w,h,w*(bpp/8),w*h*(bpp/8),bpp==16 ? CIUKI_PRESENT_RGB565 : CIUKI_PRESENT_XRGB8888},
            .native_width=w,.native_height=h,.native_bpp=bpp};
    } else revokes++;
    return 0;
}
static void glerror_layout_request(int root,unsigned id,unsigned flags,unsigned w,unsigned h,unsigned bpp)
{
    struct ciuki_message m; msg(&m,DESK_V3_LEASE,16,id,1); m.sender_pid=42;
    desk_put32(m.data+16,flags); desk_put32(m.data+20,w); desk_put32(m.data+24,h); desk_put32(m.data+28,bpp);
    assert(!desk_v3_receive(&d,root,&m)); flush();
}
static void glerror_independent_origin(void)
{
    for(unsigned cds=0;cds<2;cds++) {
        setup(); int root=peer(10,42);
        int console=create(root,22,3,1,0,0); place_state(root,console,2);
        int carrier=create_size(root,21,2,1,DESK_V3_POPUP|DESK_V3_NOTASK|DESK_V3_FRAME_EXACT,0,32,32);
        int game=create_at(root,20,1,DESK_V3_POPUP|DESK_V3_TOPMOST,0,0,640,480);
        df_tid(root,game,101,101); df_tid(root,carrier,102,101); df_tid(root,console,103,202);
        d.v3_lease=glerror_layout_lease;
        desk_focus(&d,game);
        if(cds) {
            glerror_layout_request(root,2,DESK_V3_LEASE_CARRIER,800,600,16);
            assert(d.v3_lease_state==1 && d.v3_lease_cds);
            int old=create_state_size(root,23,4,1,DESK_V3_POPUP|DESK_V3_TOPMOST,0,2,800,600);
            glerror_layout_request(root,4,DESK_V3_LEASE_BORROW,800,600,16);
            assert(d.clients[old].v3_cds_borrower);
            glerror_layout_request(root,2,0,0,0,0); /* USER releases the preflight layout */
        }
        glerror_layout_request(root,1,1u|(cds ? DESK_V3_LEASE_CDS : 0),640,480,32);
        assert(d.v3_lease_state==1 && d.v3_lease_cds==cds && d.clients[game].v3_lease_cds==cds);
        glerror_layout_request(root,1,DESK_V3_LEASE_BORROW,640,480,32);
        desk_v3_present_update(&d);
        assert(d.v3_lease_drawable==d.clients[game].window_id && !d.v3_lease_composed);
        uint32_t token=d.v3_lease_tuple.token,generation=d.v3_lease_tuple.generation;
        unsigned returned=revokes;
        place_state(root,console,0); desk_focus(&d,console); flush();
        if(cds) {
            assert(d.v3_lease_state==1 && d.v3_lease_cds && d.v3_lease_composed && !d.clients[game].minimized);
            assert(d.v3_lease_tuple.token==token && d.v3_lease_tuple.generation==generation && revokes==returned);
            assert(!desk_redraw(&d)); struct desk_box b=desk_content(&d.clients[console]);
            assert(d.pixels[(b.y+40)*d.width+b.x+40]==0x7498b0);
            place_state(root,console,2); desk_focus(&d,game); desk_v3_present_update(&d);
            assert(!d.v3_lease_composed && d.v3_lease_tuple.token==token);
            desk_v3_revoke(&d); flush(); assert(!d.v3_lease_state);
            desk_v3_reactivate(&d,game); flush();
            assert(d.v3_lease_state==1 && d.v3_lease_cds && !d.v3_lease_carrier);
            place_state(root,console,0); desk_focus(&d,console); flush();
            assert(d.v3_lease_state==1 && d.v3_lease_composed && !d.clients[game].minimized);
        } else assert(!d.v3_lease_state && revokes>returned && d.clients[game].minimized);
        desk_drop_client(&d,root); flush(); cleanup();
    }
    puts("PASS fx-u13glerror independent origin: CDS 800x600x16 -> 640x480x32, different-thread console composes and resumes same tuple; ordinary DirectDraw still revokes");
}
/* fx-hlblack3: trial upd13g, the Half-Life launcher (a DirectDraw mode set,
 * 640x480x16, drawn with GDI) opens its quit confirmation: the desktop paused
 * the lease ("present_lease=compose ... desktop=1") and composed nothing
 * ("turn-cost ... frames=0"): a black screen. The holder's own windows over a
 * 16/32-bit lease that is not a ChangeDisplaySettings mode are put on the
 * leased screen by the holder's USER; the lease stays direct, the mouse route
 * ends while the dialog is active (the desktop's own input serves it) and
 * returns with the launcher. Another process's system dialog still composes,
 * and so does a window of the holder over a CDS mode (fx-u13glerror) or an
 * 8-bit lease (asserted by the tests above). */
static void hlblack3_holder_dialog(void)
{
    for (unsigned bpp=16;bpp<=32;bpp+=16) {
        setup(); int root=peer(10,42);
        int launcher=create_at(root,20,1,DESK_V3_POPUP,0,0,640,480);
        df_tid(root,launcher,101,101);
        d.v3_lease=glerror_layout_lease; d.lease_route=fake_lease_route; route_count=0; route_error=0;
        desk_focus(&d,launcher); flush();
        glerror_layout_request(root,1,1u,640,480,bpp);
        assert(d.v3_lease_state==1 && !d.v3_lease_cds && d.v3_lease_drawable==d.clients[launcher].window_id);
        desk_v3_present_update(&d); desk_lease_route_tick(&d);
        assert(!d.v3_lease_composed && !strcmp(desk_lease_route_state(&d),"armed-cover"));
        uint32_t token=d.v3_lease_tuple.token; unsigned returned=revokes;
        /* The quit confirmation: owned by the launcher, same thread, above it. */
        int dialog=create_size(root,21,2,1,DESK_V3_POPUP,1,318,198);
        df_tid(root,dialog,102,101); desk_focus(&d,dialog); flush();
        desk_v3_present_update(&d); desk_lease_route_tick(&d);
        assert(d.v3_lease_state==1 && d.focus==dialog && d.clients[dialog].order>d.clients[launcher].order);
        assert(!d.v3_lease_composed && d.v3_lease_tuple.token==token && revokes==returned);
        assert(!strcmp(desk_lease_route_state(&d),"armed-cover"));
        assert(!d.clients[launcher].minimized);
        /* A system-modal error of another process is the desktop's to show. */
        int other=peer(11,84);
        int error=create(other,70,2,1,DESK_V3_SYSTEM_MODAL|DESK_V3_TOPMOST,0); flush();
        desk_v3_present_update(&d);
        assert(d.v3_lease_state==1 && d.v3_lease_composed && d.v3_lease_tuple.token==token && revokes==returned);
        desk_drop_client(&d,error); flush(); desk_v3_present_update(&d);
        assert(!d.v3_lease_composed && d.v3_lease_tuple.token==token);
        /* Closed: USER activates the owner before it destroys the dialog
         * (EndDialog); the launcher covers the leased screen again. */
        desk_focus(&d,launcher); flush();
        assert(d.v3_lease_state==1 && !d.v3_lease_composed && revokes==returned);
        desk_drop_client(&d,dialog); flush();
        desk_v3_present_update(&d); desk_lease_route_tick(&d);
        if (d.v3_lease_state!=1 || d.v3_lease_composed || revokes!=returned || strcmp(desk_lease_route_state(&d),"armed-cover"))
            fprintf(stderr,"hlblack3 close: state=%u composed=%u revokes=%u/%u route=%s focus=%d\n",d.v3_lease_state,
                    d.v3_lease_composed,revokes,returned,desk_lease_route_state(&d),d.focus);
        assert(d.v3_lease_state==1 && !d.v3_lease_composed && revokes==returned &&
               !strcmp(desk_lease_route_state(&d),"armed-cover"));
        d.clients[launcher].v3_lease_wanted=0; desk_v3_revoke(&d); cleanup();
    }
    puts("PASS fx-hlblack3 holder dialog: a window of the lease holder above its 16/32-bit GDI drawable keeps the lease direct (USER presents it), another process's system dialog still composes and resumes the same tuple");
}
/* fx-hlquit: trial upd13m (boot 137). The game returns to Half-Life's
 * launcher, which takes 640x480x16 with ChangeDisplaySettings: the lease is
 * USER's private carrier, the launcher (a GDI window of the leased size that
 * never asked for the frame tuple) is the drawable and USER's GDI presenter
 * shows it. Its quit confirmation paused the lease and was never drawn. The
 * drawable's own GUI thread's windows stay with USER's presenter; a window
 * of another thread of the program (Quake III's error console), a window
 * above a drawable that borrowed the tuple (an OpenGL window) and another
 * process's system dialog keep the composition. */
static void hlquit_cds_holder_dialog(void)
{
    for (unsigned bpp=16;bpp<=32;bpp+=16) {
        setup(); int root=peer(10,42);
        int launcher=create_at(root,20,1,DESK_V3_POPUP,0,0,640,480);
        int carrier=create_size(root,21,2,1,DESK_V3_POPUP|DESK_V3_NOTASK|DESK_V3_FRAME_EXACT,0,32,32);
        df_tid(root,launcher,101,81); df_tid(root,carrier,102,81);
        d.v3_lease=glerror_layout_lease; d.lease_route=fake_lease_route; route_count=0; route_error=0;
        desk_focus(&d,launcher); flush();
        glerror_layout_request(root,2,DESK_V3_LEASE_CARRIER,640,480,bpp);
        desk_v3_present_update(&d);
        assert(d.v3_lease_state==1 && d.v3_lease_cds && d.v3_lease_window==d.clients[carrier].window_id);
        assert(d.v3_lease_drawable==d.clients[launcher].window_id && !d.clients[launcher].v3_cds_borrower);
        assert(!d.v3_lease_composed);
        uint32_t token=d.v3_lease_tuple.token; unsigned returned=revokes;
        /* The quit confirmation: #32770, 318x198, owned by the launcher, its thread. */
        int dialog=create_size(root,22,3,1,DESK_V3_POPUP,1,318,198);
        df_tid(root,dialog,103,81); desk_focus(&d,dialog); flush();
        desk_v3_present_update(&d);
        if (d.v3_lease_composed) fprintf(stderr,"hlquit cds dialog bpp=%u: composed (the base behaviour)\n",bpp);
        assert(d.v3_lease_state==1 && d.focus==dialog && d.clients[dialog].order>d.clients[launcher].order);
        assert(!d.v3_lease_composed && d.v3_lease_tuple.token==token && revokes==returned);
        assert(!d.clients[launcher].minimized);
        /* USER presents the GDI process's other GUI threads too. */
        int console=create_size(root,23,4,1,0,0,300,200);
        df_tid(root,console,104,202); desk_focus(&d,console); flush();
        desk_v3_present_update(&d);
        assert(d.v3_lease_state==1 && !d.v3_lease_composed && d.v3_lease_tuple.token==token && revokes==returned);
        place_state(root,console,2); desk_focus(&d,dialog); flush(); desk_v3_present_update(&d);
        assert(d.v3_lease_state==1 && !d.v3_lease_composed && d.v3_lease_tuple.token==token);
        /* Another process's system-modal error is the desktop's to show. */
        int other=peer(11,84);
        int error=create(other,70,2,1,DESK_V3_SYSTEM_MODAL|DESK_V3_TOPMOST,0); flush();
        desk_v3_present_update(&d);
        assert(d.v3_lease_state==1 && d.v3_lease_composed && d.v3_lease_tuple.token==token && revokes==returned);
        desk_drop_client(&d,error); flush(); desk_v3_present_update(&d);
        assert(!d.v3_lease_composed && d.v3_lease_tuple.token==token);
        /* Closed: the launcher covers the leased screen again, same tuple. */
        desk_focus(&d,launcher); flush(); desk_drop_client(&d,dialog); flush();
        desk_v3_present_update(&d);
        assert(d.v3_lease_state==1 && !d.v3_lease_composed && revokes==returned && d.v3_lease_tuple.token==token);
        /* The drawable takes the tuple (an OpenGL or DirectDraw presenter of
         * its own frames): a dialog above it is composed by the desktop. */
        glerror_layout_request(root,1,DESK_V3_LEASE_BORROW,640,480,bpp);
        assert(d.clients[launcher].v3_cds_borrower);
        int second=create_size(root,24,5,1,DESK_V3_POPUP,1,318,198);
        df_tid(root,second,105,81); desk_focus(&d,second); flush();
        desk_v3_present_update(&d);
        assert(d.v3_lease_state==1 && d.v3_lease_composed && d.v3_lease_tuple.token==token && revokes==returned);
        glerror_layout_request(root,2,0,0,0,0); cleanup();
    }
    puts("PASS fx-hlquit CDS holder dialog: over a ChangeDisplaySettings lease whose drawable is a GDI window (16/32 bit), a dialog of the drawable's thread keeps the lease direct (USER presents it); another thread's window, a dialog above a drawable that borrowed the tuple and another process's system dialog still compose, same tuple");
}
static void glerror_recovery(void)
{
    /* A process remains alive after renderer shutdown. Its helper's release
     * must restore composition before the ordinary error console takes input. */
    setup(); int root=peer(10,42);
    int console=create(root,22,3,1,0,0);
    int carrier=create_size(root,21,2,1,DESK_V3_POPUP|DESK_V3_NOTASK|DESK_V3_FRAME_EXACT,0,32,32);
    int game=create_at(root,20,1,DESK_V3_POPUP|DESK_V3_TOPMOST,0,0,320,200);
    d.v3_lease=lease; desk_focus(&d,carrier); lease_flags(root,2,DESK_V3_LEASE_CARRIER);
    desk_focus(&d,game); flush();
    assert(d.v3_lease_state==1);
    lease_flags(root,2,0); /* ChangeDisplaySettings(NULL, 0) */
    desk_drop_client(&d,game); desk_drop_client(&d,carrier);
    desk_focus(&d,console); flush();
    assert(d.v3_mode_released && d.v3_mode_hold_until);
    d.now_ns=d.v3_mode_hold_until;desk_v3_present_update(&d);
    assert(!d.v3_lease_state && !d.v3_lease_window && !d.v3_lease_pid && !d.v3_lease_tuple.token);
    assert(d.focus==console && !d.clients[console].minimized);
    unsigned presents=fake_presents;
    assert(!desk_redraw(&d) && fake_presents>presents);
    unsigned before=fake_sent; key(0x1c,1); key(0x1c,0); flush();
    assert(window_message(before,DESK_KEY,3,40,0x1c)>=0);
    cleanup();
    /* Held fault: no application cleanup can run. Both a direct exclusive
     * window and the CDS helper compose the system crash dialog in the
     * retained mode, without revoking the lease (fx-fglock). */
    for (unsigned cds=0;cds<2;cds++) {
        setup(); root=peer(10,42);
        game=create_at(root,20,1,DESK_V3_POPUP|DESK_V3_TOPMOST,0,0,320,200);
        d.v3_lease=lease; desk_focus(&d,game);
        if (cds) {
            carrier=create_size(root,21,2,1,DESK_V3_POPUP|DESK_V3_NOTASK|DESK_V3_FRAME_EXACT,0,32,32);
            desk_focus(&d,carrier); lease_flags(root,2,DESK_V3_LEASE_CARRIER); desk_focus(&d,game);
        } else request_lease(root,1);
        assert(d.v3_lease_state==1); flush();
        struct ciuki_w32_fault f={.kind=W32_REPORT_CRASH,.pid=42,.tid=1,.code=0xc0000005};
        strcpy(f.exe,"fixture.exe"); d.terminate=terminate;
        desk_w32_fault_dialog(&d,&f); flush(); crash_notice_in_front();
        assert(d.v3_lease_state==1 && d.v3_lease_composed && !d.v3_pointer_window);
        presents=fake_presents; assert(!desk_redraw(&d) && fake_presents>presents);
        unsigned ended=terminated;
        key(0x1c,1); key(0x1c,0); flush();
        assert(terminated==ended+1 && !d.v3_dialog_kind);
        cleanup();
    }
    terminated=0;
    puts("PASS fx-glerror desktop: live console after CDS release, desktop repaint and Enter; direct/CDS exclusive crash dialogs visible and Close accepts input");
}
static void activate_service_notice(void)
{
    int notice=-1;
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].internal==DESK_INTERNAL_MESSAGE) notice=i;
    assert(notice>=0 && d.focus!=notice && d.clients[notice].notice_flash_ns && !d.clients[notice].owner_id);
    struct desk_box caption=d.clients[notice].frame;
    int x=d.mouse_x,y=d.mouse_y;
    d.mouse_x=caption.x+caption.w-80;d.mouse_y=caption.y+DESK_TITLE/2;
    assert(desk_hit(&d,d.mouse_x,d.mouse_y)==notice);
    struct ciuki_input_event click={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1};
    desk_input(&d,&click);click.value=0;desk_input(&d,&click);
    assert(d.focus==notice && !d.clients[notice].notice_flash_ns && !d.clients[notice].flash);
    d.mouse_x=x;d.mouse_y=y;
}
static unsigned recovery_queries,retry_requests;
static int retry_refused;
static struct ciuki_display_recovery recovery_status;
static int query_recovery(struct ciuki_display_recovery *q)
{
    assert(q->version==CIUKI_DISPLAY_RECOVERY_VERSION && q->size==sizeof(*q));
    recovery_queries++;*q=recovery_status;return 0;
}
static int retry_display(struct ciuki_display_recovery *q)
{
    assert(q->version==CIUKI_DISPLAY_RECOVERY_VERSION && q->size==sizeof(*q));
    retry_requests++;
    if (retry_refused) return -EBUSY;
    recovery_status.serial++;recovery_status.state=CIUKI_DISPLAY_RECOVERY_NORMAL;
    *q=recovery_status;return 0;
}
/* fx-chromerec Part 10 (owner decision 2026-12-22): CIUKI_DISPLAY_LANGUAGE. */
int ciuki_intl_set_language(const char *code);   /* sdk/libciuki/intl_runtime.h, weak in every desktop unit */
static unsigned language_reports,language_last;
static int language_refused;
static int report_language(unsigned language)
{ language_reports++;language_last=language;return language_refused; }
static void display_recovery_ui(void)
{
    setup(); int root=peer(10,42),app=create(root,20,1,1,0,0);flush();
    d.display_recovery=query_recovery;d.display_retry=retry_display;
    assert(!ciuki_intl_set_language("en"));
    d.display_language=report_language;d.display_language_sent=0;language_reports=0;language_refused=0;
    recovery_queries=retry_requests=0;retry_refused=0;
    recovery_status=(struct ciuki_display_recovery){.version=1,.size=28,.serial=1,.state=CIUKI_DISPLAY_RECOVERY_SAFE};
    desk_display_recovery_poll(&d);
    assert(d.v3_dialog_kind==DESK_DIALOG_DISPLAY_RECOVERY && d.display_recovery_state==CIUKI_DISPLAY_RECOVERY_SAFE);
    assert(!strcmp(d.sh.message_text,"The video driver restored a safe display mode."));
    assert(language_reports==1 && language_last==CIUKI_DISPLAY_LANGUAGE_ENGLISH);   /* at start */
    for(unsigned n=0;n<4000;n++)desk_display_recovery_poll(&d);
    assert(recovery_queries==1 && !d.sh.notice_count && language_reports==1);
    assert(!desk_redraw(&d) && fake_presents); /* notice paints through the production compositor */
    int32_t old_x=d.clients[app].frame.x;
    const uint32_t *backing=d.clients[app].pixels;
    desk_display_relayout(&d,640,480);
    assert(d.width==640 && d.height==480 && d.clients[app].frame.x==old_x*640/800);
    assert(backing && d.clients[app].pixels==backing); /* retained source remains attached for scaled composition */
    assert(!desk_v3_dialog_accept(&d) && retry_requests==1 && !d.v3_dialog_kind);
    assert(d.display_recovery_state==CIUKI_DISPLAY_RECOVERY_NORMAL);
    /* Text mode skips scanout and accepts F5, without forwarding keys to apps. */
    recovery_status.state=CIUKI_DISPLAY_RECOVERY_TEXT;recovery_status.serial++;
    d.display_recovery_after=0;desk_display_recovery_poll(&d);
    unsigned before=fake_presents;assert(!desk_redraw(&d) && fake_presents==before);
    retry_refused=1;key(0x3f,1);key(0x3f,0);assert(retry_requests==2);
    assert(strstr(d.notice,"could not be restored"));
    recovery_status.state=CIUKI_DISPLAY_RECOVERY_BLOCKED;recovery_status.serial++;
    d.display_recovery_after=0;desk_display_recovery_poll(&d);
    assert(d.display_recovery_state==CIUKI_DISPLAY_RECOVERY_TEXT); /* physical text survives a failed Retry */
    retry_refused=0;key(0x3f,1);key(0x3f,0);assert(retry_requests==3);
    assert(d.display_recovery_state==CIUKI_DISPLAY_RECOVERY_NORMAL && d.clients[app].window);
    /* The language is reported again only when it changes; a refused report
     * is retried at the next poll. */
    assert(language_reports==1);
    assert(!ciuki_intl_set_language("it"));language_refused=-EIO;
    d.display_recovery_after=0;desk_display_recovery_poll(&d);
    assert(language_reports==2 && language_last==CIUKI_DISPLAY_LANGUAGE_ITALIAN);
    language_refused=0;d.display_recovery_after=0;desk_display_recovery_poll(&d);
    assert(language_reports==3 && language_last==CIUKI_DISPLAY_LANGUAGE_ITALIAN);
    d.display_recovery_after=0;desk_display_recovery_poll(&d);assert(language_reports==3);
    assert(!ciuki_intl_set_language("en"));
    d.display_recovery_after=0;desk_display_recovery_poll(&d);
    assert(language_reports==4 && language_last==CIUKI_DISPLAY_LANGUAGE_ENGLISH);
    d.display_language=NULL;
    cleanup();
    puts("PASS fx-displayfallback desktop: English notice and Retry, scaled retained window placement, bounded queries, text scanout exclusion, F5 failure/recovery, session retained; the UI language reported to the kernel at start and on change, a refused report retried (fx-chromerec Part 10)");
}
/* fx-areafix2 item 1 (trial upd12j): an AutoPlay prompt raised behind the
 * foreground Win32 window, later activated when that window closed, stayed
 * above every window opened after it: built-in windows formed a band above
 * every other window while any Win32 window existed. Windows 9x bands only
 * topmost windows; the shell's windows are ordinary overlapped windows, and
 * only the system dialogs (Close Program/End Task, Shut Down) stay above. */
static void shell_window_band(void)
{
    setup(); int root=peer(10,42); int a=create(root,20,1,1,0,0); flush();
    assert(d.focus==a);
    int ap=desk_internal_notice(&d,DESK_INTERNAL_AUTOPLAY);
    assert(ap>=0 && d.focus==a && d.clients[a].order>d.clients[ap].order);   /* foreground lock */
    desk_focus(&d,ap);                                                         /* e.g. a closed, AutoPlay is next */
    assert(d.focus==ap && d.clients[ap].order>d.clients[a].order);
    int b=create(root,21,2,1,0,0); flush();                                    /* a newly started program */
    assert(d.focus==b && d.clients[b].order>d.clients[ap].order);
    desk_move(&d,b,d.clients[ap].frame.x,d.clients[ap].frame.y);
    struct desk_box f=d.clients[b].frame;
    assert(desk_hit(&d,f.x+f.w/2,f.y+f.h/2)==b);                                /* AutoPlay never covers it */
    desk_focus(&d,a);
    assert(d.clients[a].order>d.clients[ap].order && d.clients[a].order>d.clients[b].order);
    int run=desk_internal_open(&d,DESK_INTERNAL_RUN); assert(run>=0 && d.focus==run);
    desk_focus(&d,b);
    assert(d.clients[b].order>d.clients[run].order);                           /* Run is ordinary too */
    int sd=desk_internal_open(&d,DESK_INTERNAL_SHUTDOWN); assert(sd>=0 && d.focus==sd);
    desk_focus(&d,a);
    assert(d.clients[sd].order>d.clients[a].order && d.clients[sd].order>d.clients[b].order); /* system dialog band */
    flush(); cleanup();
    puts("PASS fx-areafix2 shell windows are ordinary overlapped windows above Win32 ones only by activation; system dialogs stay above");
}
static void frames(const char *folder)
{
    const char *themes[]={"ciuki-blue","platinum"};
    for (unsigned t=0;t<2;t++) {
        const unsigned styles[]={0,DESK_V3_POPUP,DESK_V3_TOOL,DESK_V3_TOPMOST};
        const char *names[]={"overlapped","popup","tool","topmost"};
        for (unsigned k=0;k<4;k++) {
            setup(); int root=peer(10,42); int a=create(root,20,1,1,styles[k],0);
            if (k==3) { int b=create(root,21,2,1,0,0); desk_focus(&d,b); assert(d.clients[a].order>d.clients[b].order); }
            flush(); frame(folder,themes[t],names[k]); cleanup();
        }
        setup(); d.v3_links_list=list_links; d.v3_link_read=read_link; d.v3_launch=launch_link;
        desk_links_refresh(&d); desk_internal_open(&d,DESK_INTERNAL_PROGRAMS); frame(folder,themes[t],"programs-folder"); cleanup();
        setup(); int root=peer(10,42); create(root,20,1,1,0,0); create(root,21,2,1,0,0); flush();
        key(0x38,1); key(0x0f,1); frame(folder,themes[t],"alt-tab"); key(0x0f,0); key(0x38,0); flush();
        frame(folder,themes[t],"alt-tab-committed");
        d.v3_lease=lease; desk_focus(&d,2); request_lease(root,2); flush();
        key(0x38,1); key(0x1c,1); key(0x1c,0); key(0x38,0); assert(!d.v3_lease_state);
        frame(folder,themes[t],"alt-enter");
        request_lease(root,2); d.launch=task_launch_record; d.program_count=1; strcpy(d.programs[0].name,"tasks"); strcpy(d.programs[0].path,"/Programs/tasks");
        key(0x1d,1); key(0x38,1); key(0x153,1); key(0x153,0); key(0x38,0); key(0x1d,0); assert(!d.v3_lease_state);
        frame(folder,themes[t],"ctrl-alt-del"); d.clients[2].v3_lease_wanted=0;
        struct ciuki_message m; msg(&m,DESK_V3_CRASH,20,2,1); desk_put32(m.data+16,0xc0000005); desk_put32(m.data+20,0x401234); desk_put32(m.data+24,8); memcpy(m.data+28,"game.exe",8);
        d.terminate=terminate; assert(!desk_v3_receive(&d,root,&m)); crash_notice_in_front(); frame(folder,themes[t],"crash");
        assert(strstr(d.sh.message_text,"game.exe has performed an illegal operation and will be shut down."));
        key(0x0f,1);key(0x0f,0);assert(d.v3_details_open);frame(folder,themes[t],"crash-details");
        assert(strstr(d.v3_details,"Exception: c0000005")&&strstr(d.v3_details,"????????"));
        key(0x1c,1); key(0x1c,0); assert(terminated==t+1);
        d.v3_restart=restart; msg(&m,DESK_V3_RESTART,4,2,1); desk_put32(m.data+16,2); assert(!desk_v3_receive(&d,root,&m)); activate_service_notice(); frame(folder,themes[t],"restart");
        key(0x1c,1); key(0x1c,0); assert(restart_count==t+1); flush(); cleanup();
        for(unsigned reason=1;reason<=7;reason++){
            setup();struct ciuki_w32_fault fault={.kind=W32_REPORT_REFUSE,.code=reason,.pid=42};
            strcpy(fault.exe,"fixture.exe");strcpy(fault.module,"fixture.dll");desk_w32_fault_dialog(&d,&fault);
            assert(d.v3_dialog_kind==3);char name[32];snprintf(name,sizeof(name),"refuse-%u",reason);frame(folder,themes[t],name);
            key(0x1c,1);key(0x1c,0);assert(!d.v3_dialog_kind);flush();cleanup();
        }
        /* fx-autorun, fx-win16beta: the 16-bit Windows refusal names the missing support files (193) or, when the
         * Win16 group table or arena is exhausted (8), Windows 98's not-enough-memory wording. */
        setup();{struct ciuki_w32_fault fault={.kind=W32_REPORT_REFUSE,.code=W32_REFUSE_WIN16,.pid=42,.offset=193};
            strcpy(fault.exe,"SETUP.EXE");desk_w32_fault_dialog(&d,&fault);
            assert(d.v3_dialog_kind==3&&!strcmp(d.sh.message_title,"Error Starting Program"));
            assert(strstr(d.sh.message_text,"SETUP.EXE is a 16-bit Windows program, but the CiukiOS 16-bit Windows support files are missing."));
            key(0x1c,1);key(0x1c,0);assert(!d.v3_dialog_kind);flush();cleanup();}
        setup();{struct ciuki_w32_fault fault={.kind=W32_REPORT_REFUSE,.code=W32_REFUSE_WIN16,.pid=42,.offset=8};
            strcpy(fault.exe,"WRITE.EXE");desk_w32_fault_dialog(&d,&fault);
            assert(d.v3_dialog_kind==3&&!strcmp(d.sh.message_title,"Error Starting Program"));
            assert(!strcmp(d.sh.message_text,"There is not enough memory to run WRITE.EXE. Quit one or more programs, and then try again."));
            key(0x1c,1);key(0x1c,0);assert(!d.v3_dialog_kind);flush();cleanup();}
        /* review r1 F8: any other failure to create the group (31) is no memory shortage. */
        setup();{struct ciuki_w32_fault fault={.kind=W32_REPORT_REFUSE,.code=W32_REFUSE_WIN16,.pid=42,.offset=31};
            strcpy(fault.exe,"WRITE.EXE");desk_w32_fault_dialog(&d,&fault);
            assert(d.v3_dialog_kind==3&&!strcmp(d.sh.message_title,"Error Starting Program"));
            assert(!strcmp(d.sh.message_text,"WRITE.EXE cannot be started: its 16-bit Windows environment could not be created."));
            key(0x1c,1);key(0x1c,0);assert(!d.v3_dialog_kind);flush();cleanup();}
        /* fx-peimage round 2: the system's "insert the disk" prompt: NT's {No Disk} / {Wrong Volume}
         * wording with Windows 95's serial number; Retry (Enter) and Cancel (Esc, the button) answer. */
        setup();{struct ciuki_w32_fault he={.kind=W32_REPORT_HARD_ERROR,.pid=42,.tid=43,.code=W32_HARD_ERROR_NO_DISK,.eip=77,.offset=3,.valid=0x1a2b3c4du};
            he.registers[0]=1;strcpy(he.exe,"SETUP.EXE");strcpy(he.module,"WINZIPSE");
            hard_answers=0;d.v3_hard_error=hard_answer;desk_w32_fault_dialog(&d,&he);
            assert(d.v3_dialog_kind==DESK_DIALOG_HARD_ERROR&&d.v3_dialog_pid==42&&d.v3_restart_flags==77);
            assert(!strcmp(d.sh.message_title,"SETUP.EXE - No Disk"));
            assert(!strcmp(d.sh.message_text,"There is no disk in drive D:.\nInsert the disk labeled WINZIPSE (serial number 1A2B-3C4D) into drive D:, then click Retry."));
            desk_redraw(&d);
            key(0x1c,1);key(0x1c,0);assert(!d.v3_dialog_kind&&hard_answers==1&&hard_last_id==77&&hard_last==W32_HARD_ERROR_RETRY);flush();cleanup();}
        setup();{struct ciuki_w32_fault he={.kind=W32_REPORT_HARD_ERROR,.pid=42,.code=W32_HARD_ERROR_WRONG_VOLUME,.eip=78,.offset=0};
            strcpy(he.exe,"GAME.EXE");
            hard_answers=0;d.v3_hard_error=hard_answer;desk_w32_fault_dialog(&d,&he);
            assert(d.v3_dialog_kind==DESK_DIALOG_HARD_ERROR&&!strcmp(d.sh.message_title,"GAME.EXE - Wrong Volume"));
            assert(!strcmp(d.sh.message_text,"The wrong disk is in drive A:.\nInsert the original disk into drive A:, then click Retry."));
            desk_redraw(&d);
            key(0x01,1);key(0x01,0);assert(!d.v3_dialog_kind&&hard_answers==1&&hard_last_id==78&&hard_last==W32_HARD_ERROR_CANCEL);flush();cleanup();}
        /* G13 (ER-1): a native program's fault, Windows 9x wording, Details and the crash file text. */
        setup();struct ciuki_w32_fault nf={.kind=W32_REPORT_NATIVE_FAULT,.pid=42,.tid=43,.code=14u|6u<<8,.eip=0x401234,.offset=0x10,.valid=3};
        strcpy(nf.exe,"crasher");nf.registers[7]=0xbffffff0;nf.stack[0]=0xdeadbeef;nf.stack[1]=0x01020304;
        native_fault_closed=0;d.v3_fault_close=native_fault_close;desk_w32_fault_dialog(&d,&nf);
        assert(d.v3_dialog_kind==1&&d.v3_dialog_pid==42&&!d.v3_details_open);
        assert(strstr(d.sh.message_text,"This program has performed an illegal operation and will be shut down."));
        assert(strstr(d.sh.message_text,"contact the program vendor"));frame(folder,themes[t],"native-fault");
        key(0x0f,1);key(0x0f,0);assert(d.v3_details_open);frame(folder,themes[t],"native-fault-details");
        assert(strstr(d.v3_details,"Program: crasher (PID 42, thread 43)")&&strstr(d.v3_details,"Page fault: write of unmapped address 00000010"));
        assert(strstr(d.v3_details,"Exception: 0E, error code 000006")&&strstr(d.v3_details,"EIP: 00401234")&&strstr(d.v3_details,"ESP: BFFFFFF0"));
        assert(strstr(d.v3_details,"DEADBEEF 01020304 ???????? ????????"));
        key(0x1c,1);key(0x1c,0);assert(!d.v3_dialog_kind&&native_fault_closed==42);flush();cleanup();
    }
}
#ifdef DESKTOP_GUEST_FIXTURE
#include "v3_guest_test.inc"
#endif
static struct ciuki_message ping_backlog[17];
static unsigned ping_at, ping_count;
static int ping_receive(int fd,struct ciuki_message *m,uint32_t flags)
{
    assert(fd==10 && flags==DONTWAIT);
    if(ping_at<ping_count){*m=ping_backlog[ping_at++];return 1;}
    errno=EAGAIN;return -1;
}
static void ping_receive_budget(void)
{
    setup(); int root=peer(10,42), a=create(root,20,1,1,0,0), b=create(root,21,2,1,0,0);
    desk_heartbeat(&d,1000000000ull);flush();
    assert(d.clients[a].ping_pending && !d.clients[a].ping_queued);
    for(unsigned n=0;n<16;n++){
        desk_v3_message(&ping_backlog[n],DESK_PING,4,0,1,1);
        ping_backlog[n].sender_pid=42;
    }
    desk_v3_message(&ping_backlog[16],DESK_PONG,4,0,1,1);
    ping_backlog[16].sender_pid=42;
    desk_put32(ping_backlog[16].data+16,d.clients[a].serial);
    ping_at=0;ping_count=17;d.now_ns=6000000000ull;
    desk_receive_turn(&d,root,ping_receive);
    desk_heartbeat(&d,6000000000ull);
    assert(ping_at==16 && !d.clients[a].unresponsive && !d.clients[b].unresponsive);
    desk_receive_turn(&d,root,ping_receive);
    desk_heartbeat(&d,6000000000ull);
    assert(ping_at==17 && !d.clients[a].ping_pending && !d.clients[a].unresponsive);
    assert(d.clients[b].unresponsive); /* its own serial was never answered */
    desk_v3_message(&ping_backlog[0],DESK_PONG,4,0,2,1);
    ping_backlog[0].sender_pid=42;
    desk_put32(ping_backlog[0].data+16,d.clients[b].serial);
    ping_at=0;ping_count=1;desk_receive_turn(&d,root,ping_receive);
    assert(!d.clients[b].unresponsive);
    cleanup();puts("PASS v3 PONG backlog: shared transport EAGAIN, per-window serial and recovery");
}
static void gaps_access(void)
{
    setup();int observer=peer(10,42),emitter=peer(11,43);
    struct ciuki_message m;struct desk_packet packet;
    msg(&m,DESK_ACCESS_SUBSCRIBE,4,0,0);desk_put32(m.data+16,1);
    struct ciuki_message bad=m;desk_put32(bad.data+16,2);assert(!desk_parse(&bad,1,NULL,&packet));
    bad=m;desk_put32(bad.data+8,1);desk_put32(bad.data+12,1);assert(!desk_parse(&bad,1,NULL,&packet));
    assert(!desk_v3_receive(&d,observer,&m));flush();unsigned before=fake_sent;
    msg(&m,DESK_ACCESS_PUBLISH,28,0,0);m.sender_pid=43;
    m.sender_tid=9876;
    const uint32_t values[]={0x8005,0x1234,(uint32_t)-4,7,9876,123,999};
    for(unsigned k=0;k<7;k++)desk_put32(m.data+16+k*4,values[k]);
    assert(desk_parse(&m,1,NULL,&packet) && !desk_parse(&m,0,NULL,&packet));
    bad=m;bad.length--;assert(!desk_parse(&bad,1,NULL,&packet));
    bad=m;bad.sender_tid=9877;
    assert(desk_v3_receive(&d,emitter,&bad)==-EACCES);flush();assert(fake_sent==before);
    bad=m;bad.sender_tid=0;
    assert(desk_v3_receive(&d,emitter,&bad)==-EACCES);flush();assert(fake_sent==before);
    assert(!desk_v3_receive(&d,emitter,&m));flush();unsigned seen=0;
    for(unsigned k=before;k<fake_sent;k++)if(fake_messages[k].data[1]==DESK_ACCESS_EVENT) {
        assert(fake_destinations[k]==10 && desk_parse(&fake_messages[k],0,NULL,&packet));
        assert(packet.access_event[6]==43 && packet.access_event[4]==9876);seen++;
    }
    assert(seen==1);
    msg(&m,DESK_INPUT_SETTINGS,28,0,0);desk_put32(m.data+16,DESK_INPUT_FILTER);
    desk_put32(m.data+20,0x7f);desk_put32(m.data+28,1234);desk_put32(m.data+32,2345);
    desk_put32(m.data+36,3456);desk_put32(m.data+40,0);
    assert(!desk_v3_receive(&d,observer,&m));
    assert(d.sh.cfg.access.filter==0x7f && d.sh.cfg.access.filter_wait==1234 && d.sh.cfg.access.filter_repeat==3456);
    struct ciuki_settings saved;desk_preferences_persistent(&d,&saved);
    assert(saved.access.filter==0x7e && saved.access.filter_wait==1000);
    desk_put32(m.data+28,20001);assert(desk_v3_receive(&d,observer,&m)==-EINVAL);
    assert(d.sh.cfg.access.filter_wait==1234);cleanup();
    puts("PASS fx-gaps-a cross-process event broker and atomic accessibility SPI policy/persistence");
}
/* ---- fx-t23logs X1: WinEvents reach the desktop only while somebody listens.
 * Windows delivers WinEvents only to installed hooks (Microsoft Learn,
 * SetWinEventHook, IsWinEventHookInstalled; Wine 10.0 dlls/win32u/hook.c
 * NtUserNotifyWinEvent returns before the server request when
 * is_hooked(WH_WINEVENT) is false). In boot 58 of the trial machine nobody
 * subscribed and Half-Life still sent 83 DESK_ACCESS_PUBLISH every 2 s. */
static int x1_peer(int fd, unsigned pid)   /* a minor-1 connection, as du3_connect */
{
    fake_channel(fd); int root=desk_add_client(&d,fd); assert(root>=0);
    struct ciuki_message m; desk_v3_message(&m,DESK_HELLO,0,0,0,0); m.data[2]=DESK_V3_SESSION_MINOR; m.sender_pid=pid;
    assert(!desk_v3_receive(&d,root,&m)); return root;
}
static void x1_subscribe(int root, unsigned on)
{
    struct ciuki_message m; msg(&m,DESK_ACCESS_SUBSCRIBE,4,0,0); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,on); assert(!desk_v3_receive(&d,root,&m));
}
/* The listener states sent to one channel since `from`, as digits ("" none). */
static const char *x1_states(int fd, unsigned from)
{
    static char text[64]; unsigned n=0; struct desk_packet p;
    for (unsigned k=from;k<fake_sent;k++) if (fake_destinations[k]==fd && fake_messages[k].data[1]==DESK_ACCESS_LISTENERS) {
        assert(desk_parse(&fake_messages[k],0,NULL,&p) && !p.window_id && !p.generation && !p.request && p.flags<=1);
        assert(n<sizeof(text)-1); text[n++]=(char)('0'+p.flags);
    }
    text[n]=0; return text;
}
static unsigned x1_events(int fd, unsigned from)
{
    unsigned n=0;
    for (unsigned k=from;k<fake_sent;k++) n+=fake_destinations[k]==fd && fake_messages[k].data[1]==DESK_ACCESS_EVENT;
    return n;
}
static unsigned x1_publish(int root, unsigned tid)   /* the ACCESS_EVENTs it causes, everywhere */
{
    flush(); unsigned before=fake_sent;
    struct ciuki_message m; msg(&m,DESK_ACCESS_PUBLISH,28,0,0); m.sender_pid=d.clients[root].pid; m.sender_tid=tid;
    const uint32_t values[]={0x8000,0x1234,0,0,tid,77,0};
    for (unsigned k=0;k<7;k++) desk_put32(m.data+16+k*4,values[k]);
    assert(!desk_v3_receive(&d,root,&m)); flush();   /* a late publication is accepted, never an error */
    unsigned n=0;
    for (unsigned k=before;k<fake_sent;k++) n+=fake_messages[k].data[1]==DESK_ACCESS_EVENT;
    return n;
}
/* fx-xprocwin round 2: the Windows 98 foreground lock (client.c desk_fg_*;
 * Microsoft Learn SetForegroundWindow, LockSetForegroundWindow,
 * AllowSetForegroundWindow, SystemParametersInfo). */
static uint64_t fg_orphan_age=UINT64_MAX;
static int fg_input_alive=1;
static int fg_chain(struct desktop *dd, uint32_t pid, uint32_t input_pid, struct desk_fg_chain *c)
{
    (void)dd;
    c->count=0; c->orphan_age_ns=UINT64_MAX; c->input_alive=input_pid ? fg_input_alive : 0;
    if (pid==44) { c->up[0]=42; c->count=1; }                    /* started by the foreground process */
    if (pid==47) { c->up[0]=46; c->up[1]=45; c->count=2; }       /* a grandchild of a granted launch */
    if (pid==71) c->orphan_age_ns=fg_orphan_age;                 /* its creator has ended */
    if (pid==72) { c->up[0]=70; c->count=1; }                    /* started by the process of the last press */
    return pid==99 ? -ESRCH : 0;
}
/* fx-b2acc: the production chain (fg_chain.h) over a process list shaped as
 * acc-t23 run 4588e9d9 (acc-uninstall-win32) left it: the foreground program
 * (Control Panel there, pid 42 here) ran an uninstaller through its launch
 * helper (84); the uninstaller (85, NSIS) started its copy (86) and ended,
 * and the helper with it. creators: the kernel lists who created each
 * process (call 70, CIUKI_PROC_LIST_CREATORS); 0: the list of a kernel
 * before the fix, where the copy's ppid only names the supervisor. */
#include "fg_chain.h"
static int fg_table_creators;
static int fg_chain_table(struct desktop *dd, uint32_t pid, uint32_t input_pid, struct desk_fg_chain *c)
{
    (void)dd;
    static const struct ciuki_proc_creator_record table[]={
#define FG_ROW(PID,PPID,START,...) {.version=CIUKI_PROC_CREATOR_VERSION,.size=sizeof(struct ciuki_proc_creator_record),.pid=PID,.ppid=PPID,.state=CIUKI_PROC_LIVE,.threads=1,.start_tick=START,.creators={__VA_ARGS__}}
        FG_ROW(1,0,0,0), FG_ROW(7,1,20000,1), FG_ROW(42,7,40000,7,1), FG_ROW(43,7,41000,7,1),
        FG_ROW(86,1,66582,85,84,42,7),   /* the uninstaller's copy: its creator and the helper have ended */
        FG_ROW(88,1,66590,87,1),         /* another orphan: a service's child, nobody of the foreground started it */
#undef FG_ROW
    };
    enum { rows=sizeof(table)/sizeof(table[0]) };
    struct ciuki_proc_system system={.version=CIUKI_PROC_VERSION,.size=sizeof(system),.tick_hz=1000,.records=rows,.total_ticks=70000};
    if (fg_table_creators) return desk_fg_chain_build(&system,table,sizeof(table[0]),1,pid,input_pid,c);
    struct ciuki_proc_record plain[rows];
    for (unsigned k=0;k<rows;k++) { memcpy(&plain[k],&table[k],sizeof(plain[k])); plain[k].version=CIUKI_PROC_VERSION; plain[k].size=sizeof(plain[k]); }
    return desk_fg_chain_build(&system,plain,sizeof(plain[0]),0,pid,input_pid,c);
}
static uint32_t fg_launch_pid;
static int fg_launch(struct desktop *dd, const struct desk_program *program) { (void)dd; (void)program; return (int)fg_launch_pid; }
static int fg_result(uint32_t request)
{
    struct desk_packet p;
    for (unsigned k=fake_sent;k;k--) if (fake_messages[k-1].data[1]==DESK_V3_RESULT && desk_get32(fake_messages[k-1].data+4)==request) {
        assert(desk_parse(&fake_messages[k-1],0,NULL,&p)); return p.result;
    }
    assert(0); return 1;
}
static int fg_activate(int root, unsigned id)
{
    flush(); struct ciuki_message m; msg(&m,DESK_V3_ACTIVATE,8,id,1); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,1); desk_put32(m.data+20,1);
    int e=desk_v3_receive(&d,root,&m); flush();
    assert(fg_result(token)==e); return e;
}
static struct desk_packet fg_state;
static int fg_request(int root, unsigned action, unsigned value, unsigned flags, unsigned hwnd)
{
    flush(); struct ciuki_message m; msg(&m,DESK_V3_FOREGROUND,16,0,0); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,action); desk_put32(m.data+20,value); desk_put32(m.data+24,flags); desk_put32(m.data+28,hwnd);
    struct desk_packet p; assert(desk_parse(&m,1,NULL,&p) && p.index==action);
    int e=desk_v3_receive(&d,root,&m); flush();
    int state=0;
    for (unsigned k=0;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_V3_FOREGROUND && desk_get32(fake_messages[k].data+4)==token) {
        assert(desk_parse(&fake_messages[k],0,NULL,&fg_state) && !fg_state.window_id); state++;
    }
    assert(state==1 && fg_result(token)==e); return e;
}
static void fg_key(int code, int value)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=value,.monotonic_ns=d.now_ns};
    desk_input(&d,&e); flush();
}
static void xprocwin_foreground_lock(void)
{
    /* Protocol: the client request and the desktop's state answer. */
    struct ciuki_message m; struct desk_packet p;
    desk_v3_message(&m,DESK_V3_FOREGROUND,16,7,0,0); desk_put32(m.data+16,DESK_FG_LOCK);
    check_packet(&m,1,NULL);
    desk_put32(m.data+16,0); assert(!desk_parse(&m,1,NULL,&p));
    desk_put32(m.data+16,DESK_FG_MAY+1); assert(!desk_parse(&m,1,NULL,&p));   /* round 3: 8 is the menu notice; fx-hlreturn round 3: 9 the query */
    desk_put32(m.data+16,DESK_FG_LOCK); desk_put32(m.data+24,1); assert(!desk_parse(&m,1,NULL,&p));   /* flags only for setters */
    desk_put32(m.data+16,DESK_FG_SET_TIMEOUT); assert(desk_parse(&m,1,NULL,&p) && p.flags==1);
    desk_put32(m.data+24,0); desk_put32(m.data+28,5); assert(!desk_parse(&m,1,NULL,&p));       /* hwnd only for FOR */
    desk_v3_message(&m,DESK_V3_FOREGROUND,16,0,0,0); desk_put32(m.data+16,DESK_FG_LOCK); assert(!desk_parse(&m,1,NULL,&p)); /* a request token */
    desk_v3_message(&m,DESK_V3_FOREGROUND,16,9,1,1); desk_put32(m.data+16,DESK_FG_LOCK); assert(!desk_parse(&m,1,NULL,&p)); /* connection scope */
    desk_v3_message(&m,DESK_V3_FOREGROUND,12,7,0,0); desk_put32(m.data+16,200000); desk_put32(m.data+20,3); desk_put32(m.data+24,1);
    check_packet(&m,0,NULL); assert(desk_parse(&m,0,NULL,&p) && p.index==200000 && p.values[0]==3 && p.flags==1);
    desk_v3_message(&m,DESK_V3_RESULT,8,7,0,0); desk_put32(m.data+16,DESK_V3_FOREGROUND); desk_put32(m.data+20,(uint32_t)-EACCES);
    assert(desk_parse(&m,0,NULL,&p) && p.result==-EACCES);

    setup(); d.now_ns=1000000000ull;
    assert(d.fg.timeout_ms==200000u && d.fg.flash_count==3u);
    int ra=peer(10,42), a=create(ra,20,1,1,0,0);
    int rb=peer(11,43), b=create(rb,21,1,1,0,0);
    /* No input yet: the lock time-out has expired, any process may. */
    assert(d.focus==b && !d.fg.refused);
    assert(fg_request(ra,DESK_FG_LOCK,0,0,0)==-EACCES);   /* allowed is not the foreground owner */
    desk_focus(&d,a); d.now_ns+=1000000; fg_key(0x1e,1); fg_key(0x1e,0);
    assert(d.fg.input_pid==42 && d.fg.input_ns==d.now_ns);
    /* SetForegroundWindow/SetActiveWindow of a background process: refused,
     * its taskbar button flashes ForegroundFlashCount times. */
    assert(fg_activate(rb,1)==-EACCES && d.focus==a && d.fg.refused==1);
    assert(d.clients[b].notice_flash_ns && d.clients[b].tray_flash && d.clients[b].notice_flashes==4);
    /* Its new window opens behind the foreground one. */
    int b2=create(rb,22,2,1,0,0);
    assert(d.focus==a && d.clients[b2].order<d.clients[a].order && d.fg.refused==2);
    /* The foreground process itself, and the process that received the last input. */
    int a2=create(ra,23,2,1,0,0); assert(d.focus==a2);
    desk_focus(&d,a);
    /* The time-out (200000 ms after the last input) expires. */
    d.now_ns+=200000000000ull; assert(!fg_activate(rb,1) && d.focus==b);
    desk_focus(&d,a); fg_key(0x1e,1);
    assert(fg_activate(rb,1)==-EACCES);
    /* AllowSetForegroundWindow: only a process that may set the foreground;
     * the right ends at the next input aimed at another process. */
    assert(fg_request(rb,DESK_FG_ALLOW,42,0,0)==-EACCES);
    assert(fg_request(ra,DESK_FG_ALLOW,0,0,0)==-EINVAL);
    d.process_chain=fg_chain;
    assert(fg_request(ra,DESK_FG_ALLOW,99,0,0)==-EINVAL);
    assert(!fg_request(ra,DESK_FG_ALLOW,43,0,0) && !fg_activate(rb,1) && d.focus==b);
    desk_focus(&d,a); d.now_ns+=1000; fg_key(0x1e,1);
    assert(fg_activate(rb,1)==-EACCES);
    assert(!fg_request(ra,DESK_FG_ALLOW,DESK_FG_ANY,0,0) && !fg_activate(rb,1));
    desk_focus(&d,a); d.now_ns+=1000; fg_key(0x1e,1); assert(fg_activate(rb,1)==-EACCES);
    /* Started by the foreground process (the kernel's parent chain). */
    int rc=peer(12,44), c=create(rc,24,1,1,0,0); assert(d.focus==c);
    desk_focus(&d,a); d.now_ns+=1000; fg_key(0x1e,1);
    /* LockSetForegroundWindow: the foreground process locks; even after the
     * time-out nobody else may; another process cannot unlock; Alt unlocks. */
    assert(fg_request(rb,DESK_FG_LOCK,0,0,0)==-EACCES);
    assert(!fg_request(ra,DESK_FG_LOCK,0,0,0) && d.fg.lock_pid==42 && (fg_state.flags&1));
    d.now_ns+=300000000000ull; assert(fg_activate(rb,1)==-EACCES);
    assert(fg_request(rb,DESK_FG_UNLOCK,0,0,0)==-EACCES && d.fg.lock_pid==42);
    assert(!fg_activate(ra,2) && d.focus==a2);   /* the lock holder itself */
    fg_key(0x38,1); fg_key(0x38,0); assert(!d.fg.lock_pid);
    d.now_ns+=300000000000ull; assert(!fg_activate(rb,1));
    assert(!fg_request(rb,DESK_FG_LOCK,0,0,0) && !fg_request(rb,DESK_FG_UNLOCK,0,0,0) && !d.fg.lock_pid);
    /* The lock of a holder that has gone no longer counts. */
    assert(!fg_request(rb,DESK_FG_LOCK,0,0,0)); desk_drop_client(&d,b2); desk_drop_client(&d,b); desk_drop_client(&d,rb);
    assert(d.fg.lock_pid==43);
    desk_focus(&d,a); d.now_ns+=1000; fg_key(0x1e,1);
    d.now_ns+=300000000000ull; assert(!fg_activate(rc,1));
    /* Shell launches: the Start menu/Run/Games, the console bridge's START and a
     * foreground program's request give the new process the foreground; a
     * background program's request and the Task Scheduler do not. */
    desk_focus(&d,a); d.now_ns+=1000; fg_key(0x1e,1);
    d.launch=fg_launch; d.program_count=1; snprintf(d.programs[0].name,sizeof(d.programs[0].name),"paint");
    static const unsigned origins[]={DESK_LAUNCH_RUN,DESK_LAUNCH_SHELL,DESK_LAUNCH_GAME,DESK_LAUNCH_BRIDGE,DESK_LAUNCH_SCHEDULE};
    for (unsigned k=0;k<5;k++) {   /* fds 30..34, windows 40..44 */
        fg_launch_pid=50+k; desk_launch_origin(&d,origins[k],NULL);
        assert(desk_task_launch(&d,"paint",NULL)==(int)fg_launch_pid);
        int r=peer(30+(int)k,fg_launch_pid), w=create(r,40+(int)k,1,1,0,0);
        assert(k<4 ? d.focus==w : d.focus!=w);
        desk_focus(&d,a);
    }
    /* The right ends with the next press aimed at another process. */
    fg_launch_pid=60; desk_launch_origin(&d,DESK_LAUNCH_RUN,NULL); assert(desk_task_launch(&d,"paint",NULL)==60);
    d.now_ns+=1000; fg_key(0x1e,1);
    int r60=peer(35,60), w60=create(r60,45,1,1,0,0); assert(d.focus==a && d.clients[w60].tray_flash);
    /* A program's launch request: the foreground program's is granted. */
    fg_launch_pid=61; desk_launch_origin(&d,DESK_LAUNCH_CLIENT,NULL);
    d.launch_request.client=ra; d.launch_request.channel=d.clients[ra].channel; d.launch_request.pid=42;
    assert(desk_task_launch(&d,"paint",NULL)==61);
    int r61=peer(36,61), w61=create(r61,46,1,1,0,0); assert(d.focus==w61);
    desk_focus(&d,a); d.now_ns+=1000; fg_key(0x1e,1);
    fg_launch_pid=62; desk_launch_origin(&d,DESK_LAUNCH_CLIENT,NULL);
    d.launch_request.client=r60; d.launch_request.channel=d.clients[r60].channel; d.launch_request.pid=60;
    assert(desk_task_launch(&d,"paint",NULL)==62);
    int r62=peer(37,62), w62=create(r62,47,1,1,0,0); assert(d.focus==a && d.clients[w62].tray_flash);
    /* AutoPlay and Startup launches are the shell's too (their windows keep their own rule). */
    desk_launch_origin(&d,DESK_LAUNCH_AUTOPLAY,NULL); assert(desk_fg_launch_grants(&d));
    desk_launch_origin(&d,DESK_LAUNCH_STARTUP,NULL); assert(desk_fg_launch_grants(&d));
    desk_launch_origin(&d,DESK_LAUNCH_SCHEDULE,NULL); assert(!desk_fg_launch_grants(&d));
    memset(&d.launch_request,0,sizeof(d.launch_request));
    /* A queued launch completes later with its decision. */
    struct desk_launch_request queued={.origin=DESK_LAUNCH_RUN,.fg_grant=1,.client=-1};
    desk_launch_completed(&d,&queued,"paint",63);
    int r63=peer(38,63), w63=create(r63,48,1,1,0,0); assert(d.focus==w63);
    desk_focus(&d,a);
    /* A child of a process holding a launch grant (a setup program's own child). */
    fg_launch_pid=45; desk_launch_origin(&d,DESK_LAUNCH_SHELL,NULL); assert(desk_task_launch(&d,"paint",NULL)==45);
    int r47=peer(39,47), w47=create(r47,49,1,1,0,0); assert(d.focus==w47);
    desk_focus(&d,a);
    /* Created by the program the last press went to (an AutoPlay menu's
     * Setup): allowed while that program runs, and after it ended when the
     * new process started after the press. */
    desk_fg_grant(&d,70);   /* started from the Start menu */
    int r70=peer(50,70), w70=create(r70,51,1,1,0,0); assert(d.focus==w70);
    d.now_ns+=1000; fg_key(0x1e,1); assert(d.fg.input_pid==70);
    desk_focus(&d,a); assert(d.fg.input_pid==70);
    int r72=peer(52,72), w72=create(r72,53,1,1,0,0); assert(d.focus==w72);
    desk_focus(&d,a);
    d.now_ns+=1000000; fg_input_alive=0; fg_orphan_age=500000;     /* started 0.5 ms ago, after the press */
    int r71=peer(54,71), w71=create(r71,55,1,1,0,0); assert(d.focus==w71);
    desk_focus(&d,a); fg_orphan_age=2000000;                         /* started before the press */
    assert(fg_activate(r71,1)==-EACCES);
    fg_input_alive=1; fg_orphan_age=500000; assert(fg_activate(r71,1)==-EACCES);   /* its presser still runs */
    fg_orphan_age=UINT64_MAX; desk_focus(&d,a); d.now_ns+=1000; fg_key(0x1e,1);
    /* fx-b2acc: started by a process the foreground process started, which has
     * ended since (an NSIS uninstaller's copy, a setup program's second
     * stage). Windows decided its right when it was created; here the kernel
     * keeps who created it. Before: "[desktop] foreground refused pid=16
     * window=6 why=activate foreground=13 input=13", the confirmation stayed
     * behind Control Panel and the removal ended with -EAGAIN. */
    {
        d.process_chain=fg_chain_table;
        struct desk_fg_chain chain; assert(d.fg.input_pid==42 && d.focus==a);
        fg_table_creators=0;
        assert(!fg_chain_table(&d,86,42,&chain) && !chain.count && chain.input_alive && chain.orphan_age_ns==3418000000ull);
        unsigned refused=d.fg.refused;
        int r86=peer(56,86), w86=create(r86,57,1,1,0,0);
        assert(d.focus==a && d.fg.refused>refused && fg_activate(r86,1)==-EACCES);   /* the list of a kernel before the fix */
        fg_table_creators=1;
        assert(!fg_chain_table(&d,86,42,&chain) && chain.count==4 && chain.up[0]==85 && chain.up[1]==84 && chain.up[2]==42 && chain.up[3]==7 &&
               chain.orphan_age_ns==3418000000ull);
        assert(!fg_activate(r86,1) && d.focus==w86);
        /* Nobody of the foreground started the other orphan. */
        desk_focus(&d,a); d.now_ns+=1000; fg_key(0x1e,1);
        assert(!fg_chain_table(&d,88,42,&chain) && chain.count==1 && chain.up[0]==87);
        int r88=peer(58,88), w88=create(r88,59,1,1,0,0);
        assert(d.focus==a && fg_activate(r88,1)==-EACCES); (void)w88;
        /* The right ends with the user's next input aimed at another program. */
        desk_focus(&d,w70); d.now_ns+=1000; fg_key(0x1e,1); assert(d.fg.input_pid==70);
        assert(fg_activate(r86,1)==-EACCES && d.focus==w70);
        assert(fg_chain_table(&d,99,42,&chain)==-ESRCH);
        d.process_chain=fg_chain;
        desk_focus(&d,a); d.now_ns+=1000; fg_key(0x1e,1);
        puts("PASS fx-b2acc foreground: a process whose creator ended keeps the right of the foreground process that started the chain (creation-time ancestry); an unrelated orphan and input elsewhere are refused");
    }
    /* No menus active: the Start menu blocks everyone but the desktop and a program just launched. */
    d.menu_open=1; assert(!desk_fg_allowed(&d,42) && desk_fg_allowed(&d,0));
    /* ... but a program the user has just started ends menu mode (fx-t31-ui). */
    desk_fg_grant(&d,80); assert(desk_fg_allowed(&d,80)); d.menu_open=0;
    assert(desk_fg_allowed(&d,42));
    /* SetForegroundWindow of another process's window (DESK_FG_FOR): the
     * caller's right; refused, that window's button flashes. */
    d.clients[w61].v3_win32_hwnd=0x1234;
    d.now_ns+=1000; fg_key(0x1e,1);
    assert(fg_request(r62,DESK_FG_FOR,61,0,0x1234)==-EACCES && d.clients[w61].notice_flash_ns);
    assert(fg_request(ra,DESK_FG_FOR,61,0,0)==-EINVAL);
    assert(!fg_request(ra,DESK_FG_FOR,61,0,0x1234) && !fg_activate(r61,1) && d.focus==w61);
    desk_focus(&d,a); d.now_ns+=1000; fg_key(0x1e,1);
    /* SPI_SET/GETFOREGROUNDLOCKTIMEOUT and FLASHCOUNT. */
    assert(fg_request(r62,DESK_FG_SET_TIMEOUT,0,0,0)==-EACCES && d.fg.timeout_ms==200000u);
    assert(!fg_request(ra,DESK_FG_SET_TIMEOUT,0,0,0) && !d.fg.timeout_ms && !fg_state.index && !d.sh.cfg.foreground_lock_set);
    assert(!fg_activate(r62,1));   /* a zero time-out never locks */
    desk_focus(&d,a); d.now_ns+=1000; fg_key(0x1e,1);
    assert(!fg_request(ra,DESK_FG_SET_TIMEOUT,0xffffffffu,1,0) && d.fg.timeout_ms==0x7fffffffu &&
           d.sh.cfg.foreground_lock_set && d.sh.cfg.foreground_lock_timeout==0x7fffffff && d.sh.want_save);
    assert(!fg_request(r62,DESK_FG_SET_FLASH,5,0,0) && d.fg.flash_count==5 && fg_state.values[0]==5);
    assert(!fg_request(r62,DESK_FG_QUERY,0,0,0) && fg_state.index==0x7fffffffu && fg_state.values[0]==5 && !fg_state.flags);
    assert(fg_activate(r62,1)==-EACCES && d.clients[w62].notice_flashes==8);
    assert(!fg_request(r62,DESK_FG_SET_FLASH,3,1,0) && d.sh.cfg.foreground_flash_set && d.sh.cfg.foreground_flash_count==3);
    /* Round 3: SPIF_UPDATEINIFILE marks both values for the HKCU\Control Panel\Desktop mirror. */
    assert(d.fg.registry_dirty==(DESK_FG_REG_TIMEOUT|DESK_FG_REG_FLASH));
    /* desktop.cfg round trip; unset values are not written. */
    static char text[CFG_TEXT_MAX]; struct ciuki_settings s;
    cfg_defaults(&s); size_t n=cfg_format(&s,text,sizeof(text)); assert(n && !strstr(text,"foreground_"));
    s.foreground_lock_set=1; s.foreground_lock_timeout=12345; s.foreground_flash_set=1; s.foreground_flash_count=7;
    n=cfg_format(&s,text,sizeof(text)); assert(n && strstr(text,"foreground_lock_timeout=12345\n") && strstr(text,"foreground_flash_count=7\n"));
    struct ciuki_settings back; cfg_defaults(&back); assert(!cfg_parse(&back,text,n));
    assert(back.foreground_lock_set && back.foreground_lock_timeout==12345 && back.foreground_flash_set && back.foreground_flash_count==7);
    cfg_defaults(&back); assert(cfg_parse(&back,"foreground_flash_count=1001\n",28)==1 && !back.foreground_flash_set);
    d.process_chain=NULL; d.launch=NULL; cleanup();
    puts("PASS fx-xprocwin round 2 foreground lock: refusal flashes, time-out, Allow/Lock/Alt, launch grants, parent chain, menus, cross-process requests, SPI values");
}
/* fx-hlupd12u: "The calling process was started by the foreground process"
 * (Microsoft Learn, SetForegroundWindow) when the foreground process is the
 * shell itself. Trial upd12u boot 84: the owner answered the AutoPlay prompt,
 * Half-Life (pid 35) showed its window 7.5 s later, and a press on the
 * desktop in between had ended the launch grant: "[desktop] foreground
 * refused pid=35 window=13 why=activate foreground=0 input=0 lock=0", three
 * times; the launcher never got its 640x480 full-screen mode. */
static int flash_ex(int root, unsigned id, unsigned flags, unsigned count, unsigned timeout)
{
    flush();
    struct ciuki_message m; msg(&m,DESK_V3_FLASH,12,id,1); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,flags); desk_put32(m.data+20,count); desk_put32(m.data+24,timeout);
    struct desk_packet parsed; assert(desk_parse(&m,1,NULL,&parsed));
    assert(!desk_v3_receive(&d,root,&m)); flush();
    return fg_result(token);
}
static void fglock_flashing(void)
{
    unsigned saved_leases=leases, saved_revokes=revokes, saved_calls=revoke_calls;
    setup(); d.now_ns=1000000000ull;
    struct ciuki_message result; struct desk_packet parsed;
    desk_v3_message(&result,DESK_V3_RESULT,8,1,1,1);
    desk_put32(result.data+16,DESK_V3_FLASH); desk_put32(result.data+20,1);
    assert(desk_parse(&result,0,NULL,&parsed));
    desk_put32(result.data+20,2); assert(!desk_parse(&result,0,NULL,&parsed));
    desk_put32(result.data+16,DESK_V3_ACTIVATE); desk_put32(result.data+20,1);
    assert(!desk_parse(&result,0,NULL,&parsed));
    int ra=peer(10,42), a=create(ra,20,1,1,0,0);
    int rb=peer(11,43), b=create(rb,21,1,1,0,0);
    desk_focus(&d,a);
    struct desk_client *c=&d.clients[b];
    /* Two complete tray-only cycles, 200 ms per transition. */
    assert(!flash_ex(rb,1,2,2,200) && !c->flash_caption && c->flash_tray && d.focus==a);
    desk_scene_reconcile(&d); assert(d.task_shown[b].flags&1u);
    d.now_ns+=199000000ull; desk_heartbeat(&d,d.now_ns); assert(c->flash_tray);
    d.now_ns+=1000000ull; desk_heartbeat(&d,d.now_ns); assert(!c->flash_tray && !c->flash_caption);
    d.now_ns+=200000000ull; desk_heartbeat(&d,d.now_ns); assert(c->flash_tray);
    d.now_ns+=200000000ull; desk_heartbeat(&d,d.now_ns); assert(!c->flash_tray);
    d.now_ns+=200000000ull; desk_heartbeat(&d,d.now_ns); assert(!c->flash_tray && d.focus==a);
    /* Caption-only, default caret period; return the prior caption state. */
    d.sh.cfg.cursor_blink_ms=650;
    assert(!flash_ex(rb,1,1,1,0) && c->flash_caption && !c->flash_tray);
    desk_scene_reconcile(&d); assert(!(d.task_shown[b].flags&1u));
    d.now_ns+=649000000ull; desk_heartbeat(&d,d.now_ns); assert(c->flash_caption);
    assert(flash_ex(rb,1,0,0,0)==1 && !c->flash_caption && !c->flash_tray);
    assert(!flash_ex(rb,1,1,1,0));
    d.now_ns+=650000000ull; desk_heartbeat(&d,d.now_ns); assert(!c->flash_caption && !c->flash_tray);
    /* TIMER ignores count and continues even after activation. */
    assert(!flash_ex(rb,1,3|4,1,25));
    desk_notice_attention(&d,b); /* a refused activation must not cancel TIMER */
    assert(!c->notice_flash_ns && !c->tray_flash);
    d.now_ns+=10000000000ull; desk_heartbeat(&d,d.now_ns); assert(c->flash_caption && c->flash_tray);
    desk_focus(&d,b);
    d.now_ns+=25000000ull; desk_heartbeat(&d,d.now_ns); assert(!c->flash_caption && !c->flash_tray);
    d.now_ns+=25000000ull; desk_heartbeat(&d,d.now_ns); assert(c->flash_caption && c->flash_tray);
    assert(!flash_ex(rb,1,0,0,0) && !c->flash_caption && !c->flash_tray); /* active caption was inverted */
    desk_focus(&d,a);
    assert(!flash_ex(rb,1,2|12,0,10));
    for (unsigned k=0;k<8;k++) { d.now_ns+=10000000ull; desk_heartbeat(&d,d.now_ns); assert(c->flash_tray==(int)(k&1u)); }
    desk_focus(&d,b); assert(!c->flash_caption && !c->flash_tray);
    d.now_ns+=100000000ull; desk_heartbeat(&d,d.now_ns); assert(!c->flash_tray);
    assert(flash_ex(rb,1,3|12,0,10)==1 && !c->flash_caption && !c->flash_tray); /* already foreground */
    /* Large counts do not wrap; zero finite count does not start a timer. */
    desk_focus(&d,a); assert(!flash_ex(rb,1,2,UINT32_MAX,1));
    d.now_ns+=4000000000000000ull; desk_heartbeat(&d,d.now_ns);
    assert(c->flash_tray && !flash_ex(rb,1,0,0,0));
    assert(!flash_ex(rb,1,3,0,1) && !c->flash_caption && !c->flash_tray);
    /* Legacy FlashWindow still inverts once and cancels an Ex timer. */
    assert(!flash_ex(rb,1,3|4,0,10));
    struct ciuki_message m; msg(&m,DESK_V3_FLASH,4,1,1); m.sender_pid=43; desk_put32(m.data+16,0);
    assert(!desk_v3_receive(&d,rb,&m) && !c->flash_caption && !c->flash_tray);
    d.now_ns+=100000000ull; desk_heartbeat(&d,d.now_ns); assert(!c->flash_caption && !c->flash_tray);
    /* FlashWindow after Ex reads the desktop's actual phase, rather than a
     * stale USER cache, while old four-byte clients keep their zero result. */
    assert(!flash_ex(rb,1,1|4,0,10));
    msg(&m,DESK_V3_FLASH,8,1,1); m.sender_pid=43;
    desk_put32(m.data+16,1); desk_put32(m.data+20,0);
    struct desk_packet inversion; assert(desk_parse(&m,1,NULL,&inversion));
    assert(!desk_v3_receive(&d,rb,&m)); flush();
    assert(fg_result(token)==1 && !c->flash && !c->flash_caption && !c->flash_next_ns);
    desk_put32(m.data+20,1); assert(!desk_parse(&m,1,NULL,&inversion));
    /* A background flash changes neither exclusive ownership nor mode. */
    d.v3_lease=lease; request_lease(ra,1);
    uint32_t held=d.v3_lease_tuple.token; unsigned before=revokes;
    assert(d.v3_lease_state==1 && !flash_ex(rb,1,2|12,0,20));
    d.now_ns+=20000000ull; desk_heartbeat(&d,d.now_ns);
    assert(d.focus==a && d.v3_lease_state==1 && d.v3_lease_tuple.token==held && revokes==before);
    desk_drop_client(&d,b); assert(!d.clients[b].flash_next_ns && d.v3_lease_state==1);
    cleanup(); leases=saved_leases; revokes=saved_revokes; revoke_calls=saved_calls;
    puts("PASS fx-fglock FlashWindowEx: finite count, period/default, caption/tray, TIMER/NOFG, STOP, overflow and legacy cancellation");
}
/* fx-hlreturn round 3 (review r2, finding 2): DESK_FG_MAY (protocol.h).
 * DirectDraw asks it before it shows and activates a hidden exclusive window:
 * the answer is DESK_V3_ACTIVATE's for that window, and the question changes
 * nothing (no focus, flash, order, counter or record). */
static void hlreturn_fg_may(void)
{
    struct ciuki_message m; struct desk_packet p;
    desk_v3_message(&m,DESK_V3_FOREGROUND,16,7,0,0); desk_put32(m.data+16,DESK_FG_MAY); desk_put32(m.data+28,0x500);
    check_packet(&m,1,NULL); assert(desk_parse(&m,1,NULL,&p) && p.index==DESK_FG_MAY && p.values[1]==0x500);
    desk_put32(m.data+28,0); assert(!desk_parse(&m,1,NULL,&p));                           /* the window is named */
    desk_put32(m.data+28,0x500); desk_put32(m.data+20,1); assert(!desk_parse(&m,1,NULL,&p)); /* no value */
    desk_put32(m.data+20,0); desk_put32(m.data+24,1); assert(!desk_parse(&m,1,NULL,&p));    /* no flags */

    setup(); d.now_ns=1000000000ull;
    int ra=peer(10,42), a=create(ra,20,1,1,0,0);
    int rb=peer(11,43), b=create(rb,21,1,1,0,0);
    int hidden=create_state(rb,22,2,1,0,0,2); d.clients[hidden].v3_win32_hwnd=0x500;
    desk_focus(&d,a); d.now_ns+=1000000; fg_key(0x1e,1); fg_key(0x1e,0);   /* the user works in A */
    assert(d.focus==a && d.clients[hidden].minimized==2);
    unsigned refused=d.fg.refused, admitted=d.fg.admitted;
    uint64_t order=d.clients[hidden].order, border=d.clients[b].order;
    /* B may not take the foreground: refused, and nothing happens. */
    assert(fg_request(rb,DESK_FG_MAY,0,0,0x500)==-EACCES);
    assert(d.focus==a && d.fg.refused==refused && d.fg.admitted==admitted && d.clients[hidden].order==order &&
           d.clients[b].order==border && d.clients[hidden].minimized==2 && !d.clients[hidden].tray_flash &&
           !d.clients[b].tray_flash && !d.clients[hidden].notice_flash_ns && !d.clients[b].notice_flash_ns);
    /* The activation of B's shown window gives the same answer (with its flash). */
    assert(fg_activate(rb,1)==-EACCES && d.focus==a && d.clients[b].tray_flash);
    /* A window the desktop does not know (or of another process): the activation decides. */
    assert(!fg_request(rb,DESK_FG_MAY,0,0,0x999) && !fg_request(ra,DESK_FG_MAY,0,0,0x500) && d.focus==a);
    /* The foreground process's own hidden window. */
    int ah=create_state(ra,23,2,1,0,0,2); d.clients[ah].v3_win32_hwnd=0x600;
    assert(!fg_request(ra,DESK_FG_MAY,0,0,0x600) && d.focus==a && d.clients[ah].minimized==2);
    /* The lock time-out expires: B may, and still nothing is shown or focused. */
    d.now_ns+=200000000000ull;
    assert(!fg_request(rb,DESK_FG_MAY,0,0,0x500) && d.focus==a && d.clients[hidden].minimized==2);
    /* LockSetForegroundWindow of the foreground process: refused again. */
    d.now_ns+=1000; fg_key(0x1e,1); fg_key(0x1e,0);
    assert(!fg_request(ra,DESK_FG_LOCK,0,0,0) && d.fg.lock_pid==42);
    d.now_ns+=300000000000ull; assert(fg_request(rb,DESK_FG_MAY,0,0,0x500)==-EACCES);
    /* An AutoPlay window keeps its own rule, as DESK_V3_ACTIVATE does. */
    d.clients[hidden].launch_origin=DESK_LAUNCH_AUTOPLAY;
    assert(!fg_request(rb,DESK_FG_MAY,0,0,0x500) && d.focus==a && d.clients[hidden].minimized==2);
    cleanup();
    puts("PASS fx-hlreturn round 3 desktop: DESK_FG_MAY answers as the activation would, without focus, flash, order or record");
}
/* fx-hlreturn round 4 (review r3, finding 3): a program refused the
 * foreground stays reachable. DirectDraw's SetDisplayMode shows its hidden
 * exclusive window without activating it (SW_SHOWNA, a PLACE without an
 * activation) and asks for the foreground once (SetForegroundWindow, a
 * DESK_V3_ACTIVATE): refused, the window keeps a taskbar button that flashes
 * (Microsoft Learn, SetForegroundWindow: "Windows flashes the taskbar
 * button of the window to notify the user"; fx-xprocwin round 2),
 * while its retries only ask DESK_FG_MAY, which changes nothing. The user's
 * click on the button activates it: the program receives the desktop's
 * activation (USER: WM_ACTIVATEAPP(TRUE), the retry of the mode) and its
 * foreground requests are then allowed. */
static void hlreturn_reachable(void)
{
    setup(); d.now_ns=1000000000ull;
    int ra=peer(10,42), a=create(ra,20,1,1,0,0);
    int rb=peer(11,43), b=create_state(rb,21,1,1,0,0,2); d.clients[b].v3_win32_hwnd=0x500;
    desk_focus(&d,a); d.now_ns+=1000000; fg_key(0x1e,1); fg_key(0x1e,0);   /* the user works in A */
    assert(d.focus==a && d.clients[b].minimized==2 && !desk_task_visible(&d.clients[b]));
    /* SetCooperativeLevel's query: refused, nothing changes (round 3). */
    assert(fg_request(rb,DESK_FG_MAY,0,0,0x500)==-EACCES && d.focus==a && !d.clients[b].tray_flash);
    /* SetDisplayMode: shown without activation, then the foreground request. */
    place_state(rb,b,0); flush();
    assert(d.focus==a && !d.clients[b].minimized && desk_task_visible(&d.clients[b]));
    unsigned refused=d.fg.refused;
    assert(fg_activate(rb,1)==-EACCES && d.focus==a && d.fg.refused==refused+1);
    assert(d.clients[b].tray_flash && d.clients[b].notice_flash_ns);
    /* The program's retries ask the policy only. */
    uint64_t order=d.clients[b].order;
    for (unsigned k=0;k<5;k++) assert(fg_request(rb,DESK_FG_MAY,0,0,0x500)==-EACCES);
    assert(d.focus==a && d.fg.refused==refused+1 && d.clients[b].order==order && d.clients[b].tray_flash);
    /* The flashes end; the button stays highlighted until the activation. */
    for (unsigned k=0;k<16;k++) { d.now_ns+=DESK_NOTICE_FLASH_NS; desk_notice_attention_tick(&d,b); }
    assert(d.clients[b].tray_flash && d.clients[b].notice_flash_ns==UINT64_MAX && d.focus==a);
    /* The click on its taskbar button. */
    struct desk_box button=desk_task_button(&d,b); assert(button.w>0 && button.h>0);
    struct ciuki_input_event move={.type=CIUKI_INPUT_MOTION,.source=DESK_ACCESS_SOURCE,
                                   .value=button.x+button.w/2-d.mouse_x,.value2=button.y+button.h/2-d.mouse_y};
    struct ciuki_input_event down={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1}, up=down; up.value=0;
    flush(); unsigned before=fake_sent;
    desk_input(&d,&move); desk_input(&d,&down); desk_input(&d,&up); flush();
    assert(d.focus==b && !d.clients[b].tray_flash && !d.clients[b].notice_flash_ns && !d.clients[b].flash);
    int told=0;
    for (unsigned k=before;k<fake_sent;k++)
        if (fake_destinations[k]==11 && fake_messages[k].data[1]==DESK_V3_ACTIVATE &&
            desk_get32(fake_messages[k].data+8)==1 && desk_get32(fake_messages[k].data+16)==1) told++;
    assert(told==1);
    /* Now the foreground process: the retry is allowed. */
    assert(!fg_request(rb,DESK_FG_MAY,0,0,0x500) && !fg_activate(rb,1) && d.focus==b);
    cleanup();
    puts("PASS fx-hlreturn round 4 desktop: a refused exclusive window is shown with a flashing button; the click activates it");
}
/* fx-hlreturn round 6 (T23 trial boot 187): DirectDraw shows a hidden
 * exclusive window right before it asks for the display mode, because the
 * desktop grants a mode only to the active application and activates no
 * hidden window. Windows shows that window only after the mode change (Wine
 * 10.0 dlls/ddraw/ddraw.c device_parent_mode_changed: SWP_SHOWWINDOW |
 * SWP_NOACTIVATE once the mode is set); on the T23 the launcher stood 0.7 s
 * on the old desktop, first dark, then drawn at 640x480. Its PLACE carries
 * DESK_V3_PLACE_MODE: out of the scene and of hit testing (the old desktop
 * stays on the screen) until the mode request is answered, the activation
 * refused, the window hidden, or DESK_MODE_SHOW_NS. */
static int mode_show_pixel(int i)
{
    assert(!desk_redraw(&d));
    struct desk_box b=desk_content(&d.clients[i]);
    return d.pixels[(b.y+20)*d.width+b.x+20]==0x7498b0;
}
static void hlreturn_mode_show(void)
{
    /* The later cases count leases and revocations from here (input_and_lease). */
    unsigned saved_leases=leases, saved_revokes=revokes, saved_calls=revoke_calls;
    struct ciuki_message m; struct desk_packet p; struct ciuki_surface_info s={24,32,32,128,1,4096};
    msg(&m,DESK_V3_PLACE,28,1,1); desk_put32(m.data+24,32); desk_put32(m.data+28,32); desk_put32(m.data+32,1);
    for (unsigned state=0;state<8;state++) {
        desk_put32(m.data+36,state);
        assert(desk_parse(&m,1,&s,&p)==(state<=3 || state==DESK_V3_PLACE_MODE || state==(3|DESK_V3_PLACE_MODE)));   /* round 7: state 3 too */
    }
    setup(); d.now_ns=1000000000ull;
    int ra=peer(10,43), a=create(ra,20,1,1,0,0);
    int rb=peer(11,42), b=create_state(rb,21,10,1,DESK_V3_POPUP,0,2);
    desk_focus(&d,a); flush();
    assert(!mode_show_pixel(b) && d.clients[b].minimized==2);
    /* SetDisplayMode: the show for the mode, the activation, the mode. */
    place_state(rb,b,DESK_V3_PLACE_MODE); flush();
    struct desk_box content=desk_content(&d.clients[b]);
    assert(!d.clients[b].minimized && d.clients[b].mode_show_until==d.now_ns+DESK_MODE_SHOW_NS);
    assert(desk_mode_show_deadline(&d)==d.clients[b].mode_show_until);
    assert(!desk_scene_visible(&d,&d.clients[b]) && desk_hit(&d,content.x+20,content.y+20)!=b);
    assert(!mode_show_pixel(b));
    assert(!fg_activate(rb,10) && d.focus==b && d.clients[b].mode_show_until && !mode_show_pixel(b));
    /* DirectDraw's topmost band keeps the hold: round 7, USER sends the bit on
     * every shown PLACE while the hold lasts. */
    place_state(rb,b,DESK_V3_PLACE_MODE); assert(d.clients[b].mode_show_until && !mode_show_pixel(b));
    d.v3_lease=lease; lease_error=0; unsigned granted=leases, blacks=present_blacks;
    request_lease(rb,10); flush();
    assert(d.v3_lease_state==1 && leases==granted+1 && !d.clients[b].mode_show_until);
    assert(desk_scene_visible(&d,&d.clients[b]) && desk_mode_show_deadline(&d)==UINT64_MAX);
    /* Round 7 (review r6, finding 1): the window entered the scene before the
     * grant's restack, so the grant is a plain direct lease: no black "hide"
     * hold (COMPOSE BLACK) and no composition. */
    printf("TRACE fx-hlreturn round 7 desktop grant hold_until=%llu composed=%d blacks=%u\n",
        (unsigned long long)d.v3_mode_hold_until,d.v3_lease_composed,present_blacks-blacks);
    assert(!d.v3_mode_hold_until && !d.v3_lease_composed && present_blacks==blacks);
    desk_v3_revoke(&d); flush(); assert(!d.v3_lease_state);
    cleanup();
    /* The companion variant: a visible window of the same program (its
     * launcher, a console), the game holding an exclusive pointer. Round 6
     * composed the lease (the companion seen beside a hidden drawable), which
     * released the game's pointer at the grant. */
    setup(); d.now_ns=1000000000ull;
    ra=peer(10,43); a=create(ra,20,1,1,0,0);
    rb=peer(11,42); b=create_state(rb,21,10,1,DESK_V3_POPUP,0,2);
    int companion=create(rb,22,11,1,0,0);
    desk_focus(&d,a); flush();
    place_state(rb,b,DESK_V3_PLACE_MODE); flush();
    assert(!fg_activate(rb,10) && d.focus==b && d.clients[b].mode_show_until);
    df_pointer(rb,10,DESK_V3_CAPTURE|DESK_V3_RELATIVE);
    assert(d.v3_pointer_window==b+1 && desk_scene_visible(&d,&d.clients[companion]));
    d.v3_lease=lease; lease_error=0; blacks=present_blacks;
    request_lease(rb,10); flush();
    printf("TRACE fx-hlreturn round 7 desktop companion hold_until=%llu composed=%d pointer=%d blacks=%u\n",
        (unsigned long long)d.v3_mode_hold_until,d.v3_lease_composed,d.v3_pointer_window,present_blacks-blacks);
    assert(d.v3_lease_state==1 && !d.clients[b].mode_show_until);
    assert(!d.v3_mode_hold_until && !d.v3_lease_composed && present_blacks==blacks);
    assert(d.v3_pointer_window==b+1);
    desk_v3_revoke(&d); flush(); assert(!d.v3_lease_state);
    cleanup();
    /* Refused by the foreground lock: the window waits on the desktop,
     * reachable, its button flashing (round 4). */
    setup(); d.now_ns=1000000000ull;
    ra=peer(10,43); a=create(ra,20,1,1,0,0);
    rb=peer(11,42); b=create_state(rb,21,10,1,DESK_V3_POPUP,0,2);
    desk_focus(&d,a); d.now_ns+=1000000; fg_key(0x1e,1); fg_key(0x1e,0);
    place_state(rb,b,DESK_V3_PLACE_MODE); flush();
    assert(d.clients[b].mode_show_until && !mode_show_pixel(b));
    assert(fg_activate(rb,10)==-EACCES && d.focus==a && d.clients[b].tray_flash);
    content=desk_content(&d.clients[b]);
    assert(!d.clients[b].mode_show_until && desk_scene_visible(&d,&d.clients[b]) && mode_show_pixel(b));
    assert(desk_hit(&d,content.x+20,content.y+20)==b);
    cleanup();
    /* The mode refused (here: the activation was granted, then a menu of
     * the shell is open), the time bound, and the hide. */
    setup(); d.now_ns=1000000000ull;
    rb=peer(11,42); b=create_state(rb,21,10,1,DESK_V3_POPUP,0,2);
    place_state(rb,b,DESK_V3_PLACE_MODE); assert(!fg_activate(rb,10) && d.focus==b);
    d.v3_lease=lease; lease_error=-EIO; unsigned refused=leases;
    {
        struct ciuki_message r; msg(&r,DESK_V3_LEASE,16,10,1); r.sender_pid=42;
        desk_put32(r.data+16,1); desk_put32(r.data+20,320); desk_put32(r.data+24,200); desk_put32(r.data+28,8);
        assert(desk_v3_receive(&d,rb,&r)==-EIO);
    }
    lease_error=0; flush();
    assert(leases==refused && !d.v3_lease_state && !d.clients[b].mode_show_until && mode_show_pixel(b));
    place_state(rb,b,2); place_state(rb,b,DESK_V3_PLACE_MODE);
    uint64_t until=d.clients[b].mode_show_until; assert(until);
    d.now_ns=until-1; desk_animation_tick(&d); assert(d.clients[b].mode_show_until==until && !mode_show_pixel(b));
    d.now_ns=until; desk_animation_tick(&d); assert(!d.clients[b].mode_show_until && mode_show_pixel(b));
    place_state(rb,b,2); place_state(rb,b,DESK_V3_PLACE_MODE); assert(d.clients[b].mode_show_until);
    place_state(rb,b,2); assert(!d.clients[b].mode_show_until && d.clients[b].minimized==2);
    /* A window already on the screen is not taken off it. */
    place_state(rb,b,0); assert(mode_show_pixel(b));
    place_state(rb,b,DESK_V3_PLACE_MODE); assert(!d.clients[b].mode_show_until && mode_show_pixel(b));
    cleanup(); leases=saved_leases; revokes=saved_revokes; revoke_calls=saved_calls;
    puts("PASS fx-hlreturn round 6 desktop: a window shown for its display mode stays off the old desktop until the mode is answered");
}
/* fx-hlreturn round 7 (review r6, finding 3): the hold ends with the request.
 * USER sends the bit on every shown PLACE while it lasts, and a shown PLACE
 * without it is USER's end (SetDisplayMode returned with no answer, or the
 * program blocks idle in its message loop); a
 * maximised window (state 3) is held too; a refusal USER retries (busy) keeps
 * it for the retry; the CDS mode's BORROW is an answer; the time bound is only
 * a safety limit, the kernel's lease timeout. */
_Static_assert(DESK_MODE_SHOW_NS==10000000000ull,"fx-hlreturn round 7: the hold's safety limit is the 10 s lease timeout");
static void hlreturn_mode_hold(void)
{
    unsigned saved_leases=leases, saved_revokes=revokes, saved_calls=revoke_calls;
    setup(); d.now_ns=1000000000ull;
    int ra=peer(10,43), a=create(ra,20,1,1,0,0);
    int rb=peer(11,42), b=create_state(rb,21,10,1,DESK_V3_POPUP,0,2);
    desk_focus(&d,a); flush();
    /* USER's end: a shown PLACE without the bit. */
    place_state(rb,b,DESK_V3_PLACE_MODE); assert(d.clients[b].mode_show_until && !mode_show_pixel(b));
    assert(!fg_activate(rb,10) && d.focus==b);
    place_state(rb,b,DESK_V3_PLACE_MODE); assert(d.clients[b].mode_show_until && !mode_show_pixel(b));
    place_state(rb,b,0);
    assert(!d.clients[b].mode_show_until && desk_scene_visible(&d,&d.clients[b]) && mode_show_pixel(b));
    /* Maximised: state 3 with the bit holds, a plain state 3 ends it. */
    place_state(rb,b,2); assert(d.clients[b].minimized==2);
    place_state(rb,b,3|DESK_V3_PLACE_MODE);
    assert(!d.clients[b].minimized && d.clients[b].mode_show_until==d.now_ns+DESK_MODE_SHOW_NS && !mode_show_pixel(b));
    place_state(rb,b,3); assert(!d.clients[b].mode_show_until && mode_show_pixel(b));
    /* Busy (the application is not the active one: USER retries only while
     * it is, or gives up and SetDisplayMode's return ends the hold): kept. */
    place_state(rb,b,2); desk_focus(&d,a); flush();
    place_state(rb,b,DESK_V3_PLACE_MODE); assert(d.clients[b].mode_show_until);
    d.v3_lease=lease; lease_error=0; unsigned granted=leases;
    {
        struct ciuki_message r; msg(&r,DESK_V3_LEASE,16,10,1); r.sender_pid=42;
        desk_put32(r.data+16,1); desk_put32(r.data+20,320); desk_put32(r.data+24,200); desk_put32(r.data+28,8);
        assert(desk_v3_receive(&d,rb,&r)==-EBUSY);
    }
    flush();
    assert(leases==granted && !d.v3_lease_state && d.clients[b].mode_show_until && !mode_show_pixel(b));
    /* ... and the retry, once the window is activated, is granted with it in the scene. */
    assert(!fg_activate(rb,10) && d.focus==b);
    unsigned blacks=present_blacks;
    request_lease(rb,10); flush();
    assert(d.v3_lease_state==1 && leases==granted+1 && !d.clients[b].mode_show_until);
    assert(!d.v3_mode_hold_until && !d.v3_lease_composed && present_blacks==blacks);
    desk_v3_revoke(&d); flush(); assert(!d.v3_lease_state);
    cleanup();
    /* The CDS mode's BORROW answers the mode of a held window of the same
     * program (user32 display.c display_lease: the same mode as the
     * program's ChangeDisplaySettings carrier). */
    setup(); d.now_ns=1000000000ull;
    rb=peer(11,42); int g=create(rb,20,9,1,DESK_V3_POPUP,0); b=create_state(rb,21,10,1,DESK_V3_POPUP,0,2);
    desk_focus(&d,g); flush();
    d.v3_lease=lease; lease_error=0; request_lease(rb,9); flush();
    assert(d.v3_lease_state==1);
    d.v3_lease_cds=1;   /* as a carrier's (DESK_V3_LEASE_CARRIER) grant records it */
    place_state(rb,b,DESK_V3_PLACE_MODE); assert(d.clients[b].mode_show_until);
    assert(!fg_activate(rb,10) && d.focus==b && d.v3_lease_state==1);
    blacks=present_blacks;
    {
        struct ciuki_message r; msg(&r,DESK_V3_LEASE,16,10,1); r.sender_pid=42;
        desk_put32(r.data+16,DESK_V3_LEASE_BORROW); desk_put32(r.data+20,320); desk_put32(r.data+24,200); desk_put32(r.data+28,8);
        assert(!desk_v3_receive(&d,rb,&r));
    }
    flush();
    printf("TRACE fx-hlreturn round 7 desktop borrow held=%d drawable=%u hold_until=%llu composed=%d blacks=%u\n",
        d.clients[b].mode_show_until!=0,d.v3_lease_drawable,(unsigned long long)d.v3_mode_hold_until,d.v3_lease_composed,
        present_blacks-blacks);
    assert(!d.clients[b].mode_show_until && d.v3_lease_drawable==d.clients[b].window_id);
    assert(!d.v3_mode_hold_until && present_blacks==blacks);
    desk_v3_revoke(&d); flush(); assert(!d.v3_lease_state);
    cleanup(); leases=saved_leases; revokes=saved_revokes; revoke_calls=saved_calls;
    puts("PASS fx-hlreturn round 7 desktop: a window held for its mode enters the scene before the grant, and the hold ends with the request");
}
static void fglock_fullscreen(void)
{
    unsigned saved_leases=leases, saved_revokes=revokes, saved_calls=revoke_calls;
    setup(); d.now_ns=1000000000ull;
    int ra=peer(10,42), a=create_size(ra,20,1,1,DESK_V3_POPUP,0,320,200);
    d.v3_lease=lease; lease_error=0; request_lease(ra,1);
    assert(d.v3_lease_state==1 && d.focus==a);
    unsigned before=revokes;
    uint32_t held=d.v3_lease_tuple.token;
    fake_channel(90); int native=desk_add_client(&d,90); assert(native>=0);
    struct ciuki_message message;
    desk_message(&message,DESK_HELLO,4); message.data[0]=DESK_SHELL_VERSION; message.sender_pid=99;
    desk_receive(&d,native,&message);
    fake_surface(91,120,80,0x123456);
    desk_message(&message,DESK_CREATE_WINDOW,20); message.data[0]=DESK_SHELL_VERSION; message.sender_pid=99;
    message.fd_count=1; message.fds[0]=91;
    desk_put32(message.data+4,120); desk_put32(message.data+8,80); desk_put32(message.data+12,4); memcpy(message.data+16,"Test",4);
    desk_receive(&d,native,&message);
    assert(d.clients[native].window && d.focus==a && d.clients[native].tray_flash &&
        d.clients[native].order<d.clients[a].order && d.v3_lease_tuple.token==held && revokes==before);
    /* A system-modal bit is invalid on a tooltip, desktop component or
     * no-activate popup; ordinary modal/topmost combinations remain legal. */
    struct desk_packet parsed;
    msg(&message,DESK_CREATE_WINDOW,36,4,1); message.fd_count=1; message.fds[0]=91;
    desk_put32(message.data+16,DESK_V3_SYSTEM_MODAL|DESK_V3_TOOL);
    desk_put32(message.data+36,120); desk_put32(message.data+40,80); desk_put32(message.data+44,1);
    assert(!desk_parse(&message,1,&d.clients[native].info,&parsed));
    desk_put32(message.data+16,DESK_V3_SYSTEM_MODAL|DESK_V3_POPUP|DESK_V3_TIP);
    assert(!desk_parse(&message,1,&d.clients[native].info,&parsed));
    desk_put32(message.data+16,DESK_V3_SYSTEM_MODAL|DESK_V3_POPUP);
    assert(desk_parse(&message,1,&d.clients[native].info,&parsed));
    /* No desktop-observed input, an expired timeout and grants (including
     * the self-test privilege) must all preserve exclusive ownership. */
    int first_peer=-1, first_window=-1;
    for (unsigned k=0;k<8;k++) {
        int rb=peer(30+(int)k,43+k);
        if (!k) first_peer=rb;
        d.clients[rb].launch_origin=k==0 ? DESK_LAUNCH_AUTOPLAY : k==1 ? DESK_LAUNCH_STARTUP : DESK_LAUNCH_CLIENT;
        d.clients[rb].selftest=k==2;
        desk_fg_grant(&d,43+k); d.clients[rb].fg_grant_ns=d.now_ns;
        d.now_ns+=300000000000ull;
        int b=create(rb,50+(int)k,1,1,k&1 ? DESK_V3_TOPMOST : 0,0);
        if (!k) first_window=b;
        assert(d.focus==a && d.clients[b].tray_flash && d.clients[b].order<d.clients[a].order);
        assert(fg_activate(rb,1)==-EACCES && d.focus==a);
        assert(!desk_fg_client_may(&d,rb));
        assert(d.v3_lease_state==1 && d.v3_lease_tuple.token==held && revokes==before && !d.v3_lease_composed);
    }
    /* Zero disables the ordinary lock, but not fullscreen protection. */
    assert(!fg_request(ra,DESK_FG_SET_TIMEOUT,0,0,0));
    assert(!desk_fg_allowed(&d,43) && desk_fg_allowed(&d,42));
    int rb=first_peer;
    assert(rb>=0);
    assert(!desk_about_owned(&d,first_window,1,"Background\nAbout"));
    assert(d.about>=0 && d.focus==a && !d.v3_lease_composed && revokes==before &&
        d.clients[d.about].order<d.clients[a].order);
    desk_drop_client(&d,d.about);
    int tip=create(rb,71,3,1,DESK_V3_POPUP|DESK_V3_TOPMOST|DESK_OWNED_NOACTIVATE,1);
    assert(d.focus==a && d.clients[tip].order<d.clients[a].order && !d.v3_lease_composed && revokes==before);
    /* A real system-modal error composes above the drawable, unlike an
     * ordinary TOPMOST window. Its closing resumes the same lease. */
    int error=create(rb,70,2,1,DESK_V3_SYSTEM_MODAL|DESK_V3_TOPMOST,0);
    assert(d.focus==a && d.v3_lease_composed && revokes==before && d.clients[error].order>d.clients[a].order);
    desk_focus(&d,error); assert(d.v3_lease_state==1 && !d.clients[a].minimized);
    desk_drop_client(&d,error);
    assert(d.focus==a && !d.v3_lease_composed && d.v3_lease_tuple.token==held && revokes==before);
    /* UI-thread teardown sends CLOSE without hiding an owned modal first. */
    error=create(ra,72,2,1,DESK_V3_SYSTEM_MODAL|DESK_V3_MODAL,1);
    assert(d.clients[error].owner_id==d.clients[a].window_id && desk_modal_target(&d,a)==error);
    desk_focus(&d,error); assert(d.focus==error && d.v3_lease_state==1);
    msg(&message,DESK_CLOSE,0,2,1); desk_receive(&d,ra,&message);
    assert(!d.clients[error].window && d.focus==a && d.v3_lease_state==1 &&
           !d.v3_lease_composed && d.v3_lease_tuple.token==held && revokes==before);
    /* User Alt+Tab is the system's activation path and still leaves it. */
    key(0x38,1); key(0x0f,1); key(0x0f,0); key(0x38,0);
    assert(d.focus!=a && !d.v3_lease_state && revokes==before+1);
    assert(desk_fg_allowed(&d,43));
    cleanup();
    /* Explicit handoff by the fullscreen application itself remains valid:
     * AllowSetForegroundWindow (one PID/ANY) and foreign SetForegroundWindow. */
    for (unsigned path=0;path<6;path++) {
        setup(); d.now_ns=1000000000ull;
        ra=peer(10,42); a=create(ra,20,1,1,0,0);
        rb=peer(11,43); int target=create(rb,21,1,1,0,0);
        d.clients[target].v3_win32_hwnd=0x1234;
        desk_focus(&d,a); d.v3_lease=lease; request_lease(ra,1);
        unsigned prior=revokes;
        if (path<2) {
            unsigned to=path ? DESK_FG_ANY : 43;
            assert(!fg_request(ra,DESK_FG_ALLOW,to,0,0));
            if (path) {
                d.now_ns+=1000; fg_key(0x1e,1); fg_key(0x1e,0);
                assert(fg_activate(rb,1)==-EACCES && d.v3_lease_state==1);
                assert(!fg_request(ra,DESK_FG_ALLOW,to,0,0));
            }
            assert(!fg_activate(rb,1));
        } else if (path==2) assert(!fg_request(ra,DESK_FG_FOR,43,0,0x1234));
        else {
            assert(!fg_request(ra,DESK_FG_ALLOW,43,0,0));
            if (path==3) {
                assert(!fg_request(rb,DESK_FG_ALLOW,84,0,0));
                target=create(peer(12,84),22,1,1,0,0);
            } else if (path==4) assert(!fg_request(rb,DESK_FG_FOR,43,0,0x1234));
            else {
                d.process_chain=fg_chain;
                target=create(peer(12,44),22,1,1,0,0);   /* child of the exclusive owner */
            }
        }
        assert(d.focus==target && !d.v3_lease_state && revokes==prior+1);
        cleanup();
    }
    /* A DOS fullscreen owner gets the same programmatic protection even
     * though it does not have a Win32 presentation tuple. */
    setup(); ra=peer(10,42); a=create(ra,20,1,1,0,0); d.sh.lowres.memory.fullscreen=1;
    rb=peer(11,43); int b=create(rb,21,1,1,0,0);
    assert(d.focus==a && d.clients[b].tray_flash && !desk_fg_allowed(&d,43));
    desk_focus(&d,b); assert(d.focus==b);   /* user taskbar/click path */
    d.sh.lowres.memory.fullscreen=0;
    d.focus=-1; d.shell=0; d.now_ns=d.last_input_ns=1;
    assert(desk_fg_allowed(&d,999));   /* Windows' no-foreground-window condition */
    d.shell=1; desk_focus(&d,b);
    cleanup();
    leases=saved_leases; revokes=saved_revokes; revoke_calls=saved_calls;
    puts("PASS fx-fglock fullscreen: concurrent creates and activation keep lease, TOPMOST stays below, system-modal error composes, Alt+Tab switches, owner delegates/releases, DOS fullscreen protected");
}
static void hlupd12u_shell_foreground(void)
{
    setup(); d.now_ns=1000000000ull; d.process_chain=fg_chain;
    d.launch=fg_launch; d.program_count=1; snprintf(d.programs[0].name,sizeof(d.programs[0].name),"paint");
    assert(d.shell && d.focus<0);
    /* The answer to the prompt is a press on the shell; the shell starts the
     * program; the user presses on the desktop again while it loads. */
    fg_key(0x1c,1); fg_key(0x1c,0); assert(!d.fg.input_pid && d.fg.input_ns==d.now_ns);
    d.now_ns+=1000; fg_launch_pid=35; desk_launch_origin(&d,DESK_LAUNCH_AUTOPLAY,NULL);
    assert(desk_task_launch(&d,"paint",NULL)==35);
    d.now_ns+=7500000000ull; fg_key(0x1e,1); fg_key(0x1e,0);
    assert(!d.fg.input_pid && d.fg.input_ns==d.now_ns && d.focus<0);
    unsigned refused=d.fg.refused;
    int r35=peer(10,35), w35=create(r35,20,1,1,0,0);
    assert(d.focus==w35 && d.fg.refused==refused && !d.clients[w35].tray_flash);
    /* The Task Scheduler's program has no launch grant: it stays behind. */
    desk_focus(&d,-1); assert(d.focus<0);
    d.now_ns+=1000; fg_launch_pid=36; desk_launch_origin(&d,DESK_LAUNCH_SCHEDULE,NULL);
    assert(desk_task_launch(&d,"paint",NULL)==36);
    d.now_ns+=1000; fg_key(0x1e,1); fg_key(0x1e,0);
    int r36=peer(11,36), w36=create(r36,21,1,1,0,0);
    assert(d.focus!=w36 && d.fg.refused==refused+1 && d.clients[w36].tray_flash && !desk_fg_allowed(&d,36));
    /* So does a program the shell did not start. */
    int r43=peer(12,43), w43=create(r43,22,1,1,0,0);
    assert(d.focus!=w43 && d.fg.refused==refused+2 && !desk_fg_allowed(&d,43));
    /* "No menus are active" still comes first: an open Start menu refuses a
     * program whose grant has ended; closed, the shell is the foreground. */
    d.now_ns+=1000; fg_launch_pid=37; desk_launch_origin(&d,DESK_LAUNCH_SHELL,NULL);
    assert(desk_task_launch(&d,"paint",NULL)==37);
    d.now_ns+=1000; fg_key(0x1e,1); fg_key(0x1e,0);
    d.menu_open=1; assert(!desk_fg_allowed(&d,37));
    d.menu_open=0; assert(desk_fg_allowed(&d,37));
    /* Another program in the foreground that took the last press: the grant
     * has ended and the shell is not the foreground process (the existing
     * rule). Back on the desktop the shell is, and it started pid 37. */
    desk_focus(&d,w35); d.now_ns+=1000; fg_key(0x1e,1); fg_key(0x1e,0);
    assert(d.fg.input_pid==35 && !desk_fg_allowed(&d,37) && !desk_fg_allowed(&d,36));
    desk_focus(&d,-1); assert(d.focus<0 && desk_fg_allowed(&d,37) && !desk_fg_allowed(&d,36) && !desk_fg_allowed(&d,43));
    /* The child of a program the shell started (a disc's autorun program
     * that starts the game): fg_chain gives 47 the creators 46 and 45. */
    d.now_ns+=1000; fg_launch_pid=45; desk_launch_origin(&d,DESK_LAUNCH_AUTOPLAY,NULL);
    assert(desk_task_launch(&d,"paint",NULL)==45);
    d.now_ns+=1000; fg_key(0x1e,1); fg_key(0x1e,0); assert(!d.fg.input_pid && d.focus<0);
    refused=d.fg.refused;
    int r47=peer(13,47), w47=create(r47,23,1,1,0,0);
    assert(d.focus==w47 && d.fg.refused==refused);
    d.process_chain=NULL; d.launch=NULL; cleanup();
    puts("PASS fx-hlupd12u foreground: a program the shell started takes the foreground while the shell itself is the foreground process (AutoPlay, a press on the desktop meanwhile, a child of the started program); the scheduler's program, a program nobody started for the user, an open menu and another program in the foreground still refuse it");
}
/* fx-xprocwin round 3 (lead decisions of 2026-11-23): programs' own Win32
 * menus count as "menus active"; a launch a background program asks for
 * gives the new process no foreground right; WindowFromPoint hits Win32
 * window rectangles whatever the appearance's frame scale. */
static int r3_open_grants=-1;
static int r3_open_path(struct desktop *dd, const char *path) { (void)path; r3_open_grants=desk_fg_request_grants(dd); return 0; }
static uint32_t r3_window_at(int root, int32_t x, int32_t y)
{
    flush(); struct ciuki_message m; msg(&m,DESK_V3_WINDOW_AT,8,0,0); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,(uint32_t)x); desk_put32(m.data+20,(uint32_t)y);
    assert(!desk_v3_receive(&d,root,&m)); flush();
    for (unsigned k=0;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_V3_WINDOW_AT && desk_get32(fake_messages[k].data+4)==token) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p)); return p.values[0];
    }
    assert(0); return 0;
}
/* fx-wormsmouse round 6 (build/codex/review-wormsmouse-4.md, finding 1):
 * SetCursorPos on the desktop's path. The desktop answers an accepted
 * DESK_V3_WARP with the window at the pointer's new position (the
 * DESK_V3_WINDOW_AT answer, with the WARP's token, window 0) before the
 * WARP's RESULT, found in the turn that applies the warp: Wine 10.0
 * server/queue.c set_cursor_pos moves the cursor and picks the receiver in
 * the one set_cursor request. USER sent a WINDOW_AT ahead of the WARP in
 * round 5; desk_receive_turn takes at most 16 packets of a connection a
 * turn, so the two could be answered in different turns with another
 * program's window shown in between. R6_WARP: the WARP of window ID of
 * ROOT's connection to screen point X,Y; its answer (HWND, PID; all ones
 * for none) and its RESULT error. */
static int r6_warp(int root, int window, int32_t x, int32_t y, uint32_t *hwnd, uint32_t *pid)
{
    flush(); unsigned before=fake_sent; struct ciuki_message m; struct desk_packet p;
    struct desk_box c=desk_content(&d.clients[window]);
    msg(&m,DESK_V3_WARP,8,d.clients[window].v3_id,d.clients[window].v3_generation); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,(uint32_t)(x-c.x)); desk_put32(m.data+20,(uint32_t)(y-c.y));
    check_packet(&m,1,NULL);
    (void)desk_v3_receive(&d,root,&m); flush();
    int answer=-1, result=-1;
    for (unsigned k=before;k<fake_sent;k++) if (desk_get32(fake_messages[k].data+4)==token) {
        if (fake_messages[k].data[1]==DESK_V3_WINDOW_AT && answer<0) answer=(int)k;
        if (fake_messages[k].data[1]==DESK_V3_RESULT && result<0) result=(int)k;
    }
    assert(result>=0 && desk_parse(&fake_messages[result],0,NULL,&p) && p.index==DESK_V3_WARP);
    int error=p.result;
    *hwnd=*pid=0xffffffffu;
    if (answer>=0) {
        assert(answer<result && desk_parse(&fake_messages[answer],0,NULL,&p) && !p.window_id && !p.generation);
        *hwnd=p.values[0]; *pid=p.values[1];
    }
    return error;
}
static void wormsmouse_round6(void)
{
    setup();
    int ra=peer(10,42), a=create_size(ra,20,1,1,0,0,300,200), rb=peer(11,43), b=create(rb,21,2,1,0,0);
    d.clients[a].v3_win32_hwnd=0x100; d.clients[b].v3_win32_hwnd=0x200;
    desk_focus(&d,a); flush();
    struct desk_box fa=d.clients[a].frame, fb=d.clients[b].frame;
    uint32_t hwnd, pid;
    /* A's own window at the point: named, with its process. */
    int32_t px=fa.x+5, py=fa.y+fa.h-5;
    assert(!desk_contains(fb,px,py) || desk_layer_above(&d.clients[a],&d.clients[b]));
    assert(!r6_warp(ra,a,px,py,&hwnd,&pid) && hwnd==0x100 && pid==42);
    assert(d.mouse_x==px && d.mouse_y==py);
    /* Another program's window shown at the point between two warps (a
     * topmost one, above the focus): the next warp names it, as the window
     * at the point when the warp is applied. A WINDOW_AT answered before it
     * named A. */
    assert(r3_window_at(ra,px,py)==0x100);
    int rc=peer(12,44); fake_surface(22,120,80,0x445566);
    struct ciuki_message m; msg(&m,DESK_CREATE_WINDOW,40,1,1); m.sender_pid=44; m.fd_count=1; m.fds[0]=22;
    desk_put32(m.data+16,DESK_V3_TOPMOST); desk_put32(m.data+28,(uint32_t)(px-40)); desk_put32(m.data+32,(uint32_t)(py-40));
    desk_put32(m.data+36,120); desk_put32(m.data+40,80); desk_put32(m.data+44,1); desk_put32(m.data+48,4); memcpy(m.data+52,"Test",4);
    assert(!desk_v3_receive(&d,rc,&m));
    int cw=-1; for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].v3_peer==(unsigned)rc+1 && d.clients[i].v3_id==1) cw=i;
    assert(cw>=0 && desk_contains(d.clients[cw].frame,px,py)); d.clients[cw].v3_win32_hwnd=0x300;
    if (d.focus!=a) desk_focus(&d,a);   /* the warp is the focus program's (client.c DESK_V3_WARP) */
    assert(!r6_warp(ra,a,px,py,&hwnd,&pid));
    if (hwnd!=0x300) printf("fx-wormsmouse round 6 desktop: the WARP named %08x, not the window shown over the point\n",(unsigned)hwnd);
    assert(hwnd==0x300 && pid==44);
    /* The answer is for the position the warp set: clamped to the screen,
     * off every window (the shell's areas answer 0). */
    assert(!r6_warp(ra,a,9999,9999,&hwnd,&pid) && d.mouse_x==799 && d.mouse_y==599 && hwnd==0 && pid==0);
    /* A refused warp (not the focus program's) moves nothing and names no
     * window. */
    int32_t mx=d.mouse_x, my=d.mouse_y;
    assert(r6_warp(rb,b,fb.x+5,fb.y+5,&hwnd,&pid)==-EPERM && hwnd==0xffffffffu && d.mouse_x==mx && d.mouse_y==my);
    cleanup();
    puts("PASS fx-wormsmouse round 6 desktop: an accepted DESK_V3_WARP is answered with the window at the new position (DESK_V3_WINDOW_AT, the WARP's token) before its RESULT, in the turn that applies it; a refused one names none");
}
/* fx-wormsmouse round 7 (build/codex/review-wormsmouse-5.md): WindowFromPoint
 * walks the desktop's order. A DESK_V3_WINDOW_AT request may carry a third
 * word, a window USER passed over at the point (disabled, HTTRANSPARENT); the
 * answer is the next window down the desktop's order, as Wine 10.0
 * win32u/window.c window_from_point walks the server's ordered list. */
static uint32_t r7_window_at(int root, int32_t x, int32_t y, uint32_t below)
{
    flush(); struct ciuki_message m; msg(&m,DESK_V3_WINDOW_AT,12,0,0); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,(uint32_t)x); desk_put32(m.data+20,(uint32_t)y); desk_put32(m.data+24,below);
    if (below) check_packet(&m,1,NULL);
    assert(!desk_v3_receive(&d,root,&m)); flush();
    for (unsigned k=0;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_V3_WINDOW_AT && desk_get32(fake_messages[k].data+4)==token) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p)); return p.values[0];
    }
    assert(0); return 0;
}
static void wormsmouse_round7(void)
{
    setup();
    /* X and Z are one program's windows, Y another's; all three hold P. */
    int ra=peer(10,42), x=create_size(ra,20,1,1,0,0,300,200), z=create_size(ra,21,3,1,0,0,300,200);
    int rb=peer(11,43), y=create_size(rb,22,2,1,0,0,300,200);
    d.clients[x].v3_win32_hwnd=0x100; d.clients[z].v3_win32_hwnd=0x101; d.clients[y].v3_win32_hwnd=0x200;
    desk_focus(&d,y); desk_focus(&d,z); desk_focus(&d,x); flush();   /* the desktop's order: X, Z, Y */
    int32_t px=200, py=250;
    assert(desk_contains(d.clients[x].frame,px,py) && desk_contains(d.clients[y].frame,px,py) && desk_contains(d.clients[z].frame,px,py));
    assert(desk_layer_above(&d.clients[x],&d.clients[z]) && desk_layer_above(&d.clients[z],&d.clients[y]));
    assert(r3_window_at(ra,px,py)==0x100 && r7_window_at(ra,px,py,0)==0x100);
    uint32_t below_x=r7_window_at(ra,px,py,0x100), below_z=r7_window_at(ra,px,py,0x101);
    if (below_x!=0x101 || below_z!=0x200)
        printf("fx-wormsmouse round 7 desktop: below X %08x, below Z %08x\n",(unsigned)below_x,(unsigned)below_z);
    assert(below_x==0x101 && below_z==0x200);
    assert(r7_window_at(ra,px,py,0x200)==0);       /* nothing below Y at P: the desktop's background */
    assert(r7_window_at(ra,px,py,0x999)==0x100);   /* a window the desktop does not know: from the top */
    /* The request is 8 or 12 bytes; the answer keeps its reserved third word. */
    struct ciuki_message m; struct desk_packet p;
    msg(&m,DESK_V3_WINDOW_AT,16,0,0); assert(!desk_parse(&m,1,NULL,&p));
    msg(&m,DESK_V3_WINDOW_AT,12,0,0); desk_put32(m.data+24,0x100); assert(desk_parse(&m,1,NULL,&p) && p.values[0]==0x100);
    assert(!desk_parse(&m,0,NULL,&p));
    cleanup();
    puts("PASS fx-wormsmouse round 7 desktop: DESK_V3_WINDOW_AT below a window passed over answers the next window down the desktop's order (0 past the last, from the top for an unknown window)");
}
static int r3_launch(int root, int window, const char *title, const char *argument)
{
    flush(); struct ciuki_message m; size_t t=strlen(title), n=strlen(argument);
    msg(&m,DESK_V3_LAUNCH,(unsigned)(8+t+n),d.clients[window].v3_id,d.clients[window].v3_generation); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+16,(uint32_t)t); memcpy(m.data+20,title,t); desk_put32(m.data+20+t,(uint32_t)n); memcpy(m.data+24+t,argument,n);
    int e=desk_v3_receive(&d,root,&m); flush(); return e;
}
static void xprocwin_round3(void)
{
    struct ciuki_message m; struct desk_packet p;
    /* Protocol: DESK_FG_MENU, value 0 or 1, the owner window allowed. */
    desk_v3_message(&m,DESK_V3_FOREGROUND,16,7,0,0); desk_put32(m.data+16,DESK_FG_MENU); desk_put32(m.data+20,1); desk_put32(m.data+28,0x777);
    check_packet(&m,1,NULL); assert(desk_parse(&m,1,NULL,&p) && p.values[0]==1 && p.values[1]==0x777);
    desk_put32(m.data+20,2); assert(!desk_parse(&m,1,NULL,&p));
    desk_put32(m.data+20,0); desk_put32(m.data+24,1); assert(!desk_parse(&m,1,NULL,&p));

    setup(); d.now_ns=1000000000ull;
    int ra=peer(10,42), a=create(ra,20,1,1,0,0);
    int rb=peer(11,43), b=create(rb,21,1,1,0,0);
    desk_focus(&d,a); d.now_ns+=1000000; fg_key(0x1e,1); fg_key(0x1e,0);
    d.now_ns+=300000000000ull;   /* the lock time-out has expired: B may take the foreground */
    assert(desk_fg_allowed(&d,43) && !desk_fg_menus_active(&d,43));
    /* A opens its menu: nobody else may, A itself and a program just launched may. */
    assert(!fg_request(ra,DESK_FG_MENU,1,0,0x777) && d.clients[ra].fg_menu_hwnd==0x777);
    assert(desk_fg_menus_active(&d,43) && !desk_fg_menus_active(&d,42) && desk_fg_allowed(&d,42));
    assert(fg_activate(rb,1)==-EACCES && d.focus==a && d.clients[b].tray_flash);
    desk_fg_grant(&d,81); assert(desk_fg_allowed(&d,81));
    /* A menu counts only while its program holds the foreground (Windows ends
     * menu mode with WM_CANCELMODE when another window is activated). */
    desk_focus(&d,b); assert(!desk_fg_menus_active(&d,44)); desk_focus(&d,a);
    assert(desk_fg_menus_active(&d,44));
    assert(!fg_request(ra,DESK_FG_MENU,0,0,0) && !d.clients[ra].fg_menu_hwnd && desk_fg_allowed(&d,43));
    /* Window slots never carry it; a dropped connection leaves no menu behind. */
    assert(!fg_request(rb,DESK_FG_MENU,1,0,0x888)); desk_focus(&d,b); assert(desk_fg_menus_active(&d,42));
    desk_drop_client(&d,b); desk_drop_client(&d,rb); assert(!desk_fg_menus_active(&d,42));

    /* Requests of a background program start nothing with the foreground
     * right: a launch it asks for, or a shell-open the launch worker queues. */
    rb=peer(11,43); b=create(rb,21,1,1,0,0);
    desk_focus(&d,a); d.now_ns+=1000; fg_key(0x1e,1);
    desk_launch_origin(&d,DESK_LAUNCH_SHELL,NULL); assert(desk_fg_request_grants(&d));
    d.launch_request.fg_denied=1; assert(!desk_fg_request_grants(&d));
    memset(&d.launch_request,0,sizeof(d.launch_request));
    assert(desk_fg_client_may(&d,ra) && !desk_fg_client_may(&d,rb) && !desk_fg_client_may(&d,-1));
    d.launch=fg_launch; d.program_count=1; snprintf(d.programs[0].name,sizeof(d.programs[0].name),"files");
    d.clients[a].v3_win32_hwnd=0x100; d.clients[b].v3_win32_hwnd=0x200;
    fg_launch_pid=90; assert(!r3_launch(rb,b,"files","/Documents"));   /* ShellExecute of a folder (CiukiShellOpenFolder) */
    assert(!desk_fg_allowed(&d,90) && !d.launch_request.fg_denied);
    fg_launch_pid=91; assert(!r3_launch(ra,a,"files","/Documents")); assert(desk_fg_allowed(&d,91));
    d.open_path=r3_open_path; strcpy(d.clients[rb].application,"telegram"); strcpy(d.clients[ra].application,"telegram");
    assert(!r3_launch(rb,b,"shell-open","/Documents/a.txt") && r3_open_grants==0 && !d.launch_request.fg_denied);
    assert(!r3_launch(ra,a,"shell-open","/Documents/a.txt") && r3_open_grants==1);
    d.open_path=NULL; d.launch=NULL;
    cleanup();

    /* WindowFromPoint at the display scale: round 4 frames USER's captioned
     * windows as the desktop does, so GetWindowRect is the desktop's frame at
     * every DPI (xprocwin_round4 checks the frame itself). */
    for (int dpi=96;dpi<=144;dpi+=24) {
        setup();   /* the shell applies its own appearance first */
        struct appearance look; ap_default(&look,0); look.dpi=(uint16_t)dpi; desk_appearance_apply(&look);
        ra=peer(10,42); a=create(ra,20,1,1,0,0); d.clients[a].v3_win32_hwnd=0x100;
        struct desk_box c=desk_content(&d.clients[a]), f=d.clients[a].frame;
        assert(f.y==c.y-DESK_TITLE && DESK_TITLE==ap_scale(&look,24) && DESK_BORDER==ap_scale(&look,3));
        assert(r3_window_at(ra,c.x+5,c.y+5)==0x100);                                   /* the client area */
        assert(r3_window_at(ra,c.x+5,f.y)==0x100);                                     /* the top row of the scaled caption */
        assert(r3_window_at(ra,f.x,f.y)==0x100 && r3_window_at(ra,f.x-1,f.y)==0 && r3_window_at(ra,f.x,f.y-1)==0);
        assert(r3_window_at(ra,f.x+f.w-1,c.y+5)==0x100 && r3_window_at(ra,f.x+f.w,c.y+5)==0);
        assert(r3_window_at(ra,c.x+5,f.y+f.h-1)==0x100 && r3_window_at(ra,c.x+5,f.y+f.h)==0);
        cleanup(); desk_appearance_apply(NULL);
    }
    puts("PASS fx-xprocwin round 3: programs' Win32 menus are active menus, background programs' launches and shell-opens get no foreground right, WindowFromPoint hits Win32 rectangles at any DPI, SPI values marked for the registry");
}
/* fx-xprocwin round 4 (lead decisions of 2026-11-23 03:45). Decision 1: USER
 * frames a captioned top-level window with the frame the desktop draws at the
 * scheme's DPI (appearance.h ap_caption_frame over the record and flag the
 * desktop sends), so Win32 coordinates and desktop pixels agree; checked here
 * against the production DESK_FRAME_BORDER/DESK_FRAME_TITLE for the skin, a
 * changed colour, classic schemes, changed sizes, a High Contrast skin and
 * accessibility High Contrast at 96, 120 and 144 DPI. Decision 2: a refused
 * SetActiveWindow (DESK_V3_ACTIVATE_QUIET) does not flash. */
static int r4_input_flags(int root)
{
    flush(); unsigned before=fake_sent; struct ciuki_message m; struct desk_packet p;
    msg(&m,DESK_INPUT_SETTINGS,12,0,0); m.sender_pid=d.clients[root].pid;
    desk_put32(m.data+24,DESK_INPUT_APPEARANCE|DESK_INPUT_ACCESS|DESK_INPUT_MOUSE);
    assert(!desk_v3_receive(&d,root,&m)); flush();
    unsigned parts=0; int skin=-1;
    for (unsigned k=before;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_INPUT_STATE) {
        assert(desk_parse(&fake_messages[k],0,NULL,&p));
        if(!p.appearance_serial) {assert(p.count==DESK_INPUT_VALUES);continue;}
        assert(p.appearance_part==parts);
        int bit=!!(p.flags&DESK_INPUT_SKIN_CAPTION); assert(skin<0 || skin==bit); skin=bit; parts++;
    }
    assert(parts==DESK_APPEARANCE_PARTS); return skin;
}
static void r4_frame_case(const struct ciuki_settings *s, int root, int expect_skin, int border, int band)
{
    /* The desktop applies the settings as desk_shell_apply does. */
    d.sh.cfg=*s;
    if (desk_theme_use(cfg_effective_theme(&d.sh.cfg))) desk_theme_use(DESK_THEME_DEFAULT);
    desk_appearance_use(&d);
    /* What USER has: the record and its flag (DESK_INPUT_STATE), with its own High Contrast overlay
     * (sdk/win32/user32/system.c effective_appearance) when accessibility High Contrast is on. */
    static struct appearance w; int skin=cfg_win32_appearance(&d.sh.cfg,&w,0);
    assert(skin==expect_skin && r4_input_flags(root)==skin);
    int contrast=(s->access.contrast&ACC_ON) && access_scheme_valid(s->access.scheme) ? hc_index(s->access.scheme) : -1;
    if (contrast>=0) hc_appearance(&w,(unsigned)contrast);
    int bx, by; ap_caption_frame(&w,&bx,&by);   /* round 6: border + caption + 1 for every scheme */
    if (bx!=DESK_FRAME_BORDER || by!=DESK_FRAME_TITLE)
        fprintf(stderr,"round 4 frame: theme=%s dpi=%u USER %d/%d desktop %d/%d\n",s->theme,(unsigned)s->appearance.dpi,
                bx,by,DESK_FRAME_BORDER,DESK_FRAME_TITLE);
    assert(bx==DESK_FRAME_BORDER && by==DESK_FRAME_TITLE && bx==border && by==band);
}
static void xprocwin_round4(void)
{
    struct ciuki_message m; struct desk_packet p;
    /* Protocol: the quiet bit only on a client's activation. */
    msg(&m,DESK_V3_ACTIVATE,8,1,1); desk_put32(m.data+16,1); desk_put32(m.data+20,1|DESK_V3_ACTIVATE_QUIET);
    check_packet(&m,1,NULL); assert(desk_parse(&m,1,NULL,&p) && p.focused==1 && p.flags==(1|DESK_V3_ACTIVATE_QUIET));
    desk_put32(m.data+20,DESK_V3_ACTIVATE_QUIET); assert(!desk_parse(&m,1,NULL,&p));           /* app-active follows focus */
    desk_put32(m.data+20,1|4); assert(!desk_parse(&m,1,NULL,&p));
    desk_put32(m.data+16,0); desk_put32(m.data+20,DESK_V3_ACTIVATE_QUIET); assert(!desk_parse(&m,1,NULL,&p));   /* not on a deactivation */
    desk_put32(m.data+20,0); assert(desk_parse(&m,1,NULL,&p));
    desk_v3_message(&m,DESK_V3_ACTIVATE,8,0,1,1); desk_put32(m.data+16,1); desk_put32(m.data+20,1);
    assert(desk_parse(&m,0,NULL,&p)); desk_put32(m.data+20,1|DESK_V3_ACTIVATE_QUIET); assert(!desk_parse(&m,0,NULL,&p));   /* never an event */

    /* Decision 2: SetActiveWindow's refusal is quiet, SetForegroundWindow's (and ShowWindow's) flashes. */
    setup(); d.now_ns=1000000000ull;
    int ra=peer(10,42), a=create(ra,20,1,1,0,0);
    int rb=peer(11,43), b=create(rb,21,1,1,0,0);
    desk_focus(&d,a); d.now_ns+=1000000; fg_key(0x1e,1); fg_key(0x1e,0);   /* A has the last input; the lock holds */
    struct desk_client *cb=&d.clients[b];
    cb->tray_flash=0; cb->notice_flash_ns=0; cb->notice_flashes=0;          /* its creation's notice */
    unsigned refused=d.fg.refused;
    flush(); msg(&m,DESK_V3_ACTIVATE,8,1,1); m.sender_pid=43; desk_put32(m.data+16,1); desk_put32(m.data+20,1|DESK_V3_ACTIVATE_QUIET);
    int e=desk_v3_receive(&d,rb,&m); flush();
    assert(e==-EACCES && fg_result(token)==-EACCES && d.focus==a && d.fg.refused==refused+1);
    assert(!cb->tray_flash && !cb->notice_flash_ns && !cb->notice_flashes);
    assert(fg_activate(rb,1)==-EACCES && d.focus==a && d.fg.refused==refused+2 && cb->tray_flash && cb->notice_flash_ns);
    /* A process that may set the foreground is activated with the bit as without it (the lock time-out expired). */
    cb->tray_flash=0; cb->notice_flash_ns=0; cb->notice_flashes=0;
    d.now_ns+=300000000000ull; assert(desk_fg_allowed(&d,43));
    flush(); msg(&m,DESK_V3_ACTIVATE,8,1,1); m.sender_pid=43; desk_put32(m.data+16,1); desk_put32(m.data+20,1|DESK_V3_ACTIVATE_QUIET);
    e=desk_v3_receive(&d,rb,&m); flush();
    assert(!e && fg_result(token)==0 && d.focus==b && !cb->tray_flash);
    cleanup();

    /* Decision 1: the frame. */
    setup(); int root=peer(10,42);
    for (int dpi=96;dpi<=144;dpi+=24) {
        static struct ciuki_settings s; struct appearance at; at.dpi=(uint16_t)dpi;
        /* The skin as installed (appearance unset at 96 DPI) and with a colour changed: the 24 px band holds
         * the 3 px border, the record's title is iCaptionHeight 20 and the flag is set. */
        cfg_defaults(&s); s.appearance.dpi=(uint16_t)dpi; cfg_appearance_normalise(&s);
        assert(s.appearance_set==(dpi!=96));
        r4_frame_case(&s,root,DESK_WIN32_SKIN_CAPTION,ap_scale(&at,3),ap_scale(&at,24));
        /* USER's own metrics add up to that frame at these DPIs: SM_CYFRAME + SM_CYCAPTION (iCaptionHeight + 1). */
        static struct appearance w; (void)cfg_win32_appearance(&s,&w,0);
        assert(ap_scale(&w,w.item[AP_ACTIVE_BORDER].size)+ap_scale(&w,w.item[AP_ACTIVE_TITLE].size)+1==ap_scale(&at,24));
        s.appearance.item[AP_ACTIVE_TITLE].colour=0x112233; cfg_appearance_normalise(&s); assert(s.appearance_set);
        r4_frame_case(&s,root,DESK_WIN32_SKIN_CAPTION,ap_scale(&at,3),ap_scale(&at,24));
        /* Classic schemes: the scheme's own border and iCaptionHeight, drawn since round 6 (lead decision 4) as
         * border + caption + 1 (Windows Standard 1/18: 20, Rose (large) 2/28: 31). */
        cfg_defaults(&s); ap_builtin(&s.appearance,0); s.appearance.dpi=(uint16_t)dpi; s.appearance_set=1;
        r4_frame_case(&s,root,DESK_WIN32_SKIN_CAPTION,ap_scale(&at,1),ap_scale(&at,20));
        cfg_defaults(&s); ap_builtin(&s.appearance,26); s.appearance.dpi=(uint16_t)dpi; s.appearance_set=1;
        r4_frame_case(&s,root,DESK_WIN32_SKIN_CAPTION,ap_scale(&at,2),ap_scale(&at,31));
        /* Sizes the user changed on the skin: a 30 px caption (band 34); 20, the skin's own (24); 24 (28), which
         * round 5 could not tell from the skin's band; a 5 px border with the skin's caption (26). */
        cfg_defaults(&s); s.appearance.dpi=(uint16_t)dpi; s.appearance_set=1;
        s.appearance.item[AP_ACTIVE_TITLE].size=s.appearance.item[AP_INACTIVE_TITLE].size=30;
        r4_frame_case(&s,root,DESK_WIN32_SKIN_CAPTION,ap_scale(&at,3),ap_scale(&at,34));
        s.appearance.item[AP_ACTIVE_TITLE].size=s.appearance.item[AP_INACTIVE_TITLE].size=20;
        r4_frame_case(&s,root,DESK_WIN32_SKIN_CAPTION,ap_scale(&at,3),ap_scale(&at,24));
        s.appearance.item[AP_ACTIVE_TITLE].size=s.appearance.item[AP_INACTIVE_TITLE].size=24;
        r4_frame_case(&s,root,DESK_WIN32_SKIN_CAPTION,ap_scale(&at,3),ap_scale(&at,28));
        s.appearance.item[AP_ACTIVE_TITLE].size=s.appearance.item[AP_INACTIVE_TITLE].size=20;
        s.appearance.item[AP_ACTIVE_BORDER].size=s.appearance.item[AP_INACTIVE_BORDER].size=5;
        r4_frame_case(&s,root,DESK_WIN32_SKIN_CAPTION,ap_scale(&at,5),ap_scale(&at,26));
        /* A High Contrast skin (1/20: 22), and accessibility High Contrast over the skin (USER applies the scheme,
         * 7/31: 39). */
        cfg_defaults(&s); strcpy(s.theme,"High Contrast Black"); s.appearance.dpi=(uint16_t)dpi; cfg_appearance_normalise(&s);
        r4_frame_case(&s,root,DESK_WIN32_SKIN_CAPTION,ap_scale(&at,1),ap_scale(&at,22));
        cfg_defaults(&s); s.appearance.dpi=(uint16_t)dpi; cfg_appearance_normalise(&s);
        s.access.contrast|=ACC_ON; strcpy(s.access.scheme,"High Contrast White (large)");
        r4_frame_case(&s,root,DESK_WIN32_SKIN_CAPTION,ap_scale(&at,7),ap_scale(&at,39));
    }
    cfg_defaults(&d.sh.cfg); desk_theme_use(DESK_THEME_DEFAULT); desk_appearance_apply(NULL);
    cleanup();
    puts("PASS fx-xprocwin round 4: USER's caption frame is the desktop's at 96/120/144 DPI (skin, colours, classic schemes, changed sizes, High Contrast), its flag on the wire; a refused SetActiveWindow is quiet, SetForegroundWindow's flashes");
}
/* fx-xprocwin round 5. A Win32 program's SystemParametersInfo appearance write (DESK_APPEARANCE_SPI). */
static int r5_spi(int root, uint32_t action, uint32_t flags, const struct ap_spi *write)
{
    flush(); unsigned before=fake_sent;
    struct ap_spi q=*write; q.action=action; q.flags=flags;
    struct ciuki_message m; msg(&m,DESK_APPEARANCE_SPI,AP_SPI_BYTES,0,0); m.sender_pid=d.clients[root].pid;
    ap_spi_encode(&q,m.data+16);
    check_packet(&m,1,NULL);
    int e=desk_v3_receive(&d,root,&m); flush();
    assert(fg_result(token)==e);
    /* A changed record reaches the caller before its RESULT: the call returns with it in force. */
    int state=-1, result=-1, caller=d.clients[root].channel;
    for (unsigned k=before;k<fake_sent;k++) if (fake_destinations[k]==caller) {
        if (fake_messages[k].data[1]==DESK_INPUT_STATE && state<0) state=(int)k;
        if (fake_messages[k].data[1]==DESK_V3_RESULT && desk_get32(fake_messages[k].data+4)==token) result=(int)k;
    }
    assert(result>=0 && (state<0 || state<result));
    return e;
}
static struct ap_spi r5_effect(uint32_t action, int on)
{ struct ap_spi q={0}; q.effect_mask=ap_spi_effect(action); q.effects=(action==73 ? !on : on) ? q.effect_mask : 0; return q; }
static struct ap_spi r5_size(unsigned k, unsigned value)
{ struct ap_spi q={0}; q.size_mask=1u<<k; q.size[k]=(uint8_t)value; return q; }
static void r5_apply(void)
{
    if (desk_theme_use(cfg_effective_theme(&d.sh.cfg))) desk_theme_use(DESK_THEME_DEFAULT);
    desk_appearance_use(&d); desk_theme_changed(&d);
}
static void xprocwin_round5(void)
{
    struct ciuki_message m; struct desk_packet p; static struct appearance view, skin; static struct ciuki_settings s;
    /* Protocol: client to desktop, connection scope, a token, one action's own fields. */
    struct ap_spi q=r5_effect(37,0); q.action=37; q.flags=3;
    msg(&m,DESK_APPEARANCE_SPI,AP_SPI_BYTES,0,0); ap_spi_encode(&q,m.data+16);
    check_packet(&m,1,NULL); assert(desk_parse(&m,1,NULL,&p) && p.opcode==DESK_APPEARANCE_SPI && p.index==37 && p.flags==3);
    assert(!desk_parse(&m,0,NULL,&p));                                                  /* never server to client */
    struct ciuki_message bad=m; desk_put32(bad.data+4,0); assert(!desk_parse(&bad,1,NULL,&p));       /* a token */
    bad=m; desk_put32(bad.data+8,1); desk_put32(bad.data+12,1); assert(!desk_parse(&bad,1,NULL,&p));   /* no window */
    static const struct { unsigned at; uint8_t value; } wrong[]={
        {16,4},{20,38},{24,6},{28,4},{32,1},{33,1},{36,1},{49,1},{55,1},{60,1},{72,1}};
    for (unsigned k=0;k<sizeof(wrong)/sizeof(*wrong);k++) {   /* flags, action, mask, values, padding */
        bad=m; bad.data[wrong[k].at]=wrong[k].value; assert(!desk_parse(&bad,1,NULL,&p));
    }
    q=r5_size(AP_SPI_TITLE,30); q.action=42;
    ap_spi_encode(&q,m.data+16); assert(desk_parse(&m,1,NULL,&p) && p.index==42);
    bad=m; bad.data[16+24+AP_SPI_TITLE]=0; assert(!desk_parse(&bad,1,NULL,&p));           /* a present size is 1..128 */
    bad=m; bad.data[16+24+AP_SPI_TITLE]=129; assert(!desk_parse(&bad,1,NULL,&p));
    bad=m; bad.data[16+8]=AP_FULL_DRAG; assert(!desk_parse(&bad,1,NULL,&p));              /* NONCLIENTMETRICS has no effect */
    q=(struct ap_spi){0}; q.action=42; q.font_mask=1u|AP_SPI_FONT_FACE(4); q.font[0]=(struct ap_spi_font){12,1,0};
    q.font[4].face=AP_SPI_FACE_FIXED; ap_spi_encode(&q,m.data+16); assert(desk_parse(&m,1,NULL,&p));
    bad=m; bad.data[16+36]=5; assert(!desk_parse(&bad,1,NULL,&p));                        /* 6..36 points */
    bad=m; bad.data[16+36+16+2]=3; assert(!desk_parse(&bad,1,NULL,&p));                   /* two families */
    bad=m; bad.data[16+36+4+2]=1; assert(!desk_parse(&bad,1,NULL,&p));                    /* an absent face is 0 */

    /* The defect (fx-xprocwin round 4, decision 2): USER32 wrote its Win32 view back to desktop.cfg as the desktop's
     * record. Read back, that record is no longer the skin: the desktop draws Windows' 32-pixel icons instead of
     * the skin's 48 (round 5 also drew a 20-pixel band and 18-pixel rows; since round 6 the title and menu are
     * Windows' units in the record, so the view's 20 and 18 are the skin's 24-pixel band and 19-pixel rows). */
    setup();
    cfg_defaults(&s); assert(!s.appearance_set);
    assert(cfg_win32_appearance(&s,&view,0)==DESK_WIN32_SKIN_CAPTION && view.item[AP_ACTIVE_TITLE].size==20 &&
           view.item[AP_MENU].size==18 && view.item[AP_ICON].size==32);
    s.appearance=view; s.appearance_set=1; cfg_appearance_normalise(&s); assert(s.appearance_set);
    d.sh.cfg=s; r5_apply();
    assert(DESK_FRAME_TITLE==24 && desk_metric(AP_MENU,19)==19 && d.sh.cfg.appearance.item[AP_ICON].size==32);
    cfg_defaults(&d.sh.cfg); r5_apply(); assert(DESK_FRAME_TITLE==24);

    /* The fix, on the production desktop: the skin as installed at 96 DPI, one Win32 program and another. */
    int root=peer(10,42), other=peer(11,43);
    (void)r4_input_flags(root); (void)r4_input_flags(other);   /* both take the appearance record */
    cfg_defaults(&d.sh.cfg); r5_apply();
    const struct desk_theme *t=desk_theme_named(DESK_THEME_DEFAULT); assert(t);
    desk_skin_appearance(t,&skin,t->desktop);
    /* 1. A program writes back what it read (GetNonClientMetrics, then SPI_SETNONCLIENTMETRICS with
     * SPIF_UPDATEINIFILE | SPIF_SENDCHANGE): nothing changed, the record stays the skin's, nothing is drawn
     * differently; the other program and the native windows still hear the action. */
    d.sh.want_save=0; unsigned from=fake_sent;
    q=(struct ap_spi){0}; assert(!r5_spi(root,42,3,&q));
    assert(!d.sh.cfg.appearance_set && d.sh.want_save && DESK_FRAME_TITLE==24 && DESK_FRAME_BORDER==3);
    unsigned heard_other=0, heard_caller=0;
    for (unsigned k=from;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_SETTING_CHANGED) {
        assert(desk_parse(&fake_messages[k],0,NULL,&p) && p.index==DESK_SETTING_SPI && p.values[0]==42);
        heard_other+=fake_destinations[k]==11; heard_caller+=fake_destinations[k]==10;
    }
    assert(heard_other==1 && !heard_caller);
    static char text[CFG_TEXT_MAX]; static struct ciuki_settings durable; static struct appearance saved;
    desk_preferences_persistent(&d,&durable); size_t n=cfg_format(&durable,text,sizeof(text));
    assert(n && !strstr(text,"appearance="));
    /* 2. The four Effects with SPIF_UPDATEINIFILE: the effect changes, the rest of the record stays in the desktop's
     * units (the skin's 24-pixel band, 19-pixel menus and 48-pixel icons), and so does what desktop.cfg gets. */
    static const uint32_t effects[4][2]={{37,AP_FULL_DRAG},{75,AP_SMOOTH},{0x1003,AP_MENU_ANIMATION},{73,AP_NO_WINDOW_ANIMATION}};
    for (unsigned k=0;k<4;k++) {
        q=r5_effect(effects[k][0],0); assert(!r5_spi(root,effects[k][0],1,&q));
        assert(d.sh.cfg.appearance_set && (effects[k][0]==73 ? (d.sh.cfg.appearance.effects&effects[k][1])!=0 : !(d.sh.cfg.appearance.effects&effects[k][1])));
        assert(d.sh.cfg.appearance.item[AP_ACTIVE_TITLE].size==20 && d.sh.cfg.appearance.item[AP_MENU].size==18 &&
               d.sh.cfg.appearance.item[AP_ICON].size==48 && DESK_FRAME_TITLE==24);
        desk_preferences_persistent(&d,&durable); n=cfg_format(&durable,text,sizeof(text));
        assert(n && ap_settings_decode(&saved,text,(unsigned)n) && saved.item[AP_ACTIVE_TITLE].size==20 &&
               saved.item[AP_MENU].size==18 && saved.item[AP_ICON].size==48 && saved.effects==d.sh.cfg.appearance.effects);
        (void)cfg_win32_appearance(&d.sh.cfg,&view,0);
        assert(view.item[AP_ACTIVE_TITLE].size==20 && view.effects==d.sh.cfg.appearance.effects);
        q=r5_effect(effects[k][0],1); assert(!r5_spi(root,effects[k][0],1,&q));
        assert(!d.sh.cfg.appearance_set);   /* back to the skin as installed */
    }
    /* 3. NONCLIENTMETRICS: a 30-pixel iCaptionHeight is drawn as a 34-pixel band (round 6: border + caption + 1),
     * 20 is the skin's own 24-pixel band; iMenuHeight 22 is 22 (23-pixel rows), 18 the skin's 19-pixel rows. */
    q=r5_size(AP_SPI_TITLE,30); assert(!r5_spi(root,42,1,&q));
    assert(d.sh.cfg.appearance.item[AP_ACTIVE_TITLE].size==30 && d.sh.cfg.appearance.item[AP_INACTIVE_TITLE].size==30 && DESK_FRAME_TITLE==34);
    assert(cfg_win32_appearance(&d.sh.cfg,&view,0)==DESK_WIN32_SKIN_CAPTION && view.item[AP_ACTIVE_TITLE].size==30);
    q=r5_size(AP_SPI_TITLE,20); assert(!r5_spi(root,42,1,&q));
    assert(!d.sh.cfg.appearance_set && DESK_FRAME_TITLE==24 && cfg_win32_appearance(&d.sh.cfg,&view,0)==DESK_WIN32_SKIN_CAPTION);
    q=r5_size(AP_SPI_MENU,22); assert(!r5_spi(root,42,1,&q));
    assert(d.sh.cfg.appearance.item[AP_MENU].size==22 && (cfg_win32_appearance(&d.sh.cfg,&view,0),view.item[AP_MENU].size==22));
    q=r5_size(AP_SPI_MENU,18); assert(!r5_spi(root,42,1,&q));
    assert(!d.sh.cfg.appearance_set && d.sh.cfg.appearance.item[AP_MENU].size==18 && desk_metric(AP_MENU,19)==19);
    /* A border change keeps the caption the program saw: 5 over the 20 it read (band 26), then 3 again is the skin's. */
    q=r5_size(AP_SPI_BORDER,5); assert(!r5_spi(root,42,1,&q));
    assert(d.sh.cfg.appearance.item[AP_ACTIVE_BORDER].size==5 && d.sh.cfg.appearance.item[AP_INACTIVE_BORDER].size==5 &&
           d.sh.cfg.appearance.item[AP_ACTIVE_TITLE].size==20 && DESK_FRAME_BORDER==5 && DESK_FRAME_TITLE==26);
    assert(cfg_win32_appearance(&d.sh.cfg,&view,0)==DESK_WIN32_SKIN_CAPTION && view.item[AP_ACTIVE_BORDER].size==5 && view.item[AP_ACTIVE_TITLE].size==20);
    q=r5_size(AP_SPI_BORDER,3); assert(!r5_spi(root,42,1,&q));
    assert(!d.sh.cfg.appearance_set && DESK_FRAME_BORDER==3 && DESK_FRAME_TITLE==24);
    /* Fonts: the caption's height and weight; a family the desktop draws (Inconsolata for the message font, then
     * Inter, which is the skin's own face again); the widths the desktop does not draw stay for USER. */
    q=(struct ap_spi){0}; q.font_mask=1u<<AP_SPI_FONT_CAPTION; q.font[0]=(struct ap_spi_font){12,1,0};
    assert(!r5_spi(root,42,1,&q));
    assert(d.sh.cfg.appearance.item[AP_ACTIVE_TITLE].points==12 && d.sh.cfg.appearance.item[AP_INACTIVE_TITLE].points==12 &&
           d.sh.cfg.appearance.item[AP_ACTIVE_TITLE].font==skin.item[AP_ACTIVE_TITLE].font);
    q.font[0]=(struct ap_spi_font){skin.item[AP_ACTIVE_TITLE].points,skin.item[AP_ACTIVE_TITLE].style,0}; assert(!r5_spi(root,42,1,&q));
    q=(struct ap_spi){0}; q.font_mask=AP_SPI_FONT_FACE(AP_SPI_FONT_MESSAGE); q.font[AP_SPI_FONT_MESSAGE].face=AP_SPI_FACE_FIXED;
    assert(!r5_spi(root,42,1,&q) && d.sh.cfg.appearance.item[AP_MESSAGE].font==3);
    assert((cfg_win32_appearance(&d.sh.cfg,&view,0),!strcmp(ap_font_face(view.item[AP_MESSAGE].font),"Inconsolata")));
    q.font[AP_SPI_FONT_MESSAGE].face=AP_SPI_FACE_PROPORTIONAL;
    assert(!r5_spi(root,42,1,&q) && d.sh.cfg.appearance.item[AP_MESSAGE].font==skin.item[AP_MESSAGE].font);
    q=r5_size(AP_SPI_SCROLL_HEIGHT,20); assert(!r5_spi(root,42,1,&q));
    assert(d.sh.cfg.appearance.dimension[AP_SCROLL_HEIGHT]==20 && DESK_FRAME_TITLE==24 && DESK_FRAME_BORDER==3);
    q=r5_size(AP_SPI_SCROLL_HEIGHT,16); assert(!r5_spi(root,42,1,&q));
    assert(!d.sh.cfg.appearance_set);
    /* 4. Without SPIF_UPDATEINIFILE the change is the session's: drawn and sent, not saved; a later write with the
     * flag saves its own value; once both agree the session has nothing of its own. */
    d.sh.want_save=0;
    q=r5_size(AP_SPI_TITLE,30); assert(!r5_spi(root,42,0,&q));
    assert(DESK_FRAME_TITLE==34 && !d.sh.want_save && d.spi_durable.active);
    desk_preferences_persistent(&d,&durable); assert(!durable.appearance_set);
    n=cfg_format(&durable,text,sizeof(text)); assert(n && !strstr(text,"appearance="));
    q=r5_size(AP_SPI_MENU,22); assert(!r5_spi(root,42,1,&q));
    assert(d.sh.want_save && d.spi_durable.active && DESK_FRAME_TITLE==34);
    desk_preferences_persistent(&d,&durable);
    assert(durable.appearance_set && durable.appearance.item[AP_MENU].size==22 && durable.appearance.item[AP_ACTIVE_TITLE].size==20);
    q=r5_size(AP_SPI_TITLE,30); assert(!r5_spi(root,42,1,&q));
    assert(!d.spi_durable.active);
    desk_preferences_persistent(&d,&durable); assert(durable.appearance.item[AP_ACTIVE_TITLE].size==30);
    q=r5_size(AP_SPI_TITLE,20); assert(!r5_spi(root,42,1,&q));
    q=r5_size(AP_SPI_MENU,18); assert(!r5_spi(root,42,1,&q));
    assert(!d.sh.cfg.appearance_set && !d.spi_durable.active);
    /* 5. Refusals change nothing: a title below Appearance's 18 pixels, and no shell session. */
    q=r5_size(AP_SPI_TITLE,16); assert(r5_spi(root,42,1,&q)==-EINVAL && !d.sh.cfg.appearance_set && DESK_FRAME_TITLE==24);
    d.sh.gate=1; q=r5_effect(37,0); assert(r5_spi(root,37,1,&q)==-EPERM); d.sh.gate=0;
    assert(!d.sh.cfg.appearance_set);
    cleanup();

    /* Decision 2: a live change of the text size keeps each window's content; another frame change keeps the frame. */
    setup(); root=peer(10,42);
    cfg_defaults(&d.sh.cfg); r5_apply();
    int w=create(root,20,1,1,DESK_V3_OVERLAPPED,0), pop=create(root,21,2,1,DESK_V3_POPUP,0);
    int z=create(root,22,3,1,DESK_V3_OVERLAPPED,0), rolled=create(root,23,4,1,DESK_V3_OVERLAPPED,0);
    desk_zoom(&d,z); assert(d.clients[z].zoomed);
    desk_collapse(&d,rolled); assert(d.clients[rolled].collapsed && d.clients[rolled].frame.h==24);
    struct desk_box content=desk_content(&d.clients[w]), frame=d.clients[w].frame, popup=d.clients[pop].frame;
    struct desk_box zoomed=d.clients[z].frame, restore=d.clients[z].restore, shade=d.clients[rolled].frame;
    int shade_height=d.clients[rolled].shade_height;
    assert(content.w==200 && content.h==100 && frame.w==206 && frame.h==127);
    for (int dpi=144;dpi>=96;dpi-=48) {   /* 96 -> 144 -> 96 */
        d.sh.cfg.appearance.dpi=(uint16_t)dpi; cfg_appearance_normalise(&d.sh.cfg); r5_apply();
        int b=dpi==144 ? 5 : 3, band=dpi==144 ? 36 : 24;
        assert(DESK_FRAME_BORDER==b && DESK_FRAME_TITLE==band);
        struct desk_box now=desk_content(&d.clients[w]);
        assert(now.w==content.w && now.h==content.h && d.clients[w].frame.x==frame.x && d.clients[w].frame.y==frame.y &&
               d.clients[w].frame.w==200+2*b && d.clients[w].frame.h==100+band+b);
        assert(!memcmp(&d.clients[pop].frame,&popup,sizeof(popup)));
        assert(!memcmp(&d.clients[z].frame,&zoomed,sizeof(zoomed)) && d.clients[z].restore.x==restore.x &&
               d.clients[z].restore.w==restore.w+2*(b-3) && d.clients[z].restore.h==restore.h+(band-24)+(b-3));
        assert(d.clients[rolled].frame.h==band && d.clients[rolled].frame.w==shade.w+2*(b-3) &&
               d.clients[rolled].shade_height==shade_height+(band-24)+(b-3));
    }
    /* An Appearance size at the same text size: the frames stay and the content follows (ReactOS
     * SpiNotifyNCMetricsChanged); a rolled-up window shows the new band. */
    d.sh.cfg.appearance.item[AP_ACTIVE_TITLE].size=d.sh.cfg.appearance.item[AP_INACTIVE_TITLE].size=30;
    cfg_appearance_normalise(&d.sh.cfg); r5_apply();
    assert(DESK_FRAME_TITLE==34 && !memcmp(&d.clients[w].frame,&frame,sizeof(frame)) && desk_content(&d.clients[w]).h==100-10);
    assert(d.clients[rolled].frame.h==34);
    cfg_defaults(&d.sh.cfg); r5_apply(); desk_appearance_apply(NULL);
    cleanup();
    puts("PASS fx-xprocwin round 5: a program's SPI appearance write is mapped back to the desktop's record (re-applied "
         "metrics leave the skin, Effects, caption/menu/border/fonts/widths, session-only vs SPIF_UPDATEINIFILE, "
         "SENDCHANGE to the others, refusals); a live text-size change keeps every window's content, other frame "
         "changes keep the frame");
}
/* fx-xprocwin round 6 (lead decisions of 2026-11-23 08:15). Decision 1: native windows (libdeskui, DOS) on every
 * frame change: a resizable one keeps its frame (its content at a new dpi) and is configured with the new content
 * well under a fresh serial, so a surface swap in flight for the previous serial is accepted instead of failing the
 * size check and closing the window; a non-resizable one keeps its content and its frame grows around it, also
 * when a DOS box is maximised. Decision 4: the title and menu items are Windows' iCaptionHeight and iMenuHeight in
 * every record, drawn as border + caption + 1 and rows of iMenuHeight + 1, so a program's 24 or 19 reads back. */
static int r6_native(int fd, int surface, unsigned pid, unsigned w, unsigned h, int resizable, unsigned step)
{
    fake_channel(fd); int i=desk_add_client(&d,fd); assert(i>=0);
    struct ciuki_message m; desk_message(&m,DESK_HELLO,4); m.sender_pid=pid; m.data[0]=DESK_SHELL_VERSION; m.data[2]=DESK_RESIZE_MINOR;
    desk_receive(&d,i,&m); assert(d.clients[i].hello);
    fake_surface(surface,w,h,0x335577);
    desk_message(&m,DESK_CREATE_WINDOW,48); m.sender_pid=pid; m.data[0]=DESK_SHELL_VERSION; m.data[2]=DESK_RESIZE_MINOR;
    m.fd_count=1; m.fds[0]=surface;
    desk_put32(m.data+4,w); desk_put32(m.data+8,h); desk_put32(m.data+12,4); memcpy(m.data+16,"Test",4);
    if (resizable) {
        const unsigned limits[7]={DESK_RESIZABLE,160,120,700,560,step,step};
        for (unsigned k=0;k<7;k++) desk_put32(m.data+20+k*4,limits[k]);
    }
    desk_receive(&d,i,&m); assert(d.clients[i].window && d.clients[i].resizable==!!resizable);
    return i;
}
/* The last CONFIGURE queued for channel fd since `from`: count, size and serial. */
static unsigned r6_configures(unsigned from, int fd, unsigned *w, unsigned *h, unsigned *serial)
{
    unsigned n=0;
    for (unsigned k=from;k<fake_sent && k<2048;k++) if (fake_destinations[k]==fd && fake_messages[k].data[1]==DESK_CONFIGURE) {
        if (w) *w=desk_get32(fake_messages[k].data+4);
        if (h) *h=desk_get32(fake_messages[k].data+8);
        if (serial) *serial=desk_get32(fake_messages[k].data+12);
        n++;
    }
    return n;
}
static void r6_swap(int i, int surface, unsigned pid, unsigned w, unsigned h, unsigned serial)
{
    fake_surface(surface,w,h,0x557799);
    struct ciuki_message m; desk_message(&m,DESK_DAMAGE,24); m.sender_pid=pid; m.data[0]=DESK_SHELL_VERSION; m.data[2]=DESK_RESIZE_MINOR;
    m.fd_count=1; m.fds[0]=surface; desk_put32(m.data+12,w); desk_put32(m.data+16,h); desk_put32(m.data+20,serial);
    desk_receive(&d,i,&m);
}
static void r6_title(int size)
{
    d.sh.cfg.appearance.item[AP_ACTIVE_TITLE].size=d.sh.cfg.appearance.item[AP_INACTIVE_TITLE].size=(uint8_t)size;
    cfg_appearance_normalise(&d.sh.cfg); r5_apply();
}
static void xprocwin_round6(void)
{
    /* Decision 1. The skin at 96 DPI: a resizable libdeskui window R (steps of 1), one with 8-pixel steps (G), a
     * fixed window F and a DOS box X (fixed, placement minor, maximised: moved to the work area with its size). */
    setup(); cfg_defaults(&d.sh.cfg); r5_apply(); flush();
    int r=r6_native(30,31,60,320,240,1,1), g=r6_native(32,33,61,320,240,1,8), f=r6_native(34,35,62,320,240,0,0);
    int x=r6_native(36,37,63,640,400,0,0);
    d.clients[x].dosbox=1; d.clients[x].minor=DESK_PLACEMENT_MINOR; desk_zoom(&d,x); assert(d.clients[x].zoomed);
    flush();
    /* R is being resized: CONFIGURE serial 1 for 400 x 288 is on its way, the program has not answered yet. */
    desk_resize(&d,r,desk_frame(400,288,20,52)); flush();
    assert(d.clients[r].resize_serial==1 && d.clients[r].applied_serial==0);
    struct desk_box fr=d.clients[r].frame, fg=d.clients[g].frame, ff=d.clients[f].frame, fx=d.clients[x].frame, rx=d.clients[x].restore;
    /* An Appearance size: a 30-pixel caption (band 34 over the 3-pixel border). */
    unsigned from=fake_sent; r6_title(30); flush();
    assert(DESK_FRAME_TITLE==34 && DESK_FRAME_BORDER==3);
    unsigned w=0,h=0,serial=0;
    assert(!memcmp(&d.clients[r].frame,&fr,sizeof(fr)) && d.clients[r].resize_serial==2);
    assert(r6_configures(from,30,&w,&h,&serial)==1 && w==400 && h==288-10 && serial==2);
    assert((desk_content(&d.clients[g]).h-120)%8==0 && desk_content(&d.clients[g]).h<=240-10 && desk_content(&d.clients[g]).h>240-10-8 &&
           d.clients[g].frame.y==fg.y && desk_content(&d.clients[g]).w==320);                       /* on its 8-pixel grid */
    assert(r6_configures(from,32,&w,&h,NULL)==1 && h==(unsigned)desk_content(&d.clients[g]).h);
    assert(desk_content(&d.clients[f]).w==320 && desk_content(&d.clients[f]).h==240 && d.clients[f].frame.x==ff.x &&
           d.clients[f].frame.y==ff.y && d.clients[f].frame.h==ff.h+10 && !r6_configures(from,34,NULL,NULL,NULL));
    assert(desk_content(&d.clients[x]).w==640 && desk_content(&d.clients[x]).h==400 && d.clients[x].frame.x==fx.x &&
           d.clients[x].restore.h==rx.h+10 && !r6_configures(from,36,NULL,NULL,NULL));
    /* The swap that was in flight (serial 1, the old size) is an intermediate one: kept, not a protocol error. */
    r6_swap(r,38,60,400,288,1);
    assert(d.clients[r].window && d.clients[r].channel>=0 && d.clients[r].applied_serial==1);
    r6_swap(r,39,60,400,278,2);
    assert(d.clients[r].window && d.clients[r].applied_serial==2 && d.clients[r].info.height==278);
    flush();   /* the two committed CONFIGUREs */
    /* A text size (96 -> 144 DPI): every native window keeps its content; R is configured with it (a new serial). */
    struct desk_box cr=desk_content(&d.clients[r]), cf=desk_content(&d.clients[f]);
    from=fake_sent; d.sh.cfg.appearance.dpi=144; cfg_appearance_normalise(&d.sh.cfg); r5_apply(); flush();
    assert(DESK_FRAME_BORDER==5 && DESK_FRAME_TITLE==ap_scale(&d.sh.cfg.appearance,34));
    assert(desk_content(&d.clients[r]).w==cr.w && desk_content(&d.clients[r]).h==cr.h && d.clients[r].frame.x==fr.x);
    assert(r6_configures(from,30,&w,&h,&serial)==1 && w==(unsigned)cr.w && h==(unsigned)cr.h && serial==3);
    assert(desk_content(&d.clients[f]).w==cf.w && desk_content(&d.clients[f]).h==cf.h && !r6_configures(from,34,NULL,NULL,NULL));
    assert(desk_content(&d.clients[x]).w==640 && desk_content(&d.clients[x]).h==400 && !r6_configures(from,36,NULL,NULL,NULL));
    /* A maximised resizable window keeps the work area; its content follows a scheme change (back to the skin). */
    d.sh.cfg.appearance.dpi=96; cfg_appearance_normalise(&d.sh.cfg); r5_apply(); flush();
    desk_zoom(&d,r); assert(d.clients[r].zoomed); flush();
    struct desk_box zoomed=d.clients[r].frame;
    from=fake_sent; r6_title(20); flush();
    assert(DESK_FRAME_TITLE==24 && !memcmp(&d.clients[r].frame,&zoomed,sizeof(zoomed)));
    assert(r6_configures(from,30,&w,&h,NULL)==1 && h==(unsigned)(zoomed.h-24-3) && w==(unsigned)(zoomed.w-6));
    assert(d.clients[r].window && d.clients[f].window && d.clients[g].window && d.clients[x].window);
    cfg_defaults(&d.sh.cfg); r5_apply(); desk_appearance_apply(NULL);
    cleanup();

    /* Decision 4. The record's units: the skins' own title and menu are iCaptionHeight 20 and iMenuHeight 18. */
    static struct ciuki_settings s; static struct appearance view; struct ap_spi q;
    const struct desk_theme *t=desk_theme_named(DESK_THEME_DEFAULT); assert(t);
    static struct appearance skin; desk_skin_appearance(t,&skin,t->desktop);
    assert(skin.item[AP_ACTIVE_TITLE].size==20 && skin.item[AP_INACTIVE_TITLE].size==20 && skin.item[AP_MENU].size==18 &&
           skin.item[AP_ACTIVE_BORDER].size==3);
    setup(); int root=peer(10,42); (void)r4_input_flags(root);
    cfg_defaults(&d.sh.cfg); r5_apply();
    assert(DESK_FRAME_TITLE==24 && desk_metric(AP_MENU,19)==19 && desk_menu_bar()==20);
    /* A program sets iCaptionHeight 24: drawn as 3 + 24 + 1 = 28 and read back as 24 (round 5 read back 20). */
    q=r5_size(AP_SPI_TITLE,24); assert(!r5_spi(root,42,1,&q));
    assert(d.sh.cfg.appearance_set && d.sh.cfg.appearance.item[AP_ACTIVE_TITLE].size==24 && DESK_FRAME_TITLE==28);
    assert(cfg_win32_appearance(&d.sh.cfg,&view,0)==DESK_WIN32_SKIN_CAPTION && view.item[AP_ACTIVE_TITLE].size==24);
    /* iMenuHeight 19: rows of 20, a bar of 21, read back as 19 (round 5 read back 18). */
    q=r5_size(AP_SPI_MENU,19); assert(!r5_spi(root,42,1,&q));
    assert(d.sh.cfg.appearance.item[AP_MENU].size==19 && desk_metric(AP_MENU,19)==20 && desk_menu_bar()==21);
    assert((cfg_win32_appearance(&d.sh.cfg,&view,0),view.item[AP_MENU].size==19));
    /* The saved record holds the same numbers and reads back as written (it carries the units mark). */
    static char text[CFG_TEXT_MAX]; static struct ciuki_settings durable; static struct appearance saved;
    desk_preferences_persistent(&d,&durable); size_t n=cfg_format(&durable,text,sizeof(text));
    assert(n && ap_settings_decode(&saved,text,(unsigned)n) && saved.item[AP_ACTIVE_TITLE].size==24 && saved.item[AP_MENU].size==19);
    /* 20 and 18 are the skin's own again. */
    q=r5_size(AP_SPI_TITLE,20); assert(!r5_spi(root,42,1,&q));
    q=r5_size(AP_SPI_MENU,18); assert(!r5_spi(root,42,1,&q));
    assert(!d.sh.cfg.appearance_set && DESK_FRAME_TITLE==24 && desk_metric(AP_MENU,19)==19 && desk_menu_bar()==20);
    /* Every iCaptionHeight and iMenuHeight from Appearance's minimum up reads back as set, and the band and rows
     * are what GetSystemMetrics adds up to: SM_CYFRAME + SM_CYCAPTION and SM_CYMENU. */
    for (unsigned size=18;size<=40;size++) {
        q=r5_size(AP_SPI_TITLE,size); assert(!r5_spi(root,42,0,&q));
        q=r5_size(AP_SPI_MENU,size); assert(!r5_spi(root,42,0,&q));
        (void)cfg_win32_appearance(&d.sh.cfg,&view,0);
        assert(view.item[AP_ACTIVE_TITLE].size==size && view.item[AP_MENU].size==size);
        assert(DESK_FRAME_TITLE==(int)(view.item[AP_ACTIVE_BORDER].size+size+1) && desk_metric(AP_MENU,19)==(int)size+1);
    }
    q=r5_size(AP_SPI_TITLE,20); assert(!r5_spi(root,42,1,&q));
    q=r5_size(AP_SPI_MENU,18); assert(!r5_spi(root,42,1,&q));
    assert(!d.sh.cfg.appearance_set);
    /* A classic scheme: Windows Standard (border 1, iCaptionHeight 18, iMenuHeight 18) is drawn as Windows draws
     * it, a 20-pixel band and 19-pixel rows (round 5: 18 and 18). */
    ap_builtin(&d.sh.cfg.appearance,0); d.sh.cfg.appearance_set=1; r5_apply();
    assert(DESK_FRAME_BORDER==1 && DESK_FRAME_TITLE==20 && desk_metric(AP_MENU,19)==19 && desk_menu_bar()==20);
    cfg_defaults(&d.sh.cfg); r5_apply(); desk_appearance_apply(NULL);
    cleanup();
    /* Records saved before this round (no units mark): the skins' 24-pixel band over the 3-pixel border and their
     * 19-pixel rows become 20 and 18 once, as USER saw them; other sizes were Windows' already. */
    static char hex[AP_HEX_BYTES+1];
    cfg_defaults(&s); desk_skin_appearance(t,&s.appearance,t->desktop);
    s.appearance.item[AP_ACTIVE_TITLE].colour=0x112233;
    static struct appearance old, decoded; old=s.appearance;
    old.item[AP_ACTIVE_TITLE].size=old.item[AP_INACTIVE_TITLE].size=24; old.item[AP_MENU].size=19;
    ap_encode(&old,hex); assert(hex[4]=='8'); hex[4]='0';                                  /* the unmarked form */
    assert(ap_decode(&decoded,hex) && decoded.item[AP_ACTIVE_TITLE].size==20 && decoded.item[AP_INACTIVE_TITLE].size==20 &&
           decoded.item[AP_MENU].size==18 && decoded.effects==old.effects);
    ap_encode(&old,hex); assert(ap_decode(&decoded,hex) && decoded.item[AP_ACTIVE_TITLE].size==24 && decoded.item[AP_MENU].size==19);
    old.item[AP_ACTIVE_BORDER].size=old.item[AP_INACTIVE_BORDER].size=1; ap_encode(&old,hex); hex[4]='0';
    assert(ap_decode(&decoded,hex) && decoded.item[AP_ACTIVE_TITLE].size==24);              /* not the skins' band */
    ap_builtin(&old,0); ap_encode(&old,hex); hex[4]='0';
    assert(ap_decode(&decoded,hex) && !memcmp(&decoded,&old,sizeof(old)));                 /* a classic scheme as it was */
    /* Through desktop.cfg: an old file's appearance and saved scheme lines. */
    old=s.appearance; old.item[AP_ACTIVE_TITLE].size=old.item[AP_INACTIVE_TITLE].size=24; old.item[AP_MENU].size=19;
    ap_encode(&old,hex); hex[4]='0';
    int len=snprintf(text,sizeof(text),"appearance=%s\nappearance_saved0=Old|%s\n",hex,hex); assert(len>0);
    cfg_defaults(&s); (void)cfg_parse(&s,text,(size_t)len);
    assert(s.appearance_set && s.appearance.item[AP_ACTIVE_TITLE].size==20 && s.appearance.item[AP_MENU].size==18 &&
           s.schemes[0].value.item[AP_ACTIVE_TITLE].size==20 && s.schemes[0].value.item[AP_MENU].size==18);
    puts("PASS fx-xprocwin round 6: native windows on a frame change (resizable configured to the new content well "
         "under a fresh serial, an in-flight resize swap kept; fixed and maximised DOS windows keep their content); "
         "title and menu in Windows' units for every scheme (border + caption + 1, rows of iMenuHeight + 1, 24 and 19 "
         "read back, Windows Standard 20/19, old records migrated once)");
}
static void t23logs_access_listeners(void)
{
    /* The packet: server to client, connection scope, 0 or 1. */
    struct ciuki_message m; struct desk_packet p;
    for (unsigned v=0;v<2;v++) {
        desk_v3_message(&m,DESK_ACCESS_LISTENERS,4,0,0,0); desk_put32(m.data+16,v); check_packet(&m,0,NULL);
        assert(desk_parse(&m,0,NULL,&p) && p.opcode==DESK_ACCESS_LISTENERS && p.flags==v);
    }
    struct ciuki_message bad=m; desk_put32(bad.data+16,2); assert(!desk_parse(&bad,0,NULL,&p));
    bad=m; desk_put32(bad.data+4,5); assert(!desk_parse(&bad,0,NULL,&p));
    bad=m; desk_put32(bad.data+8,1); desk_put32(bad.data+12,1); assert(!desk_parse(&bad,0,NULL,&p));

    /* 1. Nobody subscribes: each minor-1 connection hears 0 after HELLO (a
     * minor-0 one nothing), and a publication reaches nobody. */
    setup();
    int observer=x1_peer(10,42), emitter=x1_peer(11,43), second=x1_peer(12,44), legacy=peer(13,45);
    flush();
    assert(!strcmp(x1_states(10,0),"0") && !strcmp(x1_states(11,0),"0") && !strcmp(x1_states(12,0),"0") && !*x1_states(13,0));
    assert(!d.access_listening && !x1_publish(emitter,9001));
    assert(d.clients[emitter].channel>=0);

    /* 2. A subscriber: every minor-1 connection hears 1 once, and the
     * subscriber hears it before its SUBSCRIBE's RESULT. */
    unsigned from=fake_sent; x1_subscribe(observer,1); flush();
    assert(d.access_listening && !strcmp(x1_states(10,from),"1") && !strcmp(x1_states(11,from),"1") &&
        !strcmp(x1_states(12,from),"1") && !*x1_states(13,from));
    int state_at=-1, result_at=-1;
    for (unsigned k=from;k<fake_sent;k++) if (fake_destinations[k]==10) {
        assert(desk_parse(&fake_messages[k],0,NULL,&p));
        if (p.opcode==DESK_ACCESS_LISTENERS) state_at=(int)k;
        if (p.opcode==DESK_V3_RESULT && p.index==DESK_ACCESS_SUBSCRIBE) result_at=(int)k;
    }
    assert(state_at>=0 && result_at>state_at);
    from=fake_sent; assert(x1_publish(emitter,9001)==1 && x1_events(10,from)==1);

    /* 3. More subscriptions, a repeated one, and the first subscriber leaving
     * while another remains change nothing. */
    from=fake_sent;
    x1_subscribe(second,1); x1_subscribe(observer,1); x1_subscribe(observer,0); flush();
    assert(d.access_listening && !*x1_states(10,from) && !*x1_states(11,from) && !*x1_states(12,from));
    from=fake_sent; assert(x1_publish(emitter,9001)==1 && x1_events(12,from)==1 && !x1_events(10,from));

    /* 4. The last one leaves: everybody hears 0. A publication still in
     * flight is accepted and reaches nobody; the connection stays. */
    from=fake_sent; x1_subscribe(second,0); flush();
    assert(!d.access_listening && !strcmp(x1_states(10,from),"0") && !strcmp(x1_states(11,from),"0") &&
        !strcmp(x1_states(12,from),"0") && !*x1_states(13,from));
    assert(!x1_publish(emitter,9001) && d.clients[emitter].channel>=0);

    /* 5. Subscribe and unsubscribe in one turn: both states, in order. */
    from=fake_sent; x1_subscribe(observer,1); x1_subscribe(observer,0); flush();
    assert(!d.access_listening && !strcmp(x1_states(11,from),"10") && !strcmp(x1_states(10,from),"10"));

    /* 6. A connection made while somebody subscribes hears 1 after HELLO. */
    x1_subscribe(second,1); flush(); from=fake_sent;
    int late=x1_peer(14,46); flush();
    assert(!strcmp(x1_states(14,from),"1"));

    /* 7. The only subscriber's connection ends (a crash, End Task): the
     * others hear 0; another subscriber's end while one remains changes
     * nothing. */
    from=fake_sent; desk_drop_client(&d,second); flush();
    assert(!d.access_listening && !strcmp(x1_states(10,from),"0") && !strcmp(x1_states(14,from),"0"));
    x1_subscribe(observer,1); x1_subscribe(late,1); flush();
    from=fake_sent; desk_drop_client(&d,late); flush();
    assert(d.access_listening && !*x1_states(10,from) && !*x1_states(11,from));

    /* 8. A connection whose transport is full of control messages misses
     * the change (v3_hold discards it): it is owed, and once the transport
     * drains it hears the current state, last. A change back while it is
     * owed is not sent twice: the drained connection hears only the final 0. */
    struct desk_client *e=&d.clients[emitter];
    for (unsigned k=0;k<DESK_TX_MAX+DESK_V3_OVER_MAX;k++) {
        struct ciuki_message busy; desk_v3_message(&busy,DESK_REGIONAL_CHANGED,4,0,0,0);
        desk_put32(busy.data+16,0); desk_queue(&d,emitter,&busy);
    }
    assert(e->tx_count==DESK_TX_MAX && e->v3_over_count==DESK_V3_OVER_MAX);
    from=fake_sent; x1_subscribe(observer,0);   /* listening -> 0 */
    assert(!d.access_listening && e->access_owed);
    x1_subscribe(observer,1); assert(d.access_listening && e->access_owed);
    x1_subscribe(observer,0); assert(!d.access_listening && e->access_owed);
    for (unsigned k=0;k<8 && (e->tx_count || e->v3_over_count || e->access_owed);k++) flush();
    assert(!e->access_owed && !e->tx_count && !e->v3_over_count);
    assert(!strcmp(x1_states(11,from),"0") && !strcmp(x1_states(10,from),"010"));
    unsigned last=0;
    for (unsigned k=from;k<fake_sent;k++) if (fake_destinations[k]==11) last=k;
    assert(fake_messages[last].data[1]==DESK_ACCESS_LISTENERS && !desk_get32(fake_messages[last].data+16));
    assert(e->channel>=0 && !e->v3_failed);
    (void)legacy;
    cleanup();
    puts("PASS fx-t23logs X1 desktop: DESK_ACCESS_LISTENERS 0 after HELLO and no event without a subscriber; 1 to every connection before the SUBSCRIBE RESULT; "
        "repeated/extra subscriptions silent; last unsubscribe, subscribe+unsubscribe in one turn, a new connection, a subscriber's end; a full transport owes the final state");
}
/* fx-t23tg: reject actions missing their required token without emitting
 * a RESULT that the protocol itself rejects. Keep the live window intact. */
static void zero_token_requests(void)
{
    setup(); int root=peer(10,42), w=create_size(root,20,1,1,0,0,200,100);
    flush();
    /* DAMAGE is a notification (progress_notifications); these actions
     * still require a definitive acknowledgement. */
    const unsigned ops[]={DESK_POWER_REPLY,DESK_V3_LIMITS,DESK_V3_PLACE,DESK_V3_ACTIVATE,DESK_SET_CURSOR};
    const unsigned sizes[]={8,16,28,8,12};
    for (unsigned k=0;k<sizeof(ops)/sizeof(*ops);k++) {
        fake_sent=0;
        struct ciuki_message m; desk_v3_message(&m,ops[k],sizes[k],0,1,1); m.sender_pid=42;
        if (ops[k]==DESK_POWER_REPLY) desk_put32(m.data+20,1);
        if (ops[k]==DESK_V3_PLACE) {
            desk_put32(m.data+16,100); desk_put32(m.data+20,100);
            desk_put32(m.data+24,200); desk_put32(m.data+28,100); desk_put32(m.data+32,1);
        }
        if (ops[k]==DESK_V3_ACTIVATE) { desk_put32(m.data+16,1); desk_put32(m.data+20,1); }
        assert(desk_v3_receive(&d,root,&m)==-EINVAL); flush();
        for (unsigned j=0;j<fake_sent;j++) {
            struct desk_packet p; assert(desk_parse(&fake_messages[j],0,NULL,&p));
            assert(p.opcode!=DESK_V3_RESULT);
        }
        assert(d.clients[w].window && d.clients[root].channel>=0);
    }
    /* Success and error replies still correlate when explicitly requested. */
    for (unsigned k=0;k<2;k++) {
        fake_sent=0;
        struct ciuki_message m; msg(&m,DESK_V3_LIMITS,16,k ? 99 : 1,1);
        int result=desk_v3_receive(&d,root,&m); assert(result==(k ? -ENOENT : 0)); flush();
        unsigned replies=0;
        for (unsigned j=0;j<fake_sent;j++) {
            struct desk_packet p; assert(desk_parse(&fake_messages[j],0,NULL,&p));
            if (p.opcode==DESK_V3_RESULT) { assert(p.request==token && p.result==result); replies++; }
        }
        assert(replies==1);
    }
    cleanup();
    puts("PASS zero-token actions rejected without invalid RESULT; requested results preserve success/errors");
}
/* Top-level tracking previews are ordinary compositor overlays, never PLACE. */
static void tracking_outline(void)
{
    setup();int root=peer(10,42),w=create(root,20,1,1,DESK_V3_OVERLAPPED,0);
    struct desk_box frame=d.clients[w].frame;assert(!desk_redraw(&d));
    uint32_t *before=malloc(800*600*4),*incremental=malloc(800*600*4);assert(before && incremental);
    memcpy(before,d.pixels,800*600*4);
    struct ciuki_message m;msg(&m,DESK_V3_TRACK_OUTLINE,20,1,1);
    desk_put32(m.data+16,1);desk_put32(m.data+20,20);desk_put32(m.data+24,60);
    desk_put32(m.data+28,320);desk_put32(m.data+32,190);check_packet(&m,1,NULL);
    struct desk_packet p;struct ciuki_message bad=m;
    desk_put32(bad.data+16,2);assert(!desk_parse(&bad,1,NULL,&p));
    bad=m;desk_put32(bad.data+28,0);assert(!desk_parse(&bad,1,NULL,&p));
    bad=m;desk_put32(bad.data+32,8193);assert(!desk_parse(&bad,1,NULL,&p));
    assert(!desk_v3_receive(&d,root,&m) && d.v3_outline_window==w+1);
    assert(!memcmp(&frame,&d.clients[w].frame,sizeof(frame)) && !desk_redraw(&d));
    /* fx-w32resize: the outline inverts the scene under it (PATINVERT with a gray brush). */
    assert(memcmp(before,d.pixels,800*600*4) && d.pixels[60*800+20]==(before[60*800+20]^0x808080u));
    memcpy(incremental,d.pixels,800*600*4);desk_composite(&d,(struct desk_box){0,0,800,600});
    assert(!memcmp(incremental,d.pixels,800*600*4));
    bad=m;desk_put32(bad.data+12,2);assert(desk_v3_receive(&d,root,&bad)==-ENOENT && d.v3_outline_window==w+1);
    desk_put32(m.data+20,50);assert(!desk_v3_receive(&d,root,&m) && !desk_redraw(&d));
    memcpy(incremental,d.pixels,800*600*4);desk_composite(&d,(struct desk_box){0,0,800,600});
    assert(!memcmp(incremental,d.pixels,800*600*4));
    desk_put32(m.data+16,0);assert(!desk_v3_receive(&d,root,&m) && !d.v3_outline_window && !desk_redraw(&d));
    assert(!memcmp(before,d.pixels,800*600*4));
    desk_put32(m.data+16,1);assert(!desk_v3_receive(&d,root,&m));desk_drop_client(&d,w);
    assert(!d.v3_outline_window && !desk_redraw(&d));
    free(before);free(incremental);cleanup();
    puts("PASS revfix 4 desktop tracking outline paints, moves, erases, rejects stale tuples and clears on teardown without geometry changes");
}
/* fx-ddraw8: the 72-byte LEASE_EVENT of an exact 8-bpp grant (Worms
 * Armageddon, mode 101h 640x480x8, INDEX8 source) reaches the client; a
 * native depth no mode has (24) is still refused. */
static void lease_event_native8(void)
{
    for (unsigned depth=8;depth<=32;depth+=8) {
        struct ciuki_message m; desk_v3_message(&m,DESK_V3_LEASE_EVENT,72,0,7,1);
        uint8_t *b=m.data+16;
        const uint32_t words[]={1,9,640,480,8,111504,111606,0x101,1,640,480,640,307200,CIUKI_PRESENT_INDEX8,640,480,depth,0};
        for (unsigned k=0;k<sizeof(words)/sizeof(*words);k++) desk_put32(b+4*k,words[k]);
        struct desk_packet p; int ok=desk_parse(&m,0,NULL,&p);
        assert(ok==(depth!=24));
        if (ok) assert(p.flags==1 && p.lease.native_bpp==depth && p.lease.surface.format==CIUKI_PRESENT_INDEX8 &&
                       p.lease.mode==0x101 && p.width==640 && p.bpp==8);
    }
    puts("PASS fx-ddraw8 LEASE_EVENT: 640x480x8 INDEX8 grant on an 8-bpp native mode accepted, 24-bpp native refused");
}
/* fx-followups1: Win32 tooltips (tooltips_class32; user32 u32_style puts DESK_V3_TIP on them unless TTS_NOFADE)
 * fade in when a PLACE shows them and out when a PLACE hides them or the window goes, under the Effects switch
 * (docs/design/window-animations.md section 8). Steps are put on the clock and the frames compared. With
 * CIUKI_TIP_FRAMES=<dir> the frames are written as PPM files for review. */
static void tip_frame(const char *name)
{
    desk_composite(&d,(struct desk_box){0,0,800,600});
    const char *dir=getenv("CIUKI_TIP_FRAMES");
    if (!dir) return;
    char path[1024]; snprintf(path,sizeof(path),"%s/%s.ppm",dir,name);
    FILE *f=fopen(path,"wb"); assert(f); fprintf(f,"P6\n800 600\n255\n");
    for (unsigned k=0;k<800*600;k++) { uint32_t p=d.pixels[k]; unsigned char rgb[3]={p>>16,p>>8,p}; assert(fwrite(rgb,1,3,f)==3); }
    assert(!fclose(f));
}
static uint64_t tip_distance(const uint32_t *a, struct desk_box r)
{
    uint64_t sum=0;
    for (int y=r.y;y<r.y+r.h;y++) for (int x=r.x;x<r.x+r.w;x++) {
        uint32_t p=a[(size_t)y*800+(size_t)x], q=d.pixels[(size_t)y*800+(size_t)x];
        for (unsigned sh=0;sh<24;sh+=8) { int u=(int)(p>>sh&255), v=(int)(q>>sh&255); sum+=(uint64_t)(u>v ? u-v : v-u); }
    }
    return sum;
}
static void win32_tooltip_fade(void)
{
    setup(); d.now_ns=1000000000ull;
    struct appearance saved=desk_appearance; int saved_active=desk_appearance_active;
    ap_default(&desk_appearance,0); desk_appearance.effects|=AP_MENU_ANIMATION; desk_appearance_active=1;
    int root=peer(10,42), owner=create(root,20,1,1,DESK_V3_OVERLAPPED,0); assert(owner>=0);
    const unsigned tip_style=DESK_V3_POPUP|DESK_V3_TOPMOST|DESK_V3_TIP|DESK_V3_BORDER;
    int tip=create_state(root,21,2,1,tip_style,0,2);   /* created hidden, as comctl32 creates it */
    struct desk_client *T=&d.clients[tip];
    assert(T->minimized==2 && !T->tip_in_ns && (T->v3_style&DESK_V3_TIP) && !desk_tip_active(&d));
    uint32_t *below=malloc(800*600*4); assert(below);
    tip_frame("tip-below"); memcpy(below,d.pixels,800*600*4);
    /* Shown: fading in from this instant. */
    d.now_ns+=700000000ull;
    place_window(root,2,tip,0,tip_style);
    assert(!T->minimized && T->tip_in_ns==d.now_ns && desk_tip_active(&d));
    struct desk_box box=desk_outer(T); assert(box.w>=200 && box.h>=100);
    uint64_t start=T->tip_in_ns, step_in=SH_TIP_FADE_NS/SH_TIP_FADE_STEPS;
    tip_frame("tip-in-1"); uint64_t d1=tip_distance(below,box);
    assert(desk_tip_alpha(&d,T)==1*256/SH_TIP_FADE_STEPS);
    d.now_ns=start+4*step_in; desk_tip_tick(&d); tip_frame("tip-in-5"); uint64_t d5=tip_distance(below,box);
    assert(desk_tip_alpha(&d,T)==5*256/SH_TIP_FADE_STEPS);
    d.now_ns=start+8*step_in; desk_tip_tick(&d); tip_frame("tip-in-9"); uint64_t d9=tip_distance(below,box);
    assert(!T->tip_in_ns && !desk_tip_active(&d) && d1>0 && d1<d5 && d5<d9 && d1*5<d9);
    /* Moving it while shown (a tooltip follows its tool) does not restart the fade. */
    place_window(root,2,tip,0,tip_style); assert(!T->tip_in_ns);
    /* Hidden by PLACE: its pixels fade out over the screen it leaves. */
    uint32_t *opaque=malloc(800*600*4); assert(opaque); memcpy(opaque,d.pixels,800*600*4);
    place_window(root,2,tip,2,tip_style);
    assert(T->minimized==2);
    unsigned ghosts=0; const struct desk_tip_ghost *G=NULL;
    for (unsigned k=0;k<DESK_TIP_GHOSTS;k++) if (d.tip_ghost[k].pixels) { ghosts++; G=&d.tip_ghost[k]; }
    assert(ghosts==1 && G->box.x==box.x && G->box.y==box.y && G->box.w==box.w && G->box.h==box.h);
    uint64_t out=G->start_ns, step_out=SH_TIP_OUT_NS/SH_TIP_OUT_STEPS;
    d.now_ns=out; desk_tip_tick(&d); tip_frame("tip-out-1"); uint64_t o1=tip_distance(below,box);
    d.now_ns=out+2*step_out; desk_tip_tick(&d); tip_frame("tip-out-3"); uint64_t o3=tip_distance(below,box);
    d.now_ns=out+4*step_out; desk_tip_tick(&d); tip_frame("tip-out-5"); uint64_t o5=tip_distance(below,box);
    assert(desk_tip_active(&d) && o1<d9 && o1>o3 && o3>o5 && o5>0);
    d.now_ns=out+5*step_out; desk_tip_tick(&d); tip_frame("tip-gone");
    assert(!desk_tip_active(&d) && tip_distance(below,box)==0);
    /* Shown again: it fades in again; closing the window while visible fades it out too. */
    d.now_ns+=700000000ull; place_window(root,2,tip,0,tip_style);
    assert(T->tip_in_ns==d.now_ns);
    d.now_ns+=SH_TIP_FADE_NS; desk_tip_tick(&d); assert(!T->tip_in_ns);
    tip_frame("tip-shown-again");
    desk_drop_client(&d,tip);
    ghosts=0; for (unsigned k=0;k<DESK_TIP_GHOSTS;k++) if (d.tip_ghost[k].pixels) ghosts++;
    assert(ghosts==1);
    d.now_ns+=SH_TIP_OUT_NS; desk_tip_tick(&d); tip_frame("tip-closed");
    assert(!desk_tip_active(&d) && tip_distance(below,box)==0);
    /* TTS_NOFADE (no DESK_V3_TIP): appears and goes at once. */
    int plain=create_state(root,22,3,1,DESK_V3_POPUP|DESK_V3_TOPMOST|DESK_V3_BORDER,0,2);
    d.now_ns+=700000000ull;
    place_window(root,3,plain,0,DESK_V3_POPUP|DESK_V3_TOPMOST|DESK_V3_BORDER);
    assert(!d.clients[plain].tip_in_ns && desk_tip_alpha(&d,&d.clients[plain])==256 && !desk_tip_active(&d));
    place_window(root,3,plain,2,DESK_V3_POPUP|DESK_V3_TOPMOST|DESK_V3_BORDER);
    assert(!desk_tip_active(&d));
    /* The setting off, and Safe Mode: at once. */
    int quick=create_state(root,23,4,1,tip_style,0,2);
    desk_appearance.effects&=~AP_MENU_ANIMATION;
    d.now_ns+=700000000ull; place_window(root,4,quick,0,tip_style);
    assert(!d.clients[quick].tip_in_ns && !desk_tip_active(&d));
    place_window(root,4,quick,2,tip_style); assert(!desk_tip_active(&d));
    desk_appearance.effects|=AP_MENU_ANIMATION; d.safe_mode=1;
    d.now_ns+=700000000ull; place_window(root,4,quick,0,tip_style);
    assert(!d.clients[quick].tip_in_ns && !desk_tip_active(&d));
    free(below); free(opaque);
    cleanup();
    desk_appearance=saved; desk_appearance_active=saved_active;
    puts("PASS fx-followups1 Win32 tooltips fade in on show and out on hide or close (steps 1, 5, 9 and 6 out); TTS_NOFADE, the Effects switch off and Safe Mode appear at once");
}
/* fx-w32resize (owner report 2026-11-27: WinRAR flickers and stops
 * responding while it is resized, upd12v boot 86): the desktop tracks a Win32
 * window's frame and runs Windows 98's move/size loop with the program
 * (DESK_V3_SIZEMOVE). Checked here on the production desktop with a client
 * that applies its steps late: BEGIN at the press and END after the last
 * step; one CONFIGURE in flight, newer pointer positions waiting for its ACK
 * and sent as one; a RESIZE of the step in flight accepted after the frame
 * moved on and shown unscaled at the top left; unsent CONFIGUREs of a stalled
 * transport coalesced (the 128-deep backlog that made clicks 27-34 s late);
 * without full drag the size outline and one final CONFIGURE after END; the
 * outline inverting the scene; no loop for a window that is not Win32.
 * Counted checks (FAIL lines) so a run before the change lists them all. */
static unsigned rz_fail;
#define RZ_EXPECT(x,what) do { if (!(x)) { rz_fail++; printf("FAIL fx-w32resize desktop %s (line %d: %s)\n",what,__LINE__,#x); } } while (0)
static unsigned rz_count(unsigned from, unsigned op, unsigned id)
{
    unsigned n=0;
    for (unsigned k=from;k<fake_sent;k++) n+=fake_messages[k].data[1]==op && desk_get32(fake_messages[k].data+8)==id;
    return n;
}
static int rz_last(unsigned from, unsigned op, unsigned id)
{
    int at=-1;
    for (unsigned k=from;k<fake_sent;k++) if (fake_messages[k].data[1]==op && desk_get32(fake_messages[k].data+8)==id) at=(int)k;
    return at;
}
static void rz_ack(int root, uint32_t serial)
{
    struct ciuki_message m; msg(&m,137 /* DESK_V3_SIZEMOVE */,8,1,1); desk_put32(m.data+4,0);
    desk_put32(m.data+16,3 /* ACK */); desk_put32(m.data+20,serial);
    int r=desk_v3_receive(&d,root,&m);
    RZ_EXPECT(!r,"the program's ACK is accepted");
}
static void rz_win32(int root)
{
    struct ciuki_message m; msg(&m,DESK_V3_WIN32_HWND,8,1,1);
    desk_put32(m.data+16,101); desk_put32(m.data+20,111); assert(!desk_v3_receive(&d,root,&m));
}
static void rz_point(int x, int y)
{
    /* fx-integfix11: pixel destination, unscaled MouseKeys motion (fx-mouseaccel scales relative hardware counts). */
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.source=DESK_ACCESS_SOURCE,.value=x-d.mouse_x,.value2=y-d.mouse_y};
    desk_input(&d,&e);
}
static void rz_button(int down)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=down};
    desk_input(&d,&e);
}
static void w32resize_desktop(void)
{
    rz_fail=0;
    struct appearance saved=desk_appearance; int saved_active=desk_appearance_active;
    /* Full drag, a client that applies its steps late. */
    setup(); int root=peer(10,42), w=create(root,20,1,1,DESK_V3_OVERLAPPED,0); rz_win32(root); flush();
    struct desk_client *c=&d.clients[w];
    struct desk_box f=c->frame;
    rz_point(f.x+f.w-1,f.y+f.h-1); unsigned from=fake_sent;
    rz_button(1); flush();
    RZ_EXPECT(d.drag==w && d.resize_edges==(DESK_EDGE_RIGHT|DESK_EDGE_BOTTOM),"the press on the corner sizes");
    int begin=rz_last(from,137,1);
    RZ_EXPECT(begin>=0 && desk_get32(fake_messages[begin].data+16)==1 && desk_get32(fake_messages[begin].data+20)==8 &&
              (desk_get32(fake_messages[begin].data+24)&1),"BEGIN, WMSZ_BOTTOMRIGHT, full drag, at the press");
    from=fake_sent;
    for (int k=1;k<=20;k++) { rz_point(f.x+f.w-1+3*k,f.y+f.h-1+2*k); flush(); }
    unsigned configures=rz_count(from,DESK_CONFIGURE,1);
    RZ_EXPECT(configures==1,"twenty pointer positions, one CONFIGURE in flight");
    RZ_EXPECT(c->frame.w==f.w+60 && c->frame.h==f.h+40,"the frame follows the pointer meanwhile");
    int first=rz_last(from,DESK_CONFIGURE,1);
    uint32_t s1=first>=0 ? desk_get32(fake_messages[first].data+28) : 0, w1=first>=0 ? desk_get32(fake_messages[first].data+16) : 0,
             h1=first>=0 ? desk_get32(fake_messages[first].data+20) : 0;
    /* The client applied the first step: its surface is accepted although the frame went on. */
    fake_surface(21,w1 ? w1 : 1,h1 ? h1 : 1,0x22aa33);
    struct ciuki_message m; msg(&m,DESK_V3_RESIZE,12,1,1); m.fd_count=1; m.fds[0]=21;
    desk_put32(m.data+16,w1); desk_put32(m.data+20,h1); desk_put32(m.data+24,s1);
    int resized=desk_v3_receive(&d,root,&m);
    RZ_EXPECT(!resized && c->info.width==w1 && c->applied_serial==s1,"the RESIZE of the step in flight is accepted");
    if (resized) fake_ops.close(21);
    /* Shown at the top left, the rest in the window colour, never stretched. */
    struct desk_box b=desk_content(c);
    uint32_t *drawn=calloc(800*600,4); assert(drawn);
    uint32_t *screen=d.pixels; d.pixels=drawn; desk_composite(&d,(struct desk_box){0,0,800,600}); d.pixels=screen;
    uint32_t inside=drawn[(size_t)(b.y+5)*800+(size_t)b.x+5], beyond=drawn[(size_t)(b.y+5)*800+(size_t)b.x+(int)w1+20];
    RZ_EXPECT(inside==0x22aa33u && beyond==(desk_theme->face&0xffffffu),"a lagging surface padded, not stretched");
    free(drawn);
    from=fake_sent; rz_ack(root,s1); flush();
    int second=rz_last(from,DESK_CONFIGURE,1);
    RZ_EXPECT(rz_count(from,DESK_CONFIGURE,1)==1 && second>=0 &&
              desk_get32(fake_messages[second].data+16)==(uint32_t)desk_content(c).w,"the ACK sends the newest position once");
    uint32_t s2=second>=0 ? desk_get32(fake_messages[second].data+28) : 0;
    /* Two more positions wait; the release sends the last one, then END. */
    for (int k=21;k<=23;k++) { rz_point(f.x+f.w-1+3*k,f.y+f.h-1+2*k); flush(); }
    from=fake_sent; rz_button(0); flush();
    int last=rz_last(from,DESK_CONFIGURE,1), end=rz_last(from,137,1);
    RZ_EXPECT(last>=0 && end>last && desk_get32(fake_messages[end].data+16)==2 && !(desk_get32(fake_messages[end].data+24)&4),
              "the last position, then END (accepted)");
    RZ_EXPECT(d.drag<0 && !c->v3_sizemove,"the loop is over");
    (void)s2;
    cleanup();
    /* A stalled transport: CONFIGUREs that cannot leave are coalesced. */
    setup(); root=peer(10,42); w=create(root,20,1,1,DESK_V3_OVERLAPPED,0); rz_win32(root); flush(); c=&d.clients[w];
    f=c->frame; fake_block=1;
    for (int k=1;k<=40;k++) desk_resize(&d,w,(struct desk_box){f.x,f.y,f.w+k,f.h+k});
    flush();
    struct desk_client *t=&d.clients[root];
    unsigned queued=0;
    for (unsigned k=0;k<t->tx_count;k++) queued+=t->tx[(t->tx_head+k)%DESK_TX_MAX].data[1]==DESK_CONFIGURE;
    for (unsigned k=0;k<t->v3_over_count;k++) queued+=t->v3_over[(t->v3_over_head+k)%DESK_V3_OVER_MAX].data[1]==DESK_CONFIGURE;
    RZ_EXPECT(queued==1 && !t->v3_busy,"forty unsent proposals are one CONFIGURE, the transport not busy");
    fake_block=0; from=fake_sent; flush();
    int one=rz_last(from,DESK_CONFIGURE,1);
    RZ_EXPECT(rz_count(from,DESK_CONFIGURE,1)==1 && one>=0 && desk_get32(fake_messages[one].data+16)==(uint32_t)desk_content(c).w,
              "the newest size reaches the program once");
    cleanup();
    /* fx-integfix11: coalescing keeps the order of states. Maximise, minimise and maximise again while the
     * transport is stalled: the last CONFIGURE the program gets is the maximised one (the third used to fold
     * into the first, so the program heard 3 then 1 and stayed minimised under a maximised frame). */
    setup(); root=peer(10,42); w=create(root,20,1,1,DESK_V3_OVERLAPPED,0); rz_win32(root); flush(); c=&d.clients[w];
    fake_block=1;
    place_window(root,1,w,3,c->v3_style); place_window(root,1,w,1,c->v3_style); place_window(root,1,w,3,c->v3_style);
    RZ_EXPECT(c->zoomed && !c->minimized,"the desktop shows the window maximised");
    fake_block=0; from=fake_sent; flush();
    one=rz_last(from,DESK_CONFIGURE,1);
    RZ_EXPECT(one>=0 && desk_get32(fake_messages[one].data+40)==3 && rz_count(from,DESK_CONFIGURE,1)==3,
              "maximised, minimised, maximised reach the program in that order");
    cleanup();
    /* Without "Show window contents while dragging": the outline, END, one CONFIGURE. */
    setup(); root=peer(10,42); w=create(root,20,1,1,DESK_V3_OVERLAPPED,0); rz_win32(root); flush(); c=&d.clients[w];
    ap_default(&desk_appearance,0); desk_appearance.effects&=(uint16_t)~AP_FULL_DRAG; desk_appearance_active=1;
    f=c->frame; assert(desk_redraw(&d)>=0);
    rz_point(f.x+f.w-1,f.y+f.h/2); from=fake_sent; rz_button(1);
    for (int k=1;k<=10;k++) rz_point(f.x+f.w-1+4*k,f.y+f.h/2+k);
    flush();
    RZ_EXPECT(!memcmp(&f,&c->frame,sizeof(f)) && d.geometry_outline && d.geometry_preview.w==f.w+40 &&
              d.geometry_preview.h==f.h && !rz_count(from,DESK_CONFIGURE,1),"a size drag without full drag shows the outline only");
    begin=rz_last(from,137,1);
    RZ_EXPECT(begin>=0 && !(desk_get32(fake_messages[begin].data+24)&1),"BEGIN without full drag");
    /* The outline inverts the scene under it. */
    struct desk_box o=d.geometry_preview;
    if (o.w<2 || o.h<2) o=(struct desk_box){f.x,f.y,f.w,f.h};
    uint32_t *with=calloc(800*600,4),*without=calloc(800*600,4); assert(with && without);
    screen=d.pixels; d.pixels=with; desk_composite(&d,(struct desk_box){0,0,800,600});
    d.geometry_outline=0; d.pixels=without; desk_composite(&d,(struct desk_box){0,0,800,600}); d.geometry_outline=1; d.pixels=screen;
    size_t ring=(size_t)(o.y+o.h/2)*800+(size_t)(o.x+o.w-1);
    RZ_EXPECT(with[ring]==(without[ring]^0x808080u),"the outline is the scene inverted (PATINVERT, gray brush)");
    free(with); free(without);
    from=fake_sent; rz_button(0); flush();
    end=rz_last(from,137,1); last=rz_last(from,DESK_CONFIGURE,1);
    RZ_EXPECT(end>=0 && last>end && rz_count(from,DESK_CONFIGURE,1)==1 && c->frame.w==f.w+40,
              "END, then the one CONFIGURE of the outline's size");
    cleanup();
    desk_appearance=saved; desk_appearance_active=saved_active;
    /* The title bar: BEGIN and END around a press (Windows enters SC_MOVE's loop at the press). */
    setup(); root=peer(10,42); w=create(root,20,1,1,DESK_V3_OVERLAPPED,0); rz_win32(root); flush(); c=&d.clients[w];
    f=c->frame; rz_point(f.x+f.w/2,f.y+8); from=fake_sent; rz_button(1); rz_point(f.x+f.w/2+30,f.y+18); rz_button(0); flush();
    begin=-1;
    for (unsigned k=from;k<fake_sent && begin<0;k++) if (fake_messages[k].data[1]==137 && desk_get32(fake_messages[k].data+16)==1) begin=(int)k;
    int moved=rz_last(from,DESK_CONFIGURE,1); end=begin;
    for (unsigned k=from;k<fake_sent;k++) if (fake_messages[k].data[1]==137 && desk_get32(fake_messages[k].data+16)==2) end=(int)k;
    RZ_EXPECT(begin>=0 && desk_get32(fake_messages[begin].data+20)==0 && moved>begin && end>moved && c->frame.x==f.x+30,
              "a caption drag is a move loop: BEGIN edge 0, the moves, END");
    cleanup();
    /* A v3 window that is not a Win32 window gets no loop messages. */
    setup(); root=peer(10,42); w=create(root,20,1,1,DESK_V3_OVERLAPPED,0); flush(); c=&d.clients[w];
    f=c->frame; rz_point(f.x+f.w-1,f.y+f.h-1); from=fake_sent; rz_button(1); rz_point(f.x+f.w+20,f.y+f.h+10); rz_button(0); flush();
    RZ_EXPECT(!rz_count(from,137,1) && c->frame.w==f.w+21,"no DESK_V3_SIZEMOVE for a native v3 window, which still sizes");
    cleanup();
    printf("RESULT fx-w32resize desktop failures=%u\n",rz_fail);
    assert(!rz_fail);
    puts("PASS fx-w32resize desktop: BEGIN/END around the loop, one CONFIGURE in flight paced by the ACK, lagging RESIZE accepted and padded, stalled CONFIGUREs coalesced, outline size with END first, inverted outline, caption move loop");
}
static void fslife_console_startup(void)
{
    setup();int root=peer(10,42);
    int console=create_state(root,20,1,1,DESK_V3_OVERLAPPED,0,2);
    assert(!desk_redraw(&d));uint64_t hidden=d.stats.frames;unsigned hidden_presents=fake_presents;
    for(unsigned i=0;i<64;i++){flush();assert(!desk_redraw(&d));}
    assert(d.stats.frames==hidden && fake_presents==hidden_presents);
    place_state(root,console,0);desk_focus(&d,console);flush();
    assert(!desk_redraw(&d));uint64_t shown=d.stats.frames;unsigned shown_presents=fake_presents;
    for(unsigned i=0;i<64;i++){flush();assert(!desk_redraw(&d));}
    assert(d.stats.frames==shown && fake_presents==shown_presents && shown==hidden+1 && shown_presents-hidden_presents<=8);
    printf("PASS fx-fslife console composition bounded: hidden_idle=64 shown_idle=64 idle_frames=0 show_frames=%u bound=1\n",(unsigned)(shown-hidden));
    cleanup();
}

#include "modeseam_test.inc"
#include "hlmenu5_test.inc"
#include "hlmenu6_test.inc"
int main(int argc,char **argv)
{
    if(argc==3 && !strcmp(argv[1],"--hlmenu6-r2-only")){hlmenu6_round2(argv[2]);return 0;}
    if(argc==3 && !strcmp(argv[1],"--hlmenu6-only")){hlmenu6_sequences(argv[2]);return 0;}
    if(argc==2 && !strcmp(argv[1],"--hlmenu5-only")){hlmenu5_sequences();return 0;}
    if(argc==2 && !strcmp(argv[1],"--hlmenu5-pointer-only")){hlmenu5_pointer_owner();return 0;}
    if(argc==2 && !strcmp(argv[1],"--modeseam-only")){modeseam_sequences();return 0;}
    if(argc==3 && !strcmp(argv[1],"--modeseam-only")){   /* fx-modeseam round 2: one case (round 1 comparison) */
        if(!strcmp(argv[2],"m1-console"))modeseam_m1_console();
        else if(!strcmp(argv[2],"m1-dialog"))modeseam_m1_dialog();
        else if(!strcmp(argv[2],"h2-resume"))modeseam_h2_resume();
        else return 2;
        return 0;
    }
    zero_token_requests();
    gaps_access();
    t23logs_access_listeners();
    setvbuf(stdout,NULL,_IONBF,0);
    if(argc==2 && !strcmp(argv[1],"--console-startup")){fslife_console_startup();return 0;}
    if(argc==2 && !strcmp(argv[1],"--fslife-only")) {
        if(fslife_client_mode)fslife_client_mode(0);
        input_and_lease(); hl_application_lease(); q3tab_hidden_console();
        glerror_hidden_and_replaced(); alt_tab_leaves_lease_holder(); alttab_minimises_full_screen();
        if(fslife_client_finish)fslife_client_finish();
        puts("PASS fx-fslife desktop: exclusive redraw suppression, retained application dialogs, hidden console, Alt-Tab/regrant and quit");
        return 0;
    }
    if(argc==2 && !strcmp(argv[1],"--stfiles-only")){stfiles_first_paints();return 0;}
    lease_event_native8();
    if(argc==2 && !strcmp(argv[1],"--hlmode-only")){input_and_lease();return 0;}
    if(argc==2 && !strcmp(argv[1],"--gl-present-only")){gl_completion();return 0;}
    if(argc==2 && !strcmp(argv[1],"--hlupd12u-only")){hlupd12u_shell_foreground();return 0;}
    if(argc==2 && !strcmp(argv[1],"--fglock-only")){xprocwin_foreground_lock();fglock_fullscreen();fglock_flashing();hlreturn_fg_may();hlreturn_reachable();hlreturn_mode_show();hlreturn_mode_hold();return 0;}
    if(argc==2 && !strcmp(argv[1],"--deskfocus-only")){deskfocus_pointer_state();deskfocus_thread_input();deskfocus_round3();return 0;}   /* fx-deskfocus */
#ifdef DESKTOP_GUEST_FIXTURE
    assert(argc==2);guest_fixture_run(argv[1]);return 0;
#endif
    if(argc==2 && !strcmp(argv[1],"--tray-session-only")){native_session();return 0;}
    assert(argc==3); FILE *f=fopen(argv[1],"rb"); assert(f && fread(portrait,4,256*256,f)==256*256); fclose(f);
    mouse_ballistics();
    mouse_volatile_repaint();
    mouse_motion_sources();
    mouse_gate_motion();
    wormscrash_keyboard_loss();
    tracking_outline();
    w32resize_desktop();   /* fx-w32resize */
    display_recovery_ui();
#ifdef DESKTOP_ADAPTER_FIXTURE
    production_lease_replay();
#endif
    xprocwin_foreground_lock();
    fglock_fullscreen();
    fglock_flashing();
    hlreturn_fg_may();   /* fx-hlreturn round 3 */
    hlreturn_reachable();   /* fx-hlreturn round 4 */
    hlreturn_mode_show();   /* fx-hlreturn round 6 */
    hlreturn_mode_hold();   /* fx-hlreturn round 7 */
    hlupd12u_shell_foreground();
    xprocwin_round3();
    xprocwin_round4();
    xprocwin_round5();
    xprocwin_round6();
    wormsmouse_round6();
    wormsmouse_round7();
    win32_tooltip_fade(); shell_window_band(); native_session(); userr7_protocol(); many_windows(); web_admission(); creation_typeahead(); protocol(); appearance_snapshots(); regional_request(); setting_changed(); syscolors_session(); hotkey_request(); high_contrast_snapshot(); ownership(); captionless_popups(); modal_page_shown(); owned_dialog_sheets(); stale_updates(); window_order(); about_closed(); help_broker(); context_help(); input_and_lease(); lease_cost_trace(); lease_route_tick_test(); wormsupd12u_mode_change_capture(); deskfocus_pointer_state(); deskfocus_thread_input(); deskfocus_round3(); mouse_route_settings(); lease_route_race_test(); q3vid_lease_screen_test(); hl_application_lease(); alt_tab_leaves_lease_holder(); alttab_minimises_full_screen(); q3tab_hidden_console(); resize_and_cursor(); bridge(); native_power(); links(); shell_links(); q3_personal_menu(); close_and_native_tasks(); slow_client_storm(); progress_notifications(); phantom_slow_client(); gamekeys_slow_client(); bksp_text_routing(); ghl_busy_program(); exclusive_liveness_test(); ping_receive_budget(); glerror_retained_renderer(); glerror_hidden_and_replaced(); glerror_independent_origin(); hlblack3_holder_dialog(); hlquit_cds_holder_dialog(); glerror_recovery(); frames(argv[2]); q3keys_stale_alt(); scperf_cover_route_test(); scperf_receive_skip_test();
    puts("PASS desktop v3 integration (host only)"); return 0;
}
