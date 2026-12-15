#include "test_program.h"
/* SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#include "../../../apps/files/folder_window.h"
#include "../../../apps/desktop/network_launch.h"
#include "../../../apps/desktop/profile.h"
#include "../../../apps/mail/attachment_open.h"   /* fx-mail round 3: mail_link_chunks */
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <unistd.h>
static struct desktop d;
static void request(struct ciuki_message *m, unsigned op, unsigned n)
{ desk_message(m,op,n); m->sender_pid=42; }
static void create_message(struct ciuki_message *m, int surface, unsigned w, unsigned h)
{
    request(m,DESK_CREATE_WINDOW,20); m->fd_count=1; m->fds[0]=surface;
    desk_put32(m->data+4,w); desk_put32(m->data+8,h); desk_put32(m->data+12,4);
    memcpy(m->data+16,"Test",4);
}
static int client(int ch, int surf, unsigned w, unsigned h, uint32_t colour)
{
    fake_channel(ch); int i=desk_add_client(&d,ch); assert(i>=0);
    struct ciuki_message m; request(&m,DESK_HELLO,4); desk_receive(&d,i,&m);
    fake_surface(surf,w,h,colour); create_message(&m,surf,w,h); desk_receive(&d,i,&m);
    assert(d.clients[i].window); return i;
}
static void setup(unsigned w, unsigned h)
{ fake_reset(); assert(!desk_ignore_sigpipe()); desk_init(&d,&fake_ops,w,h); }
static void shell_click(int x,int y)
{
    d.mouse_x=x; d.mouse_y=y;
    desk_shell_button(&d,CIUKI_BUTTON_LEFT,1);
    desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
}
static void cleanup(void)
{ for (int i=0; i<DESK_CLIENTS; i++) desk_drop_client(&d,i); desk_render_release(&d); assert(!fake_live()); }
#include "taskmgr_test.h"
static void test_creation_typeahead(void)
{
    for (unsigned version=1;version<=2;version++) {
        setup(640,480);
        int old=client(10,11,100,80,0);
        struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=0x2d,.value=1,.monotonic_ns=1};
        desk_input(&d,&e); e.value=0; desk_input(&d,&e);
        d.now_ns=1000000000ull;
        fake_channel(12); int next=desk_add_client(&d,12); assert(next>=0);
        d.clients[next].awaiting_frame=1; /* the launcher has handed off this slot */
        struct ciuki_message create;
        request(&create,DESK_HELLO,4); create.data[0]=(uint8_t)version;
        create.data[2]=version==2 ? DESK_RESIZE_MINOR : 0;
        desk_receive(&d,next,&create);
        fake_surface(13,100,80,0); create_message(&create,13,100,80);
        create.data[0]=(uint8_t)version; create.data[2]=version==2 ? DESK_RESIZE_MINOR : 0;
        if (version==2) create.length+=28; /* fixed-size v2.1 CREATE extension */
        desk_receive(&d,next,&create);
        assert(d.focus==next);
        fake_block=1;
        struct ciuki_message ping; desk_message(&ping,DESK_PING,8);
        while (d.clients[next].tx_count<DESK_TX_MAX) desk_queue(&d,next,&ping);
        const unsigned ms[]={0,50,200};
        for (unsigned k=0;k<3;k++) {
            d.now_ns=e.monotonic_ns=1000000000ull+(uint64_t)ms[k]*1000000;
            e.code=0x1e +(int)k; e.value=1; desk_input(&d,&e);
            e.value=0; desk_input(&d,&e);
        }
        assert(d.clients[next].awaiting_frame); /* no first DAMAGE */
        /* Focus changes before delivery must not retarget queued keys. */
        desk_focus(&d,old);
        fake_block=0;
        for (unsigned k=0;k<4;k++) for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
        unsigned seen=0,previous=0;
        for (unsigned k=0;k<fake_sent;k++) {
            struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p));
            if (p.opcode==DESK_FOCUS && p.focused)
                assert(!!(fake_send_flags[k]&CIUKI_CHANNEL_FOCUS)==(fake_destinations[k]==10));
            if (p.opcode==DESK_FOCUS) assert(!(fake_send_flags[k]&CIUKI_CHANNEL_UNFOCUS));
            if (p.opcode!=DESK_KEY || p.event.type!=CIUKI_INPUT_KEY) continue;
            if (fake_destinations[k]==10) { assert(p.event.code==0x2d); previous++; continue; }
            assert(fake_destinations[k]==12 && seen<6);
            assert(p.event.code==0x1e +(int)(seen/2) && p.event.value==(seen%2==0));
            assert(p.event.monotonic_ns==1000000000ull+(uint64_t)ms[seen/2]*1000000);
            seen++;
        }
        assert(previous==2 && seen==6 && !d.clients[next].resync_pending);
        unsigned sent=fake_sent; desk_focus(&d,-1);
        for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
        unsigned unfocused=0;
        for (unsigned k=sent;k<fake_sent;k++) unfocused+=!!(fake_send_flags[k]&CIUKI_CHANNEL_UNFOCUS);
        assert(unfocused==1); /* returning to the shell still withdraws the client's boost */
        /* Preserve the established recovery if both bounded queues fill:
         * input RESYNC must not strand CONFIGURE, focus or close replies. */
        struct desk_client *c=&d.clients[next];
        while (c->tx_count<DESK_TX_MAX) desk_queue(&d,next,&ping);
        struct ciuki_message m; desk_event_message(&m,DESK_KEY,&e);
        while (c->v3_over_count<DESK_V3_OVER_MAX) desk_queue(&d,next,&m);
        desk_message(&m,DESK_CONFIGURE,version==2 ? 20 : 12);
        desk_put32(m.data+4,100); desk_put32(m.data+8,80);
        if (version==2) desk_put32(m.data+16,DESK_CONFIGURE_COMMITTED);
        desk_queue(&d,next,&m);
        desk_message(&m,DESK_FOCUS,8); desk_queue(&d,next,&m);
        desk_message(&m,version==2 ? DESK_CLOSE_REQUEST : DESK_CLOSED,4); desk_queue(&d,next,&m);
        assert(c->resync_pending && c->focus_pending && c->close_pending);
        assert(version==2 ? c->commit_pending : c->configure_pending);
        sent=fake_sent;
        for (unsigned k=0;k<4;k++) desk_flush(&d,next);
        unsigned configured=0,closed=0,resynced=0;
        for (unsigned k=sent;k<fake_sent;k++) {
            struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p));
            configured+=p.opcode==DESK_CONFIGURE;
            closed+=p.opcode==DESK_CLOSE_REQUEST || p.opcode==DESK_CLOSED;
            resynced+=p.opcode==DESK_KEY && p.event.type==CIUKI_INPUT_RESYNC;
        }
        assert(configured==1 && closed==1 && resynced==1 && c->window);
        cleanup();
    }
    puts("PASS fx-inputlat native/v2: focus-bound typeahead at 0/50/200 ms, first-frame/backpressure FIFO");
}
static unsigned joystick_requests;
static int joystick_service(struct desktop *desktop, struct ciuki_joystick_control *c)
{
    (void)desktop; joystick_requests++;
    c->device=257; c->generation=42; c->attached=1; c->axes=3; return 0;
}
static void test_joystick_broker(void)
{
    setup(640,480); int ch=70, i=client(ch,71,100,100,0);
    d.shell=1;d.clients[i].version=2;d.joystick_control=joystick_service;
    struct ciuki_message m;struct desk_packet p;
    request(&m,DESK_JOYSTICK,108);m.data[0]=2;desk_put32(m.data+4,900);
    struct ciuki_joystick_control c={.version=1,.size=100,.operation=CIUKI_JOY_NEXT};
    memcpy(m.data+8,&c,sizeof(c));
    assert(desk_parse(&m,1,NULL,&p) && !desk_parse(&m,0,NULL,&p));
    m.length--;assert(!desk_parse(&m,1,NULL,&p));m.length++;
    m.fd_count=1;m.fds[0]=1;assert(!desk_parse(&m,1,NULL,&p));m.fd_count=0;m.fds[0]=0;
    d.clients[i].program=0;unsigned old=fake_sent;desk_receive(&d,i,&m);desk_flush(&d,i);
    assert(!joystick_requests && fake_sent>old);
    assert(desk_parse(&fake_messages[fake_sent-1],0,NULL,&p) && p.result==-EPERM);
    d.clients[i].program=DESK_APP_CONTROL;desk_receive(&d,i,&m);desk_flush(&d,i);
    assert(joystick_requests==1 && desk_parse(&fake_messages[fake_sent-1],0,NULL,&p));
    assert(p.opcode==DESK_JOYSTICK_RESULT && !p.result && p.joystick.device==257 && p.joystick.generation==42);
    /* f2-125: GET_GAME (8) reads a game's saved choice for Game properties. */
    for (unsigned op=CIUKI_JOY_SAVE_GAME;op<=CIUKI_JOY_GET_GAME;op++) {
        c.operation=op;memcpy(m.data+8,&c,sizeof(c));
        assert(desk_parse(&m,1,NULL,&p));
    }
    c.operation=CIUKI_JOY_GET_GAME+1;memcpy(m.data+8,&c,sizeof(c));assert(!desk_parse(&m,1,NULL,&p));
    c.operation=CIUKI_JOY_NEXT;memcpy(m.data+8,&c,sizeof(c));
    d.power.state=1;desk_receive(&d,i,&m);desk_flush(&d,i);assert(joystick_requests==1);
    assert(desk_parse(&fake_messages[fake_sent-1],0,NULL,&p) && p.result==-EBUSY);
    d.power.state=0;cleanup();puts("PASS joystick broker: strict wire, fd refusal, Control Panel authority, shutdown guard and reply");
}
static void test_protocol(void)
{
    struct ciuki_message m; struct desk_packet p;
    struct ciuki_surface_info s={24,32,24,128,1,4096};
    for (unsigned op=DESK_HELLO; op<=DESK_CLOSED; op++) {
        int inbound=op<=DESK_PING || op==DESK_PONG;
        unsigned n=op==DESK_CREATE_WINDOW ? 20 : op==DESK_DAMAGE ? 20 :
                   op==DESK_MOVE || op==DESK_CONFIGURE ? 12 :
                   op==DESK_PING || op==DESK_PONG || op==DESK_FOCUS ? 8 :
                   op>=DESK_KEY && op<=DESK_BUTTON ? 44 : 4;
        request(&m,op,n);
        if (op==DESK_CREATE_WINDOW) create_message(&m,9,32,24);
        if (op==DESK_CONFIGURE) { desk_put32(m.data+4,32); desk_put32(m.data+8,24); }
        if (op>=DESK_KEY && op<=DESK_BUTTON) {
            struct ciuki_input_event e={.type=op==DESK_KEY ? CIUKI_INPUT_KEY : op==DESK_MOTION ? CIUKI_INPUT_MOTION : CIUKI_INPUT_BUTTON,
                .code=op==DESK_MOTION ? 0 : 1,.value=1,.monotonic_ns=0x123456789abcdef0ull};
            desk_event_message(&m,op,&e);
        }
        assert(desk_parse(&m,inbound,&s,&p));
        if (op>=DESK_KEY && op<=DESK_BUTTON) assert(p.event.monotonic_ns==0x123456789abcdef0ull);
        if (op!=DESK_PING && op!=DESK_PONG) assert(!desk_parse(&m,!inbound,&s,&p));
        struct ciuki_message bad=m;
        bad.length--; assert(!desk_parse(&bad,inbound,&s,&p));
        bad=m; bad.length++; assert(!desk_parse(&bad,inbound,&s,&p));
        bad=m; bad.data[0]=3; assert(!desk_parse(&bad,inbound,&s,&p));
        bad=m; bad.data[2]=1; assert(!desk_parse(&bad,inbound,&s,&p));
        bad=m; bad.data[255]=1; assert(!desk_parse(&bad,inbound,&s,&p));
        bad=m; bad.sender_tid=123; assert(desk_parse(&bad,inbound,&s,&p));
        bad=m; bad.fd_count=5; assert(!desk_parse(&bad,inbound,&s,&p));
        bad=m; bad.fd_count=op==DESK_CREATE_WINDOW ? 0 : 1;
        assert(!desk_parse(&bad,inbound,&s,&p));
        bad=m; bad.fds[3]=8; assert(!desk_parse(&bad,inbound,&s,&p));
    }
    request(&m,99,4); assert(!desk_parse(&m,1,&s,&p));
    m.length=257; assert(!desk_parse(&m,1,&s,&p));
    create_message(&m,9,31,24); assert(!desk_parse(&m,1,&s,&p));
    create_message(&m,9,32,24); m.data[16]=0; assert(!desk_parse(&m,1,&s,&p));
    create_message(&m,9,32,24); m.fds[0]=-1; assert(!desk_parse(&m,1,&s,&p));
    for (unsigned field=0; field<6; field++) {
        struct ciuki_surface_info bad=s;
        uint32_t *fields=(uint32_t *)&bad; fields[field]=0;
        assert(!desk_surface_valid(&bad));
    }
    request(&m,DESK_DAMAGE,20);
    desk_put32(m.data+4,INT_MAX); assert(!desk_parse(&m,1,&s,&p));
    desk_put32(m.data+4,31); desk_put32(m.data+12,2); assert(!desk_parse(&m,1,&s,&p));
    desk_put32(m.data+12,1); assert(desk_parse(&m,1,&s,&p));
    request(&m,DESK_MOVE,12); desk_put32(m.data+4,INT_MIN); assert(!desk_parse(&m,1,&s,&p));
    struct ciuki_input_event e={.type=CIUKI_INPUT_TEXT,.code=0x10ffff};
    desk_event_message(&m,DESK_KEY,&e); assert(desk_parse(&m,0,NULL,&p));
    e.code=0xd800; desk_event_message(&m,DESK_KEY,&e); assert(!desk_parse(&m,0,NULL,&p));
    e.code=0x110000; desk_event_message(&m,DESK_KEY,&e); assert(!desk_parse(&m,0,NULL,&p));
    e.code=0; desk_event_message(&m,DESK_KEY,&e); assert(desk_parse(&m,0,NULL,&p));
    e.type=CIUKI_INPUT_BUTTON; e.code=4; desk_event_message(&m,DESK_BUTTON,&e); assert(!desk_parse(&m,0,NULL,&p));
    e.type=CIUKI_INPUT_RESYNC; e.code=0; e.value=8; desk_event_message(&m,DESK_KEY,&e); assert(!desk_parse(&m,0,NULL,&p));
    desk_message(&m,DESK_CLOSE_REQUEST,4); assert(!desk_parse(&m,0,NULL,&p));
    m.data[0]=DESK_SHELL_VERSION;
    assert(desk_parse(&m,0,NULL,&p) && !desk_parse(&m,1,NULL,&p));
    m.data[2]=3; assert(!desk_parse(&m,0,NULL,&p)); /* minors 1 (resize) and 2 (fx-bc-dos placement) are known */
    puts("PASS protocol: every opcode/direction, lengths, fds, versions, geometry, events");
}
static int covers(struct desk_box b,int x,int y)
{ return x>=b.x && y>=b.y && x<b.x+b.w && y<b.y+b.h; }
static void test_cursor_requests(void)
{
    struct ciuki_message m,bad; struct desk_packet p;
    for(unsigned shape=0;shape<DESK_CURSOR_COUNT;shape++) {
        request(&m,DESK_SET_CURSOR,8); m.data[0]=DESK_SHELL_VERSION; desk_put32(m.data+4,shape);
        assert(desk_parse(&m,1,NULL,&p) && p.flags==shape); assert(!desk_parse(&m,0,NULL,&p));
        bad=m; bad.data[0]=DESK_VERSION; assert(!desk_parse(&bad,1,NULL,&p));
        bad=m; bad.length=9; assert(!desk_parse(&bad,1,NULL,&p));
        bad=m; bad.fd_count=1; bad.fds[0]=10; assert(!desk_parse(&bad,1,NULL,&p));
    }
    desk_put32(m.data+4,DESK_CURSOR_COUNT); assert(!desk_parse(&m,1,NULL,&p));
    setup(640,480); int indices[2];
    for(int k=0;k<2;k++) {
        fake_channel(10+k); indices[k]=desk_add_client(&d,10+k); assert(indices[k]>=0);
        request(&m,DESK_HELLO,4); m.data[0]=DESK_SHELL_VERSION; desk_receive(&d,indices[k],&m);
        fake_surface(20+k,120,80,0x123456); create_message(&m,20+k,120,80); m.data[0]=DESK_SHELL_VERSION;
        desk_receive(&d,indices[k],&m); assert(d.clients[indices[k]].window);
    }
    int i=indices[0],j=indices[1];
    desk_move(&d,i,30,60); desk_move(&d,j,300,60);
    struct desk_box box=desk_content(&d.clients[i]); d.mouse_x=box.x+20; d.mouse_y=box.y+20;
    request(&m,DESK_SET_CURSOR,8); m.data[0]=DESK_SHELL_VERSION; desk_put32(m.data+4,DESK_CURSOR_BRUSH);
    desk_receive(&d,i,&m); assert(d.cursor_shape==DESK_CURSOR_BRUSH && d.clients[j].cursor==DESK_CURSOR_ARROW);
    d.power.state=1; desk_cursor_update(&d); assert(d.cursor_shape==DESK_CURSOR_ARROW);
    d.power.state=0; desk_cursor_update(&d); assert(d.cursor_shape==DESK_CURSOR_BRUSH);
    /* fx-notify: only a notification panel under the pointer forces the arrow
     * (notify_shell_test); an active one elsewhere leaves the window's cursor. */
    d.sh.notification.active=1; desk_cursor_update(&d); assert(d.cursor_shape==DESK_CURSOR_BRUSH);
    d.sh.notification.active=0; desk_cursor_update(&d); assert(d.cursor_shape==DESK_CURSOR_BRUSH);
    box=desk_content(&d.clients[j]); d.mouse_x=box.x+20; d.mouse_y=box.y+20; desk_cursor_update(&d);
    assert(d.cursor_shape==DESK_CURSOR_ARROW);
    d.mouse_x=d.clients[i].frame.x+40; d.mouse_y=d.clients[i].frame.y+5; desk_cursor_update(&d); assert(d.cursor_shape==DESK_CURSOR_ARROW);
    m.sender_pid=43; desk_receive(&d,i,&m); assert(!d.clients[i].window && d.clients[j].window);
    cleanup(); puts("PASS cursor requests: v2 bounds/direction/length/fds, sending window only, power/notification override, inactive peers and chrome unchanged, sender rejection");
}
static void test_titles(void)
{
    struct ciuki_message m, bad; struct desk_packet p;
    for (unsigned n = 1; n <= DESK_TITLE_MAX; n += DESK_TITLE_MAX - 1) {
        request(&m, DESK_SET_TITLE, 8 + n); m.data[0] = DESK_SHELL_VERSION;
        desk_put32(m.data + 4, n); memset(m.data + 8, 'x', n);
        assert(desk_parse(&m, 1, NULL, &p) && strlen(p.title) == n);
        assert(!desk_parse(&m, 0, NULL, &p));
        bad=m; bad.data[0]=DESK_VERSION; assert(!desk_parse(&bad, 1, NULL, &p));
        bad=m; bad.length--; assert(!desk_parse(&bad, 1, NULL, &p));
        bad=m; bad.length++; assert(!desk_parse(&bad, 1, NULL, &p));
        bad=m; bad.fd_count=1; bad.fds[0]=9; assert(!desk_parse(&bad, 1, NULL, &p));
        bad=m; bad.data[8]=31; assert(!desk_parse(&bad, 1, NULL, &p));
        bad=m; bad.data[8]=127; assert(!desk_parse(&bad, 1, NULL, &p));
        bad=m; desk_put32(bad.data + 4, 0); assert(!desk_parse(&bad, 1, NULL, &p));
        bad=m; desk_put32(bad.data + 4, DESK_TITLE_MAX + 1); assert(!desk_parse(&bad, 1, NULL, &p));
    }
    setup(640, 480); desk_shell_enable(&d);
    int indices[2];
    for (int k = 0; k < 2; k++) {
        fake_channel(10 + k); indices[k]=desk_add_client(&d, 10 + k); assert(indices[k]>=0);
        request(&m, DESK_HELLO, 4); m.data[0]=DESK_SHELL_VERSION; desk_receive(&d, indices[k], &m);
        fake_surface(20 + k, 32, 24, 0xffc0c0c0u);
        create_message(&m, 20 + k, 32, 24); m.data[0]=DESK_SHELL_VERSION; desk_receive(&d, indices[k], &m);
        assert(d.clients[indices[k]].window);
    }
    request(&m, DESK_SET_TITLE, 21); m.data[0]=DESK_SHELL_VERSION;
    desk_put32(m.data + 4, 13); memcpy(m.data + 8, "Files - C:\\X", 13);
    /* The title above includes its terminator: reject it, then send the 12 bytes. */
    assert(!desk_parse(&m, 1, NULL, &p)); m.length=20; desk_put32(m.data + 4, 12);
    d.damage.count=0; desk_receive(&d, indices[0], &m);
    assert(!strcmp(d.clients[indices[0]].title, "Files - C:\\X") && !strcmp(d.clients[indices[1]].title, "Test"));
    int taskbar=0, frame=0;
    struct desk_box button=desk_task_button(&d,indices[0]),caption=d.clients[indices[0]].frame;
    for (unsigned k=0; k<d.damage.count; k++) {
        taskbar |= covers(d.damage.boxes[k],button.x+button.w/2,button.y+button.h/2);
        frame |= covers(d.damage.boxes[k],caption.x+caption.w/2,caption.y+DESK_TITLE/2);
        struct desk_box ignored;
        assert(!desk_intersect(d.damage.boxes[k],desk_content(&d.clients[indices[0]]),&ignored));
    }
    assert(taskbar && frame);
    d.damage.count=0; desk_receive(&d, indices[0], &m); assert(!d.damage.count);
    m.sender_pid=43; desk_receive(&d, indices[0], &m);
    assert(d.clients[indices[0]].channel<0 && d.clients[indices[1]].window);
    fake_channel(12); int empty=desk_add_client(&d, 12); assert(empty>=0);
    request(&bad, DESK_HELLO, 4); bad.data[0]=DESK_SHELL_VERSION; desk_receive(&d, empty, &bad);
    m.sender_pid=42; desk_receive(&d, empty, &m); assert(d.clients[empty].channel<0);
    cleanup();
    puts("PASS window titles: v2 bounds/direction/ASCII/fds, own window only, frame/taskbar damage, no-op updates, sender/pre-create rejection");
}
static void resize_create(struct ciuki_message *m,int fd)
{
    create_message(m,fd,320,240);m->data[0]=2;m->data[2]=1;m->length+=28;
    unsigned limits[]={DESK_RESIZABLE,200,160,600,480,8,8};
    for(unsigned k=0;k<7;k++) desk_put32(m->data+20+k*4,limits[k]);
}
static void test_resize_protocol(void)
{
    struct ciuki_surface_info s={24,320,240,1280,1,307200};
    struct ciuki_message m,bad; struct desk_packet p;
    resize_create(&m,9);assert(desk_parse(&m,1,&s,&p) && p.min_width==200 && p.step_height==8);
    assert(!desk_parse(&m,0,&s,&p));
    for(unsigned k=0;k<7;k++) {
        bad=m;desk_put32(bad.data+20+k*4,k==0?4:0);assert(!desk_parse(&bad,1,&s,&p));
    }
    bad=m;desk_put32(bad.data+28,241);assert(!desk_parse(&bad,1,&s,&p));
    bad=m;desk_put32(bad.data+32,2049);assert(!desk_parse(&bad,1,&s,&p));
    bad=m;desk_put32(bad.data+40,7);assert(!desk_parse(&bad,1,&s,&p));
    for(unsigned n=0;n<28;n++) m.data[20+n]=0;
    assert(desk_parse(&m,1,&s,&p)); /* v2.1 fixed windows */
    desk_put32(m.data+20,DESK_CREATE_FIRST_PAINT);
    assert(desk_parse(&m,1,&s,&p) && p.flags==DESK_CREATE_FIRST_PAINT);
    desk_put32(m.data+24,1); assert(!desk_parse(&m,1,&s,&p)); /* no resize constraints for fixed windows */
    for(unsigned op=DESK_CREATE_WINDOW;op<=DESK_CONFIGURE;op++) {
        if(op!=DESK_CREATE_WINDOW && op!=DESK_DAMAGE && op!=DESK_CONFIGURE) continue;
        int client=op!=DESK_CONFIGURE;
        if(op==DESK_CREATE_WINDOW) resize_create(&m,9);
        else {
            request(&m,op,op==DESK_DAMAGE?24:20);m.data[0]=2;m.data[2]=1;
            if(client) { m.fd_count=1;m.fds[0]=9;desk_put32(m.data+12,320);desk_put32(m.data+16,240);desk_put32(m.data+20,1); }
            else { desk_put32(m.data+4,320);desk_put32(m.data+8,240);desk_put32(m.data+12,1); }
        }
        assert(desk_parse(&m,client,&s,&p) && !desk_parse(&m,!client,&s,&p));
        bad=m;bad.length--;assert(!desk_parse(&bad,client,&s,&p));
        bad=m;bad.length++;assert(!desk_parse(&bad,client,&s,&p));
        bad=m;bad.data[2]=0;assert(!desk_parse(&bad,client,&s,&p));
        bad=m;bad.data[0]=1;assert(!desk_parse(&bad,client,&s,&p));
        bad=m;bad.data[2]=3;assert(!desk_parse(&bad,client,&s,&p));
        /* fx-owned-dialogs: byte 3 names an owned window (1..DESK_OWNED_MAX) only. */
        bad=m;bad.data[3]=DESK_OWNED_MAX+1;assert(!desk_parse(&bad,client,&s,&p));
        bad=m;bad.fd_count=client?0:1;assert(!desk_parse(&bad,client,&s,&p));
        bad=m;bad.data[255]=1;assert(!desk_parse(&bad,client,&s,&p));
    }
    /* fx-resize: flag 2 is DESK_CONFIGURE_MAXIMIZED (a proposal while maximised); it never goes with COMMITTED, and
     * other bits stay invalid. */
    desk_put32(m.data+16,4);assert(!desk_parse(&m,0,NULL,&p));
    desk_put32(m.data+16,DESK_CONFIGURE_COMMITTED|DESK_CONFIGURE_MAXIMIZED);assert(!desk_parse(&m,0,NULL,&p));
    desk_put32(m.data+16,DESK_CONFIGURE_MAXIMIZED);assert(desk_parse(&m,0,NULL,&p)&&p.flags==DESK_CONFIGURE_MAXIMIZED);
    desk_put32(m.data+12,0);desk_put32(m.data+16,0);assert(!desk_parse(&m,0,NULL,&p));
    desk_put32(m.data+16,DESK_CONFIGURE_COMMITTED|DESK_CONFIGURE_FIRST_PAINT);
    assert(desk_parse(&m,0,NULL,&p));
    desk_put32(m.data+12,1); assert(!desk_parse(&m,0,NULL,&p)); /* initial surface only */
    desk_put32(m.data+16,DESK_CONFIGURE_COMMITTED);assert(desk_parse(&m,0,NULL,&p));
    request(&m,DESK_DAMAGE,24);m.data[0]=2;m.data[2]=1;
    assert(desk_parse(&m,1,&s,&p));m.fd_count=1;m.fds[0]=9;assert(!desk_parse(&m,1,&s,&p));
    desk_put32(m.data+20,1);assert(!desk_parse(&m,1,&s,&p)); /* swap must damage full surface */
    puts("PASS resize protocol: v2.1 directions/lengths/attachments/min-max/steps/flags, v1/v2.0 isolation");
}
static void test_damage(void)
{
    struct desk_damage a={0};
    desk_damage_add(&a,(struct desk_box){-5,-5,10,10},64,64);
    desk_damage_add(&a,(struct desk_box){10,0,5,5},64,64);
    desk_damage_add(&a,(struct desk_box){5,0,5,5},64,64);
    assert(a.count==1 && a.boxes[0].x==0 && a.boxes[0].w==15);
    desk_damage_add(&a,(struct desk_box){INT_MAX,INT_MAX,INT_MAX,INT_MAX},64,64);
    assert(a.count==1);
    uint8_t changed[64][64]={{0}}; memset(&a,0,sizeof(a));
    unsigned state=123;
    for (int n=0; n<200; n++) {
        state=state*1664525u+1013904223u; int x=(int)(state%80)-8;
        state=state*1664525u+1013904223u; int y=(int)(state%80)-8;
        struct desk_box b={x,y,3,3}; desk_damage_add(&a,b,64,64);
        for (int yy=0; yy<64; yy++) for (int xx=0; xx<64; xx++) changed[yy][xx]|=(uint8_t)covers(b,xx,yy);
    }
    for (int y=0; y<64; y++) for (int x=0; x<64; x++) if (changed[y][x]) {
        int covered=0; for (unsigned i=0; i<a.count; i++) covered|=covers(a.boxes[i],x,y); assert(covered);
    }
    assert(a.count<=DESK_DAMAGE_MAX);
    memset(&a,0,sizeof(a));
    /* f2-95: a 33rd separate rectangle joins the closest pair (least added
     * area), not the whole list into one 97-pixel bounding box. */
    for (int n=0; n<33; n++) desk_damage_add(&a,(struct desk_box){n*3,0,1,1},128,128);
    unsigned area=0; for (unsigned i=0;i<a.count;i++) area+=(unsigned)(a.boxes[i].w*a.boxes[i].h);
    assert(a.count==DESK_DAMAGE_MAX && area==35);
    for (int n=0; n<33; n++) { int covered=0; for (unsigned i=0;i<a.count;i++) covered|=covers(a.boxes[i],n*3,0); assert(covered); }
    struct desk_box f=desk_frame(2048,2048,0,32);
    assert(f.w==2054 && f.h==2075);
    puts("PASS damage/frame: clipping, signed extremes, transitive merge, saturation, coverage");
}
static void flush_all(void)
{ for (int i=0; i<DESK_CLIENTS; i++) desk_flush(&d,i); }
static void event(unsigned type,int code,int value,int value2)
{ struct ciuki_input_event e={.type=type,.code=code,.value=value,.value2=value2}; desk_input(&d,&e); }
static void pointer(int x,int y)
{
    /* Screen-pixel destinations, using the same unscaled motion as MouseKeys.
     * Relative hardware counts instead undergo Windows pointer acceleration. */
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.source=DESK_ACCESS_SOURCE,
                               .value=x-d.mouse_x,.value2=y-d.mouse_y};
    desk_input(&d,&e);
}
static void test_motion_profiles(void)
{
    for (int gate=0;gate<=1;gate++) {
        setup(640,480); d.sh.gate=gate; desk_shell_enable(&d);
        assert(d.sh.cfg.mouse_threshold1==6 && d.sh.cfg.mouse_threshold2==10 &&
               d.sh.cfg.mouse_spi_speed==10 && d.sh.cfg.mouse_acceleration==!gate);
        int x=d.mouse_x,y=d.mouse_y;
        event(CIUKI_INPUT_MOTION,0,13,-13);
        assert(d.mouse_x==x+(gate ? 13 : 26) && d.mouse_y==y-(gate ? 13 : 26));
        pointer(123,145); assert(d.mouse_x==123 && d.mouse_y==145);
        cleanup(); free(d.sh.autoplay.workspace); d.sh.autoplay.workspace=NULL;
    }
    puts("PASS pointer profiles: normal sessions accelerate hardware counts, runtime gate is linear, pixel helpers land exactly");
}
static void test_resize_title_buttons(void)
{
    setup(800,600);desk_shell_enable(&d);
    fake_channel(10);int i=desk_add_client(&d,10);assert(i>=0);
    struct ciuki_message m;request(&m,DESK_HELLO,4);m.data[0]=2;m.data[2]=1;desk_receive(&d,i,&m);
    fake_surface(11,320,240,0x112233);resize_create(&m,11);desk_receive(&d,i,&m);flush_all();
    struct desk_client *c=&d.clients[i];struct desk_box original=c->frame;
    struct desk_box zoom=desk_shade_box(c);
    pointer(zoom.x+1,zoom.y+1);assert(d.title_hot==i*4+3);
    event(CIUKI_INPUT_BUTTON,1,1,0);
    assert(c->zoomed && d.drag==-1 && d.title_down==i*4+3 && !d.routed_buttons);
    event(CIUKI_INPUT_BUTTON,1,0,0);assert(!d.title_down);
    zoom=desk_shade_box(c);pointer(zoom.x+1,zoom.y+1);
    event(CIUKI_INPUT_BUTTON,1,1,0);event(CIUKI_INPUT_BUTTON,1,0,0);
    assert(!c->zoomed && !memcmp(&original,&c->frame,sizeof(original)));
    pointer(c->frame.x+c->frame.w-8,c->frame.y+c->frame.h-8);
    assert(!d.title_hot);event(CIUKI_INPUT_BUTTON,1,1,0);
    assert(d.drag==i && d.resize_edges==(DESK_EDGE_RIGHT|DESK_EDGE_BOTTOM) && !d.title_down);
    event(CIUKI_INPUT_BUTTON,1,0,0);
    pointer(c->frame.x+60,c->frame.y+10);event(CIUKI_INPUT_BUTTON,1,1,0);
    assert(d.drag==i && !d.resize_edges && !d.title_down);
    pointer(d.mouse_x+16,d.mouse_y+12);event(CIUKI_INPUT_BUTTON,1,0,0);
    assert(c->frame.x==original.x+16 && c->frame.y==original.y+12);
    /* A short surface must not extend its corner grab region into Close. */
    c->frame=desk_frame(320,1,20,52);
    struct desk_box close=desk_close_box(c);pointer(close.x+close.w-1,close.y+close.h-1);
    assert(!desk_resize_hit(c,d.mouse_x,d.mouse_y) && d.title_hot==i*4+1);
    event(CIUKI_INPUT_BUTTON,1,1,0);
    assert(c->closing && d.drag==-1 && d.title_down==i*4+1);
    event(CIUKI_INPUT_BUTTON,1,0,0);assert(!d.title_down);cleanup();
    puts("PASS merged title/resize input: zoom hover/press/release, corner capture, title drag, short-frame Close priority");
}
static void test_resize(void)
{
    setup(800,600);desk_shell_enable(&d);
    fake_channel(10);int i=desk_add_client(&d,10);assert(i>=0);
    struct ciuki_message m;request(&m,DESK_HELLO,4);m.data[0]=2;m.data[2]=1;desk_receive(&d,i,&m);
    fake_surface(11,320,240,0x112233);resize_create(&m,11);desk_receive(&d,i,&m);flush_all();
    struct desk_client *c=&d.clients[i];struct desk_box f=c->frame;
    assert(c->resizable && fake_live()==2);   /* fx-bc-w32q round 4: the channel and the surface's mapping (its descriptor is closed) */
    c->awaiting_frame=1; /* A resize acknowledgement may be the first rendered frame. */
    c->placeholder=1;    /* fx-deskopen: on the screen (and under the pointer) only as its placeholder (DESK_OPEN_PLACEHOLDER_NS without a frame) */
    int x[8]={f.x-6,f.x+f.w+6,f.x+100,f.x+100,f.x-6,f.x+f.w+6,f.x-6,f.x+f.w+6};
    int y[8]={f.y+100,f.y+100,f.y-6,f.y+f.h+6,f.y-6,f.y-6,f.y+f.h+6,f.y+f.h+6};
    unsigned edges[8]={1,2,4,8,5,6,9,10};
    for(int k=0;k<8;k++) assert(desk_resize_hit(c,x[k],y[k])==edges[k] && desk_hit(&d,x[k],y[k])==i);
    assert(!desk_resize_hit(c,f.x+100,f.y+100));
    /* fx-resize round 2 (review F5): the corner covers the whole 13 px status-bar grip inside the 3 px border, 16 px
     * from the frame's corner (Wine STATUSBAR_WMNCHitTest: HTBOTTOMRIGHT across the grip); a pixel further in is
     * client area. */
    assert(desk_resize_hit(c,f.x+f.w-16,f.y+f.h-16)==10 && desk_hit(&d,f.x+f.w-16,f.y+f.h-16)==i);
    assert(!desk_resize_hit(c,f.x+f.w-17,f.y+f.h-17) && !desk_resize_hit(c,f.x+f.w-17,f.y+f.h-16));
    pointer(f.x+f.w+2,f.y+f.h+2);event(CIUKI_INPUT_BUTTON,1,1,0);
    assert(d.drag==i && d.resize_edges==10 && !d.routed_buttons);
    pointer(d.mouse_x+83,d.mouse_y+51);event(CIUKI_INPUT_BUTTON,1,0,0);
    assert(d.drag==-1 && c->frame.w==406 && c->frame.h==315 && c->info.width==320 && c->surface<0 && !fake_fd_free(11));
    assert(c->resize_serial==1);
    assert(c->awaiting_frame); /* CREATE/CONFIGURE do not release scripted input. */
    flush_all();fake_surface(12,400,288,0x445566);
    request(&m,DESK_DAMAGE,24);m.data[0]=2;m.data[2]=1;m.fd_count=1;m.fds[0]=12;
    desk_put32(m.data+12,400);desk_put32(m.data+16,288);desk_put32(m.data+20,1);desk_receive(&d,i,&m);
    assert(!c->awaiting_frame && c->launch_frame_pending && c->surface<0 && !fake_fd_free(12) && fake_fd_free(11) && c->info.width==400 && c->applied_serial==1 && fake_live()==2);flush_all();
    struct desk_box user=c->frame;desk_zoom(&d,i);
    assert(c->zoomed && !c->collapsed && c->frame.x==0 && c->frame.y==DESK_TOPBAR && c->frame.w<=800 && c->frame.h<=600-DESK_BARS);
    desk_collapse(&d,i);assert(c->collapsed);desk_collapse(&d,i);assert(!c->collapsed);
    desk_zoom(&d,i);assert(!c->zoomed && !memcmp(&user,&c->frame,sizeof(user)));
    /* Backpressure remembers a commit and the latest proposal separately. */
    flush_all();fake_block=1;desk_message(&m,DESK_PONG,8);
    for(int k=0;k<DESK_TX_MAX;k++) desk_queue(&d,i,&m);
    desk_resize(&d,i,desk_frame(600,480,20,52));assert(c->configure_pending);
    /* A slot opens while the old pending proposal waits: queueing the next
     * size must clear pending state, or it would be sent twice later. */
    c->tx_head=(c->tx_head+1)%DESK_TX_MAX;c->tx_count--;
    desk_resize(&d,i,desk_frame(592,472,20,52));assert(!c->configure_pending);
    /* Its acknowledgement arrives while the outbound FIFO is full. */
    uint32_t serial=c->resize_serial;
    fake_surface(13,592,472,0x778899);
    request(&m,DESK_DAMAGE,24);m.data[0]=2;m.data[2]=1;m.fd_count=1;m.fds[0]=13;
    desk_put32(m.data+12,592);desk_put32(m.data+16,472);desk_put32(m.data+20,serial);
    desk_receive(&d,i,&m);assert(c->commit_pending && fake_live()==2);   /* fx-bc-w32q round 4: channel + mapping */
    desk_resize(&d,i,desk_frame(584,464,20,52));
    desk_collapse(&d,i); /* pending CONFIGURE must retain the full unshaded size */
    fake_block=0;flush_all();flush_all();
    int n=0,commits=0;for(unsigned k=0;k<fake_sent;k++) if(fake_messages[k].data[1]==DESK_CONFIGURE && fake_messages[k].length==20) {
        if(desk_get32(fake_messages[k].data+12)==c->resize_serial) { n++;assert(desk_get32(fake_messages[k].data+8)==464); }
        if(desk_get32(fake_messages[k].data+12)==serial && desk_get32(fake_messages[k].data+16)) commits++;
    }
    assert(n==1 && commits==1);cleanup();
    /* fx-resize round 2 (review F1): a maximised proposal carries DESK_CONFIGURE_MAXIMIZED (2) in the flags word;
     * only DESK_CONFIGURE_COMMITTED (1) makes a commit acknowledgement. A: the user maximises while the 64-message
     * queue is full. The proposal stays pending as a proposal and reaches the program once, maximised, at the
     * new serial; no commit is invented (libdeskui rejects a commit with no swap in flight and drops the window). */
    for(int scenario=0;scenario<2;scenario++) {
        setup(800,600);desk_shell_enable(&d);fake_channel(10);i=desk_add_client(&d,10);assert(i>=0);
        request(&m,DESK_HELLO,4);m.data[0]=2;m.data[2]=1;desk_receive(&d,i,&m);
        fake_surface(11,320,240,0x112233);resize_create(&m,11);desk_receive(&d,i,&m);flush_all();
        c=&d.clients[i];uint32_t acked=0;
        if(scenario==1) {
            /* B: a commit acknowledgement is pending under backpressure when a slot opens and the user maximises. */
            desk_resize(&d,i,desk_frame(400,288,20,52));flush_all();acked=c->resize_serial;
            fake_block=1;desk_message(&m,DESK_PONG,8);for(int k=0;k<DESK_TX_MAX;k++) desk_queue(&d,i,&m);
            fake_surface(12,400,288,0x445566);
            request(&m,DESK_DAMAGE,24);m.data[0]=2;m.data[2]=1;m.fd_count=1;m.fds[0]=12;
            desk_put32(m.data+12,400);desk_put32(m.data+16,288);desk_put32(m.data+20,acked);
            desk_receive(&d,i,&m);assert(c->commit_pending && c->applied_serial==acked);
            c->tx_head=(c->tx_head+1)%DESK_TX_MAX;c->tx_count--;
        } else {
            fake_block=1;desk_message(&m,DESK_PONG,8);for(int k=0;k<DESK_TX_MAX;k++) desk_queue(&d,i,&m);
        }
        unsigned from=fake_sent;
        desk_zoom(&d,i);assert(c->zoomed);
        if(scenario==0) assert(c->configure_pending && !c->commit_pending);
        else assert(c->commit_pending && !c->configure_pending);   /* the proposal took the open slot; the ack still waits */
        fake_block=0;flush_all();flush_all();
        unsigned proposals=0,maximised=0,acks=0,wrong=0;
        for(unsigned k=from;k<fake_sent;k++) if(fake_messages[k].data[1]==DESK_CONFIGURE && fake_messages[k].length==20) {
            uint32_t flags=desk_get32(fake_messages[k].data+16),serial=desk_get32(fake_messages[k].data+12);
            if(flags&DESK_CONFIGURE_COMMITTED) { if(serial==acked && scenario==1) acks++; else wrong++; }
            else { proposals++; if(flags==DESK_CONFIGURE_MAXIMIZED && serial==c->resize_serial) maximised++; }
        }
        if(proposals!=1 || maximised!=1 || acks!=(unsigned)scenario || wrong)
            fprintf(stderr,"resize F1 scenario %c: proposals=%u maximised=%u acks=%u wrong commits=%u\n",'A'+scenario,proposals,maximised,acks,wrong);
        assert(proposals==1 && maximised==1 && acks==(unsigned)scenario && !wrong);
        assert(!c->commit_pending && !c->configure_pending && d.clients[i].window);
        cleanup();
    }
    /* fx-resize round 2 (review F6): maximising a window that already fills the work area keeps its frame, and the
     * program still learns it is maximised (Windows: WM_SIZE SIZE_MAXIMIZED with SWP_STATECHANGED); restoring it
     * tells it again. */
    setup(800,600);desk_shell_enable(&d);fake_channel(10);i=desk_add_client(&d,10);assert(i>=0);
    request(&m,DESK_HELLO,4);m.data[0]=2;m.data[2]=1;desk_receive(&d,i,&m);
    fake_surface(11,320,240,0x112233);resize_create(&m,11);desk_receive(&d,i,&m);flush_all();
    c=&d.clients[i];
    {
        struct desk_box work=desk_work_area(&d);desk_resize(&d,i,work);flush_all();
        struct desk_box filled=c->frame;uint32_t serial=c->resize_serial;
        for(int step=0;step<2;step++) {
            unsigned from=fake_sent;desk_zoom(&d,i);flush_all();
            assert(c->zoomed==!step && !memcmp(&filled,&c->frame,sizeof(filled)) && c->resize_serial==serial+1+(uint32_t)step);
            unsigned told=0;
            for(unsigned k=from;k<fake_sent;k++) if(fake_messages[k].data[1]==DESK_CONFIGURE && fake_messages[k].length==20 &&
                desk_get32(fake_messages[k].data+12)==c->resize_serial &&
                desk_get32(fake_messages[k].data+16)==(step ? 0u : DESK_CONFIGURE_MAXIMIZED)) told++;
            if(told!=1) fprintf(stderr,"resize F6 step %d: %u proposals with the %s state\n",step,told,step ? "restored" : "maximised");
            assert(told==1);
        }
    }
    cleanup();
    /* Fixed old clients and internal windows cannot acquire resize/zoom. */
    setup(800,600);i=client(10,11,320,240,0x112233);f=d.clients[i].frame;
    desk_resize(&d,i,desk_frame(600,480,0,32));desk_zoom(&d,i);assert(!memcmp(&f,&d.clients[i].frame,sizeof(f)));
    cleanup();puts("PASS resize WM: eight edges/margin/corner capture, live step limits, read-only swaps/cleanup, zoom restore/windowshade, backlog, maximised proposals under backpressure, maximise of a filled frame, fixed clients");
    for(int fault=0;fault<5;fault++) {
        setup(800,600);fake_channel(10);i=desk_add_client(&d,10);
        request(&m,DESK_HELLO,4);m.data[0]=2;m.data[2]=1;desk_receive(&d,i,&m);
        fake_surface(11,320,240,0x112233);resize_create(&m,11);desk_receive(&d,i,&m);
        desk_resize(&d,i,desk_frame(400,288,20,52));flush_all();
        if(fault==3) fake_channel(12); else fake_surface(12,fault==2?408:400,288,0x445566);
        request(&m,DESK_DAMAGE,24);m.data[0]=2;m.data[2]=1;m.fd_count=1;m.fds[0]=12;
        desk_put32(m.data+12,fault==2?408:400);desk_put32(m.data+16,288);desk_put32(m.data+20,fault==1?2:1);
        if(fault==0) m.data[2]=0; /* channel version changes */
        if(fault==4) fake_fail_map=1;
        desk_receive(&d,i,&m);assert(!d.clients[i].window && !fake_live());cleanup();
    }
    puts("PASS resize peer isolation: wrong version/serial/size/non-surface/map failure, every fd and mapping released");
}
/* Quake III console (QEMU, 2026-10-26): "map q3dm17" arrived as "map q3d17",
 * "demo demo001" as "demo deo001". The QA driver types each character as a
 * key down, 40 ms, key up, 60 ms gap; Alt had been tapped earlier (the
 * installer's Alt+Y, Alt+Enter). Every key down, its character and its key
 * up must reach the focused program. */
