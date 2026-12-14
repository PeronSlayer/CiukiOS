/* SPDX-License-Identifier: MIT */
/* Grant events enter the same consumer as desktop.c's installed loop.
 * Only the application channel/surface boundary is modelled. */
#include "desktop_consumer.h"
#include "../desktop/fake.h"
#include <assert.h>
#include <stdlib.h>
static struct desktop *desktop;
void iso_desktop_begin(int input)
{
    fake_reset();desktop=calloc(1,sizeof(*desktop));assert(desktop);
    desk_init(desktop,&fake_ops,800,600);desktop->input=input;
    desk_shell_enable(desktop);
    struct desk_client *c=&desktop->clients[0];
    fake_channel(63);c->channel=63;c->hello=c->window=1;c->pid=77;c->window_id=1;
    c->info.width=700;c->info.height=500;c->frame=desk_frame(700,500,0,DESK_TOPBAR);
    desk_focus(desktop,0);desk_flush(desktop,0);
}
void iso_desktop_drain(int (*read)(int,struct ciuki_input_event *,uint32_t),
                       const struct ciuki_input_event *events,unsigned count)
{
    unsigned first=fake_sent;int x=desktop->mouse_x,y=desktop->mouse_y;
    assert(desk_drain_input(desktop,read)==(int)count);desk_flush(desktop,0);
    unsigned at=first;
    for(unsigned i=0;i<count;i++) {
        const struct ciuki_input_event *e=&events[i];
        if(e->type==CIUKI_INPUT_KEY) {
            unsigned final=i;
            for(unsigned k=i+1;k<count;k++)if(events[k].type==CIUKI_INPUT_KEY && events[k].code==e->code)final=k;
            assert(desktop->keys[e->code]==(events[final].value!=0));
        }
        if(e->type==CIUKI_INPUT_MOTION){x+=e->value;y+=e->value2;}
        struct desk_packet p;int found=0;
        /* Focus/cursor policy may publish other messages; every actual
         * input message must match the hardware event in order. */
        while(at<fake_sent) {
            assert(desk_parse(&fake_messages[at],0,NULL,&p));at++;
            if(p.opcode==DESK_KEY || p.opcode==DESK_MOTION || p.opcode==DESK_BUTTON){found=1;break;}
        }
        assert(found && fake_destinations[at-1]==63);
        assert(p.event.type==e->type && p.event.code==e->code);
        assert(p.event.source==e->source && p.event.generation==e->generation);
        if(e->type!=CIUKI_INPUT_MOTION)assert(p.event.value==e->value);
        else {
            struct desk_box b=desk_content(&desktop->clients[0]);
            assert(p.event.value==x-b.x && p.event.value2==y-b.y);
        }
    }
    assert(at==fake_sent && desktop->mouse_x==x && desktop->mouse_y==y);
}
void iso_desktop_end(void)
{
    desk_drop_client(desktop,0);assert(!fake_live());
    sh_icons_free(desktop);free(desktop->sh.autoplay.workspace);free(desktop);desktop=NULL;
}