static const int scan_of[128]={['m']=0x32,['a']=0x1e,['p']=0x19,[' ']=0x39,['q']=0x10,['3']=0x04,['d']=0x20,['1']=0x02,['7']=0x08,['e']=0x12,['o']=0x18,['0']=0x0b};
static void type_text(const char *text)
{
    for (const char *c=text;*c;c++) {
        int scan=scan_of[(unsigned char)*c]; assert(scan);
        event(CIUKI_INPUT_KEY,scan,1,0); event(CIUKI_INPUT_TEXT,(unsigned char)*c,0,0); event(CIUKI_INPUT_KEY,scan,0,0);
    }
}
static void count_keys(const char *text,unsigned *downs,unsigned *ups,unsigned *chars,char *received)
{
    *downs=*ups=*chars=0; unsigned n=0;
    for (unsigned k=0;k<fake_sent;k++) {
        struct desk_packet p; if (!desk_parse(&fake_messages[k],0,NULL,&p) || p.opcode!=DESK_KEY) continue;
        if (p.event.type==CIUKI_INPUT_KEY) { if (p.event.value) (*downs)++; else (*ups)++; }
        else if (p.event.type==CIUKI_INPUT_TEXT) { (*chars)++; if (n<127) received[n++]=(char)p.event.code; }
    }
    received[n]=0; (void)text;
}
static void test_console_typing(void)
{
    setup(640,480); desk_shell_enable(&d);
    int a=client(10,11,200,100,0x112233); assert(d.focus==a); flush_all();
    /* An Alt tap before the typing (nothing else pressed with it). */
    event(CIUKI_INPUT_KEY,0x38,1,0); event(CIUKI_INPUT_KEY,0x38,0,0); flush_all(); fake_sent=0;
    const char *lines[]={"map q3dm17","demo demo001"};
    for (unsigned l=0;l<2;l++) {
        fake_sent=0; type_text(lines[l]); flush_all();
        unsigned downs,ups,chars; char received[128]; count_keys(lines[l],&downs,&ups,&chars,received);
        if (strcmp(received,lines[l]) || downs!=strlen(lines[l]) || ups!=strlen(lines[l]))
            fprintf(stderr,"console typing: \"%s\" -> \"%s\" downs=%u ups=%u\n",lines[l],received,downs,ups);
        assert(!strcmp(received,lines[l]) && chars==strlen(lines[l]));
        assert(downs==strlen(lines[l]) && ups==strlen(lines[l]));
        for (int k=0;k<=0x200;k++) assert(!d.keys[k]);
    }
    cleanup();
    puts("PASS console typing: after an Alt tap every key down, character and key up of \"map q3dm17\" and \"demo demo001\" reaches the focused program");
}
static void test_input(void)
{
    setup(640,480);
    int a=client(10,11,100,80,0x112233), b=client(12,13,100,80,0x445566);
    assert(d.focus==b); flush_all(); fake_sent=0;
    event(CIUKI_INPUT_KEY,0x1e,1,0); assert(d.keys[0x1e]);
    event(CIUKI_INPUT_KEY,0x11d,2,0); assert(d.keys[0x11d]);
    event(CIUKI_INPUT_KEY,0x200,1,0); assert(d.keys[0x200]);
    event(CIUKI_INPUT_TEXT,'a',0,0);
    struct ciuki_input_event e={.type=CIUKI_INPUT_RESYNC,.value=3,.lost_count=9}; desk_input(&d,&e);
    assert(!d.keys[0x1e] && !d.keys[0x11d] && !d.keys[0x200] && d.buttons==3 && d.drag==-1);
    flush_all(); assert(fake_sent==8); /* 4 events, 3 releases, RESYNC */
    for (unsigned i=0; i<fake_sent; i++) assert(fake_destinations[i]==12);
    event(CIUKI_INPUT_KEY,0x1e,1,0); desk_focus(&d,a); assert(!d.keys[0x1e] && d.focus==a);
    struct desk_box content=desk_content(&d.clients[a]);
    pointer(content.x+3,content.y+3); event(CIUKI_INPUT_BUTTON,1,1,0); assert(d.routed_buttons==1);
    pointer(639,479); event(CIUKI_INPUT_BUTTON,1,0,0); assert(!d.routed_buttons);
    pointer(d.clients[a].frame.x+8,d.clients[a].frame.y+8); event(CIUKI_INPUT_BUTTON,1,1,0); assert(d.drag==a);
    pointer(200,180); assert(d.clients[a].frame.x==192 && d.clients[a].frame.y==172);
    event(CIUKI_INPUT_BUTTON,1,0,0); assert(d.drag==-1);
    pointer(INT_MAX,INT_MAX); assert(d.mouse_x==639 && d.mouse_y==479);
    event(CIUKI_INPUT_MOTION,0,INT_MIN,INT_MIN); assert(!d.mouse_x && !d.mouse_y);
    struct desk_box close_box=desk_close_box(&d.clients[a]); pointer(close_box.x+1,close_box.y+1);
    event(CIUKI_INPUT_BUTTON,1,1,0); assert(!d.clients[a].window && d.focus==b);
    int wheel_x=d.mouse_x, wheel_y=d.mouse_y;
    event(CIUKI_INPUT_WHEEL,0,-1,0);
    assert(d.mouse_x==wheel_x && d.mouse_y==wheel_y);
    flush_all();
    struct ciuki_message wheel_message;
    struct ciuki_input_event wheel_event={.type=CIUKI_INPUT_WHEEL,.value=-1};
    struct desk_packet wheel_packet;
    desk_event_message(&wheel_message,DESK_MOTION,&wheel_event);
    assert(desk_parse(&wheel_message,0,NULL,&wheel_packet) && wheel_packet.event.type==CIUKI_INPUT_WHEEL && wheel_packet.event.value==-1);
    /* Common consumer, without gate_input: actual routed message and an
     * immediate, bounded console record even with buffered stdout. */
    int capture[2]; assert(!pipe(capture));
    int saved=dup(STDERR_FILENO); assert(saved>=0 && dup2(capture[1],STDERR_FILENO)>=0);
    close(capture[1]); fake_sent=0;
    for (unsigned i=0;i<20;i++) {
        struct ciuki_input_event wheel={.type=CIUKI_INPUT_WHEEL,.value=i&1 ? 1:-1,.source=3};
        desk_input(&d,&wheel); flush_all();
        assert(fake_sent==i+1 && fake_destinations[i]==12);
        assert(desk_parse(&fake_messages[i],0,NULL,&wheel_packet));
        assert(wheel_packet.opcode==DESK_MOTION && wheel_packet.event.type==CIUKI_INPUT_WHEEL &&
               wheel_packet.event.value==wheel.value && wheel_packet.event.source==3);
    }
    assert(dup2(saved,STDERR_FILENO)>=0); close(saved);
    char records[1024]; ssize_t bytes=read(capture[0],records,sizeof(records)-1); assert(bytes>0); close(capture[0]);
    records[bytes]=0; unsigned lines=0; for (char *s=records;*s;s++) if (*s=='\n') lines++;
    assert(lines==16 && d.usb_wheel_records==16 && strstr(records,"[desktop] usb wheel value=-1\n") && strstr(records,"[desktop] usb wheel value=1\n"));
    assert(d.mouse_x==wheel_x && d.mouse_y==wheel_y);
    puts("PASS F1-68 desktop wheel routing and immediate bounded consumption records on the common input path");
    struct desk_box body=desk_content(&d.clients[b]); pointer(body.x+4,body.y+4); flush_all();
    for (int button=CIUKI_BUTTON_RIGHT;button<=CIUKI_BUTTON_MIDDLE;button++) {
        fake_sent=0;
        struct ciuki_input_event edge={.type=CIUKI_INPUT_BUTTON,.code=button,.value=1,.source=3};
        desk_input(&d,&edge); edge.value=0; desk_input(&d,&edge); flush_all();
        assert(fake_sent==3);
        for (unsigned j=1;j<3;j++) {
            assert(desk_parse(&fake_messages[j],0,NULL,&wheel_packet));
            assert(wheel_packet.opcode==DESK_BUTTON && wheel_packet.event.code==button &&
                   wheel_packet.event.value==(j==1) && wheel_packet.event.source==3);
        }
    }
    /* Relative wheel detents cannot be replaced by an absolute pointer
     * update when the client FIFO is full. Use the existing RESYNC policy. */
    fake_block=1;
    wheel_event.source=3; desk_event_message(&wheel_message,DESK_MOTION,&wheel_event);
    for (unsigned j=0;j<DESK_TX_MAX;j++) desk_queue(&d,b,&wheel_message);
    struct ciuki_input_event motion_event={.type=CIUKI_INPUT_MOTION,.value=99};
    struct ciuki_message motion_message; desk_event_message(&motion_message,DESK_MOTION,&motion_event);
    desk_queue(&d,b,&motion_message);
    struct desk_client *backlog=&d.clients[b];
    assert(backlog->resync_pending && desk_get32(backlog->tx[(backlog->tx_head+backlog->tx_count-1)%DESK_TX_MAX].data+16)==CIUKI_INPUT_WHEEL);
    fake_block=0; flush_all(); flush_all();
    puts("PASS F1-68 USB right/middle desktop edges and wheel preservation under pointer backpressure");
    cleanup(); event(CIUKI_INPUT_KEY,0x1e,1,0); assert(!d.keys[0x1e]);
    event(CIUKI_INPUT_RESYNC,0,0,0); pointer(5,5); event(CIUKI_INPUT_BUTTON,1,1,0);
    puts("PASS focus/input: set-1 A/E0/Pause, TEXT, routing, RESYNC releases, drag/close, empty desktop");
}
static void test_modkeys(void)
{
    setup(640,480);
    int a=client(10,11,100,80,0x112233), b=client(12,13,100,80,0x445566);
    static const unsigned modifiers[]={0x1d,0x11d,0x2a,0x36,0x38,0x138};
    for(unsigned k=0;k<sizeof(modifiers)/sizeof(*modifiers);k++) {
        desk_focus(&d,b);
        event(CIUKI_INPUT_KEY,modifiers[k],1,0); flush_all(); fake_sent=0;
        desk_focus(&d,a);
        assert(d.keys[modifiers[k]]); /* the next A still belongs to the chord */
        event(CIUKI_INPUT_KEY,0x1e,1,0);event(CIUKI_INPUT_TEXT,'a',0,0);
        event(CIUKI_INPUT_KEY,0x1e,0,0);event(CIUKI_INPUT_KEY,modifiers[k],0,0);
        flush_all();
        unsigned held=0,letter=0,released=0;
        for(unsigned n=0;n<fake_sent;n++) {
            struct desk_packet p;assert(desk_parse(&fake_messages[n],0,NULL,&p));
            if(fake_destinations[n]!=10 || p.opcode!=DESK_KEY || p.event.type!=CIUKI_INPUT_KEY)continue;
            if((unsigned)p.event.code==modifiers[k]) { if(p.event.value)held++;else released++; }
            if(p.event.code==0x1e && p.event.value) { assert(held==1);letter++; }
        }
        assert(held==1 && letter==1 && released==1 && !d.keys[modifiers[k]]);
    }
    cleanup();
    puts("PASS fx-modkeys desktop: held modifiers precede the next window's chord and receive their release");
}
static struct ciuki_message drain_backlog[17];
static unsigned drain_at, drain_count;
static int drain_fd, drain_interrupt, drain_start_motion;
static uint64_t drain_clock_ns, drain_step_ns;
static uint64_t drain_clock(void) { return drain_clock_ns; }
static int receive_backlog(int fd, struct ciuki_message *m, uint32_t flags)
{
    assert(flags==DONTWAIT);
    if (drain_interrupt) { errno=EINTR; return -1; }
    if (fd==drain_fd && drain_at<drain_count) {
        *m=drain_backlog[drain_at++]; drain_clock_ns+=drain_step_ns;
        if (drain_start_motion) d.animation.active=1;
        return 1;
    }
    errno=EAGAIN; return -1;
}
static void test_ping_receive_budget(void)
{
    setup(640,480);
    int target=client(10,11,100,80,0x123456);
    int other=client(12,13,100,80,0x654321);
    desk_heartbeat(&d,1000000000ull); flush_all();
    struct desk_client *c=&d.clients[target];
    assert(c->ping_pending && !c->ping_queued);
    /* The client has answered. Sixteen earlier requests leave its PONG for
     * the next bounded receive turn; another channel drains completely. */
    drain_fd=c->channel; drain_at=0; drain_count=17; drain_interrupt=0;
    for (unsigned n=0;n<16;n++) request(&drain_backlog[n],DESK_PING,8);
    request(&drain_backlog[16],DESK_PONG,8);
    desk_put32(drain_backlog[16].data+4,c->serial);
    d.now_ns=6000000000ull;
    desk_receive_turn(&d,target,receive_backlog);
    desk_receive_turn(&d,other,receive_backlog);
    assert(drain_at==16 && c->ping_pending);
    desk_heartbeat(&d,6000000000ull);
    assert(!c->unresponsive);
    desk_receive_turn(&d,target,receive_backlog);
    assert(drain_at==17 && !c->ping_pending && !c->unresponsive);
    c->ping_owed=1;   /* fx-idlework: something the client has not answered yet */
    desk_heartbeat(&d,7000000000ull); flush_all();
    assert(c->ping_pending && c->ping_sent_ns==7000000000ull);
    d.now_ns=11999999999ull; desk_receive_turn(&d,target,receive_backlog);
    desk_heartbeat(&d,11999999999ull); assert(!c->unresponsive);
    d.now_ns=12000000000ull;
    drain_interrupt=1; desk_receive_turn(&d,target,receive_backlog);
    drain_interrupt=0; desk_receive_turn(&d,other,receive_backlog);
    desk_heartbeat(&d,12000000000ull);
    assert(!c->unresponsive); /* EINTR and another channel's EAGAIN prove nothing. */
    d.now_ns=12000000000ull; desk_receive_turn(&d,target,receive_backlog);
    desk_heartbeat(&d,12000000000ull); assert(c->unresponsive);
    request(&drain_backlog[0],DESK_PONG,8); desk_put32(drain_backlog[0].data+4,c->serial);
    drain_at=0; drain_count=1; desk_receive_turn(&d,target,receive_backlog);
    assert(!c->unresponsive);
    /* Even an empty read after this next deadline cannot validate a later
     * budget-limited turn: a reply may arrive between the two turns. */
    c->ping_owed=1; desk_heartbeat(&d,13000000000ull); flush_all();
    d.now_ns=18000000000ull; desk_receive_turn(&d,target,receive_backlog);
    for (unsigned n=0;n<16;n++) request(&drain_backlog[n],DESK_PING,8);
    request(&drain_backlog[16],DESK_PONG,8);desk_put32(drain_backlog[16].data+4,c->serial);
    drain_at=0;drain_count=17;d.now_ns=18100000000ull;
    desk_receive_turn(&d,target,receive_backlog);desk_heartbeat(&d,d.now_ns);
    assert(drain_at==16 && !c->unresponsive);
    desk_receive_turn(&d,target,receive_backlog);assert(!c->ping_pending);
    /* A hardware-priced handler takes 1.5 ms. Stop between requests at
     * the animation's time budget without falsely claiming EAGAIN. Keep
     * the queued PONG alive until a later turn actually reads it. */
    c->ping_owed=1; desk_heartbeat(&d,20000000000ull); flush_all();
    assert(c->ping_pending && !c->ping_queued);
    for (unsigned n=0;n<16;n++) request(&drain_backlog[n],DESK_PING,8);
    request(&drain_backlog[16],DESK_PONG,8); desk_put32(drain_backlog[16].data+4,c->serial);
    drain_at=0; drain_count=17; drain_clock_ns=25000000000ull; drain_step_ns=1500000ull;
    d.time_ns=drain_clock; d.animation.active=1; d.next_frame_ns=drain_clock_ns+DESK_FRAME_NS;
    desk_receive_turn(&d,target,receive_backlog);
    assert(drain_at==2 && !c->rx_empty_ns && c->ping_pending && !c->unresponsive);
    /* Inject a 51 ms receive to test severity, not attribution: N3953
     * measures a frame, not a handler. A due frame admits no request. */
    d.next_frame_ns=drain_clock_ns;
    drain_step_ns=51091000ull;
    desk_receive_turn(&d,target,receive_backlog);
    assert(drain_at==2 && !c->rx_empty_ns && c->ping_pending && !c->unresponsive);
    d.animation.active=0; drain_step_ns=0;
    desk_receive_turn(&d,target,receive_backlog);
    assert(drain_at==17 && !c->ping_pending && !c->unresponsive);
    /* A request that starts a motion is already in progress when active
     * changes. Its full synchronous cost must be reported, even though
     * no animation existed at entry; never pretend the slice preempted it. */
    d.animation.active=0; d.animation.stats.receive_max_ns=0;
    drain_at=0; drain_count=2; drain_step_ns=25000000ull; drain_start_motion=1;
    desk_receive_turn(&d,target,receive_backlog);
    assert(drain_at==1 && d.animation.stats.receive_max_ns==25000000ull);
    assert(d.animation.stats.receive_type==DESK_PING && !c->rx_empty_ns);
    drain_start_motion=0; drain_step_ns=0; d.animation.active=0;
    d.time_ns=NULL;
    cleanup();
    puts("PASS ping receive budget: queued PONG, channel isolation, EINTR, exact 5 s timeout and recovery");
}
static void test_lifecycle(void)
{
    setup(640,480); int survivor=client(10,11,100,80,0x123456);
    fake_block=1; struct ciuki_message m;
    for (unsigned n=0; n<DESK_TX_MAX+2; n++) { desk_message(&m,DESK_PING,8); desk_queue(&d,survivor,&m); }
    desk_flush(&d,survivor); assert(d.clients[survivor].window && d.clients[survivor].resync_pending);
    fake_block=0; flush_all(); flush_all();
    desk_heartbeat(&d,1000000000ull); desk_flush(&d,survivor);
    desk_heartbeat(&d,6000000000ull); assert(d.clients[survivor].unresponsive && d.clients[survivor].window);
    request(&m,DESK_PONG,8); desk_put32(m.data+4,d.clients[survivor].serial); desk_receive(&d,survivor,&m);
    assert(!d.clients[survivor].unresponsive);
    /* f2-88: one rule for every application. A first frame (or any reply) 2 s late is not "not responding". */
    d.clients[survivor].ping_pending=0; d.clients[survivor].next_ping_ns=0;
    /* fx-idlework: an idle window is not pinged; input queued for it is what a PING checks. */
    desk_heartbeat(&d,9000000000ull); assert(!d.clients[survivor].ping_pending);
    d.clients[survivor].ping_owed=1;
    desk_heartbeat(&d,10000000000ull); assert(d.clients[survivor].ping_pending && !d.clients[survivor].ping_owed);
    desk_flush(&d,survivor); /* fx-28: the timeout begins when this PING is delivered. */
    desk_heartbeat(&d,12100000000ull); assert(!d.clients[survivor].unresponsive);
    /* A desktop-owned wait (launch VFS lookup, present) past the 5 s deadline: the loop has not drained the
     * channels since, so the unread PONG is not charged to the application... */
    d.drain_ns=10500000000ull;
    desk_heartbeat(&d,16000000000ull); assert(!d.clients[survivor].unresponsive);
    /* ...and once the desktop drained the channels after the deadline with no PONG, the window is marked. */
    d.drain_ns=16100000000ull;
    desk_heartbeat(&d,16200000000ull); assert(d.clients[survivor].unresponsive);
    request(&m,DESK_PONG,8); desk_put32(m.data+4,d.clients[survivor].serial); desk_receive(&d,survivor,&m);
    assert(!d.clients[survivor].unresponsive); d.drain_ns=0;
    unsigned baseline=fake_live();
    for (int n=0; n<100; n++) {
        fake_sent=0;
        int victim=client(12,13,80,60,0xabcdef);
        for (int k=0; k<100; k++) { request(&m,DESK_PING,8); desk_put32(m.data+4,(uint32_t)k); desk_receive(&d,survivor,&m); desk_flush(&d,survivor); }
        fake_surface(14,8,8,0); create_message(&m,14,8,8); m.data[0]=99;
        desk_receive(&d,victim,&m);
        assert(!d.clients[victim].window && d.clients[survivor].window && fake_live()==baseline);
    }
    fake_channel(12); int i=desk_add_client(&d,12); request(&m,DESK_HELLO,4); desk_receive(&d,i,&m);
    fake_surface(13,8,8,0); create_message(&m,13,8,8); fake_fail_map=1; desk_receive(&d,i,&m);
    assert(!d.clients[i].window && fake_live()==baseline);
    fake_fail_map=0;
    i=client(12,13,8,8,0); fake_closed_peer=12;
    desk_flush(&d,i); assert(!d.clients[i].window && d.clients[survivor].window && fake_live()==baseline);
    fake_closed_peer=-1;
    /* q3crash 2026-10-25: poll said POLLNVAL for the channel (closed under the
     * desktop): the client is dropped, its surface released, the channel
     * number not closed (it may be another file of ours by now). */
    i=client(12,13,8,8,0); unsigned held=fake_live();
    desk_client_invalid(&d,i);
    assert(!d.clients[i].window && d.clients[i].channel<0 && !d.clients[i].channel_invalid && d.clients[survivor].window);
    assert(fake_live()==held-1 && fake_live()==baseline+1);   /* its map went (fx-bc-w32q round 4: the surface descriptor was closed once mapped), channel 12 stayed */
    fake_ops.close(12); assert(fake_live()==baseline);
    desk_client_invalid(&d,i);                                 /* an empty slot is ignored */
    request(&m,DESK_CLOSE,4); desk_receive(&d,survivor,&m); assert(!d.clients[survivor].window);
    cleanup();
    puts("PASS lifecycle: SIGPIPE/EPIPE isolation, backpressure, 5s heartbeat/recovery, 100 victim cycles, 100 replies/cycle, fd/map cleanup");
}
static void equivalent(uint32_t *reference, unsigned pixels)
{
    assert(!desk_redraw(&d));
    memcpy(reference,d.pixels,pixels*4);
    desk_composite(&d,(struct desk_box){0,0,(int32_t)d.width,(int32_t)d.height});
    for (unsigned i=0;i<pixels;i++) if (reference[i]!=d.pixels[i]) {
        fprintf(stderr,"incremental mismatch x=%u y=%u expected=%06x actual=%06x shell=%d menu=%d about=%d focus=%d\n",
            i%d.width,i/d.width,reference[i],d.pixels[i],d.shell,d.menu_open,d.about,d.focus);
        assert(0);
    }
    fake_presents=0;
}
static void test_compositor(void)
{
    setup(320,240);
    unsigned n=320*240; uint32_t *out=malloc((n+2)*4), *reference=malloc(n*4);
    assert(out && reference); out[0]=out[n+1]=0xfeedface; d.pixels=out+1;
    d.mouse_x=d.mouse_y=0;
    equivalent(reference,n);
    int a=client(10,11,100,80,0xff123456), b=client(12,13,120,100,0xabcdef);
    equivalent(reference,n);
    struct desk_box bc=desk_content(&d.clients[b]);
    assert(d.pixels[bc.y*d.width+bc.x]==0xabcdef);
    desk_focus(&d,a); equivalent(reference,n);
    desk_move(&d,a,-2048,2048); equivalent(reference,n);
    pointer(50,50); equivalent(reference,n);
    desk_drop_client(&d,a); equivalent(reference,n);
    desk_shell_enable(&d); equivalent(reference,n);
    pointer(40,224); event(CIUKI_INPUT_BUTTON,1,1,0); event(CIUKI_INPUT_BUTTON,1,0,0); equivalent(reference,n);
    event(CIUKI_INPUT_BUTTON,1,1,0); event(CIUKI_INPUT_BUTTON,1,0,0); equivalent(reference,n);
    desk_minimize(&d,b); equivalent(reference,n);
    desk_minimize(&d,b); equivalent(reference,n);
    desk_about(&d); equivalent(reference,n);
    desk_request_close(&d,d.about); equivalent(reference,n);
    d.damage.count=0; desk_damage_add(&d.damage,(struct desk_box){200,200,3,3},320,240);
    fake_fail_present=1; assert(desk_redraw(&d)==-1 && d.damage.count==1);
    fake_fail_present=0; assert(!desk_redraw(&d) && fake_presents==1);
    assert(fake_rects[0].width==3 && fake_rects[0].height==3 && fake_rects[0].src_x==200);
    assert(out[0]==0xfeedface && out[n+1]==0xfeedface);
    cleanup(); free(reference); free(out);
    puts("PASS compositor: incremental/full equivalence, z-order, clipping, cursor, present retry/damage bounds");
}
/* fx-deskfull: Windows 98 large-icon rule on the desktop: unselected = two lines with an ellipsis, selected = the whole label drawn over the icon below. */
static uint32_t strip_hash(struct desk_box b)
{
    uint32_t h=2166136261u;
    for (int y=b.y;y<b.y+b.h;y++) for (int x=b.x;x<b.x+b.w;x++) h=(h^d.pixels[(size_t)y*d.width+x])*16777619u;
    return h;
}
static void test_icon_full_label(void)
{
    setup(1024,768); desk_shell_enable(&d);
    uint32_t *out=calloc(1024*768,4); assert(out); d.pixels=out;
    assert(d.sh.icon_count>1 && d.sh.cfg.desktop_icons);
    struct sh_icon *ic=&d.sh.icons[0];
    sh_icon_text(&ic->label,"Quarterly Financial Statements Of The Whole Company Archive");   /* fx-bigfolders: heap label */
    assert(!desk_shell_icon_marked(&d,0));
    struct desk_box cell=ic->box, ext=desk_shell_icon_extent(&d,0);
    assert(ext.x==cell.x && ext.y==cell.y && ext.w==cell.w && ext.h>cell.h);
    struct desk_box tail={cell.x+10,cell.y+cell.h-6,cell.w-20,ext.h-cell.h+6};
    int below=d.sh.icons[1].box.y>cell.y;   /* the next icon sits under this one */
    assert(!desk_redraw(&d));
    uint32_t plain=strip_hash(tail);
    /* Unselected: a click in the tail (below the cell) does not hit icon 0. */
    pointer(tail.x+tail.w/2,tail.y+tail.h-6); event(CIUKI_INPUT_BUTTON,1,1,0); event(CIUKI_INPUT_BUTTON,1,0,0);
    assert(d.sh.icon_selected!=0);
    /* Select it by clicking its icon: the full label expands over the icon below, the tail repaints. */
    pointer(cell.x+cell.w/2,cell.y+20); event(CIUKI_INPUT_BUTTON,1,1,0); event(CIUKI_INPUT_BUTTON,1,0,0);
    assert(d.sh.icon_selected==0 && desk_shell_icon_marked(&d,0));
    assert(!desk_redraw(&d));
    assert(strip_hash(tail)!=plain || !below);
    uint32_t full=strip_hash(tail);
    /* Selected: the tail belongs to the label (it is on top of the icon below). */
    pointer(tail.x+tail.w/2,tail.y+tail.h-6); event(CIUKI_INPUT_BUTTON,1,1,0); event(CIUKI_INPUT_BUTTON,1,0,0);
    assert(d.sh.icon_selected==0);
    /* Deselecting clears the tail again: the very same pixels as before. */
    pointer(cell.x+cell.w/2,d.height-100); event(CIUKI_INPUT_BUTTON,1,1,0); event(CIUKI_INPUT_BUTTON,1,0,0);
    assert(!desk_shell_icon_marked(&d,0));
    assert(!desk_redraw(&d));
    assert(strip_hash(tail)==plain && full!=plain);
    /* A short name never grows. */
    sh_icon_text(&ic->label,"Short");
    ext=desk_shell_icon_extent(&d,0); assert(ext.h==cell.h);
    free(out); d.pixels=NULL; cleanup();
    puts("PASS desktop icon labels: unselected two lines, selected full label, hit and repaint of the tail");
}
/* fx-uninst32: desktop type-ahead with two icons that share a prefix (the installer fixture's link beside the
 * CiukiGram one). Windows list view (Wine comctl32/listview.c LISTVIEW_ProcessLetterKeys): the first letter
 * selects the first matching icon, the rest of the run keeps it while it matches, one repeated letter cycles.
 * The run used to hop to the other icon at every letter. */
static void test_icon_typeahead_run(void)
{
    setup(1024,768); desk_shell_enable(&d);
    assert(d.sh.icon_count>3 && d.sh.cfg.desktop_icons);
    for (int k=0;k<d.sh.icon_count;k++) { char name[24]; snprintf(name,sizeof(name),"Zz item %d",k); sh_icon_text(&d.sh.icons[k].label,name); }
    sh_icon_text(&d.sh.icons[1].label,"Ciuki Installer Fixture");
    sh_icon_text(&d.sh.icons[3].label,"CiukiGram Messaging");
    #define TYPE(code,after_ms) do { d.now_ns+=(uint64_t)(after_ms)*1000000ull; event(CIUKI_INPUT_KEY,(code),1,0); event(CIUKI_INPUT_KEY,(code),0,0); } while(0)
    d.now_ns=10000000000ull; d.sh.icon_selected=-1; d.sh.icon_typeahead_length=0;
    TYPE(0x2e,3000); assert(d.sh.icon_selected==1);    /* c: the first icon starting with it, no icon focused */
    TYPE(0x17,150);  assert(d.sh.icon_selected==1);    /* ci: it still matches and stays */
    TYPE(0x16,150);  assert(d.sh.icon_selected==1);    /* ciu */
    TYPE(0x25,150);  assert(d.sh.icon_selected==1);    /* ciuk */
    TYPE(0x17,150);  assert(d.sh.icon_selected==1);    /* ciuki */
    TYPE(0x22,150);  assert(d.sh.icon_selected==3);    /* ciukig: only CiukiGram Messaging */
    TYPE(0x2e,3000); assert(d.sh.icon_selected==1);    /* c again after the pause: the next icon starting with c */
    TYPE(0x2e,150);  assert(d.sh.icon_selected==3);    /* cc: one repeated letter cycles */
    TYPE(0x2e,150);  assert(d.sh.icon_selected==1);
    TYPE(0x2d,3000); assert(d.sh.icon_selected==1);    /* x: nothing starts with it */
    #undef TYPE
    cleanup();
    puts("PASS fx-uninst32 desktop type-ahead: a run keeps the focused icon while it matches, a repeated letter cycles");
}
static unsigned term_calls, term_pid;
static int terminate(uint32_t pid, int signo)
{ assert(signo==SIGTERM); term_calls++; term_pid=pid; return 0; }
static void test_shell(void)
{
    setup(640,480); desk_shell_enable(&d);
    int a=client(10,11,100,80,0x112233), b=client(12,13,100,80,0x445566);
    desk_move(&d,a,40,60); desk_move(&d,b,40,60);
    assert(desk_hit(&d,50,90)==b);
    struct desk_box ab=desk_task_button(&d,a), bb=desk_task_button(&d,b);
    assert(ab.x+ab.w<=bb.x && bb.x+bb.w<=560 && ab.y>=448 && ab.h==26);
    flush_all(); fake_sent=0;
    event(CIUKI_INPUT_KEY,0x1e,1,0); pointer(50,90); event(CIUKI_INPUT_BUTTON,1,1,0);
    desk_minimize(&d,b); flush_all();
    assert(d.focus==a && d.clients[b].minimized && desk_hit(&d,50,90)==a);
    int key_up=0,button_up=0,unfocus=0;
    for (unsigned k=0; k<fake_sent; k++) if (fake_destinations[k]==12) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p));
        key_up+=p.opcode==DESK_KEY && p.event.type==CIUKI_INPUT_KEY && p.event.code==0x1e && !p.event.value;
        button_up+=p.opcode==DESK_BUTTON && !p.event.value;
        unfocus+=p.opcode==DESK_FOCUS && !p.focused;
    }
    assert(key_up==1 && button_up==1 && unfocus==1 && !d.routed_buttons && !d.keys[0x1e]);
    event(CIUKI_INPUT_BUTTON,1,0,0);
    pointer(bb.x+3,bb.y+3); event(CIUKI_INPUT_BUTTON,1,1,0); event(CIUKI_INPUT_BUTTON,1,0,0);
    assert(!d.clients[b].minimized && d.focus==b && desk_hit(&d,50,90)==b);
    desk_move(&d,b,INT_MAX,INT_MAX);
    assert(d.clients[b].frame.y+d.clients[b].frame.h==448);
    pointer(d.clients[b].frame.x+5,d.clients[b].frame.y+8); event(CIUKI_INPUT_BUTTON,1,1,0);
    assert(d.drag==b); event(CIUKI_INPUT_RESYNC,0,0,0); assert(d.drag<0);
    /* The Ciuki button at the left end of the top bar; its menu drops below the bar. */
    desk_focus(&d,a); pointer(DESK_START_X+DESK_START_W/2,DESK_START_Y+DESK_START_H/2); event(CIUKI_INPUT_BUTTON,1,1,0);
    assert(d.menu_open && d.focus<0);
    { struct desk_box m=desk_menu_box(&d), s=desk_start_button(&d);
      /* fx-t31-ui: the C2 pill lies inside the bar; the menu drops from the bar's edge */
      assert(s.x==DESK_START_X && s.y+s.h<=DESK_TOPBAR && s.w==DESK_START_W && m.x==s.x && m.y==DESK_TOPBAR && m.y+m.h<=448); }
    event(CIUKI_INPUT_KEY,1,1,0); assert(!d.menu_open && d.focus==a);
    event(CIUKI_INPUT_BUTTON,1,0,0);
    /* Negotiated v2, request survives backlog. G3: no close deadline for a
     * v2 program (it may show its save prompt); only v1 keeps DESK_CLOSE_NS. */
    d.clients[a].version=DESK_SHELL_VERSION; d.children[0].pid=42;
    d.terminate=terminate; d.now_ns=100; term_calls=term_pid=0;
    fake_block=1;
    struct ciuki_message m; desk_message(&m,DESK_PONG,8);
    for (int k=0; k<DESK_TX_MAX; k++) desk_queue(&d,a,&m);
    desk_request_close(&d,a); assert(d.clients[a].close_pending && d.clients[a].window);
    fake_block=0; fake_sent=0; flush_all(); flush_all();
    int requested=0;
    for (unsigned k=0; k<fake_sent; k++) if (fake_messages[k].data[1]==DESK_CLOSE_REQUEST) {
        struct desk_packet p; assert(fake_messages[k].data[0]==2 && desk_parse(&fake_messages[k],0,NULL,&p)); requested++;
    }
    assert(requested==1 && !d.children[0].close_ns);
    d.now_ns=100+DESK_CLOSE_NS+60000000000ull; desk_close_timeouts(&d); assert(!term_calls);
    desk_drop_client(&d,a); desk_close_timeouts(&d); assert(!term_calls);
    desk_child_exited(&d,42,0); assert(!d.children[0].pid);
    /* v1 (told CLOSED, it cannot prompt) keeps the bounded termination. */
    b=client(22,23,8,8,0);
    d.children[0].pid=42; d.now_ns=10000000000ull; term_calls=term_pid=0;
    desk_request_close(&d,b); assert(d.children[0].close_ns==d.now_ns+DESK_CLOSE_NS);
    d.now_ns+=DESK_CLOSE_NS-1; desk_close_timeouts(&d); assert(!term_calls);
    d.now_ns++; desk_close_timeouts(&d); assert(term_calls==1 && term_pid==42);
    desk_close_timeouts(&d); assert(term_calls==1);
    desk_child_exited(&d,42,0);
    /* The v2 acknowledgement: strict wire; LATER has no deadline, DECLINED ends the close. */
    b=client(22,23,8,8,0);
    d.children[0].pid=42; d.clients[b].version=2; d.now_ns=20000000000ull;
    term_calls=term_pid=0; desk_request_close(&d,b);
    struct ciuki_message ack; request(&ack,DESK_CLOSE_ACK,8); ack.data[0]=2; desk_put32(ack.data+4,1);
    struct desk_packet parsed;
    assert(desk_parse(&ack,1,NULL,&parsed) && !desk_parse(&ack,0,NULL,&parsed));
    ack.data[0]=1; assert(!desk_parse(&ack,1,NULL,&parsed)); ack.data[0]=2;
    desk_put32(ack.data+4,2); assert(desk_parse(&ack,1,NULL,&parsed) && parsed.flags==DESK_CLOSE_DOS_ACTIVE);
    desk_put32(ack.data+4,3); assert(!desk_parse(&ack,1,NULL,&parsed)); desk_put32(ack.data+4,1);
    ack.fd_count=1; ack.fds[0]=4; assert(!desk_parse(&ack,1,NULL,&parsed)); ack.fd_count=0; ack.fds[0]=0;
    d.now_ns+=1000000000ull; desk_receive(&d,b,&ack);
    assert(d.clients[b].closing && !d.children[0].close_ns);
    d.now_ns+=600000000000ull; desk_close_timeouts(&d); assert(!term_calls && d.clients[b].closing);
    desk_put32(ack.data+4,0); desk_receive(&d,b,&ack);
    assert(!d.clients[b].closing && !d.children[0].close_ns && !term_calls);
    desk_child_exited(&d,42,0);
    desk_about(&d); int about=d.about; assert(about>=0 && d.clients[about].internal);
    desk_about(&d); assert(d.about==about);
    desk_minimize(&d,about); assert(!d.clients[about].minimized);   /* fx-area-shell: About is a dialog box, it has no minimise */
    assert(desk_close_box(&d.clients[about]).w && !desk_min_box(&d.clients[about]).w && !desk_minimizable(&d,about));
    desk_about(&d); assert(!d.clients[about].minimized && d.focus==about);
    desk_request_close(&d,about); assert(d.about<0);
    cleanup();
    puts("PASS shell: hit/z-order, taskbar restore, releases, drag RESYNC, work area, v2 close/backpressure without deadline, v1 timeout, CLOSE_ACK, About lifecycle");
}
static void test_media_shell(void)
{
    setup(1024,768); strcpy(d.programs[0].name,"files"); d.program_count=1; desk_shell_enable(&d);
    for (int i=0;i<d.sh.icon_count;i++) assert(strcmp(d.sh.icons[i].label,"Pictures"));
    d.pictures_exists=1; d.sh.icon_count=0; desk_shell_apply(&d);
    int pictures=0;
    for (int i=0;i<d.sh.icon_count;i++) if (!strcmp(d.sh.icons[i].label,"Pictures")) {
        assert(!strcmp(d.sh.icons[i].argument,"/Documents/Pictures")); pictures++;
    }
    assert(pictures==1);
    strcpy(d.programs[1].name,"music"); strcpy(d.programs[2].name,"viewer"); d.program_count=3;
    assert(desk_program_graphical("music") && desk_program_graphical("viewer"));
    desk_menu_open(&d,SH_MENU_PROGRAMS,4,32);
    int music=0,viewer=0;
    for (int i=0;i<d.sh.menus[0].count;i++) {
        music+=!strcmp(d.sh.menus[0].items[i].label,"Music Player"); viewer+=!strcmp(d.sh.menus[0].items[i].label,"Image Viewer");
    }
    assert(music==1 && viewer==1);
    strcpy(d.programs[3].name,"regedit"); d.program_count=4;
    assert(!strcmp(desk_program_category("regedit"),"accessories"));
    assert(!strcmp(desk_program_icon_name("regedit"),"tango-registry-editor"));   /* fx-iconaudit */
    desk_menu_open(&d,SH_MENU_ACCESSORIES,4,32); viewer=0;
    int registry=0;
    for (int i=0;i<d.sh.menus[0].count;i++) registry+=!strcmp(d.sh.menus[0].items[i].label,"Registry Editor");
    assert(registry==1);
    for (int i=0;i<d.sh.menus[0].count;i++) viewer+=!strcmp(d.sh.menus[0].items[i].label,"Image Viewer");
    assert(viewer==1);
    /* Budget fallback keeps the established popup/keyboard interaction:
     * optional actions are disabled, while both generic choices still work. */
    desk_menu_close(&d);
    d.sh.autoplay.content=(struct ap_content){.root="/mnt/e",.budget="time"};
    d.sh.autoplay.selected=AP_FOLDER;
    int prompt=desk_internal_open(&d,DESK_INTERNAL_AUTOPLAY); assert(prompt>=0);
    d.sh.autoplay.open=1;
    struct desk_box content=desk_content(&d.clients[prompt]);
    for (int action=AP_MUSIC;action<=AP_RUN;action++) assert(!desk_autoplay_enabled(&d,action));
    /* upd13c: unavailable actions are not listed (rows are compacted, Folder
     * then Take no action); a click on the empty rows below changes nothing. */
    for (int row=2;row<=AP_RUN;row++) {
        desk_internal_click(&d,prompt,content.x+30,content.y+58+row*24+5);
        assert(d.sh.autoplay.selected==AP_FOLDER);
    }
    assert(desk_autoplay_enabled(&d,AP_NOTHING));
    desk_shell_key(&d,DU_KEY_DOWN,1); desk_shell_key(&d,DU_KEY_DOWN,0);
    assert(d.sh.autoplay.selected==AP_NOTHING);
    desk_shell_key(&d,DU_KEY_ESC,1); desk_shell_key(&d,DU_KEY_ESC,0);
    assert(!d.sh.autoplay.open && !d.sh.autoplay.want_commit);
    cleanup(); puts("PASS media shell: Programs entries, Accessories viewer, conditional Pictures and budget popup generic keyboard choices");
}
static void test_graphics_menu(void)
{
    setup(1024,768); strcpy(d.programs[0].name,"calc");
    strcpy(d.programs[1].name,"gfxdemo"); strcpy(d.programs[1].path,"/System/tests/gfxdemo");
    d.program_count=2; desk_shell_enable(&d);
    assert(desk_program_graphical("calc") && desk_program_graphical("gfxdemo"));
    assert(!strcmp(desk_program_category("calc"),"accessories"));
    assert(!strcmp(desk_program_icon_name("calc"),"accessories-calculator"));
    desk_menu_open(&d,SH_MENU_ACCESSORIES,4,32); int graphics=0,calculator=0;
    for (int i=0;i<d.sh.menus[0].count;i++) {
        graphics+=!strcmp(d.sh.menus[0].items[i].label,"Graphics Demo");
        calculator+=!strcmp(d.sh.menus[0].items[i].label,"Calculator");
    }
    assert(!graphics && calculator==1);
    cleanup(); puts("PASS Accessories keeps Calculator with the installed Graphics Demo hidden");
}
static unsigned graphics_samples;
static int graphics_snapshot(int display,uint32_t generation,struct ciuki_accel_info *out)
{
    (void)display;assert(generation==77);
    *out=(struct ciuki_accel_info){.driver=CIUKI_ACCEL_DRIVER_LEGACY_NATIVE,.capabilities=1,.generation=77,
        .quarantined=1,.operations=0x123456789ull,.idle_waits=0xabcdef123ull,.fallbacks=5};return 0;
}
static int graphics_sample(struct desktop *desktop,unsigned index,uint64_t values[3])
{ assert(desktop==&d && index==2);graphics_samples++;values[0]=640*480*4;values[1]=1000000;values[2]=1;return 0; }
static struct desk_packet graphics_reply(int i)
{
    struct desk_client *c=&d.clients[i];assert(c->tx_count);
    struct ciuki_message m=c->tx[(c->tx_head+c->tx_count-1)%DESK_TX_MAX];struct desk_packet p;
    assert(desk_parse(&m,0,NULL,&p));c->tx_count=0;return p;
}
/* f7-14: the common present lease for a native (v2) client. */
static unsigned native_grants,native_revokes;
static int native_lease_error;
static int native_lease(struct desktop *p,uint32_t pid,int acquire,uint32_t w,uint32_t h,uint32_t bpp,uint32_t gen)
{
    assert(p==&d && pid==42 && w==640 && h==480 && bpp==32 && gen);
    if (native_lease_error) return native_lease_error;
    if (!acquire) { native_revokes++; return 0; }
    native_grants++;
    p->v3_lease_tuple=(struct desk_lease_tuple){.token=100+native_grants,.generation=7,.mode=0x111,.scale=1,
        .surface={640,480,2560,640*480*4,CIUKI_PRESENT_XRGB8888},.native_width=640,.native_height=480,.native_bpp=32};
    return 0;
}
static void lease_message(struct ciuki_message *m,unsigned on,unsigned w,unsigned h,unsigned bpp)
{
    request(m,DESK_LEASE,20); m->data[0]=DESK_SHELL_VERSION;
    desk_put32(m->data+4,on); desk_put32(m->data+8,w); desk_put32(m->data+12,h); desk_put32(m->data+16,bpp);
}
/* The last DESK_LEASE_EVENT queued for client i, parsed as the client does. */
static int lease_event(int i,struct desk_packet *out)
{
    struct desk_client *c=&d.clients[i]; int found=0;
    for (unsigned k=0;k<c->tx_count;k++) {
        struct ciuki_message m=c->tx[(c->tx_head+k)%DESK_TX_MAX]; struct desk_packet p;
        if (m.data[1]!=DESK_LEASE_EVENT) continue;
        assert(m.data[0]==DESK_SHELL_VERSION && desk_parse(&m,0,NULL,&p) && !desk_parse(&m,1,NULL,&p));
        assert(desk_parse(&m,0,NULL,out)); found++;
    }
    c->tx_count=0; return found;
}
static void test_native_lease(void)
{
    setup(800,600);
    fake_surface(1,800,600,0); d.output=1; d.pixels=fake_ops.map(1,PROT_READ); assert(d.pixels);
    int a=client(10,20,200,100,0x336699),b=client(11,21,200,100,0x993366);
    d.clients[a].version=d.clients[b].version=DESK_SHELL_VERSION;
    /* fx-hlvideo: a lease belongs to the active application, so another window of the same pid may ask
     * and keeps it on activation (WM_ACTIVATEAPP only crosses applications). Window b is another application. */
    d.clients[b].pid=43;
    struct ciuki_message m; struct desk_packet p;
    /* Bounds: action, size, depth, length and direction. */
    lease_message(&m,1,640,480,24); assert(!desk_parse(&m,1,NULL,&p));
    lease_message(&m,1,0,480,32); assert(!desk_parse(&m,1,NULL,&p));
    lease_message(&m,1,4096,480,32); assert(!desk_parse(&m,1,NULL,&p));
    lease_message(&m,2,640,480,32); assert(!desk_parse(&m,1,NULL,&p));
    lease_message(&m,0,640,0,0); assert(!desk_parse(&m,1,NULL,&p));
    lease_message(&m,1,640,480,32); m.length=24; assert(!desk_parse(&m,1,NULL,&p));
    lease_message(&m,1,640,480,32); m.data[0]=DESK_VERSION; assert(!desk_parse(&m,1,NULL,&p));
    lease_message(&m,1,640,480,32); assert(desk_parse(&m,1,NULL,&p) && !desk_parse(&m,0,NULL,&p));
    lease_event(a,&p); lease_event(b,&p);
    /* No present service: refused with ENOSYS. */
    desk_focus(&d,a); lease_event(a,&p);
    desk_receive(&d,a,&m); assert(lease_event(a,&p)==1 && p.flags==0 && p.result==-ENOSYS && !d.v3_lease_state);
    /* Only the focused window may ask. */
    d.v3_lease=native_lease; m.sender_pid=43; desk_receive(&d,b,&m); m.sender_pid=42;
    assert(lease_event(b,&p)==1 && p.flags==0 && p.result==-EBUSY && !native_grants);
    /* Granted: composition stops and the tuple reaches the client. */
    desk_receive(&d,a,&m);
    assert(lease_event(a,&p)==1 && p.flags==1 && !p.result && p.width==640 && p.height==480 && p.bpp==32);
    assert(p.lease.token==101 && p.lease.generation==7 && p.lease.surface.format==CIUKI_PRESENT_XRGB8888 && p.lease.surface.pitch==2560);
    assert(d.v3_lease_state==1 && d.v3_lease_window==d.clients[a].window_id && d.v3_lease_pid==42 && native_grants==1);
    /* fx-modeseam (directive item 2): the holder's next request goes from mode to mode. It is a replacement of
     * the held lease (a new tuple, no revocation, no desktop between), not a refusal as before fx-modeseam.
     * Another window's release is refused. */
    desk_receive(&d,a,&m);
    assert(lease_event(a,&p)==1 && p.flags==1 && !p.result && p.lease.token==102 && native_grants==2 && !native_revokes);
    assert(d.v3_lease_state==1 && d.v3_lease_window==d.clients[a].window_id && d.v3_lease_pid==42);
    lease_message(&m,0,0,0,0); m.sender_pid=43; desk_receive(&d,b,&m); m.sender_pid=42;
    assert(!lease_event(b,&p) && d.v3_lease_state==1); /* fx-hlvideo: nothing to release is success, never a revocation */
    /* Focus loss revokes; refocus reactivates the wanted lease. */
    desk_focus(&d,b); assert(!d.v3_lease_state && native_revokes==1 && lease_event(a,&p)==1 && p.flags==3);
    desk_focus(&d,a); assert(d.v3_lease_state==1 && native_grants==3 && lease_event(a,&p)==1 && p.flags==1 && p.lease.token==103);
    /* The holder's release ends it and is not reactivated. */
    desk_receive(&d,a,&m); assert(!d.v3_lease_state && native_revokes==2 && lease_event(a,&p)==1 && p.flags==3);
    desk_focus(&d,b); desk_focus(&d,a); assert(!d.v3_lease_state && native_grants==3);
    /* A kernel refusal reaches the client; a lost client loses the lease. */
    lease_message(&m,1,640,480,32); native_lease_error=-EBUSY; desk_receive(&d,a,&m);
    assert(lease_event(a,&p)==1 && p.flags==0 && p.result==-EBUSY && !d.v3_lease_state);
    native_lease_error=0; desk_receive(&d,a,&m); assert(d.v3_lease_state==1 && native_grants==4);
    desk_drop_client(&d,a); assert(!d.v3_lease_state && native_revokes==3);
    d.v3_lease=NULL;
    for (int i=0;i<DESK_CLIENTS;i++) desk_drop_client(&d,i);
    desk_render_release(&d); fake_ops.unmap(d.pixels,(800*600*4+4095)&~4095u); fake_ops.close(1); d.pixels=NULL;
    assert(!fake_live());
    puts("PASS native present lease (v2 DESK_LEASE): bounds, focus authority, grant tuple, refusals, focus revoke/reactivate, release and client loss");
}
static void test_graphics_service(void)
{
    setup(640,480);int i=client(10,11,120,80,0);d.clients[i].version=2;d.clients[i].tx_count=0;
    d.accel_info=graphics_snapshot;d.accel_generation=77;d.lfb_bytes_per_pixel=4;d.gfx_benchmark=graphics_sample;
    struct ciuki_message m;request(&m,DESK_GFX_QUERY,8);m.data[0]=2;desk_put32(m.data+4,17);
    /* A title alone cannot acquire the desktop's launch-bound authority. */
    strcpy(d.clients[i].title,"Graphics Demo");desk_receive(&d,i,&m);
    struct desk_packet p=graphics_reply(i);assert(p.opcode==DESK_TASK_RESULT && p.result==-EPERM);
    d.clients[i].gfxdemo=1;desk_receive(&d,i,&m);p=graphics_reply(i);
    assert(p.opcode==DESK_GFX_INFO && p.serial==17 && p.width==640 && p.height==480 && p.bpp==32 &&
        p.accelerator.operations==0x123456789ull && p.accelerator.idle_waits==0xabcdef123ull && p.accelerator.quarantined==1);
    request(&m,DESK_GFX_BENCH,12);m.data[0]=2;desk_put32(m.data+4,18);desk_put32(m.data+8,2);
    graphics_samples=0;d.now_ns=1000000000ull;d.focus=i;desk_receive(&d,i,&m);p=graphics_reply(i);
    assert(p.opcode==DESK_GFX_RESULT && !p.result && p.benchmark[2]==1 && graphics_samples==1);
    desk_receive(&d,i,&m);p=graphics_reply(i);assert(p.result==-EBUSY && graphics_samples==1);
    d.now_ns+=100000000ull;d.clients[i].minimized=1;desk_receive(&d,i,&m);p=graphics_reply(i);assert(p.result==-EBUSY);
    d.clients[i].minimized=0;d.focus=-1;desk_receive(&d,i,&m);p=graphics_reply(i);assert(p.result==-EBUSY);
    d.focus=i;d.power.state=DESK_POWER_CLOSING;desk_receive(&d,i,&m);p=graphics_reply(i);assert(p.result==-EBUSY);
    d.power.state=0;d.clients[i].gfxdemo=0;desk_receive(&d,i,&m);p=graphics_reply(i);assert(p.result==-EPERM);
    /* Control Panel can read the same engine snapshot but cannot benchmark. */
    d.clients[i].program=DESK_APP_CONTROL;
    desk_receive(&d,i,&m);p=graphics_reply(i);assert(p.result==-EPERM);
    request(&m,DESK_GFX_QUERY,8);m.data[0]=2;desk_put32(m.data+4,19);
    desk_receive(&d,i,&m);p=graphics_reply(i);
    assert(p.opcode==DESK_GFX_INFO && p.serial==19 && p.accelerator.quarantined==1);
    d.clients[i].program=0;
    request(&m,DESK_GFX_BENCH,12);m.data[0]=2;
    struct desk_packet parsed;desk_put32(m.data+8,6);assert(!desk_parse(&m,1,NULL,&parsed));
    desk_put32(m.data+8,2);m.data[0]=1;assert(!desk_parse(&m,1,NULL,&parsed));
    cleanup();puts("PASS graphics service: launch authorization, 64-bit kernel counters, rate limit, focus/minimize/shutdown, protocol bounds");
}
static void test_menu(void)
{
    setup(320,240);
    uint8_t elf[52]={0}; memcpy(elf,"\177ELF\1\1\1",7);
    elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    assert(desk_program_add(&d,"lua",elf,sizeof(elf)));
    assert(desk_program_add(&d,"demo",elf,sizeof(elf)) && !strcmp(d.programs[0].path,"/System/tests/demo"));
    assert(!strcmp(desk_test_program_path("SECTEST"),"/System/tests/sectest"));
    assert(!strcmp(desk_test_program_name("/SYSTEM/TESTS/SECTEST"),"sectest"));
    assert(!desk_test_program_name("/Programs/sectest"));
    assert(!strcmp(desk_test_program_path("GFXDEMO"),"/System/tests/gfxdemo"));
    assert(!strcmp(desk_test_program_name("/SYSTEM/TESTS/GFXDEMO"),"gfxdemo"));
    assert(!desk_test_program_name("/Programs/gfxdemo"));
    assert(!desk_program_add(&d,"demo",elf,sizeof(elf)));
    char longest[64]; memset(longest,'z',sizeof(longest)-1); longest[sizeof(longest)-1]=0;
    assert(desk_program_add(&d,longest,elf,sizeof(elf)));
    assert(strlen(d.programs[2].path)==strlen("/Programs/")+strlen(longest) &&
           !strcmp(d.programs[2].path+strlen("/Programs/"),longest));
    assert(!desk_program_add(&d,longest,elf,sizeof(elf)));
    const char *bad[]={"", ".", "..", ".hidden", "a/b", "a\\b", "a:b", "a b", "desktop", "DESKTOP", "\xff"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) assert(!desk_program_add(&d,bad[i],elf,sizeof(elf)));
    char huge[80]; memset(huge,'a',sizeof(huge)); huge[79]=0;
    assert(!desk_program_add(&d,huge,elf,sizeof(elf)));
    for (size_t n=0;n<sizeof(elf);n++) assert(!desk_program_add(&d,"truncated",elf,n));
    for (int k=0;k<7;k++) { uint8_t copy[52]; memcpy(copy,elf,52); copy[k]^=0xff; assert(!desk_program_add(&d,"invalid",copy,52)); }
    uint8_t copy[52]; memcpy(copy,elf,52); copy[4]=2; assert(!desk_program_add(&d,"elf64",copy,52));
    for (int i=DESK_MENU_MAX-1;i>=0;i--) { char name[20]; snprintf(name,sizeof(name),"app%02d",i); desk_program_add(&d,name,elf,52); }
    assert(d.program_count==DESK_MENU_MAX && !strcmp(d.programs[0].name,"app00") && !strcmp(d.programs[15].name,"app15"));
    desk_shell_enable(&d);
    struct desk_box menu=desk_menu_box(&d);
    /* The Start menu (shell.c) drops from the top bar; on a 240-line screen it moves up to end on the taskbar. */
    assert(menu.y>=0 && menu.y+menu.h==208 && menu.x==DESK_START_X && menu.x+menu.w<=320);
    /* fx-bc-w32q round 4: tasks beyond one taskbar page (minimum button
     * width) have no button; the shown ones stay inside the bar. */
    int shown=0;
    for (int i=0;i<DESK_CLIENTS;i++) d.clients[i].window=1;
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_box task=desk_task_button(&d,i);
        if (!task.w) continue;
        shown++;
        assert(task.x>=DESK_TASK_X && task.x+task.w<=(int)d.width-DESK_TASK_X && task.w>=24);
    }
    assert(shown>0 && shown<DESK_CLIENTS);
    for (int i=0;i<DESK_CLIENTS;i++) d.clients[i].window=0;
    cleanup();
    puts("PASS menu parser: bounded names, ELF filter, self/duplicate rejection, stable sort/cap, taskbar/menu layout");
}
static char ide_path[DESK_ARG_MAX+1];
static int ide_launch_count;
static int ide_launch(struct desktop *desktop,const struct desk_program *p)
{
    (void)desktop; assert(!strcmp(p->name,"ciukide-app"));
    snprintf(ide_path,sizeof(ide_path),"%s",p->path); ++ide_launch_count; return 123;
}
static void test_ide_launch(void)
{
    setup(640,480); int i=client(5,12,64,48,0x123456);
    d.clients[i].version=DESK_SHELL_VERSION; /* LAUNCH is a v2 client request. */
    d.launch=ide_launch; ide_launch_count=0;
    assert(desk_program_graphical("ciukide") && desk_program_kind("ciukide")==DESK_APP_IDE);
    assert(desk_program_graphical("ciukide-app") && !desk_program_kind("ciukide-app"));
    assert(desk_ide_launch(&d,"/Documents/Test/hello")==123);
    assert(!strcmp(ide_path,"/Documents/Test/hello"));
    const char *bad[]={"/System/kernel", "/Documents/../Programs/tcc", "/Documents/x/../../System/tcc",
        "/Documents//hello", "/Documents/./hello", "/Documents/hello/", "/Documents/x\\hello", "/Documents/x:hello"};
    for (unsigned b=0;b<sizeof(bad)/sizeof(bad[0]);++b) assert(desk_ide_launch(&d,bad[b])<0);
    assert(ide_launch_count==1);
    struct ciuki_message m; const char *name="ciukide-run", *path="/Documents/Test/hello";
    unsigned n=(unsigned)strlen(name),p=(unsigned)strlen(path);
    request(&m,DESK_LAUNCH,16+n+p); m.data[0]=DESK_SHELL_VERSION;
    desk_put32(m.data+4,44); desk_put32(m.data+8,n); memcpy(m.data+12,name,n);
    desk_put32(m.data+12+n,p); memcpy(m.data+16+n,path,p);
    desk_receive(&d,i,&m); assert(ide_launch_count==1 && d.clients[i].channel>=0); /* ordinary client denied */
    d.clients[i].program=DESK_APP_IDE; desk_receive(&d,i,&m); assert(ide_launch_count==2);
    d.power.state=1; assert(desk_ide_launch(&d,path)==-EBUSY);
    d.power.state=0; cleanup(); puts("PASS CiukIDE: desktop-owned identity, project path checks, ordinary launch callback");
}
static unsigned terminal_kill_pid, terminal_mix_count;
static int terminal_launch_test(struct desktop *desktop, const struct desk_program *p)
{ (void)desktop; assert(!strcmp(p->name,"ciuknote")); ide_launch_count++; return 123; }
static int terminal_kill(uint32_t pid, int sig)
{ assert(sig == SIGKILL); terminal_kill_pid = pid; return 0; }
static int terminal_mixer(struct desktop *desktop, uint32_t l, uint32_t r, uint32_t mute)
{ (void)desktop; assert(l == 20 && r == 30 && mute == 1); terminal_mix_count++; return 0; }
static unsigned terminal_line_count;
static int terminal_line(struct desktop *desktop,const struct ciuki_mixer_line *line)
{ (void)desktop; assert(line->line==CIUKI_MIXER_WAVE && line->left==20 && line->right==30 && line->mute==1); terminal_line_count++; return 0; }
static int terminal_result(int client_index)
{
    unsigned start = fake_sent; desk_flush(&d, client_index);
    for (unsigned k = start; k < fake_sent; k++) if (fake_messages[k].data[1] == DESK_TASK_RESULT)
        return (int32_t)desk_get32(fake_messages[k].data + 12);
    assert(0); return -999;
}
static int wordpad_launches;
static int wordpad_launch_test(struct desktop *desktop, const struct desk_program *p)
{ (void)desktop; assert(!strcmp(p->name,"wordpad") || !strcmp(p->name,"paint")); if (!strcmp(p->name,"wordpad")) wordpad_launches++; return 321; }
/* G28: CiukNote may hand a document above its limit to WordPad, and only that. */
static void test_note_wordpad(void)
{
    setup(640,480); int i=client(5,12,64,48,0x123456);
    d.clients[i].version=DESK_SHELL_VERSION; desk_flush(&d,i);
    assert(desk_program_graphical("wordpad") && desk_catalog_takes_file("wordpad") && !strcmp(desk_program_label("wordpad"),"WordPad"));
    strcpy(d.programs[0].name,"wordpad"); strcpy(d.programs[0].path,"/Programs/wordpad");
    strcpy(d.programs[1].name,"paint"); strcpy(d.programs[1].path,"/Programs/paint"); d.program_count=2;
    d.launch=wordpad_launch_test; wordpad_launches=0;
    struct ciuki_message m; const char *path="/Documents/big.txt";
    #define WP_LAUNCH(NAME,ARG) do { unsigned n_=(unsigned)strlen(NAME),p_=(unsigned)strlen(ARG); request(&m,DESK_LAUNCH,16+n_+p_); m.data[0]=DESK_SHELL_VERSION; \
        desk_put32(m.data+4,60); desk_put32(m.data+8,n_); memcpy(m.data+12,NAME,n_); desk_put32(m.data+12+n_,p_); memcpy(m.data+16+n_,ARG,p_); } while (0)
    WP_LAUNCH("wordpad",path);
    d.clients[i].program=0; desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && !wordpad_launches);
    d.clients[i].program=DESK_APP_NOTE; desk_receive(&d,i,&m); assert(terminal_result(i)==321 && wordpad_launches==1);
    WP_LAUNCH("wordpad","big.txt"); desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && wordpad_launches==1);   /* absolute paths only */
    WP_LAUNCH("paint",path); desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && wordpad_launches==1);          /* nothing else */
    d.clients[i].program=DESK_APP_FILES; WP_LAUNCH("wordpad",path); desk_receive(&d,i,&m); assert(terminal_result(i)==321 && wordpad_launches==2);
    /* FM-32: Quick View's Open File for Editing may start a file-taking program with an absolute path, nothing else. */
    assert(desk_program_kind("quickview")==DESK_APP_QUICKVIEW && desk_catalog_takes_file("quickview"));
    d.clients[i].program=DESK_APP_QUICKVIEW; WP_LAUNCH("wordpad",path); desk_receive(&d,i,&m); assert(terminal_result(i)==321 && wordpad_launches==3);
    WP_LAUNCH("paint","/Documents/Scene.bmp"); desk_receive(&d,i,&m); assert(terminal_result(i)==321 && wordpad_launches==3);
    WP_LAUNCH("wordpad","big.txt"); desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && wordpad_launches==3);
    WP_LAUNCH("files",path); desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && wordpad_launches==3);
    #undef WP_LAUNCH
    cleanup(); puts("PASS WordPad launch: CiukNote, Files and Quick View hand over a document, nothing else");
}
/* fx-gap61 G3 round 2: File > Send. Paint and WordPad may start Mail with one attached file, nobody else, nothing else. */
static int mail_launches;
static int mail_launch_test(struct desktop *desktop, const struct desk_program *p)
{ (void)desktop; assert(!strcmp(p->name,"mail")); mail_launches++; return 654; }
static int mail_send_calls,mail_send_result; static char mail_send_file[200];
static int mail_send_test(struct desktop *desktop,const char *file)
{ (void)desktop; mail_send_calls++; snprintf(mail_send_file,sizeof(mail_send_file),"%s",file); return mail_send_result; }
static void test_mail_send(void)
{
    static const char *const accepted[]={"paint","wordpad"};
    setup(640,480); int i=client(5,12,64,48,0x123456);
    d.clients[i].version=DESK_SHELL_VERSION; desk_flush(&d,i);
    strcpy(d.programs[0].name,"mail"); strcpy(d.programs[0].path,"/Programs/mail"); d.program_count=1;
    d.launch=mail_launch_test; mail_launches=0;
    struct ciuki_message m;
    #define MAIL_LAUNCH(NAME,ARG) do { unsigned n_=(unsigned)strlen(NAME),p_=(unsigned)strlen(ARG); request(&m,DESK_LAUNCH,16+n_+p_); m.data[0]=DESK_SHELL_VERSION; \
        desk_put32(m.data+4,61); desk_put32(m.data+8,n_); memcpy(m.data+12,NAME,n_); desk_put32(m.data+12+n_,p_); memcpy(m.data+16+n_,ARG,p_); } while (0)
    for (unsigned k=0;k<2;k++) {
        strcpy(d.clients[i].application,accepted[k]); int before=mail_launches;
        MAIL_LAUNCH("mail","--attach=/Documents/Users/Ann/AppData/CiukiOS/Outgoing/Letter.rtf"); desk_receive(&d,i,&m); assert(terminal_result(i)==654 && mail_launches==before+1);
        MAIL_LAUNCH("mail","--attach=/Documents/a b/Untitled.bmp"); desk_receive(&d,i,&m); assert(terminal_result(i)==654 && mail_launches==before+2);   /* spaces are fine */
        const char *const refused[]={"--attach=relative/file.bmp","--attach=/","--attach=/Documents/","--attach=/Documents/../System/secret","--attach=/Documents/./x",
            "--attach=/Documents//x","--attach=/Documents/\"quoted\".bmp","/Documents/x.eml","--compose"};
        for (unsigned r=0;r<sizeof(refused)/sizeof(*refused);r++) { MAIL_LAUNCH("mail",refused[r]); desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && mail_launches==before+2); }
        char longer[DESK_ARG_MAX+1]; snprintf(longer,sizeof(longer),"--attach=/%0149d",1);   /* 150 bytes of path: allowed */
        MAIL_LAUNCH("mail",longer); desk_receive(&d,i,&m); assert(terminal_result(i)==654 && mail_launches==before+3);
        MAIL_LAUNCH("paint","--attach=/Documents/x.bmp"); desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM);   /* only Mail */
    }
    /* fx-gap61 axr3: with the shell's mail route the desktop, not the client, decides (registered Software\Clients\Mail client or
     * CiukiOS Mail); only the validated absolute path reaches it, and nothing else does. */
    d.mail_send=mail_send_test; mail_send_calls=0; mail_send_result=0;
    for (unsigned k=0;k<2;k++) {
        strcpy(d.clients[i].application,accepted[k]); int sent=mail_send_calls, before_hook=mail_launches;
        MAIL_LAUNCH("mail","--attach=/Documents/a b/Letter.rtf"); desk_receive(&d,i,&m);
        assert(terminal_result(i)==0 && mail_send_calls==sent+1 && !strcmp(mail_send_file,"/Documents/a b/Letter.rtf") && mail_launches==before_hook);
        mail_send_result=-EBUSY; MAIL_LAUNCH("mail","--attach=/x.bmp"); desk_receive(&d,i,&m); assert(terminal_result(i)==-EBUSY && mail_send_calls==sent+2); mail_send_result=0;
        MAIL_LAUNCH("mail","--attach=/Documents/../System/secret"); desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && mail_send_calls==sent+2);
        MAIL_LAUNCH("mail","--compose"); desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && mail_send_calls==sent+2);
    }
    strcpy(d.clients[i].application,"calc"); { int sent=mail_send_calls; MAIL_LAUNCH("mail","--attach=/x.bmp"); desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && mail_send_calls==sent); }
    d.mail_send=NULL;
    strcpy(d.clients[i].application,"calc"); int before=mail_launches;
    MAIL_LAUNCH("mail","--attach=/Documents/x.bmp"); desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && mail_launches==before);   /* other programs: no */
    strcpy(d.clients[i].application,"paint"); d.clients[i].taskman=1;
    MAIL_LAUNCH("mail","--attach=/Documents/x.bmp"); desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && mail_launches==before);
    #undef MAIL_LAUNCH
    cleanup(); puts("PASS fx-gap61 Send: Paint and WordPad start Mail with one attached file, nothing else");
}
/* fx-mail round 3: DESK_URL_OPEN. Mail hands a clicked link longer than a LAUNCH argument to the
 * browser in ordered chunks; only Mail, only the complete http(s) URL, then one TASK_RESULT. */
static int link_launches; static char link_argument[DESK_URL_OPEN_MAX + 1];
static int link_launch_test(struct desktop *desktop, const struct desk_program *p)
{ assert(!strcmp(p->name,"netsurf")); link_launches++; snprintf(link_argument,sizeof(link_argument),"%s",desktop->launch_arg ? desktop->launch_arg : ""); return 987; }
static int task_results(int client_index, int *result)
{
    unsigned start = fake_sent; int n = 0; desk_flush(&d, client_index);
    for (unsigned k = start; k < fake_sent; k++) if (fake_messages[k].data[1] == DESK_TASK_RESULT) { n++; *result = (int32_t)desk_get32(fake_messages[k].data + 12); }
    return n;
}
static unsigned link_chunks(const char *url, uint32_t serial, struct ciuki_message *m)
{ unsigned n=mail_link_chunks(url,serial,m,MAIL_LINK_CHUNKS); for (unsigned k=0;k<n;k++) m[k].sender_pid=42; return n; }
static void test_mail_url_open(void)
{
    setup(640,480); int i=client(5,12,64,48,0x123456);
    d.clients[i].version=DESK_SHELL_VERSION; desk_flush(&d,i);
    strcpy(d.programs[0].name,"netsurf"); strcpy(d.programs[0].path,"/Programs/netsurf"); d.program_count=1;
    d.launch=link_launch_test; link_launches=0; d.url_client=-1;
    static char url[DESK_URL_OPEN_MAX + 2]; snprintf(url,sizeof(url),"https://example.test/track?id=");
    size_t n=strlen(url); while (n<400) { url[n]=(char)('a'+n%26); n++; } url[n]=0;
    struct ciuki_message *m=calloc(MAIL_LINK_CHUNKS,sizeof(*m)); assert(m); int result=0;
    strcpy(d.clients[i].application,"mail");
    unsigned count=link_chunks(url,55,m); assert(count==3);
    for (unsigned k=0;k<count;k++) {
        desk_receive(&d,i,&m[k]);
        assert(task_results(i,&result)==(k+1==count ? 1 : 0));
    }
    assert(result==987 && link_launches==1 && !strcmp(link_argument,url));
    /* the longest link the hosted view can report */
    memset(url+30,'b',DESK_URL_OPEN_MAX-30); url[DESK_URL_OPEN_MAX]=0;
    count=link_chunks(url,56,m); assert(count==MAIL_LINK_CHUNKS);
    for (unsigned k=0;k<count;k++) desk_receive(&d,i,&m[k]);
    assert(task_results(i,&result)==1 && result==987 && link_launches==2 && strlen(link_argument)==DESK_URL_OPEN_MAX);
    /* out of order: the assembly restarts, nothing opens */
    url[400]=0; count=link_chunks(url,57,m); assert(count==3);
    desk_receive(&d,i,&m[1]); desk_receive(&d,i,&m[2]); assert(!task_results(i,&result) && link_launches==2);
    desk_receive(&d,i,&m[0]); desk_receive(&d,i,&m[2]); desk_receive(&d,i,&m[1]); assert(!task_results(i,&result) && link_launches==2);
    /* a complete text that is not a mail link (no host) is refused */
    count=link_chunks(url,58,m); m[0].data[16+8]='/';
    for (unsigned k=0;k<count;k++) desk_receive(&d,i,&m[k]);
    assert(task_results(i,&result)==1 && result==-EINVAL && link_launches==2);
    /* other programs get nothing */
    strcpy(d.clients[i].application,"calc"); count=link_chunks(url,59,m);
    for (unsigned k=0;k<count;k++) desk_receive(&d,i,&m[k]);
    assert(!task_results(i,&result) && link_launches==2);
    strcpy(d.clients[i].application,"mail"); d.clients[i].taskman=1; count=link_chunks(url,60,m);
    for (unsigned k=0;k<count;k++) desk_receive(&d,i,&m[k]);
    assert(!task_results(i,&result) && link_launches==2);
    free(m); cleanup(); puts("PASS fx-mail round 3 URL_OPEN: Mail's long links reach NetSurf whole, nothing else does");
}
/* A delivered embedded launch owns its stage independently of WordPad. */
static int media_launch_mode,media_launches;
static struct desk_launch_request media_launch_request;
static int media_launch_test(struct desktop *desktop,const struct desk_program *program)
{
    assert(!strcmp(program->name,"mplayer") && desktop->launch_arg);
    media_launches++;media_launch_request=desktop->launch_request;
    assert(media_launch_request.embedded_media);
    if(media_launch_mode==1){errno=ENOEXEC;return -1;}
    if(media_launch_mode==2){desktop->launch_deferred=1;return 0;}
    return 702;
}
static void media_stage_file(char *path,size_t cap)
{
    const char *dir=profile_temp();
    int n=snprintf(path,cap,"%s/ciuki-media-XXXXXX",dir);assert(n>0 && (size_t)n<cap);
    int fd=mkstemp(path);assert(fd>=0 && !close(fd));
}
static void media_launch_message(struct ciuki_message *m,const char *argument)
{
    const char name[]="mplayer";unsigned n=sizeof(name)-1,p=(unsigned)strlen(argument);
    request(m,DESK_LAUNCH,16+n+p);m->data[0]=DESK_SHELL_VERSION;
    desk_put32(m->data+4,0x4d450001);desk_put32(m->data+8,n);memcpy(m->data+12,name,n);
    desk_put32(m->data+12+n,p);memcpy(m->data+16+n,argument,p);
}
static void test_wordpad_media_launch(void)
{
    for(unsigned scenario=0;scenario<6;scenario++){
        setup(640,480);int i=client(5,12,64,48,0x123456);
        d.clients[i].version=DESK_SHELL_VERSION;strcpy(d.clients[i].application,"wordpad");desk_flush(&d,i);
        strcpy(d.programs[0].name,"mplayer");strcpy(d.programs[0].path,"/Programs/mplayer");d.program_count=1;
        d.launch=media_launch_test;media_launches=0;media_launch_mode=scenario==1?1:scenario==2 || scenario==3?2:0;
        char path[DESK_ARG_MAX+1],argument[DESK_ARG_MAX+1];media_stage_file(path,sizeof(path));
        assert(snprintf(argument,sizeof(argument),"--embedded=%s",path)>0);
        struct ciuki_message m;media_launch_message(&m,argument);
        if(scenario==4)d.power.state=1; /* failure before spawn */
        if(scenario==5)d.program_count=0; /* no installed Media Player */
        desk_receive(&d,i,&m);
        if(scenario==2 || scenario==3){
            assert(media_launches==1 && !access(path,F_OK));
            desk_drop_client(&d,i); /* cleanup is owed even after requester disappears */
            desk_launch_completed(&d,&media_launch_request,"mplayer",scenario==2?-ENOEXEC:702);
        }else assert(terminal_result(i)==(scenario==0?702:scenario==1?-ENOEXEC:scenario==4?-EBUSY:-ENOENT));
        if(scenario==0 || scenario==3){assert(!access(path,F_OK));assert(!unlink(path));}
        else assert(access(path,F_OK)<0 && errno==ENOENT);
        d.power.state=0;cleanup();
    }
    /* Arbitrary clients and paths never confer privileged unlink ownership,
     * including a short string under a much longer temporary directory. */
    setup(640,480);int i=client(5,12,64,48,0x123456);
    d.clients[i].version=DESK_SHELL_VERSION;strcpy(d.clients[i].application,"paint");desk_flush(&d,i);
    strcpy(d.programs[0].name,"mplayer");strcpy(d.programs[0].path,"/Programs/mplayer");d.program_count=1;
    d.launch=media_launch_test;media_launch_mode=1;media_launches=0;
    char path[DESK_ARG_MAX+1],argument[DESK_ARG_MAX+1];media_stage_file(path,sizeof(path));
    assert(snprintf(argument,sizeof(argument),"--embedded=%s",path)>0);
    struct ciuki_message m;media_launch_message(&m,argument);desk_receive(&d,i,&m);
    assert(terminal_result(i)==-EPERM && !media_launches && !access(path,F_OK));
    strcpy(d.clients[i].application,"wordpad");
    const char *bad[]={"--embedded=/", "--embedded=/ciuki-media-", "--embedded=/tmp/ciuki-media-abcde",
        "--embedded=/tmp/ciuki-media-abcdefg", "--embedded=/Documents/ciuki-media-abcdef",
        "--embedded=/tmp/ciuki-media-../xyz", "--embedded=/tmp/ciuki-media-abc/ef"};
    char *saved_profile=getenv("USERPROFILE")?strdup(getenv("USERPROFILE")):NULL;
    char *saved_temp=getenv("TMPDIR")?strdup(getenv("TMPDIR")):NULL;
    for(unsigned pass=0;pass<2;pass++){
        if(pass){
            assert(!setenv("USERPROFILE","/Windows/Profiles/long-stage-directory",1));
            assert(!setenv("TMPDIR","/Windows/Profiles/long-stage-directory/Local Settings/Temp",1));
        }
        for(unsigned k=0;k<sizeof(bad)/sizeof(bad[0]);k++){
            media_launch_message(&m,bad[k]);desk_receive(&d,i,&m);
            assert(terminal_result(i)==-EPERM && !media_launches && !access(path,F_OK));
        }
    }
    if(saved_profile){assert(!setenv("USERPROFILE",saved_profile,1));free(saved_profile);}else assert(!unsetenv("USERPROFILE"));
    if(saved_temp){assert(!setenv("TMPDIR",saved_temp,1));free(saved_temp);}else assert(!unsetenv("TMPDIR"));
    assert(!unlink(path));cleanup();
    puts("PASS WordPad embedded launch: authenticated temporary ownership, immediate/deferred failures, closed requester, successful child retention, malformed path isolation");
}
static unsigned sharing_launches;
static int sharing_launch(struct desktop *desktop,const struct desk_program *p)
{ assert(!strcmp(p->name,"netshare") || !strcmp(p->name,"files"));assert(!desktop->launch_arg || desktop->launch_arg[0]);sharing_launches++;return 321; }
static void sharing_request(int i,const char *name,const char *argument,int expected)
{
    struct ciuki_message m;unsigned n=(unsigned)strlen(name),a=(unsigned)strlen(argument);
    request(&m,DESK_LAUNCH,(a ? 16 : 12)+n+a);m.data[0]=DESK_SHELL_VERSION;desk_put32(m.data+4,61);desk_put32(m.data+8,n);
    memcpy(m.data+12,name,n);if (a) { desk_put32(m.data+12+n,a);memcpy(m.data+16+n,argument,a); }desk_receive(&d,i,&m);assert(terminal_result(i)==expected);
}
static void test_sharing_launch(void)
{
    setup(640,480);int i=client(5,12,64,48,0x123456);d.clients[i].version=DESK_SHELL_VERSION;desk_flush(&d,i);
    strcpy(d.programs[0].name,"netshare");strcpy(d.programs[0].path,"/Programs/netshare");strcpy(d.programs[1].name,"files");strcpy(d.programs[1].path,"/Programs/files");d.program_count=2;d.launch=sharing_launch;sharing_launches=0;
    d.clients[i].program=0;sharing_request(i,"netshare","folder:/Documents",-EPERM);
    d.clients[i].program=DESK_APP_FILES;sharing_request(i,"netshare","folder:/Documents",321);sharing_request(i,"netshare","--serve",-EPERM);
    d.clients[i].program=DESK_APP_CONTROL;sharing_request(i,"netshare","",321);sharing_request(i,"netshare","--serve",-EPERM);
    d.clients[i].program=0;strcpy(d.clients[i].application,"netshare");sharing_request(i,"files","\\\\CIUKI-PC",321);
    sharing_request(i,"files","/System",-EPERM);sharing_request(i,"files","\\\\HOST\\path",-EPERM);sharing_request(i,"control","",-EPERM);
    assert(sharing_launches==3);cleanup();puts("PASS sharing launch: Files folder editor, Control Panel services and bounded browser UNC requests; ordinary clients denied");
}
static void test_terminal(void)
{
    setup(640,480); int i=client(5,12,64,48,0x123456);
    d.clients[i].version=DESK_SHELL_VERSION; desk_flush(&d,i);
    assert(desk_program_graphical("terminal") && desk_program_kind("terminal")==DESK_APP_TERMINAL);
    assert(!strcmp(desk_program_label("terminal"),"Terminal"));
    assert(!strcmp(desk_program_icon_name("terminal"),"utilities-terminal"));
    assert(!strcmp(desk_program_category("terminal"),"programs"));
    strcpy(d.programs[0].name,"terminal"); strcpy(d.programs[0].path,"/Programs/terminal");
    strcpy(d.programs[1].name,"ciuknote"); strcpy(d.programs[1].path,"/Programs/ciuknote");
    strcpy(d.programs[2].name,"lua"); strcpy(d.programs[2].path,"/Programs/lua"); d.program_count=3;
    desk_shell_enable(&d); desk_menu_open(&d,SH_MENU_PROGRAMS,4,32);
    int found=0; for(int k=0;k<d.sh.menus[0].count;k++)if(!strcmp(d.sh.menus[0].items[k].label,"Terminal"))found++;
    assert(found==1); desk_menu_close(&d);
    struct ciuki_message m; struct desk_packet packet;
    d.clients[i].mixer=1; d.mixer_line=terminal_line;
    request(&m,DESK_MIXER_SET,28); m.data[0]=DESK_SHELL_VERSION;
    desk_put32(m.data+8,20); desk_put32(m.data+12,30); desk_put32(m.data+16,1); desk_put32(m.data+20,CIUKI_MIXER_WAVE);
    desk_receive(&d,i,&m); assert(!terminal_result(i) && terminal_line_count==1 && terminal_mix_count==0);
    d.clients[i].mixer=0; desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && terminal_line_count==1);
    struct desk_packet decoded; desk_put32(m.data+20,CIUKI_MIXER_MIDI); desk_put32(m.data+24,1); assert(!desk_parse(&m,1,NULL,&decoded));
    desk_put32(m.data+24,0); desk_put32(m.data+20,CIUKI_MIXER_MIC_BOOST); assert(desk_parse(&m,1,NULL,&decoded));
    desk_put32(m.data+20,CIUKI_MIXER_BASS); assert(desk_parse(&m,1,NULL,&decoded));      /* fx-mmfm: bass and treble lines */
    desk_put32(m.data+20,CIUKI_MIXER_TREBLE); assert(desk_parse(&m,1,NULL,&decoded));
    desk_put32(m.data+24,1); assert(!desk_parse(&m,1,NULL,&decoded)); desk_put32(m.data+24,0);   /* no mute bit */
    desk_put32(m.data+20,CIUKI_MIXER_TREBLE+1); assert(!desk_parse(&m,1,NULL,&decoded));
    request(&m,DESK_TERMINAL_POWER,12); m.data[0]=DESK_SHELL_VERSION; desk_put32(m.data+4,9); desk_put32(m.data+8,CIUKI_POWER_OFF);
    assert(desk_parse(&m,1,NULL,&packet) && packet.flags==CIUKI_POWER_OFF);
    struct ciuki_message bad=m; desk_put32(bad.data+8,CIUKI_POWER_QUERY); assert(!desk_parse(&bad,1,NULL,&packet));
    bad=m; bad.length=8; assert(!desk_parse(&bad,1,NULL,&packet));
    desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && !d.power.state);
    d.clients[i].program=DESK_APP_TERMINAL; d.power.state=DESK_POWER_BUSY;
    desk_receive(&d,i,&m); assert(terminal_result(i)==-EBUSY); d.power.state=0;
    /* Launch authority comes from the program identity; a title is insufficient. */
    d.launch=terminal_launch_test; ide_launch_count=0;
    request(&m,DESK_LAUNCH,20); m.data[0]=DESK_SHELL_VERSION; desk_put32(m.data+8,8); memcpy(m.data+12,"ciuknote",8);
    desk_receive(&d,i,&m); assert(terminal_result(i)==123 && ide_launch_count==1);
    request(&m,DESK_LAUNCH,15); m.data[0]=DESK_SHELL_VERSION; desk_put32(m.data+8,3); memcpy(m.data+12,"lua",3);
    desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && ide_launch_count==1);
    d.clients[i].program=0; strcpy(d.clients[i].title,"Terminal");
    request(&m,DESK_LAUNCH,20); m.data[0]=DESK_SHELL_VERSION; desk_put32(m.data+8,8); memcpy(m.data+12,"ciuknote",8);
    desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM);
    /* Power opens the shared confirmation; an untrusted client is refused. */
    request(&m,DESK_SETTINGS,24);m.data[0]=DESK_SHELL_VERSION;desk_put32(m.data+8,DESK_SETTINGS_OPEN_POWER);
    d.clients[i].program=0;desk_receive(&d,i,&m);assert(terminal_result(i)==-EPERM);
    d.clients[i].program=DESK_APP_CONTROL;desk_receive(&d,i,&m);assert(!terminal_result(i));
    int dialog=d.focus;assert(dialog>=0 && d.clients[dialog].internal==DESK_INTERNAL_SHUTDOWN && !d.sh.want_power);
    desk_request_close(&d,dialog);
    d.clients[i].program=DESK_APP_TERMINAL; d.terminate=terminal_kill; d.self_pid=77;
    request(&m,DESK_END_TASK,16); m.data[0]=DESK_SHELL_VERSION; desk_put32(m.data+12,1);
    desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && !terminal_kill_pid);
    desk_put32(m.data+12,77); desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && !terminal_kill_pid);
    desk_put32(m.data+12,99); desk_receive(&d,i,&m); assert(terminal_result(i)==0 && terminal_kill_pid==99);
    d.clients[i].mixer=1; d.mixer_set=terminal_mixer;
    request(&m,DESK_MIXER_SET,20); m.data[0]=DESK_SHELL_VERSION; desk_put32(m.data+8,20); desk_put32(m.data+12,30); desk_put32(m.data+16,1);
    desk_receive(&d,i,&m); assert(terminal_result(i)==0 && terminal_mix_count==1);
    d.clients[i].mixer=0; desk_receive(&d,i,&m); assert(terminal_result(i)==-EPERM && terminal_mix_count==1);
    request(&m,DESK_TERMINAL_POWER,12); m.data[0]=DESK_SHELL_VERSION; desk_put32(m.data+8,CIUKI_POWER_REBOOT);
    desk_receive(&d,i,&m); assert(terminal_result(i)==0 && d.power.state==DESK_POWER_CLOSING && d.power.action==CIUKI_POWER_REBOOT);
    d.power.state=0; cleanup(); puts("PASS Terminal: menu, launch authorization, protected PIDs, mixer, protocol, desktop power path");
}
/* fx-bc-dospipe (AX-17): the Terminal's DOS_PIPE. The fake launcher stands
 * for win32_launch.c + launch_program: it consumes the three descriptors
 * (the launch job closes them after its spawn), binds child slot 3 and
 * records the pipe request (desk_dos_pipe_started). */
static int dospipe_launches, dospipe_fail; static char dospipe_seen[3][200];
int desk_dos_pipe_launch(struct desktop *desktop,const char *program,const char *arguments,const char *directory)
{
    assert(desktop==&d && desktop->launch_pipe_on && desktop->launch_request.opcode==DESK_DOS_PIPE);
    snprintf(dospipe_seen[0],200,"%s",program); snprintf(dospipe_seen[1],200,"%s",arguments); snprintf(dospipe_seen[2],200,"%s",directory);
    dospipe_launches++;
    for (unsigned k=0;k<3;k++) desktop->ops.close(desktop->launch_pipe[k]);
    desktop->launch_pipe_on=0;
    if (dospipe_fail) return dospipe_fail;
    desktop->children[3].pid=4321; desk_dos_pipe_started(desktop,3,&desktop->launch_request,4321);
    return 4321;
}
static void dospipe_message(struct ciuki_message *m,uint32_t serial,const char *program,const char *arguments,const char *directory)
{
    unsigned a=(unsigned)strlen(program),b=(unsigned)strlen(arguments),c=(unsigned)strlen(directory);
    request(m,DESK_DOS_PIPE,24+a+b+c); m->data[0]=DESK_SHELL_VERSION; desk_put32(m->data+4,serial);
    desk_put32(m->data+12,a); desk_put32(m->data+16,b); desk_put32(m->data+20,c);
    memcpy(m->data+24,program,a); memcpy(m->data+24+a,arguments,b); memcpy(m->data+24+a+b,directory,c);
    for (unsigned k=0;k<3;k++) { fake_channel(60+(int)k); m->fds[k]=60+(int)k; }
    m->fd_count=3;
}
/* The TASK_RESULTs queued for the client since start: request and result. */
static unsigned dospipe_results(int client_index,uint32_t requests[4],int32_t results[4],uint32_t serials[4])
{
    unsigned start=fake_sent,n=0; desk_flush(&d,client_index);
    for (unsigned k=start;k<fake_sent && n<4;k++) if (fake_messages[k].data[1]==DESK_TASK_RESULT) {
        serials[n]=desk_get32(fake_messages[k].data+4); requests[n]=desk_get32(fake_messages[k].data+8);
        results[n++]=(int32_t)desk_get32(fake_messages[k].data+12);
    }
    return n;
}
static void test_dos_pipe(void)
{
    setup(640,480); int t=client(5,12,64,48,0x123456); int dos=client(6,13,64,48,0x654321);
    d.clients[t].version=d.clients[dos].version=DESK_SHELL_VERSION; desk_flush(&d,t); desk_flush(&d,dos);
    struct ciuki_message m; struct desk_packet packet; uint32_t requests[4],serials[4]; int32_t results[4];
    /* Wire form: three descriptors, absolute native names, a DOS tail without
     * redirection or separators. */
    dospipe_message(&m,7,"/Documents/OLD.EXE","/a b","/Documents");
    assert(desk_parse(&m,1,NULL,&packet) && packet.opcode==DESK_DOS_PIPE && packet.serial==7);
    assert(!strcmp(packet.argument,"/Documents/OLD.EXE") && !strcmp(packet.tooltip,"/a b") && !strcmp(packet.startup_directory,"/Documents"));
    struct ciuki_message bad=m; bad.fd_count=2; bad.fds[2]=0; assert(!desk_parse(&bad,1,NULL,&packet));
    bad=m; assert(!desk_parse(&bad,0,NULL,&packet));                 /* client to desktop only */
    bad=m; desk_put32(bad.data+4,0); assert(!desk_parse(&bad,1,NULL,&packet));
    bad=m; bad.data[24+18]='>'; assert(!desk_parse(&bad,1,NULL,&packet));
    bad=m; bad.data[24]='D'; assert(!desk_parse(&bad,1,NULL,&packet)); /* native absolute names only */
    bad=m; desk_put32(bad.data+16,DESK_DOS_PIPE_ARGS+1); assert(!desk_parse(&bad,1,NULL,&packet));
    for (unsigned k=0;k<3;k++) d.ops.close(60+(int)k);
    /* Only the desktop-launched Terminal may ask; the descriptors are closed. */
    dospipe_message(&m,8,"/Documents/OLD.EXE","","");
    desk_receive(&d,t,&m); assert(terminal_result(t)==-EPERM && !dospipe_launches);
    d.clients[t].program=DESK_APP_TERMINAL; d.clients[t].pid=42;
    dospipe_message(&m,9,"/Documents/OLD.EXE","/a b","/Documents");
    desk_receive(&d,t,&m);
    assert(dospipe_results(t,requests,results,serials)==1 && requests[0]==DESK_DOS_PIPE && results[0]==4321 && serials[0]==9);
    assert(dospipe_launches==1 && !strcmp(dospipe_seen[1],"/a b") && !d.launch_pipe_on && d.children[3].pipe);
    /* Only the DOS Box started by the request reports, and only once. */
    struct ciuki_message exitm; request(&exitm,DESK_DOS_PIPE_EXIT,8); exitm.data[0]=DESK_SHELL_VERSION; desk_put32(exitm.data+4,0x0107);
    assert(desk_parse(&exitm,1,NULL,&packet) && packet.result==0x0107);
    bad=exitm; desk_put32(bad.data+4,0x10000); assert(!desk_parse(&bad,1,NULL,&packet));
    desk_receive(&d,t,&exitm); assert(!d.children[3].pipe_reported);    /* the Terminal is no DOS Box */
    d.clients[dos].dosbox=1; d.clients[dos].pid=4321; exitm.sender_pid=4321;
    desk_receive(&d,dos,&exitm); assert(d.children[3].pipe_reported && d.children[3].pipe_status==0x0107);
    desk_put32(exitm.data+4,3); desk_receive(&d,dos,&exitm); assert(d.children[3].pipe_status==0x0107);
    /* The second reply comes when that process ends, to the requester only. */
    desk_child_exited(&d,4321,0);
    assert(dospipe_results(t,requests,results,serials)==1 && requests[0]==DESK_DOS_PIPE_EXIT && results[0]==0x0107 && serials[0]==9);
    assert(!d.children[3].pid && !d.children[3].pipe);
    /* A DOS Box killed before it reported (End Task): -EINTR; a failed launch
     * gets its one reply only. */
    dospipe_message(&m,10,"/Documents/OLD.EXE","","");
    desk_receive(&d,t,&m); assert(terminal_result(t)==4321);
    desk_child_exited(&d,4321,9);
    assert(dospipe_results(t,requests,results,serials)==1 && requests[0]==DESK_DOS_PIPE_EXIT && results[0]==-EINTR && serials[0]==10);
    dospipe_fail=-ENOEXEC; dospipe_message(&m,11,"/Documents/OLD.EXE","","");
    desk_receive(&d,t,&m); assert(terminal_result(t)==-ENOEXEC && !d.children[3].pid); dospipe_fail=0;
    /* A requester that went away gets nothing; the record is still retired. */
    dospipe_message(&m,12,"/Documents/OLD.EXE","","");
    desk_receive(&d,t,&m); assert(terminal_result(t)==4321);
    d.clients[t].pid=99; desk_child_exited(&d,4321,0);
    assert(!dospipe_results(t,requests,results,serials) && !d.children[3].pipe);
    cleanup(); puts("PASS DOS_PIPE: wire form, Terminal-only authority, descriptors handed to the launch, DOS Box exit report, second TASK_RESULT at process end, kill/failure/requester-gone");
}
/* fx-dosfromwin: the DOS agent's DOS_RUN. The fake launcher stands for
 * win32_launch.c desk_dos_run_launch (its rules: win32_dosrun_test.c); it
 * records the request, binds child slot 4 and, with STDIO, consumes the three
 * descriptors as the launch job does. */
static int dosrun_launches, dosrun_fail, dosrun_pipe, dosrun_show; static uint32_t dosrun_flags; static char dosrun_seen[3][200];
int desk_dos_run_launch(struct desktop *desktop,uint32_t flags,int pipe,const char *program,const char *arguments,const char *directory)
{
    assert(desktop==&d && desktop->launch_request.opcode==DESK_DOS_RUN && pipe==desktop->launch_pipe_on);
    snprintf(dosrun_seen[0],200,"%s",program); snprintf(dosrun_seen[1],200,"%s",arguments); snprintf(dosrun_seen[2],200,"%s",directory);
    dosrun_launches++; dosrun_flags=flags; dosrun_pipe=pipe; dosrun_show=desktop->launch_show;
    if (pipe) { for (unsigned k=0;k<3;k++) desktop->ops.close(desktop->launch_pipe[k]); desktop->launch_pipe_on=0; }
    if (dosrun_fail) return dosrun_fail;
    desktop->children[4].pid=5432; desk_dos_pipe_started(desktop,4,&desktop->launch_request,5432);
    return 5432;
}
unsigned desk_dos_run_show(uint32_t show) { return show==3 ? 3u : show==0 || show==7 ? 7u : 1u; }
static void dosrun_message(struct ciuki_message *m,uint32_t serial,uint32_t flags,uint32_t show,const char *program,
                           const char *arguments,const char *directory)
{
    unsigned a=(unsigned)strlen(program),b=(unsigned)strlen(arguments),c=(unsigned)strlen(directory);
    request(m,DESK_DOS_RUN,28+a+b+c); m->data[0]=DESK_SHELL_VERSION; desk_put32(m->data+4,serial);
    desk_put32(m->data+8,flags); desk_put32(m->data+12,show);
    desk_put32(m->data+16,a); desk_put32(m->data+20,b); desk_put32(m->data+24,c);
    memcpy(m->data+28,program,a); memcpy(m->data+28+a,arguments,b); memcpy(m->data+28+a+b,directory,c);
    if (flags&DESK_DOS_RUN_STDIO) { for (unsigned k=0;k<3;k++) { fake_channel(70+(int)k); m->fds[k]=70+(int)k; } m->fd_count=3; }
}
static void test_dos_run(void)
{
    setup(640,480); int agent=client(7,14,64,48,0x123456); int dos=client(8,15,64,48,0x654321);
    d.clients[agent].version=d.clients[dos].version=DESK_SHELL_VERSION; desk_flush(&d,agent); desk_flush(&d,dos);
    d.clients[agent].window=0; d.clients[agent].pid=42;
    struct ciuki_message m; struct desk_packet packet; uint32_t requests[4],serials[4]; int32_t results[4];
    /* Wire form: Windows or native absolute names, the show state, no
     * descriptors unless STDIO; the shell's line keeps its redirection. */
    dosrun_message(&m,5,0,7,"C:\\GAMES\\DOOM.EXE","-warp 1","C:\\GAMES");
    assert(desk_parse(&m,1,NULL,&packet) && packet.opcode==DESK_DOS_RUN && packet.serial==5 && packet.values[0]==7);
    struct ciuki_message bad=m; bad.data[29]='X'; assert(!desk_parse(&bad,1,NULL,&packet));      /* relative */
    bad=m; desk_put32(bad.data+8,8); assert(!desk_parse(&bad,1,NULL,&packet));                  /* unknown flag */
    bad=m; desk_put32(bad.data+12,12); assert(!desk_parse(&bad,1,NULL,&packet));                /* show past SW_MAX */
    bad=m; assert(!desk_parse(&bad,0,NULL,&packet));
    dosrun_message(&m,6,DESK_DOS_RUN_SHELL,1,"C:\\WINDOWS\\COMMAND.COM","/C A.BAT > LOG","C:\\");
    assert(desk_parse(&m,1,NULL,&packet) && !strcmp(packet.tooltip,"/C A.BAT > LOG"));
    /* Only a Win32 service connection without a window may ask. */
    desk_receive(&d,agent,&m); assert(terminal_result(agent)==-EPERM && !dosrun_launches);
    d.clients[agent].w32_client=1; d.clients[agent].window=1;
    desk_receive(&d,agent,&m); assert(terminal_result(agent)==-EPERM && !dosrun_launches);
    d.clients[agent].window=0;
    dosrun_message(&m,9,0,7,"C:\\GAMES\\DOOM.EXE","-warp 1","C:\\GAMES");
    desk_receive(&d,agent,&m);
    assert(dospipe_results(agent,requests,results,serials)==1 && requests[0]==DESK_DOS_RUN && results[0]==5432 && serials[0]==9);
    assert(dosrun_launches==1 && !dosrun_pipe && dosrun_show==7 && !strcmp(dosrun_seen[0],"C:\\GAMES\\DOOM.EXE") &&
           !strcmp(dosrun_seen[1],"-warp 1") && !strcmp(dosrun_seen[2],"C:\\GAMES") && d.children[4].pipe);
    /* The DOS Box reports the exit word; the agent gets it when the box ends. */
    struct ciuki_message exitm; request(&exitm,DESK_DOS_PIPE_EXIT,8); exitm.data[0]=DESK_SHELL_VERSION; desk_put32(exitm.data+4,0x0003);
    d.clients[dos].dosbox=1; d.clients[dos].pid=5432; exitm.sender_pid=5432;
    desk_receive(&d,dos,&exitm); assert(d.children[4].pipe_reported && d.children[4].pipe_status==3);
    desk_child_exited(&d,5432,0);
    assert(dospipe_results(agent,requests,results,serials)==1 && requests[0]==DESK_DOS_PIPE_EXIT && results[0]==3 && serials[0]==9);
    /* STDIO: the three descriptors go to the launch (pipe mode). */
    dosrun_message(&m,10,DESK_DOS_RUN_STDIO,1,"/GAMES/TOOL.EXE","","");
    desk_receive(&d,agent,&m);
    assert(dospipe_results(agent,requests,results,serials)==1 && results[0]==5432 && dosrun_pipe && dosrun_flags==DESK_DOS_RUN_STDIO && !d.launch_pipe_on);
    desk_child_exited(&d,5432,9);   /* ended by End Task before reporting */
    assert(dospipe_results(agent,requests,results,serials)==1 && requests[0]==DESK_DOS_PIPE_EXIT && results[0]==-EINTR);
    /* A refused launch: one reply, no record; a refused STDIO request's
     * descriptors are closed by the launcher, show restored. */
    dosrun_fail=-ENOENT; dosrun_message(&m,11,0,1,"C:\\NONE.EXE","","");
    desk_receive(&d,agent,&m); assert(terminal_result(agent)==-ENOENT && !d.children[4].pid && d.launch_show==0); dosrun_fail=0;
    /* The agent terminated while its program runs (TerminateProcess): the
     * DOS Box ends too, as Windows 98 ends the VM. */
    dosrun_message(&m,12,0,1,"C:\\GAMES\\DOOM.EXE","","");
    desk_receive(&d,agent,&m); assert(terminal_result(agent)==5432);
    d.terminate=terminal_kill; terminal_kill_pid=0;
    desk_drop_client(&d,agent); assert(terminal_kill_pid==5432);
    desk_child_exited(&d,5432,9); assert(!d.children[4].pipe);
    cleanup(); puts("PASS DOS_RUN: wire form, Win32-service-only authority, show state, descriptors with STDIO, exit word as the second TASK_RESULT, End Task, refusal, agent terminated ends the DOS Box");
}
static void test_volume_steps(void)
{
    setup(640,480);desk_shell_enable(&d);d.sh.mixer_state=2;d.sh.volume_open=1;d.sh.volume=50;
    assert(desk_shell_key(&d,DU_KEY_UP,1) && d.sh.volume==51 && d.sh.want_mixer);
    d.sh.want_mixer=0;assert(desk_shell_key(&d,DU_KEY_UP,0) && d.sh.volume==51 && !d.sh.want_mixer);
    assert(desk_shell_key(&d,DU_KEY_DOWN,2) && d.sh.volume==50 && d.sh.want_mixer);
    d.sh.volume_open=0;d.sh.want_mixer=0;
    assert(desk_shell_key(&d,0x130,1) && d.sh.volume==51 && d.sh.want_mixer);
    assert(desk_shell_key(&d,0x12e,1) && d.sh.volume==50);
    assert(desk_shell_key(&d,0x120,1) && d.sh.muted);
    d.sh.want_mixer=0;assert(desk_shell_key(&d,0x120,2) && d.sh.muted && !d.sh.want_mixer);
    d.sh.volume=100;d.sh.want_mixer=0;assert(desk_shell_key(&d,0x130,1) && !d.sh.want_mixer);
    d.sh.volume=0;assert(desk_shell_key(&d,0x12e,1) && !d.sh.want_mixer);
    d.sh.volume_open=1;d.sh.volume=50;
    /* The popup follows the volume icon, including the measured clock width. */
    struct desk_box icon=desk_shell_tray_icon_box(&d,SH_TRAY_VOLUME);
    int track_top=DESK_TOPBAR+SH_TRAY_GAP+30;
    d.mouse_x=icon.x+icon.w-92+46;d.mouse_y=track_top+20;
    assert(desk_shell_button(&d,CIUKI_BUTTON_LEFT,1));
    assert(d.sh.volume_drag && d.sh.volume==80 && d.sh.want_mixer);
    d.sh.want_mixer=0;d.mouse_y=track_top+30;desk_shell_motion(&d);assert(d.sh.volume==70 && d.sh.want_mixer);
    d.sh.want_mixer=0;desk_shell_motion(&d);assert(!d.sh.want_mixer);
    desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);assert(!d.sh.volume_drag && !d.sh.want_mixer);
    cleanup();puts("PASS UI volume: tray steps during drag, unchanged/release silence, popup/extended keyboard, repeat and bounds");
}
static void test_hid_consumer(void)
{
    setup(640,480); desk_shell_enable(&d); d.sh.mixer_state=2; d.sh.volume=50;
    struct ciuki_input_event e={.type=CIUKI_INPUT_CONSUMER,.source=3,.generation=77,
        .code=CIUKI_CONSUMER_VOLUME_UP,.value=1,.value2=1,.lost_count=CIUKI_HID_VERSION};
    desk_input(&d,&e); assert(d.sh.volume==51 && d.sh.want_mixer);
    e.value=0; d.sh.want_mixer=0; desk_input(&d,&e); assert(d.sh.volume==51 && !d.sh.want_mixer);
    e.code=CIUKI_CONSUMER_VOLUME_DOWN; e.value=1; desk_input(&d,&e); assert(d.sh.volume==50);
    e.code=CIUKI_CONSUMER_MUTE; desk_input(&d,&e); assert(d.sh.muted);
    int a=client(11,101,240,160,0), b=client(12,102,240,160,0); flush_all();
    strcpy(d.clients[a].application,"/Programs/music");
    for (unsigned action=CIUKI_CONSUMER_PLAY_PAUSE;action<=CIUKI_CONSUMER_PREVIOUS;action++) {
        fake_sent=0; e.code=(int)action; desk_input(&d,&e); flush_all();
        assert(fake_sent==1 && fake_destinations[0]==11);
        struct desk_packet packet; assert(desk_parse(&fake_messages[0],0,NULL,&packet));
        assert(packet.opcode==DESK_KEY && packet.event.type==CIUKI_INPUT_CONSUMER && packet.event.code==(int)action);
        /* A client cannot forge desktop-to-player input. */
        assert(!desk_parse(&fake_messages[0],1,NULL,&packet));
    }
    e.lost_count=99; fake_sent=0; desk_input(&d,&e); flush_all(); assert(!fake_sent);
    assert(d.focus==b); cleanup();
    puts("PASS F1-104 explicit consumer actions through desktop mixer worker and launch-bound Music Player route");
}
static void test_dos_fullscreen_menu(void)
{
    setup(1024,768); desk_shell_enable(&d);
    int a=client(10,11,640,480,0x123456); d.clients[a].dosbox=1;
    fake_block=1; d.sh.menu_owner=a; desk_menu_open(&d,SH_MENU_TASK,20,700);
    int full=-1;
    for (int i=0;i<d.sh.menus[0].count;i++) if (d.sh.menus[0].items[i].action==SH_ACT_DOS_FULLSCREEN) full=i;
    assert(full>=0); d.sh.menus[0].hot=full;
    assert(desk_shell_key(&d,DU_KEY_ENTER,1));
    assert(d.clients[a].window && !d.clients[a].minimized);
    int sent=0;
    for (unsigned i=0;i<d.clients[a].tx_count;i++) {
        struct ciuki_message *m=&d.clients[a].tx[(d.clients[a].tx_head+i)%DESK_TX_MAX];
        if (m->data[1]==DESK_DOS_FULLSCREEN) {
            struct desk_packet packet; assert(desk_parse(m,0,NULL,&packet));
            assert(!desk_parse(m,1,NULL,&packet)); sent++;
        }
    }
    assert(sent==1);
    event(CIUKI_INPUT_KEY,0x38,1,0); event(CIUKI_INPUT_KEY,0x1D,1,0);
    event(CIUKI_INPUT_RESYNC,0,0,0); assert(!d.sh.modifiers);
    fake_block=0; cleanup();
    puts("PASS DOS full-screen menu: launch-bound command, preserved window/taskbar, direction validation, modifier resync");
}
/* f2-66: leaving a DOS full-screen session restores the desktop mode and sends exactly one RESYNC
 * (src/kernel/vm/dosvm_fullscreen.c dosvm_fullscreen_desktop_event). The display then refuses the next
 * mode change (awaiting_frame, -EBUSY) until a present whose surface and rectangle cover the whole display
 * (src/kernel/proc/grants.c full_frame). The desktop renders only when damaged (desk_frame_due), so the
 * resync must damage everything: on image 94542c30 nothing was presented and the second entry of
 * vm-fullscreen-qemu-t23 was refused reason=busy awaiting_frame=1. */
static int full_frame_presents(void)
{
    int full=0;
    for (unsigned i=0;i<fake_presents;i++) {
        const struct ciuki_rect *r=&fake_rects[i];
        full+=fake_present_surfaces[i]==d.output && !r->src_x && !r->src_y && !r->dst_x && !r->dst_y &&
              r->width==d.width && r->height==d.height;
    }
    return full;
}
static void test_dos_fullscreen_restore_frame(void)
{
    const uint64_t later=UINT64_MAX/2;   /* past any frame deadline: only damage decides */
    setup(1024,768); desk_shell_enable(&d);
    uint32_t *pixels=calloc((size_t)1024*768,4); assert(pixels); d.pixels=pixels;   /* the output surface's mapping */
    int a=client(10,11,640,480,0x123456); d.clients[a].dosbox=1;
    assert(d.focus==a); flush_all();
    assert(!desk_redraw(&d)); fake_presents=0;
    /* Settled (f2-65): no damage, no frame due, nothing presented; a key for the DOS window changes no pixel. */
    assert(!desk_frame_due(&d,later) && !desk_redraw(&d) && fake_presents==0);
    event(CIUKI_INPUT_KEY,0x1e,1,0); event(CIUKI_INPUT_KEY,0x1e,0,0); flush_all();
    assert(!desk_frame_due(&d,later) && !desk_redraw(&d) && fake_presents==0);
    /* The restore's resync: the next frame is due and is one complete frame of the output surface. */
    event(CIUKI_INPUT_RESYNC,0,0,0); flush_all();
    if (!desk_frame_due(&d,later)) {
        fprintf(stderr,"resync: no frame due (damage=%u present_damage=%u cursor_dirty=%d)\n",
                d.damage.count,d.present_damage.count,d.cursor_dirty);
        assert(!"a resync must make a frame due");
    }
    assert(!desk_redraw(&d) && fake_presents==1 && full_frame_presents()==1);
    /* Then settled again. */
    fake_presents=0;
    assert(!desk_frame_due(&d,later) && !desk_redraw(&d) && fake_presents==0);
    cleanup(); free(pixels);
    puts("PASS DOS full-screen restore: settled desktop presents nothing, RESYNC presents one full frame");
}
static void test_game_data_properties(void)
{
    setup(640,480); desk_shell_enable(&d);
    desk_menu_open(&d,SH_MENU_GAMES,10,50); d.sh.menus[0].hot=0;
    desk_shell_key(&d,0x2a,1); assert(desk_shell_key(&d,DU_KEY_F10,1));
    desk_shell_key(&d,DU_KEY_F10,0); desk_shell_key(&d,0x2a,0);
    assert(d.sh.levels>1 && d.sh.menus[d.sh.levels-1].kind==SH_MENU_GAME_ITEM);
    { struct sh_menu *top=&d.sh.menus[d.sh.levels-1];   /* deskicons: the item menu is a level over the Games menu */
      for (int k=0;k<top->count;k++) if (top->items[k].action==SH_ACT_GAME_DATA) top->hot=k; }
    desk_shell_key(&d,DU_KEY_ENTER,1);
    assert(!d.sh.levels && d.sh.save_game==1);
    assert(d.sh.save_busy && d.sh.save_op==CIUKI_DOSVM_SAVE_QUERY);
    int index=d.focus; assert(index>=0 && d.clients[index].internal==DESK_INTERNAL_GAME_DATA);
    struct ciuki_dosvm_command result={.changed=3072,.reason=64u*1024u*1024u};
    d.sh.save_op=0; desk_game_data_result(&d,1,CIUKI_DOSVM_SAVE_QUERY,0,&result);
    assert(!d.sh.save_busy && d.sh.save_bytes==3072 && d.sh.save_quota==result.reason);
    struct desk_box content=desk_content(&d.clients[index]);
    /* Reset is a question first. Escape and the default Enter both cancel. */
    desk_internal_click(&d,index,content.x+20,content.y+content.h-25);
    assert(d.sh.save_confirm && !d.sh.save_op);
    desk_shell_key(&d,DU_KEY_ESC,1); desk_shell_key(&d,DU_KEY_ESC,0);
    assert(!d.sh.save_confirm && !d.sh.save_op);
    desk_internal_click(&d,index,content.x+20,content.y+content.h-25);
    desk_shell_key(&d,DU_KEY_ENTER,1); desk_shell_key(&d,DU_KEY_ENTER,0);
    assert(!d.sh.save_confirm && !d.sh.save_op && !d.sh.save_busy);
    desk_internal_click(&d,index,content.x+20,content.y+content.h-25);
    desk_internal_click(&d,index,content.x+20,content.y+content.h-25);
    assert(!d.sh.save_confirm && d.sh.save_op==CIUKI_DOSVM_SAVE_RESET && d.sh.save_busy);
    d.sh.save_op=0; desk_game_data_result(&d,1,CIUKI_DOSVM_SAVE_RESET,-EBUSY,&result);
    assert(strstr(d.sh.save_status,"Close the game") && d.sh.save_bytes==3072);
    desk_internal_click(&d,index,content.x+174,content.y+content.h-25);
    assert(d.sh.save_op==CIUKI_DOSVM_SAVE_EXPORT && d.sh.save_busy);
    d.sh.save_op=0; result.changed=2; strcpy(result.name,"C:\\Documents\\Saves\\G1-0");
    desk_game_data_result(&d,1,CIUKI_DOSVM_SAVE_EXPORT,0,&result);
    assert(strstr(d.sh.save_status,"2 changed file(s)") && strstr(d.sh.save_status,result.name));
    cleanup();
    puts("PASS game data properties: async query, size/quota, reset confirmation/cancel, busy refusal, export folder");
}
static void test_power_status(void)
{
    setup(640,480); desk_shell_enable(&d);
    int old=desk_shell_tray_box(&d).w;
    struct ciuki_power_status p={.version=1,.size=sizeof(p),.ac_online=CIUKI_POWER_UNKNOWN,.lid_open=CIUKI_POWER_UNKNOWN};
    assert(!desk_shell_power_update(&d,&p));
    assert(desk_shell_tray_box(&d).w==old);   /* no battery: the meter stays hidden */
    p.battery_count=1; p.batteries[0]=(struct ciuki_power_battery){.id=1,.present=1,.unit=CIUKI_POWER_UNIT_PERCENT,.full=100,.remaining=50,.design=CIUKI_POWER_UNKNOWN,.rate=CIUKI_POWER_UNKNOWN,.voltage=CIUKI_POWER_UNKNOWN};
    assert(!desk_shell_power_update(&d,&p));
    assert(desk_shell_tray_box(&d).w==old+SH_TRAY_ICON_SIZE+SH_TRAY_GAP);
    struct desk_box b=desk_shell_tray_icon_box(&d,SH_TRAY_POWER);
    assert(b.w==16 && b.x>=desk_shell_tray_box(&d).x);
    p.shutdown_requests=1; assert(!desk_shell_power_update(&d,&p) && d.sh.want_power==2);
    d.sh.want_power=0; assert(!desk_shell_power_update(&d,&p) && !d.sh.want_power);
    d.sh.gate=1; p.shutdown_requests=2; assert(!desk_shell_power_update(&d,&p) && !d.sh.want_power);
    d.sh.gate=0; d.power.state=DESK_POWER_CLOSING; p.shutdown_requests=3;
    assert(!desk_shell_power_update(&d,&p) && !d.sh.want_power);
    /* APM 1.2 provider record: one percent battery feeds the same tray. */
    struct ciuki_power_status apm={.version=1,.size=sizeof(apm),.provider=CIUKI_POWER_PROVIDER_APM,.ownership=CIUKI_POWER_OWNED,
        .shutdown_requests=3,.ac_online=CIUKI_POWER_AC_BACKUP,.lid_open=CIUKI_POWER_UNKNOWN,.battery_count=1};
    apm.batteries[0]=(struct ciuki_power_battery){.id=1,.present=1,.unit=CIUKI_POWER_UNIT_PERCENT,.state=1,.design=CIUKI_POWER_UNKNOWN,
        .full=100,.remaining=7,.rate=CIUKI_POWER_UNKNOWN,.voltage=CIUKI_POWER_UNKNOWN,.seconds=600};
    d.power.state=0; assert(!desk_shell_power_update(&d,&apm) && !d.sh.want_power && d.sh.power_status.provider==CIUKI_POWER_PROVIDER_APM);
    uint32_t *pixels=calloc((size_t)640*480,4); assert(pixels); d.pixels=pixels;
    assert(!desk_redraw(&d)); /* tray: caution battery with the on-battery mark */
    struct desk_box tray=desk_shell_tray_icon_box(&d,SH_TRAY_POWER); unsigned painted=0;
    for (int y=tray.y;y<tray.y+tray.h;y++) for (int x=tray.x;x<tray.x+tray.w;x++) painted+=pixels[y*640+x]!=pixels[tray.y*640+tray.x];
    assert(painted);
    /* fx-18: the T23 under APM (main battery 75 %, UltraBay empty) draws
     * exactly as the main battery alone: an empty bay is not unknown. */
    apm.ac_online=0; apm.batteries[0].remaining=75;
    struct desk_box tb=desk_shell_tray_icon_box(&d,SH_TRAY_POWER);
    uint32_t one[16*16], two[16*16];
    assert(!desk_shell_power_update(&d,&apm) && !desk_redraw(&d));
    for (int y=0;y<16;y++) for (int x=0;x<16;x++) one[y*16+x]=pixels[(tb.y+y)*640+tb.x+x];
    apm.battery_count=2; memset(&apm.batteries[1],0xff,sizeof(apm.batteries[1])); apm.batteries[1].id=2; apm.batteries[1].present=0;
    assert(!desk_shell_power_update(&d,&apm) && !desk_redraw(&d));
    for (int y=0;y<16;y++) for (int x=0;x<16;x++) two[y*16+x]=pixels[(tb.y+y)*640+tb.x+x];
    assert(!memcmp(one,two,sizeof(one)));
    apm.batteries[1].present=CIUKI_POWER_UNKNOWN; /* an unknown bay still makes the charge unknown */
    assert(!desk_shell_power_update(&d,&apm) && !desk_redraw(&d));
    unsigned differ=0;
    for (int y=0;y<16;y++) for (int x=0;x<16;x++) differ+=one[y*16+x]!=pixels[(tb.y+y)*640+tb.x+x];
    assert(differ);
    d.pixels=NULL; free(pixels);
    p.battery_count=5; assert(desk_shell_power_update(&d,&p)==-1);
    puts("PASS power desktop: tray geometry, unknown values, coalesced orderly request, gate and shutdown guards, APM percent record, T23 empty bay");
}
/* G11 power policy on the production shell (docs/design/power-policy.md):
 * tooltip, meter option, scheme menu, alarms, button, lid, BIOS sleep
 * requests, WM_POWERBROADCAST queue, the Stand by sequence and idle timer. */
static unsigned power_sounds[SOUND_EVENTS];
static void power_sound(struct desktop *desktop, unsigned e) { (void)desktop; if (e<SOUND_EVENTS) power_sounds[e]++; }
struct power_call { unsigned action; uint32_t event, lparam; };
static struct power_call power_calls[64]; static unsigned power_call_count;
static uint32_t power_w32_state; static int power_standby_result, power_standbys;
unsigned du_mnemonic(const char *);   /* libdeskui/internal.h */
static unsigned power_hibernates;
static int power_hibernate_seam(void){power_hibernates++;return 0;}
static int power_w32(struct desktop *desktop, unsigned action, uint32_t event, uint32_t lparam, struct desk_w32_status *st)
{
    (void)desktop; assert(power_call_count<64);
    power_calls[power_call_count++]=(struct power_call){action,event,lparam};
    st->state=action==DESK_W32_POWER_STATUS ? power_w32_state : 0; st->pid=st->hwnd=st->delivered=0;
    return 0;
}
static unsigned power_cancels;
static int power_cancel_seam(void) { power_cancels++;return 0; }
static int power_standby_seam(void) { power_standbys++; if (power_standby_result) { errno=-power_standby_result; return -1; } return 0; }
static unsigned begins(uint32_t event)
{ unsigned n=0; for (unsigned i=0;i<power_call_count;i++) n+=power_calls[i].action==DESK_W32_POWER_BEGIN && power_calls[i].event==event; return n; }
static const struct power_call *last_begin(void)
{ for (unsigned i=power_call_count;i--;) if (power_calls[i].action==DESK_W32_POWER_BEGIN) return &power_calls[i]; return NULL; }
static void power_drain(void)   /* broker: every broadcast delivered */
{ power_w32_state=DESK_W32_ENDED; for (unsigned i=0;i<12;i++) { d.now_ns+=1000000ull; desk_power_policy_tick(&d); } }
static struct ciuki_power_status t23(unsigned percent, uint32_t ac)
{
    struct ciuki_power_status p={.version=1,.size=sizeof(p),.provider=CIUKI_POWER_PROVIDER_APM,.ownership=CIUKI_POWER_OWNED,
        .ac_online=ac,.lid_open=CIUKI_POWER_UNKNOWN,.battery_count=2};
    p.batteries[0]=(struct ciuki_power_battery){.id=1,.present=1,.unit=CIUKI_POWER_UNIT_PERCENT,.state=ac==1 ? 2u : 1u,
        .design=CIUKI_POWER_UNKNOWN,.full=100,.remaining=percent,.rate=CIUKI_POWER_UNKNOWN,.voltage=CIUKI_POWER_UNKNOWN,.seconds=percent*60u};
    memset(&p.batteries[1],0xff,sizeof(p.batteries[1])); p.batteries[1].id=2; p.batteries[1].present=0;
    return p;
}
static struct ciuki_power_events power_ev={.version=1,.size=sizeof(struct ciuki_power_events)};
static void power_poll(struct ciuki_power_status p, int query)
{ assert(!desk_shell_power_update(&d,&p)); desk_shell_power_events(&d,&power_ev,query); }
static void test_power_policy(void)
{
    setup(800,600); desk_shell_enable(&d);
    d.sound_event=power_sound; d.w32_power=power_w32; d.power_standby=power_standby_seam;d.power_cancel_standby=power_cancel_seam;power_cancels=0;
    memset(power_sounds,0,sizeof(power_sounds)); power_call_count=0;
    assert(d.sh.power_cfg.count==PP_BUILTIN && d.sh.power_cfg.show_meter);
    power_poll(t23(80,1),3);
    assert(pp_active(&d.sh.power_cfg,&d.sh.power_summary)==PP_PORTABLE && d.sh.power_monitor_seconds==15*60);
    /* Tooltip: hover the meter. */
    struct desk_box bi=desk_shell_tray_icon_box(&d,SH_TRAY_POWER); assert(bi.w==16);
    d.mouse_x=bi.x+4; d.mouse_y=bi.y+4; d.now_ns=1000000000ull; desk_shell_motion(&d);
    d.now_ns+=700000000ull; desk_shell_tick(&d); assert(d.sh.tooltip==6);
    power_poll(t23(80,0),3);   /* on battery: the meter's numbers change under the tooltip */
    assert(d.sh.tooltip==6 && d.sh.power_monitor_seconds==120 && begins(PP_PBT_POWERSTATUSCHANGE)==0);
    desk_power_policy_tick(&d); assert(begins(PP_PBT_POWERSTATUSCHANGE)==1);   /* AC change */
    power_drain();
    /* Show power meter on taskbar off: the icon and its width go. */
    int width=desk_shell_tray_box(&d).w;
    snprintf(d.sh.cfg.extra,sizeof(d.sh.cfg.extra),"power_meter=0\n"); desk_shell_power_config(&d);
    assert(!desk_shell_tray_icon_box(&d,SH_TRAY_POWER).w && desk_shell_tray_box(&d).w==width-SH_TRAY_ICON_SIZE-SH_TRAY_GAP && !d.sh.tooltip);
    d.sh.cfg.extra[0]=0; desk_shell_power_config(&d); assert(desk_shell_tray_icon_box(&d,SH_TRAY_POWER).w==16);
    /* Left click: the battery flyout (fx-powerdisp), whose scheme row opens
     * the G11 scheme menu; right click: the meter menu. */
    bi=desk_shell_tray_icon_box(&d,SH_TRAY_POWER);
    d.mouse_x=bi.x+4; d.mouse_y=bi.y+4; desk_shell_button(&d,CIUKI_BUTTON_LEFT,1);
    desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
    struct desk_box parts[5]; desk_shell_power_flyout_parts(&d,parts); assert(d.sh.power_open && parts[1].w);
    d.mouse_x=parts[1].x+8; d.mouse_y=parts[1].y+4; desk_shell_button(&d,CIUKI_BUTTON_LEFT,1);
    assert(!d.sh.power_open && d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_POWER && d.sh.menus[0].count==3);
    assert(d.sh.menus[0].items[PP_PORTABLE].flags&SH_ITEM_DEFAULT && d.sh.menus[0].items[PP_PORTABLE].action==SH_ACT_POWER_SCHEME);
    desk_menu_close(&d);
    desk_shell_power_scheme(&d,PP_ALWAYS_ON);
    assert(d.sh.want_save && d.sh.power_cfg.active==PP_ALWAYS_ON && strstr(d.sh.cfg.extra,"power_scheme=2\n") && d.sh.power_monitor_seconds==900);
    d.mouse_x=bi.x+4; d.mouse_y=bi.y+4; desk_shell_button(&d,CIUKI_BUTTON_RIGHT,1);
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_POWER_METER && d.sh.menus[0].count==2 &&
           d.sh.menus[0].items[0].action==SH_ACT_POWER_METER);
    desk_menu_close(&d);
    /* Alarms: low at 10 %, PBT_APMBATTERYLOW; critical at 3 % shuts down (no standby). */
    power_poll(t23(11,0),3); assert(!d.sh.want_power);
    power_poll(t23(9,0),3);
    assert(!strcmp(d.sh.message_title,"Low Battery Alarm") && strstr(d.sh.message_text,"at 9% (0 hr 09 min)") &&
           !power_sounds[SOUND_INFORMATION] && power_sounds[SOUND_ERROR]==1);   /* the message window's warning */
    assert(!d.sh.want_power); power_drain(); assert(begins(PP_PBT_BATTERYLOW)==1);
    power_poll(t23(3,0),3);
    /* Service alarms queue without replacing the message being read. Their
     * power action still takes effect independently of dialog presentation. */
    assert(!strcmp(d.sh.message_title,"Low Battery Alarm") && d.sh.notice_count==1 && power_sounds[SOUND_ERROR]==1);
    assert(d.sh.want_power==2 && !d.sh.want_power_force && !d.sh.want_standby);
    desk_request_close(&d,d.focus); desk_shell_tick(&d);
    assert(!strcmp(d.sh.message_title,"Critical Battery Alarm") && strstr(d.sh.message_text,"will now shut down") && power_sounds[SOUND_ERROR]==2);
    d.sh.want_power=0; power_poll(t23(2,0),3); assert(!d.sh.want_power);   /* once per discharge */
    /* Stand by qualified: the critical action stands by, with Force. */
    d.sh.power_cfg.critical.force=1; d.sh.power_alarm=(struct pp_alarm_state){0};
    power_poll(t23(2,0),3|CIUKI_POWER_CAN_STANDBY); assert(d.sh.want_standby==2 && !d.sh.want_power);
    d.sh.want_standby=0; d.sh.power_cfg.critical.action=PP_ACTION_SHUTDOWN; d.sh.power_alarm=(struct pp_alarm_state){0};
    power_poll(t23(2,0),3); assert(d.sh.want_power==2 && d.sh.want_power_force==1);
    d.sh.want_power=d.sh.want_power_force=0;
    /* Power button and lid. */
    struct ciuki_power_status p=t23(50,1); p.shutdown_requests=d.sh.power_seen+1; p.lid_open=1;
    d.sh.power_cfg.power_button=PP_BUTTON_STANDBY; power_poll(p,3); assert(d.sh.want_power==2 && !d.sh.want_standby);
    d.sh.want_power=0; power_poll(p,3|CIUKI_POWER_CAN_STANDBY);   /* QUERY follows the record: availability first */
    p.shutdown_requests++; power_poll(p,3|CIUKI_POWER_CAN_STANDBY); assert(d.sh.want_standby==2 && !d.sh.want_power);
    d.sh.want_standby=0; power_poll(p,3); d.sh.power_cfg.lid=PP_LID_SHUTDOWN; p.lid_open=0; power_poll(p,3); assert(d.sh.want_power==2);
    d.sh.want_power=0; power_poll(p,3); assert(!d.sh.want_power);   /* still closed: one action */
    d.sh.power_cfg.lid=PP_LID_NONE; p.lid_open=1; power_poll(p,3); p.lid_open=0; power_poll(p,3); assert(!d.sh.want_power);
    /* sec-k08 (U4-6): a LOGON session's buttons are the machine's power.cfg;
     * a reload keeps them over the user's own power_button/power_lid lines. */
    snprintf(d.sh.cfg.extra,sizeof(d.sh.cfg.extra),"power_button=shutdown\npower_lid=none\npower_scheme=0\npower_scheme0=Home/Office Desk,1500,1200,600,900,300,180\n");
    d.sh.power_machine=(struct pp_machine){.power_button=PP_BUTTON_STANDBY,.lid=PP_LID_SHUTDOWN}; d.sh.power_machine_set=1;
    desk_shell_power_config(&d); assert(d.sh.power_cfg.power_button==PP_BUTTON_STANDBY && d.sh.power_cfg.lid==PP_LID_SHUTDOWN);
    /* sec-k08b: applying machine actions preserves the user's AC/DC timers. */
    for (int src=0; src<PP_SOURCES; src++) {
        struct pp_summary source={.valid=1,.on_battery=src==PP_BATTERY};
        assert(pp_timer(&d.sh.power_cfg,&source,PP_STANDBY)==(src==PP_AC ? 1500u : 900u));
        assert(pp_timer(&d.sh.power_cfg,&source,PP_DISKS)==(src==PP_AC ? 600u : 180u));
    }
    p.lid_open=1; power_poll(p,3); p.lid_open=0; power_poll(p,3); assert(d.sh.want_power==2);
    d.sh.want_power=0; d.sh.power_machine_set=0; desk_shell_power_config(&d);
    assert(d.sh.power_cfg.power_button==PP_BUTTON_SHUTDOWN && d.sh.power_cfg.lid==PP_LID_NONE); d.sh.cfg.extra[0]=0;
    /* APM standby/suspend requests while unqualified: one notice per burst. */
    d.sh.notification.active=0; power_ev.sleep_requests++; power_poll(p,3);
    assert(d.sh.notification.active && strstr(d.sh.notification.text,"Stand by is not available"));
    d.sh.notification.active=0; d.now_ns+=1000000000ull; power_ev.sleep_requests++; power_poll(p,3); assert(!d.sh.notification.active);
    d.now_ns+=11000000000ull; power_ev.sleep_requests++; power_poll(p,3); assert(d.sh.notification.active);
    /* The Shut Down dialog offers Stand by only where qualified. */
    int index=desk_internal_open(&d,DESK_INTERNAL_SHUTDOWN); assert(index>=0);
    struct desk_box c=desk_content(&d.clients[index]);
    shell_click(c.x+SD_RADIO_X+10,c.y+SD_RADIO_Y+4); assert(!d.sh.want_standby && !d.sh.want_power && d.sh.shutdown_sel==SD_SHUTDOWN);   /* no Stand by radio: first row is Shut down */
    power_poll(p,3|CIUKI_POWER_CAN_STANDBY); power_drain();
    index=desk_internal_open(&d,DESK_INTERNAL_SHUTDOWN); assert(index>=0); c=desk_content(&d.clients[index]);
    shell_click(c.x+SD_RADIO_X+10,c.y+SD_RADIO_Y+4); assert(d.sh.shutdown_sel==SD_STANDBY && !d.sh.want_standby);
    shell_click(c.x+c.w-10-3*81+6+10,c.y+c.h-33+10); assert(d.sh.want_standby==1);   /* OK */
    /* The Stand by sequence: query (denied), then query, suspend, STANDBY, resume. */
    power_call_count=0; power_w32_state=DESK_W32_PENDING;
    desk_power_policy_tick(&d);
    assert(!d.sh.want_standby && d.pbt.standby==DESK_STANDBY_QUERY && last_begin()->event==PP_PBT_QUERYSUSPEND && last_begin()->lparam==1);
    power_w32_state=DESK_W32_VETOED; desk_power_policy_tick(&d);
    assert(d.pbt.standby==DESK_STANDBY_IDLE && !power_standbys && power_cancels==1); power_drain();
    assert(begins(PP_PBT_QUERYSUSPENDFAILED)==1);
    power_call_count=0; d.sh.want_standby=2; power_w32_state=DESK_W32_PENDING; desk_power_policy_tick(&d);
    assert(last_begin()->event==PP_PBT_QUERYSUSPEND && !last_begin()->lparam);
    desk_power_broadcast(&d,PP_PBT_POWERSTATUSCHANGE,0); /* must not overwrite query completion */
    d.now_ns+=DESK_POWER_QUERY_NS; desk_power_policy_tick(&d);
    assert(d.pbt.standby==DESK_STANDBY_QUERY); /* broker still processing a delivered query */
    power_w32_state=DESK_W32_ENDED; desk_power_policy_tick(&d); desk_power_policy_tick(&d);
    assert(d.pbt.standby==DESK_STANDBY_SUSPEND && last_begin()->event==PP_PBT_SUSPEND);
    power_drain();
    assert(power_standbys==1 && d.pbt.standby==DESK_STANDBY_IDLE && begins(PP_PBT_RESUMEAUTOMATIC)==1 && !begins(PP_PBT_RESUMESUSPEND));
    assert(!last_begin()->lparam && d.last_input_ns==d.now_ns-11000000ull);
    d.last_input_ns=d.now_ns+1;power_drain();assert(begins(PP_PBT_RESUMESUSPEND)==1);
    power_call_count=0; power_standby_result=-ENOTSUP; d.sh.want_standby=1; power_drain();
    assert(power_standbys==2 && begins(PP_PBT_RESUMESUSPEND)==1 && last_begin()->lparam==PP_PBTF_RESUMEFROMFAILURE);
    assert(d.pbt.standby_error==ENOTSUP && strstr(d.sh.notification.title,"Stand by failed"));
    power_standby_result=0;
    /* Without the qualification nothing stands by. */
    power_poll(p,3); d.sh.want_standby=1; power_call_count=0; power_drain(); assert(!power_call_count && !d.sh.want_standby);
    /* System standby after: Portable/Laptop on battery, 5 min without input. */
    d.sh.power_cfg.active=PP_PORTABLE; power_poll(t23(60,0),3|CIUKI_POWER_CAN_STANDBY); power_drain();
    d.last_input_ns=d.now_ns; d.now_ns+=299000000000ull; desk_power_policy_tick(&d); assert(d.pbt.standby==DESK_STANDBY_IDLE && !d.sh.want_standby);
    d.now_ns+=2000000000ull; d.v3_lease_state=1; desk_power_policy_tick(&d); assert(d.pbt.standby==DESK_STANDBY_IDLE);
    d.v3_lease_state=0; power_call_count=0; desk_power_policy_tick(&d); assert(d.pbt.standby==DESK_STANDBY_QUERY && begins(PP_PBT_QUERYSUSPEND)==1);
    power_drain();
    /* Status changes coalesce while a broadcast runs. */
    power_call_count=0; power_w32_state=DESK_W32_PENDING;
    desk_power_broadcast(&d,PP_PBT_POWERSTATUSCHANGE,0); desk_power_policy_tick(&d);
    desk_power_broadcast(&d,PP_PBT_POWERSTATUSCHANGE,0); desk_power_broadcast(&d,PP_PBT_POWERSTATUSCHANGE,0);
    assert(d.pbt.count==1); power_drain(); assert(begins(PP_PBT_POWERSTATUSCHANGE)==2);
    d.last_input_ns=d.now_ns;d.power_hibernate=power_hibernate_seam;power_hibernates=0;
    power_call_count=0;power_poll(p,3|CIUKI_POWER_CAN_STANDBY|CIUKI_POWER_CAN_HIBERNATE);power_drain();
    index=desk_internal_open(&d,DESK_INTERNAL_SHUTDOWN);assert(index>=0);
    /* fx-deskgreen: H&ibernate (0x17 = I); the form's &Help button owns H. Every
     * shown control has its own access key: a shared one only moves the focus. */
    assert(desk_shell_key(&d,0x17,1) && d.sh.shutdown_sel==SD_HIBERNATE);
    { const struct du_ui *su=d.sh.shutdown_ui; unsigned char seen[128]={0}; unsigned shown=0; assert(su);
      for(unsigned k=0;k<su->dialog.count;k++){ unsigned m=su->dialog.items[k].hidden ? 0 : du_mnemonic(su->dialog.items[k].text);
          if(m){ assert(m<128 && !seen[m]); seen[m]=1; shown++; } }
      assert(shown>=5 && seen['h'] && seen['i'] && seen['b'] && seen['s'] && seen['r']); }
    assert(desk_shell_key(&d,DU_KEY_ENTER,1) && d.sh.want_standby==3);
    power_drain();assert(power_hibernates==1 && d.pbt.standby==DESK_STANDBY_IDLE && begins(PP_PBT_QUERYSUSPEND)==1 && begins(PP_PBT_SUSPEND)==1);
    power_call_count=0;d.sh.want_standby=4;power_drain();assert(power_hibernates==2 && begins(PP_PBT_QUERYSUSPEND)==1);
    for(unsigned i=0;i<power_call_count;i++)if(power_calls[i].event==PP_PBT_QUERYSUSPEND)assert(!power_calls[i].lparam);
    d.sh.power_cfg.hibernate=0;index=desk_internal_open(&d,DESK_INTERNAL_SHUTDOWN);assert(index>=0);
    desk_shell_key(&d,0x17,1);assert(d.sh.shutdown_sel!=SD_HIBERNATE);desk_shell_key(&d,DU_KEY_ESC,1);
    cleanup();
    puts("PASS power policy desktop: meter tooltip and option, scheme and meter menus, alarms once per discharge with sound/message/action/Force, button and lid, APM sleep-request notice, Stand by button and sequence (query, deny, 20 s, suspend, resume, failure), idle standby, broadcast coalescing");
}
/* fx-sshfix round 2 (docs/design/ssh-admin.md 5.9): an administrator's
 * Stand by or Hibernate over SSH reaches this console desktop through the
 * kernel's system power request (call 73 SYSTEM CLAIM/DONE), whatever the
 * console's user and lock state: the desktop's own sequence runs with
 * PBT_APMQUERYSUSPEND lParam 0, the resume lock is armed whatever the
 * user's preference, the outcome is reported (slept, refused by a program,
 * the gate, the firmware, busy, unsupported); the same-user console bridge
 * runs the same code (serial 0, no report). */
#include "session_prefs.h"
#include "../../../apps/logon/logon_proto.h"
static struct ciuki_power_system sys_posted, sys_reports[16];
static int sys_pending; static unsigned sys_report_count;
static unsigned sys_notices[16], sys_notice_count, sys_lock_flags; static int sys_lock_error;
static int sys_power(struct desktop *desktop, struct ciuki_power_system *r)
{
    (void)desktop;
    if (r->op==CIUKI_POWER_SYSTEM_CLAIM) {
        if (!sys_pending) return -ENOENT;
        sys_pending=0; *r=sys_posted; r->state=CIUKI_POWER_SYSTEM_RUNNING; return 0;
    }
    assert(r->op==CIUKI_POWER_SYSTEM_DONE && sys_report_count<16);
    sys_reports[sys_report_count++]=*r; return 0;
}
static int sys_secure(struct desktop *desktop, unsigned notice, unsigned *flags)
{
    (void)desktop;
    if (sys_notice_count<16) sys_notices[sys_notice_count]=notice;
    sys_notice_count++;
    if (flags) *flags=sys_lock_flags;
    return sys_lock_error;
}
static void sys_post(uint32_t serial, uint32_t action)
{
    sys_posted=(struct ciuki_power_system){.version=1,.size=64,.op=CIUKI_POWER_SYSTEM_CLAIM,.action=action,.serial=serial,.requester_uid=1000};
    sys_pending=1;
}
static const struct ciuki_power_system *sys_last(void) { assert(sys_report_count); return &sys_reports[sys_report_count-1]; }
static int sys_gate_standby(void) { assert(d.sh.user_gate==2); power_standbys++; return 0; }
static void test_system_power(void)
{
    setup(800,600); desk_shell_enable(&d); d.now_ns=1000000000ull;
    d.w32_power=power_w32; d.power_standby=power_standby_seam; d.power_hibernate=power_hibernate_seam; d.power_cancel_standby=power_cancel_seam;
    d.power_system=sys_power; sys_report_count=0; sys_pending=0; power_standbys=0; power_hibernates=0; power_standby_result=0; power_cancels=0;
    const int caps=3|CIUKI_POWER_CAN_STANDBY|CIUKI_POWER_CAN_HIBERNATE;
    power_call_count=0; power_poll(t23(80,1),caps); power_drain();
    /* Nothing posted: the claim finds nothing (ENOENT), nothing changes. */
    desk_shell_power_system(&d); assert(!d.sh.want_standby && !sys_report_count && !d.pbt.remote);
    /* A LOGON session (its own user or another one; the kernel chose this
     * desktop because it is the console's) whose owner turned "prompt for
     * password on resume" off, already locked: claimed, lParam 0, the gate is
     * asked for anyway (LOCKED: no wait), slept, reported 0. */
    d.logon_session=1; d.session_secure=sys_secure; strcpy(d.sh.profile.name,"Bob");
    assert(!desk_secure_store(d.sh.cfg.extra,sizeof(d.sh.cfg.extra),DESK_SECURE_RESUME,0));
    sys_notice_count=0; sys_lock_flags=LGN_EVENT_LOCKED; sys_lock_error=0;
    sys_post(7,CIUKI_POWER_STANDBY); power_call_count=0;
    desk_shell_power_system(&d);
    assert(d.sh.want_standby==5 && d.pbt.remote && d.pbt.system_serial==7 && !sys_report_count);
    desk_shell_power_system(&d); assert(!sys_pending && d.sh.want_standby==5);   /* one request at a time */
    desk_power_policy_tick(&d);
    assert(d.pbt.standby==DESK_STANDBY_QUERY && last_begin()->event==PP_PBT_QUERYSUSPEND && !last_begin()->lparam);
    power_drain();
    assert(power_standbys==1 && sys_notice_count>=1 && sys_notices[0]==LGN_NOTICE_STANDBY);
    assert(sys_report_count==1 && sys_last()->serial==7 && !sys_last()->result && sys_last()->op==CIUKI_POWER_SYSTEM_DONE);
    assert(!d.pbt.remote && !d.pbt.system_serial && begins(PP_PBT_SUSPEND)==1 && begins(PP_PBT_RESUMEAUTOMATIC)==1);
    /* The console's own Stand by with the preference off: no gate (unchanged). */
    sys_notice_count=0; d.sh.want_standby=1; power_drain(); assert(power_standbys==2 && !sys_notice_count && sys_report_count==1);
    /* Unlocked at the console: the gate goes up first (LOGON's fence still
     * draining: Stand by waits), then the sleep. */
    sys_lock_flags=0; sys_post(8,CIUKI_POWER_STANDBY); desk_shell_power_system(&d);
    for (unsigned i=0;i<12;i++) { d.now_ns+=1000000ull; desk_power_policy_tick(&d); }
    assert(power_standbys==2 && sys_notice_count>=2 && sys_report_count==1);
    sys_lock_flags=LGN_EVENT_LOCKED; power_drain();
    assert(power_standbys==3 && sys_report_count==2 && sys_last()->serial==8 && !sys_last()->result);
    /* A blank owner: LOGON answers BLANK (no lock exists): the sleep goes on. */
    sys_lock_flags=LGN_EVENT_BLANK; sys_post(9,CIUKI_POWER_STANDBY); desk_shell_power_system(&d); power_drain();
    assert(power_standbys==4 && sys_last()->serial==9 && !sys_last()->result);
    /* LOGON cannot raise the gate: refused, nothing slept (fail closed). */
    sys_lock_flags=0; sys_lock_error=-EIO; sys_post(10,CIUKI_POWER_STANDBY); desk_shell_power_system(&d); power_drain();
    assert(power_standbys==4 && sys_last()->serial==10 && sys_last()->result==-EIO);
    sys_lock_error=0; sys_lock_flags=LGN_EVENT_LOCKED; d.sh.notification.active=0;
    /* A program refuses (PBT_APMQUERYSUSPEND denied): ECANCELED. */
    sys_post(11,CIUKI_POWER_STANDBY); power_call_count=0; power_w32_state=DESK_W32_PENDING;
    desk_shell_power_system(&d); desk_power_policy_tick(&d);
    power_w32_state=DESK_W32_VETOED; desk_power_policy_tick(&d);
    assert(sys_last()->serial==11 && sys_last()->result==-ECANCELED && power_standbys==4 && begins(PP_PBT_QUERYSUSPENDFAILED)<=1);
    power_drain();
    /* Hibernate: the console user's own "enable hibernation" does not
     * decide an administrator's request (the requester checked its own). */
    d.sh.power_cfg.hibernate=0; sys_post(12,CIUKI_POWER_HIBERNATE); power_call_count=0;
    desk_shell_power_system(&d); assert(d.sh.want_standby==6); power_drain();
    assert(power_hibernates==1 && sys_last()->serial==12 && !sys_last()->result);
    for (unsigned i=0;i<power_call_count;i++) if (power_calls[i].event==PP_PBT_QUERYSUSPEND) assert(!power_calls[i].lparam);
    d.sh.power_cfg.hibernate=1;
    /* The firmware sleep failed: its error. */
    power_standby_result=-EIO; sys_post(13,CIUKI_POWER_STANDBY); desk_shell_power_system(&d); power_drain();
    assert(sys_last()->serial==13 && sys_last()->result==-EIO); power_standby_result=0; d.sh.notification.active=0;
    /* Busy (the console's own sequence is due): EBUSY at once. */
    d.sh.want_standby=1; unsigned n=sys_report_count; sys_post(14,CIUKI_POWER_STANDBY); desk_shell_power_system(&d);
    assert(sys_report_count==n+1 && sys_last()->serial==14 && sys_last()->result==-EBUSY && d.sh.want_standby==1 && !d.pbt.remote);
    power_drain();
    /* Not available on this computer: ENOTSUP at once. */
    power_poll(t23(80,1),3); power_drain();
    sys_post(15,CIUKI_POWER_HIBERNATE); desk_shell_power_system(&d); assert(sys_last()->serial==15 && sys_last()->result==-ENOTSUP);
    sys_post(16,CIUKI_POWER_STANDBY); desk_shell_power_system(&d); assert(sys_last()->serial==16 && sys_last()->result==-ENOTSUP);
    power_poll(t23(80,1),caps); power_drain();
    /* The same-user console bridge: the same entry and sequence, no report. */
    n=sys_report_count; int slept=power_standbys;
    assert(!desk_shell_remote_sleep(&d,0,0,0) && d.sh.want_standby==5 && d.pbt.remote && !d.pbt.system_serial && !d.pbt.forced);
    assert(desk_shell_remote_sleep(&d,1,0,0)==-EBUSY);
    power_drain(); assert(power_standbys==slept+1 && sys_report_count==n && !d.pbt.remote);
    /* fx-sshfix round 3: SHUTDOWN /H /F (the request's CIUKI_POWER_SYSTEM_FORCE):
     * no PBT_APMQUERYSUSPEND, so a program that would refuse cannot; every
     * program gets PBT_APMSUSPEND, then the same resume lock, sleep and report. */
    sys_post(18,CIUKI_POWER_HIBERNATE); sys_posted.flags=CIUKI_POWER_SYSTEM_FORCE; power_call_count=0; sys_notice_count=0;
    unsigned hibernated=power_hibernates;
    desk_shell_power_system(&d); assert(d.sh.want_standby==6 && d.pbt.remote && d.pbt.forced && d.pbt.system_serial==18);
    power_w32_state=DESK_W32_VETOED;   /* a program that would veto a query */
    desk_power_policy_tick(&d); assert(d.pbt.standby==DESK_STANDBY_SUSPEND && last_begin()->event==PP_PBT_SUSPEND);
    power_drain();
    assert(!begins(PP_PBT_QUERYSUSPEND) && !begins(PP_PBT_QUERYSUSPENDFAILED) && begins(PP_PBT_SUSPEND)==1 && begins(PP_PBT_RESUMEAUTOMATIC)==1);
    assert(power_hibernates==hibernated+1 && sys_last()->serial==18 && !sys_last()->result && !d.pbt.forced && !d.pbt.remote);
    assert(sys_notice_count>=1 && sys_notices[0]==LGN_NOTICE_STANDBY);   /* the resume lock as without /F */
    /* The same-user bridge's FORCE: the same; the next request is not forced. */
    power_call_count=0; int before=power_standbys;
    assert(!desk_shell_remote_sleep(&d,0,0,1) && d.pbt.forced); power_drain();
    assert(power_standbys==before+1 && !begins(PP_PBT_QUERYSUSPEND) && begins(PP_PBT_SUSPEND)==1 && !d.pbt.forced);
    power_call_count=0; sys_post(19,CIUKI_POWER_STANDBY); desk_shell_power_system(&d); assert(!d.pbt.forced); power_drain();
    assert(begins(PP_PBT_QUERYSUSPEND)==1 && sys_last()->serial==19 && !sys_last()->result && power_standbys==before+2);
    slept=power_standbys-1;   /* the interim case below counts from here */
    /* fx-sshfix round 3: EVENTS.settings moved (power.cfg saved by an
     * administrator elsewhere): desktop.c re-reads the machine's settings. */
    d.sh.want_power_machine=0; power_poll(t23(80,1),caps); assert(!d.sh.want_power_machine);
    power_ev.settings++; power_poll(t23(80,1),caps); assert(d.sh.want_power_machine);
    d.sh.want_power_machine=0; power_poll(t23(80,1),caps); assert(!d.sh.want_power_machine); power_drain();
    /* The interim desktop of an image without LOGON (a named profile): its
     * G32 gate is up before the sleep whatever "power_password" (the monitor
     * is off here, so no frame is painted: this fixture has no scanout). */
    d.logon_session=0; d.session_secure=NULL; d.sh.power_cfg.password=0; strcpy(d.sh.profile.name,"Alice"); d.monitor_off=1;
    d.power_standby=sys_gate_standby; sys_post(17,CIUKI_POWER_STANDBY); desk_shell_power_system(&d); power_drain();
    assert(power_standbys==slept+2 && sys_last()->serial==17 && !sys_last()->result && d.sh.user_gate==2);
    { struct users_view v={.authenticated=1}; desk_logon_result(&d,&v,0); }
    d.power_standby=power_standby_seam; d.sh.profile.name[0]=0; d.monitor_off=0;
    /* A kernel without the operation (EINVAL): nothing. */
    d.power_system=NULL; desk_shell_power_system(&d); assert(!d.sh.want_standby);
    cleanup();
    puts("PASS fx-sshfix round 2 desktop system power request: claimed in any console state, lParam 0, resume lock whatever the preference (locked, unlocking, blank owner, gate failure), outcome reported (slept, refused, hibernate, firmware error, busy, unsupported), bridge on the same code, interim G32 gate");
    puts("PASS fx-sshfix round 3 desktop forced sleep and machine settings: /F skips PBT_APMQUERYSUSPEND (PBT_APMSUSPEND only, a veto has no effect) for the system request and the bridge, EVENTS.settings asks for power.cfg again");
}
static void test_native_power(void)
{
    setup(640,480); desk_shell_enable(&d); d.now_ns=1000000000ull;
    int a=client(70,71,100,100,0), b=client(72,73,100,100,0);
    d.clients[a].version=d.clients[b].version=2;
    struct ciuki_message msg; struct desk_packet packet;
    request(&msg,DESK_POWER_REPLY,12); msg.data[0]=2; desk_put32(msg.data+8,1);
    assert(desk_parse(&msg,1,NULL,&packet) && !desk_parse(&msg,0,NULL,&packet));
    desk_receive(&d,a,&msg); desk_receive(&d,b,&msg);
    assert(d.clients[a].power_aware && d.clients[b].power_aware);
    desk_power_broadcast(&d,PP_PBT_QUERYSUSPEND,1); desk_power_policy_tick(&d);
    uint32_t serial=d.pbt.serial; assert(d.clients[a].power_pending==1 && d.clients[b].power_pending==1);
    desk_power_reply(&d,a,serial,2); d.now_ns+=DESK_POWER_QUERY_NS;
    desk_power_policy_tick(&d); assert(d.pbt.running && d.clients[a].power_pending==2 && !d.clients[b].power_pending);
    desk_power_reply(&d,a,serial-1,0); assert(!d.pbt.denied);
    desk_power_reply(&d,a,serial,0); desk_power_policy_tick(&d); assert(d.pbt.denied && !d.pbt.running);
    desk_power_broadcast(&d,PP_PBT_QUERYSUSPENDFAILED,0); desk_power_policy_tick(&d);
    assert(!d.clients[a].power_pending && d.clients[b].power_pending); /* only the program that agreed */
    desk_power_reply(&d,b,d.pbt.serial,1); desk_power_policy_tick(&d);
    desk_power_broadcast(&d,PP_PBT_POWERSTATUSCHANGE,0); desk_power_policy_tick(&d);
    assert(d.clients[a].power_pending && d.clients[b].power_pending);
    desk_power_reply(&d,a,d.pbt.serial,1); desk_power_reply(&d,b,d.pbt.serial,1); desk_power_policy_tick(&d);
    request(&msg,DESK_POWER_EVENT,16); msg.data[0]=2;desk_put32(msg.data+4,1);
    assert(desk_parse(&msg,0,NULL,&packet) && !desk_parse(&msg,1,NULL,&packet));
    msg.fd_count=1;msg.fds[0]=1;assert(!desk_parse(&msg,0,NULL,&packet));
    cleanup(); puts("PASS G11B native power: opt-in, query/veto, handler delivery, late reply isolation, agreement-only failure, status notices, strict wire validation");
}
struct folder_publish_test { int client, stop, chunks; };
static int folder_publish_queue(void *ctx,const struct ciuki_message *msg)
{
    struct folder_publish_test *t=ctx;
    struct ciuki_message m=*msg; struct desk_packet p;
    assert(desk_parse(&m,1,NULL,&p) && (p.opcode==DESK_FOLDER_PATH || p.opcode==DESK_FOLDER_OPEN));
    assert(!desk_parse(&m,0,NULL,&p));
    m.sender_pid=42; desk_receive(&d,t->client,&m); t->chunks++;
    return t->stop && t->chunks==t->stop ? -EAGAIN : 0;
}
static char folder_launched[FM_PATH];
static int folder_launches, folder_launch_mode;
static struct desk_launch_request folder_launch_request;
static int folder_launch(struct desktop *desktop,const struct desk_program *program)
{
    assert(!strcmp(program->name,"files") && desktop->launch_arg);
    strcpy(folder_launched,desktop->launch_arg); folder_launches++; folder_launch_request=desktop->launch_request;
    if (folder_launch_mode==1) { errno=EACCES; return -1; }
    if (folder_launch_mode==2) { desktop->launch_deferred=1; return 0; }
    return 701;
}
/* fx-filesresident (docs/design/files-explorer-performance.md round 7): the desktop's end of the resident Files' host
 * connection (send only, no client slot) and of its spare window channels count against the descriptor budget; the
 * resident process's exit closes them and the session forgets it. */
static void test_files_host(void)
{
    setup(1024,768); desk_shell_enable(&d);
    int base=desk_client_descriptors(&d);
    fake_channel(90); d.files_host_on=1; d.files_host_fd=90; d.files_host_pid=77; d.files_host_env=0x1234;
    for (unsigned k=0;k<DESK_FILES_SPARES;k++) { fake_channel(100+(int)k); d.files_spare[k]=100+(int)k; d.files_spare_free|=1u<<k; }
    assert(desk_client_descriptors(&d)==base+1+(int)DESK_FILES_SPARES);
    /* A spare taken by a routed window: its slot counts it now. */
    d.files_spare_free&=~1u; int w=desk_add_client(&d,100); assert(w>=0);
    assert(desk_client_descriptors(&d)==base+1+(int)DESK_FILES_SPARES);
    desk_drop_client(&d,w);
    /* Another process's exit changes nothing. */
    desk_child_exited(&d,78,0);
    assert(d.files_host_on && d.files_host_pid==77);
    /* The resident process's exit: the host connection and every unused spare close. */
    unsigned closed=fake_closed;
    desk_child_exited(&d,77,0);
    assert(!d.files_host_on && !d.files_host_pid && !d.files_spare_free);
    assert(fake_closed==closed+1+(DESK_FILES_SPARES-1));
    assert(desk_client_descriptors(&d)==base);
    cleanup();
    puts("PASS fx-filesresident host connection: send-only end and spares in the descriptor budget, closed when the resident process exits");
}
static void test_folder_windows(void)
{
    setup(1024,768); desk_shell_enable(&d);
    const char *paths[]={"", "/", "/Documents", "/Documents/Child", "/Documents/Child/Grandchild",
                         "/Documents2", "/Documents/Child", "/Other"};
    int indices[8]; struct ciuki_message m,bad; struct desk_packet packet;
    for (int k=0;k<8;k++) {
        fake_channel(10+k); int i=indices[k]=desk_add_client(&d,10+k); assert(i>=0);
        request(&m,DESK_HELLO,4); m.data[0]=DESK_SHELL_VERSION; desk_receive(&d,i,&m);
        fake_surface(30+k,120,80,0x123456); create_message(&m,30+k,120,80); m.data[0]=DESK_SHELL_VERSION; desk_receive(&d,i,&m);
        d.clients[i].program=DESK_APP_FILES;
        struct folder_publish_test t={.client=i};
        assert(!files_folder_publish(paths[k],1,folder_publish_queue,&t));
        assert(d.clients[i].folder_valid && !strcmp(d.clients[i].folder_path,paths[k]));
    }
    int i=indices[7]; struct folder_publish_test t={.client=i,.stop=1};
    char longpath[FM_PATH]; memset(longpath,'a',sizeof(longpath)-1); longpath[0]='/'; longpath[sizeof(longpath)-1]=0;
    for (unsigned k=15;k<sizeof(longpath)-1;k+=16) longpath[k]='/';
    /* Split one UTF-8 sequence across the wire chunk boundary. */
    longpath[159]=(char)0xc3; longpath[160]=(char)0xa9;
    assert(files_folder_publish(longpath,1,folder_publish_queue,&t)==-EAGAIN && !d.clients[i].folder_valid);
    t.stop=0; t.chunks=0;
    assert(!files_folder_publish(longpath,1,folder_publish_queue,&t) && t.chunks==7);
    assert(d.clients[i].folder_valid && !strcmp(d.clients[i].folder_path,longpath));
    /* Incomplete, out-of-order, noncanonical and non-Files publication. */
    request(&m,DESK_FOLDER_PATH,17); m.data[0]=DESK_SHELL_VERSION;
    desk_put32(m.data+4,1); desk_put32(m.data+8,2); desk_put32(m.data+12,1); m.data[16]='x';
    desk_receive(&d,i,&m); assert(!d.clients[i].folder_valid);
    bad=m; desk_put32(bad.data+4,3); assert(!desk_parse(&bad,1,NULL,&packet));
    bad=m; bad.fd_count=1; bad.fds[0]=99; assert(!desk_parse(&bad,1,NULL,&packet));
    bad=m; bad.data[0]=DESK_VERSION; assert(!desk_parse(&bad,1,NULL,&packet));
    bad=m; bad.data[16]=0; assert(!desk_parse(&bad,1,NULL,&packet));
    assert(!files_folder_publish("/Documents//Child",1,folder_publish_queue,&t) && !d.clients[i].folder_valid);
    assert(!files_folder_publish(FM_RECYCLE,1,folder_publish_queue,&t) && !d.clients[i].folder_valid);
    d.clients[i].program=DESK_APP_NOTE;
    assert(!files_folder_publish("/Documents",1,folder_publish_queue,&t) && !d.clients[i].folder_valid);
    d.clients[i].program=DESK_APP_FILES;
    assert(!files_folder_publish("/Other",1,folder_publish_queue,&t));
    assert(!files_folder_publish("/Other/\n",1,folder_publish_queue,&t) && !d.clients[i].folder_valid);
    assert(files_folder_send("/Other/\n",DESK_FOLDER_OPEN,122,folder_publish_queue,&t)==-EINVAL);
    assert(!files_folder_publish("/Other",1,folder_publish_queue,&t));
    assert(!files_folder_publish("",0,folder_publish_queue,&t) && !d.clients[i].folder_valid);
    /* New-window opening bypasses the old LAUNCH's 160-byte argument limit,
     * retaining the source identity and the normal immediate/deferred reply. */
    assert(!files_folder_publish("/Other",1,folder_publish_queue,&t));
    strcpy(d.programs[0].name,"files"); strcpy(d.programs[0].path,"/Programs/files"); d.program_count=1; d.launch=folder_launch;
    for (int mode=0;mode<3;mode++) {
        folder_launch_mode=mode;
        assert(!files_folder_send(longpath,DESK_FOLDER_OPEN,123u+(unsigned)mode,folder_publish_queue,&t));
        assert(folder_launches==mode+1 && !strcmp(folder_launched,longpath));
        assert(d.clients[i].folder_valid && !strcmp(d.clients[i].folder_path,"/Other"));
        if (mode==2) desk_launch_completed(&d,&folder_launch_request,"files",-ENOENT);
        assert(terminal_result(i)==(mode==0 ? 701 : mode==1 ? -EACCES : -ENOENT));
    }
    assert(!files_folder_send("/Documents//Child",DESK_FOLDER_OPEN,126,folder_publish_queue,&t));
    assert(terminal_result(i)==-EINVAL && folder_launches==3 && d.clients[i].folder_valid);
    d.power.state=1;
    assert(!files_folder_send("/Documents",DESK_FOLDER_OPEN,127,folder_publish_queue,&t));
    assert(terminal_result(i)==-EBUSY && folder_launches==3); d.power.state=0;
    bad=m; bad.data[1]=DESK_FOLDER_OPEN; desk_put32(bad.data+12,0); assert(!desk_parse(&bad,1,NULL,&packet));
    /* Search and Bin views clear identity rather than joining the ancestors. */
    assert(!files_folder_publish("",0,folder_publish_queue,&t));
    /* A plain caption close affects only its window. */
    i=indices[6]; desk_focus(&d,i); struct desk_box box=desk_close_box(&d.clients[i]);
    pointer(box.x+box.w/2,box.y+box.h/2); event(CIUKI_INPUT_BUTTON,1,1,0); event(CIUKI_INPUT_BUTTON,1,0,0);
    assert(d.clients[i].closing && !d.clients[indices[2]].closing);
    d.clients[i].closing=0;
    /* Shift+caption-close crosses only actual path boundaries. */
    i=indices[3]; desk_focus(&d,i); box=desk_close_box(&d.clients[i]);
    event(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,1,0); pointer(box.x+box.w/2,box.y+box.h/2);
    event(CIUKI_INPUT_BUTTON,1,1,0); event(CIUKI_INPUT_BUTTON,1,0,0); event(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,0,0);
    for (int k=0;k<8;k++) assert(d.clients[indices[k]].closing==(k<4));
    /* Normal deferred/declined acknowledgements remain authoritative. */
    request(&m,DESK_CLOSE_ACK,8); m.data[0]=DESK_SHELL_VERSION; desk_put32(m.data+4,DESK_CLOSE_LATER);
    desk_receive(&d,indices[2],&m); assert(d.clients[indices[2]].close_later);
    desk_put32(m.data+4,DESK_CLOSE_DECLINED); desk_receive(&d,indices[2],&m); assert(!d.clients[indices[2]].closing);
    for (int k=0;k<8;k++) d.clients[indices[k]].closing=0;
    t.client=indices[3]; assert(!files_folder_publish("/mnt/e/Folder",1,folder_publish_queue,&t));
    t.client=indices[2]; assert(!files_folder_publish("/mnt/e",1,folder_publish_queue,&t));
    desk_close_folder_parents(&d,indices[3]);
    assert(d.clients[indices[0]].closing && d.clients[indices[2]].closing && d.clients[indices[3]].closing);
    assert(!d.clients[indices[1]].closing); /* C:\ is not a parent of E:\Folder. */
    /* Closing an active DUN relay hides its owned status window. Opening
     * the connection folder restores this window, without a second modem
     * owner or a process/session disconnect. */
    i=indices[6];t.client=i;assert(!files_folder_publish(DESK_DIALUP_FOLDER,1,folder_publish_queue,&t));
    d.clients[i].closing=1;desk_put32(m.data+4,DESK_CLOSE_LATER);desk_receive(&d,i,&m);
    assert(d.clients[i].minimized && !d.clients[i].closing && !d.clients[i].close_later);
    uint32_t relay_pid=d.clients[i].pid;assert(desk_task_launch(&d,"files","dialup:")==(int)relay_pid);
    assert(!d.clients[i].minimized && d.focus==i);
    cleanup(); puts("PASS fx-select folder windows: bounded full-length UTF-8 publication/retry/authorization, plain and Shift caption closes, strict ancestors, close deferral/cancellation");
}

static void test_web_desktop_layer(void)
{
    setup(640,480);desk_shell_enable(&d);d.sh.cfg.desktop_icons=0;
    unsigned n=640*480;uint32_t *pixels=calloc(n,4),*reference=calloc(n,4);assert(pixels && reference);d.pixels=pixels;
    int web=client(10,11,100,80,0x123456),normal=client(12,13,100,80,0xabcdef);
    struct desk_client *c=&d.clients[web];c->version=DESK_V3_VERSION;c->v3_style=DESK_V3_POPUP|DESK_V3_DESKTOP;c->web_slot=1;
    c->frame=(struct desk_box){200,160,100,80};c->order=1000;
    desk_move(&d,normal,200,160);
    assert(!desk_task_visible(c) && desk_task_visible(&d.clients[normal]));
    assert(desk_hit(&d,220,200)==normal); /* normal is above Web despite older order */
    equivalent(reference,n);assert(d.pixels[200*640+220]==0xabcdef);
    desk_move(&d,normal,400,260);equivalent(reference,n);
    assert(d.pixels[200*640+220]==0x123456 && desk_hit(&d,220,200)==web);
    d.sh.user_gate=1;assert(!desk_web_paint(&d,(struct desk_box){200,160,100,80}));d.sh.user_gate=0;
    cleanup();free(reference);free(pixels);
    puts("PASS Web desktop: under ordinary windows, no task button, live exposure repaint, page hit, trusted gate");
}

#include "control_audio_completion_test.h"

/* ---- fx-powerdisp (docs/design/power-display.md): the tray gauge, the
 * battery flyout with its brightness slider, the brightness OSD and the
 * per-source policy on the production shell, both themes, EN and IT,
 * 800x600 and 1024x768. POWERDISP_FRAMES=<dir> writes the frames as PPM. */
static struct ciuki_backlight pd_backlight(uint32_t method, uint32_t flags, uint32_t levels, uint32_t current, uint32_t changes)
{
    struct ciuki_backlight b={.version=CIUKI_BACKLIGHT_VERSION,.size=sizeof(b),.method=method,.flags=flags,.levels=levels,
        .current=current,.requested=CIUKI_POWER_UNKNOWN,.ac_level=CIUKI_POWER_UNKNOWN,.battery_level=CIUKI_POWER_UNKNOWN,
        .percent=CIUKI_POWER_UNKNOWN,.changes=changes};
    return b;
}
static unsigned pd_count(uint32_t *pixels, unsigned width, struct desk_box b, uint32_t colour)
{
    unsigned n=0;
    for (int y=b.y;y<b.y+b.h;y++) for (int x=b.x;x<b.x+b.w;x++) n+=(pixels[(unsigned)y*width+(unsigned)x]&0xffffffu)==(colour&0xffffffu);
    return n;
}
static void pd_dump(const char *tag, uint32_t *pixels, unsigned width, struct desk_box b)
{
    const char *dir=getenv("POWERDISP_FRAMES"); if (!dir || !b.w || !b.h) return;
    char path[512]; snprintf(path,sizeof(path),"%s/%s.ppm",dir,tag);
    FILE *f=fopen(path,"wb"); assert(f);
    fprintf(f,"P6\n%d %d\n255\n",b.w,b.h);
    for (int y=b.y;y<b.y+b.h;y++) for (int x=b.x;x<b.x+b.w;x++) {
        uint32_t v=pixels[(unsigned)y*width+(unsigned)x]; unsigned char rgb[3]={(unsigned char)(v>>16),(unsigned char)(v>>8),(unsigned char)v};
        assert(fwrite(rgb,1,3,f)==3);
    }
    assert(!fclose(f));
}
static void pd_click(int x, int y) { d.mouse_x=x; d.mouse_y=y; desk_shell_motion(&d); desk_shell_button(&d,CIUKI_BUTTON_LEFT,1); desk_shell_button(&d,CIUKI_BUTTON_LEFT,0); }
static void test_powerdisp_case(unsigned w, unsigned h, const char *theme, const char *lang)
{
    char tag[96]; snprintf(tag,sizeof(tag),"%ux%u-%s-%s",w,h,!strcmp(theme,"Ciuki Blue") ? "ciukiblue" : "platinum",lang);
    setup(w,h); desk_shell_enable(&d); assert(!desk_theme_use(theme));
    uint32_t *pixels=calloc((size_t)w*h,4); assert(pixels); d.pixels=pixels;
    /* Two bays: main battery discharging, UltraBay empty (fx-18's T23). The
     * alarms are off here (their windows are G11's test); the gauge then uses
     * Windows 98's default levels, 10 % and 3 %. */
    d.sh.power_cfg.low.enabled=d.sh.power_cfg.critical.enabled=0;
    power_poll(t23(62,0),3);
    struct ciuki_backlight b=pd_backlight(CIUKI_BACKLIGHT_ACPI,CIUKI_BACKLIGHT_CAN_SET|CIUKI_BACKLIGHT_HOTKEYS,8,4,0);
    desk_shell_backlight_update(&d,&b); assert(!d.sh.want_backlight);   /* nothing stored: nothing applied */
    struct desk_box bi=desk_shell_tray_icon_box(&d,SH_TRAY_POWER);
    assert(!desk_redraw(&d));
    struct desk_theme role; const struct desk_theme *saved=desk_theme_bar(&role); uint32_t accent=desk_theme->accent, ink=desk_theme->topbar_text; desk_theme=saved;
    assert(pd_count(pixels,w,bi,accent)>=10 && pd_count(pixels,w,bi,ink)>=20);    /* charge and body */
    assert(!pd_count(pixels,w,bi,0xffd84au));                                       /* no bolt on battery */
    char name[128]; snprintf(name,sizeof(name),"tray-%s-discharging",tag); pd_dump(name,pixels,w,(struct desk_box){bi.x-24,0,48,32});
    power_poll(t23(9,0),3); assert(!desk_redraw(&d)); assert(pd_count(pixels,w,bi,0xe8a317u)>=2);   /* low alarm level: amber */
    power_poll(t23(2,0),3); assert(!desk_redraw(&d)); assert(pd_count(pixels,w,bi,0xd02a2au)>=1);  /* critical: red */
    d.sh.want_power=0;
    power_poll(t23(55,1),3); assert(!desk_redraw(&d));
    assert(pd_count(pixels,w,bi,0xffd84au)>=5);                                      /* charging bolt */
    snprintf(name,sizeof(name),"tray-%s-charging",tag); pd_dump(name,pixels,w,(struct desk_box){bi.x-24,0,48,32});
    /* The flyout: every battery, source, scheme, brightness, links; nothing clipped. */
    power_poll(t23(62,0),3);
    pd_click(bi.x+4,bi.y+4);
    struct desk_box parts[5]; desk_shell_power_flyout_parts(&d,parts);
    assert(d.sh.power_open && parts[0].w>=240 && parts[0].w<440 && parts[2].w && parts[3].w && parts[4].w);
    assert(parts[0].x>=0 && parts[0].x+parts[0].w<=(int)w && parts[0].y>=0 && parts[0].y+parts[0].h<=(int)h);
    for (int k=1;k<5;k++) assert(parts[k].x>=parts[0].x && parts[k].x+parts[k].w<=parts[0].x+parts[0].w &&
                                 parts[k].y>=parts[0].y && parts[k].y+parts[k].h<=parts[0].y+parts[0].h);
    assert(parts[3].x+parts[3].w+8<parts[4].x);                                      /* the links do not touch */
    assert(!desk_redraw(&d));
    snprintf(name,sizeof(name),"flyout-%s",tag); pd_dump(name,pixels,w,(struct desk_box){parts[0].x-6,parts[0].y-6,parts[0].w+12,parts[0].h+12});
    if (!strcmp(lang,"en") && w==800) {
        /* Slider: the right end asks for the top level; the release stores it for the battery. */
        d.sh.want_save=0;
        d.mouse_x=parts[2].x+parts[2].w-1; d.mouse_y=parts[2].y+parts[2].h/2; desk_shell_button(&d,CIUKI_BUTTON_LEFT,1);
        assert(d.sh.brightness_drag && d.sh.want_backlight==8 && d.sh.brightness_pick==8);
        d.mouse_x=parts[2].x+4; desk_shell_motion(&d); assert(d.sh.want_backlight==1);
        desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
        assert(!d.sh.brightness_drag && d.sh.want_save && strstr(d.sh.cfg.extra,"power_brightness_dc=0\n") && !strstr(d.sh.cfg.extra,"power_brightness_ac"));
        /* The method answered: the pick yields to the record. */
        d.sh.want_backlight=0; b.current=0; desk_shell_backlight_update(&d,&b); assert(!d.sh.brightness_pick);
        /* Keys while the flyout is open. */
        assert(desk_shell_key(&d,DU_KEY_RIGHT,1) && d.sh.want_backlight==2);
        d.sh.want_backlight=0; b.current=1; desk_shell_backlight_update(&d,&b);
        /* fx-deskurgent: the slider's whole keyboard; the writes are the Fn keys' (want_backlight = level + 1). */
        d.sh.want_backlight=0; b.current=3; desk_shell_backlight_update(&d,&b);
        assert(desk_shell_key(&d,DU_KEY_UP,1) && d.sh.want_backlight==5);
        assert(desk_shell_key(&d,DU_KEY_DOWN,1) && d.sh.want_backlight==4);
        assert(desk_shell_key(&d,DU_KEY_HOME,1) && d.sh.want_backlight==1);
        assert(desk_shell_key(&d,DU_KEY_LEFT,1) && d.sh.want_backlight==1 && d.sh.brightness_pick==1);   /* clamped at the bottom */
        assert(desk_shell_key(&d,DU_KEY_END,1) && d.sh.want_backlight==8);
        assert(desk_shell_key(&d,DU_KEY_RIGHT,1) && d.sh.want_backlight==8);                              /* clamped at the top */
        assert(desk_shell_key(&d,DU_KEY_PGDN,1) && d.sh.want_backlight==7 && desk_shell_key(&d,DU_KEY_PGUP,1) && d.sh.want_backlight==8);
        assert(desk_shell_key(&d,DU_KEY_UP,0) && d.sh.want_backlight==8);                                 /* a release changes nothing */
        assert(desk_shell_key(&d,DU_KEY_HOME,1) && d.sh.want_backlight==1 && desk_shell_key(&d,DU_KEY_RIGHT,1) && d.sh.want_backlight==2);   /* the stored battery level the next checks expect */
        d.sh.want_backlight=0; b.current=1; desk_shell_backlight_update(&d,&b);
        /* Unplugged -> AC: the AC level is none, so nothing; back on battery: the stored battery level. */
        d.sh.power_cfg.brightness[PP_AC]=100; power_poll(t23(62,1),3); desk_shell_backlight_update(&d,&b); assert(d.sh.want_backlight==8);
        d.sh.want_backlight=0; b.current=7; power_poll(t23(62,0),3); desk_shell_backlight_update(&d,&b); assert(d.sh.want_backlight==2);
        d.sh.want_backlight=0; b.current=1;
        /* After a resume the current source's level is set again. */
        power_ev.resumes++; power_poll(t23(62,0),3); b.current=5; desk_shell_backlight_update(&d,&b); assert(d.sh.want_backlight==2);
        d.sh.want_backlight=0; b.current=1; desk_shell_backlight_update(&d,&b);
        /* Escape closes; a click outside closes. */
        assert(desk_shell_key(&d,DU_KEY_ESC,1) && !d.sh.power_open);
        pd_click(bi.x+4,bi.y+4); assert(d.sh.power_open); pd_click(10,(int)h/2); assert(!d.sh.power_open);
        pd_click(bi.x+4,bi.y+4); pd_click(bi.x+4,bi.y+4); assert(!d.sh.power_open);    /* the icon toggles */
        /* Read-only (ThinkPad NVRAM): no slider; NONE: no brightness section. */
        struct ciuki_backlight ro=pd_backlight(CIUKI_BACKLIGHT_THINKPAD,CIUKI_BACKLIGHT_HOTKEYS,8,5,0);
        desk_shell_backlight_update(&d,&ro); pd_click(bi.x+4,bi.y+4); desk_shell_power_flyout_parts(&d,parts);
        int read_only_h=parts[0].h; assert(d.sh.power_open && !parts[2].w);
        assert(!desk_redraw(&d)); pd_dump("flyout-readonly",pixels,w,(struct desk_box){parts[0].x-6,parts[0].y-6,parts[0].w+12,parts[0].h+12});
        struct ciuki_backlight none=pd_backlight(CIUKI_BACKLIGHT_NONE,0,0,CIUKI_POWER_UNKNOWN,0);
        desk_shell_backlight_update(&d,&none); desk_shell_power_flyout_parts(&d,parts);
        assert(!parts[2].w && parts[0].h<read_only_h);
        assert(desk_shell_key(&d,DU_KEY_LEFT,1) && !d.sh.want_backlight);
        desk_shell_key(&d,DU_KEY_ESC,1);
        /* Fn keys: the read-only level changes -> OSD, two seconds, never under a lease. */
        desk_shell_backlight_update(&d,&ro);                                        /* the method again: primed, no OSD */
        assert(!desk_shell_osd_box(&d).w);
        ro.changes=1; ro.current=6; desk_shell_backlight_update(&d,&ro);
        struct desk_box osd=desk_shell_osd_box(&d); assert(osd.w && desk_shell_osd_deadline(&d));
        assert(!desk_redraw(&d)); assert(pd_count(pixels,w,osd,accent)>=7*10);
        pd_dump("osd-readonly",pixels,w,(struct desk_box){osd.x-6,osd.y-6,osd.w+12,osd.h+12});
        d.now_ns+=2100000000ull; desk_shell_tick(&d); assert(!desk_shell_osd_box(&d).w && !desk_shell_osd_deadline(&d));
        d.v3_lease_state=1; ro.changes=2; desk_shell_backlight_update(&d,&ro); assert(!desk_shell_osd_box(&d).w); d.v3_lease_state=0;
        d.monitor_off=1; ro.changes=3; desk_shell_backlight_update(&d,&ro); assert(!desk_shell_osd_box(&d).w); d.monitor_off=0;
        /* An ACPI method's key change stores the level for the source. */
        b.changes=1; b.current=3; desk_shell_backlight_update(&d,&b); desk_shell_backlight_update(&d,&b);
        b.changes=2; b.current=6; desk_shell_backlight_update(&d,&b);
        assert(desk_shell_osd_box(&d).w && d.sh.power_cfg.brightness[PP_BATTERY]==86 && strstr(d.sh.cfg.extra,"power_brightness_dc=86\n"));
        /* Battery removed on AC: the meter stays (plug, empty body); meter off closes the flyout. */
        struct ciuki_power_status empty=t23(0,1); empty.batteries[0].present=0;
        power_poll(empty,3); assert(desk_shell_tray_icon_box(&d,SH_TRAY_POWER).w==16);
        char tip[256]; d.sh.tooltip=6; desk_shell_tooltip_text(&d,tip,sizeof(tip)); d.sh.tooltip=0;
        assert(!strncmp(tip,"AC power, no battery installed",30));
        pd_click(bi.x+4,bi.y+4); assert(d.sh.power_open);
        snprintf(d.sh.cfg.extra,sizeof(d.sh.cfg.extra),"power_meter=0\n"); desk_shell_power_config(&d);
        assert(!d.sh.power_open && !desk_shell_tray_icon_box(&d,SH_TRAY_POWER).w);
        d.sh.cfg.extra[0]=0; desk_shell_power_config(&d);
    } else {
        /* The OSD in every theme, size and language. */
        b.changes=1; b.current=5; desk_shell_backlight_update(&d,&b);
        struct desk_box osd=desk_shell_osd_box(&d); assert(osd.w && osd.x>0 && osd.x+osd.w<(int)w);
        assert(!desk_redraw(&d)); assert(pd_count(pixels,w,osd,accent)>=6*10);
        snprintf(name,sizeof(name),"osd-%s",tag); pd_dump(name,pixels,w,(struct desk_box){osd.x-6,osd.y-6,osd.w+12,osd.h+12});
    }
    d.pixels=NULL; free(pixels); cleanup();
}
/* fx-powerdisp: the active scheme's Turn off monitor reaches DPMS (power-policy.md item 6). */
static unsigned pd_monitor_calls;
static int pd_monitor(int state) { assert(state==2); pd_monitor_calls++; return 0; }
static void test_scheme_monitor(void)
{
    setup(800,600); desk_shell_enable(&d);
    fake_surface(1,800,600,0); d.output=1; d.pixels=fake_ops.map(1,PROT_READ); assert(d.pixels);
    d.monitor_power=pd_monitor; pd_monitor_calls=0; assert(!d.sh.cfg.monitor_seconds);
    power_poll(t23(62,1),3); assert(d.sh.power_monitor_seconds==15*60);   /* Portable/Laptop, plugged in */
    d.now_ns=5000000000000ull; d.saver_idle=d.now_ns-899000000000ull; desk_saver_tick(&d); assert(!d.monitor_off && !pd_monitor_calls);
    d.saver_idle=d.now_ns-901000000000ull; desk_saver_tick(&d); assert(d.monitor_off && pd_monitor_calls==1);
    d.monitor_off=0; power_poll(t23(62,0),3); assert(d.sh.power_monitor_seconds==120);    /* on batteries: 2 min */
    d.saver_idle=d.now_ns-121000000000ull; desk_saver_tick(&d); assert(d.monitor_off && pd_monitor_calls==2);
    d.monitor_off=0; d.sh.power_cfg.active=PP_ALWAYS_ON; d.sh.power_cfg.schemes[PP_ALWAYS_ON].timer[PP_BATTERY][PP_MONITOR]=0;
    power_poll(t23(62,0),3); assert(!d.sh.power_monitor_seconds);
    d.saver_idle=d.now_ns-86400000000000ull; desk_saver_tick(&d); assert(!d.monitor_off && pd_monitor_calls==2);   /* Never */
    desk_render_release(&d); fake_ops.unmap(d.pixels,(800*600*4+4095)&~4095u); fake_ops.close(1); d.pixels=NULL; cleanup();
    puts("PASS fx-powerdisp DPMS: the active scheme's Turn off monitor for the current source (AC 15 min, battery 2 min, Never)");
}
int ciuki_intl_set_language(const char *code);   /* sdk/libciuki/intl_runtime.h, weak in every desktop unit */
static void test_powerdisp(void)
{
    const char *langs[2]={"en",getenv("CIUKI_LOCALE_DIR") ? "it" : NULL};
    static const unsigned sizes[2][2]={{800,600},{1024,768}};
    static const char *const themes[2]={"Ciuki Blue","Platinum"};
    unsigned cases=0;
    for (unsigned l=0;l<2;l++) if (langs[l]) {
        assert(!ciuki_intl_set_language(langs[l]));
        for (unsigned s=0;s<2;s++) for (unsigned t=0;t<2;t++) { test_powerdisp_case(sizes[s][0],sizes[s][1],themes[t],langs[l]); cases++; }
    }
    assert(!ciuki_intl_set_language("en")); assert(!desk_theme_use("Ciuki Blue"));
    printf("PASS fx-powerdisp shell: gauge colours/plug/bolt, flyout fit and parts, slider, keys, per-source restore, resume, read-only and none, OSD and its guards (%u cases)\n",cases);
}
/* fx-rclick: right, middle and wheel through the desktop's real input path
 * (desk_input -> route_input -> desk_shell_button), at 1024x768 with the
 * 24 px top bar and the moved icon grid: the background menu, an icon's
 * menu at the release (WM_CONTEXTMENU follows the button up), the top bar
 * and the taskbar menus, a window's content, and no button left held. */
static void rclick(int x,int y,int button)
{
    pointer(x,y); flush_all();
    event(CIUKI_INPUT_BUTTON,button,1,0); event(CIUKI_INPUT_BUTTON,button,0,0);
}
static void test_rclick(void)
{
    setup(1024,768); desk_shell_enable(&d);
    assert(d.sh.icon_count>1 && d.sh.cfg.desktop_icons);
    rclick(600,400,CIUKI_BUTTON_RIGHT);
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_DESKTOP && !d.buttons);
    desk_menu_close(&d);
    struct desk_box ib=d.sh.icons[0].box;
    assert(ib.y>=DESK_TOPBAR);
    pointer(ib.x+ib.w/2,ib.y+8); flush_all();
    event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_RIGHT,1,0);
    assert(!d.sh.levels && d.sh.icon_drag==0 && d.sh.icon_button==CIUKI_BUTTON_RIGHT);   /* the press selects */
    event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_RIGHT,0,0);
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_ICON && d.sh.menu_owner==0 && !d.buttons);
    desk_menu_close(&d);
    rclick(400,DESK_TOPBAR/2,CIUKI_BUTTON_RIGHT);   /* empty part of the top bar */
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_TASKBAR);
    desk_menu_close(&d);
    struct desk_box bar=desk_taskbar(&d);
    rclick(bar.x+bar.w/2,bar.y+bar.h/2,CIUKI_BUTTON_RIGHT);
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_TASKBAR);
    desk_menu_close(&d);
    rclick(600,400,CIUKI_BUTTON_MIDDLE);   /* no shell action, nothing held */
    assert(!d.sh.levels && !d.buttons);
    struct ciuki_input_event wheel={.type=CIUKI_INPUT_WHEEL,.value=-1};
    desk_input(&d,&wheel); assert(!d.sh.levels && !d.buttons);
    /* A window's content receives the right and middle edges. */
    int w=client(10,11,200,150,0x112233); desk_move(&d,w,300,300); flush_all();
    struct desk_box body=desk_content(&d.clients[w]);
    for (int button=CIUKI_BUTTON_RIGHT;button<=CIUKI_BUTTON_MIDDLE;button++) {
        fake_sent=0; rclick(body.x+10,body.y+10,button); flush_all();
        unsigned down=0,up=0;
        for (unsigned k=0;k<fake_sent;k++) if (fake_destinations[k]==10) {
            struct desk_packet pk; assert(desk_parse(&fake_messages[k],0,NULL,&pk));
            if (pk.opcode==DESK_BUTTON && pk.event.code==button) { down+=pk.event.value==1; up+=pk.event.value==0; }
        }
        assert(down==1 && up==1 && !d.sh.levels && !d.buttons);
    }
    /* fx-usbhid: a USB tablet's absolute position moves the pointer there,
     * without the Control Panel speed; programs see ordinary motion. */
    struct ciuki_input_event tablet={.type=CIUKI_INPUT_ABSOLUTE,.value=65535,.value2=0};
    desk_input(&d,&tablet); assert(d.mouse_x==1023 && d.mouse_y==0);
    tablet.value=32768; tablet.value2=32768; desk_input(&d,&tablet);
    assert(d.mouse_x==(int32_t)(32768LL*1023/65535) && d.mouse_y==(int32_t)(32768LL*767/65535));
    tablet.value=70000; desk_input(&d,&tablet); assert(d.mouse_x==(int32_t)(32768LL*1023/65535));   /* out of range: ignored */
    cleanup();
    puts("PASS fx-usbhid: absolute pointer positions (USB tablet) scaled to the screen");
    puts("PASS fx-rclick: right button on the background, an icon (menu at release), the top bar, the taskbar and a window; middle and wheel hold nothing");
}
/* fx-stuckfire: a DOS window that received a press receives its release:
 * an exclusive-mouse capture that ends while the button is held (a menu,
 * the switcher) no longer strands the release, and a focus change releases
 * a captured press. */
static int dos_button_releases(int channel)
{
    int n=0;
    for (unsigned k=0; k<fake_sent; k++) if (fake_destinations[k]==channel) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p));
        n+=p.opcode==DESK_BUTTON && p.event.type==CIUKI_INPUT_BUTTON && !p.event.value;
    }
    return n;
}
static void test_stuckfire_dos_release(void)
{
    setup(1024,768); desk_shell_enable(&d);
    int a=client(10,11,640,480,0x123456), b=client(12,13,100,80,0x445566);
    d.clients[a].dosbox=1; d.clients[a].dos_policy=1; d.clients[a].dos_flags=DESK_DOS_EXCLUSIVE;
    desk_focus(&d,a); desk_dos_pointer(&d);
    assert(d.focus==a && d.v3_pointer_window==a+1);
    flush_all(); fake_sent=0;
    event(CIUKI_INPUT_BUTTON,1,1,0); assert(d.routed_buttons==1);
    desk_v3_pointer_release(&d); assert(!d.v3_pointer_window);
    struct desk_box bb=desk_content(&d.clients[b]); pointer(bb.x+2,bb.y+2);   /* away from the DOS window */
    event(CIUKI_INPUT_BUTTON,1,0,0); flush_all();
    assert(!d.routed_buttons && dos_button_releases(10)==1 && !dos_button_releases(12));
    /* Captured press, then the focus moves: release() delivers its release. */
    desk_focus(&d,a); desk_dos_pointer(&d); assert(d.v3_pointer_window==a+1);
    flush_all(); fake_sent=0;
    event(CIUKI_INPUT_BUTTON,3,1,0); assert(d.routed_buttons==4);
    desk_focus(&d,b); flush_all();
    assert(!d.routed_buttons && dos_button_releases(10)==1);
    event(CIUKI_INPUT_BUTTON,3,0,0); flush_all();
    assert(dos_button_releases(10)==1);   /* the late physical release is not doubled */
    cleanup();
    puts("PASS fx-stuckfire desktop: DOS window releases after the exclusive capture ended and on focus change");
}
int main(void)
{
    /* fx-powerdisp: DESKTOP_TEST_ONLY=power runs the power tests alone. */
    const char *only=getenv("DESKTOP_TEST_ONLY");
    if (only && !strcmp(only,"modkeys")) { test_modkeys(); fake_reset(); return 0; }
    if (only && !strcmp(only,"rclick")) { test_rclick(); fake_reset(); return 0; }
    if (only && !strcmp(only,"stuckfire")) { test_stuckfire_dos_release(); fake_reset(); return 0; }   /* fx-stuckfire */
    if (only && !strcmp(only,"typeahead")) { test_icon_typeahead_run(); fake_reset(); return 0; }   /* fx-uninst32 */
    if (only && !strcmp(only,"resize")) { test_resize(); fake_reset(); return 0; }   /* fx-resize round 2 */
    if (only && !strcmp(only,"power")) {
        test_power_status(); test_power_policy(); test_system_power(); test_native_power(); test_powerdisp(); test_scheme_monitor();
        fake_reset(); puts("PASS desktop power tests"); return 0;
    }
    test_control_audio_completion();
    test_taskmgr_utf8(); test_taskmgr_single_instance(); test_taskmgr_large_list();
    test_web_desktop_layer();
    test_creation_typeahead();
    test_joystick_broker();
    test_protocol(); test_motion_profiles(); test_titles(); test_folder_windows(); test_files_host(); test_cursor_requests(); test_resize_protocol(); test_damage();
    test_resize(); test_resize_title_buttons(); test_input(); test_modkeys(); test_console_typing(); test_lifecycle(); test_ping_receive_budget();
    test_compositor(); test_icon_full_label(); test_icon_typeahead_run(); test_shell(); test_rclick(); test_media_shell(); test_graphics_menu();
    test_graphics_service(); test_native_lease(); test_menu(); test_ide_launch(); test_note_wordpad(); test_mail_send(); test_mail_url_open(); test_wordpad_media_launch(); test_sharing_launch(); test_terminal(); test_dos_pipe(); test_dos_run();
    test_volume_steps(); test_hid_consumer(); test_dos_fullscreen_menu(); test_dos_fullscreen_restore_frame(); test_stuckfire_dos_release();
    test_game_data_properties();
    test_power_status();
    test_power_policy(); test_system_power(); test_native_power(); test_powerdisp(); test_scheme_monitor();
    /* fx-nsresponsive round 4: fake.c checked every send's NOTIFY flag; both
     * kinds occurred (power broadcasts and session queries await answers). */
    assert(fake_notify_sends > 1000 && fake_request_sends > 0);
    printf("PASS fx-nsresponsive desktop sends: %u notifications, %u requests awaiting an answer\n", fake_notify_sends, fake_request_sends);
    fake_reset(); puts("PASS desktop host model (guest qualification not_run)"); return 0;
}
