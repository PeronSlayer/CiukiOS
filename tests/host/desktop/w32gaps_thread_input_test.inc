/* Full desktop parser/queue/input/drop path, distinct authenticated peers. */
#include "../../../apps/desktop/thread_input.h"
static void wm_thread_request(int root,uint32_t tid,unsigned action,uint32_t peer,struct ciuki_user_input *q)
{
    v3_root=root;q->version=1;q->size=sizeof(*q);q->tid=tid;q->action=action;q->peer_tid=peer;
    q->mask&=15u;   /* fx-q3fps30: the rows reuse an answer as the next request; its private flag is the desktop's */
    struct ciuki_message m;v3msg(&m,DESK_V3_THREAD_INPUT,sizeof(*q),0,0);
    m.sender_tid=d.clients[root].pid==88 ? 22 : 11;
    memcpy(m.data+16,q,sizeof(*q));unsigned before=fake_sent;
    assert(!desk_v3_receive(&d,root,&m));
    for(int i=0;i<DESK_CLIENTS;i++)desk_flush(&d,i);
    if(action!=CIUKI_USER_INPUT_REMOVE) {
        int found=0;
        for(unsigned i=before;i<fake_sent;i++)if(fake_messages[i].data[1]==DESK_V3_THREAD_INPUT &&
            desk_get32(fake_messages[i].data+4)==desk_get32(m.data+4) && fake_destinations[i]==d.clients[root].channel) {
            memcpy(q,fake_messages[i].data+16,sizeof(*q));found=1;
        }
        assert(found);
    }
}
/* fx-q3fps30: the last notification for TID queued to ROOT's channel since FROM (its mask), or -1. */
static int wm_thread_notice(int root,uint32_t tid,unsigned from)
{
    int mask=-1;
    for(int i=0;i<DESK_CLIENTS;i++)desk_flush(&d,i);
    for(unsigned i=from;i<fake_sent;i++)if(fake_messages[i].data[1]==DESK_V3_THREAD_INPUT &&
        !desk_get32(fake_messages[i].data+4) && fake_destinations[i]==d.clients[root].channel) {
        struct ciuki_user_input state;memcpy(&state,fake_messages[i].data+16,sizeof(state));
        struct desk_packet p;assert(desk_parse(&fake_messages[i],0,NULL,&p));
        if(state.tid==tid)mask=(int)state.mask;
    }
    return mask;
}
static void row_w32gaps_thread_input(unsigned mode)
{
    row_name="fx-w32gaps cross-process input";wm_begin(mode,0);
    int one=wm_v3_window(DESK_V3_OVERLAPPED,-1,20,40,180,100),first=v3_root;
    assert(one>=0);v3_root=-1;
    int two=wm_v3_window(DESK_V3_OVERLAPPED,-1,70,80,180,100),second=v3_root;
    assert(two>=0 && first!=second);d.clients[second].pid=d.clients[two].pid=88;
    int slots[]={one,two},roots[]={first,second};
    for(unsigned i=0;i<2;i++) {
        v3_root=roots[i];struct desk_client *c=&d.clients[slots[i]];struct ciuki_message m;
        v3msg(&m,DESK_V3_WIN32_HWND,8,c->v3_id,c->v3_generation);
        desk_put32(m.data+16,i ? 202 : 101);desk_put32(m.data+20,i ? 22 : 11);
        assert(!desk_v3_receive(&d,v3_root,&m));
    }
    struct ciuki_user_input q={0};wm_thread_request(first,11,CIUKI_USER_INPUT_REGISTER,0,&q);
    assert(q.mask==CIUKI_USER_INPUT_PRIVATE);   /* fx-q3fps30: alone in its group */
    wm_thread_request(second,22,CIUKI_USER_INPUT_REGISTER,0,&q);assert(q.mask==CIUKI_USER_INPUT_PRIVATE);
    q.mask=15;q.focus=q.active=q.capture=101;q.focus_tid=q.active_tid=q.capture_tid=11;
    q.keys[16]=8;wm_thread_request(first,11,CIUKI_USER_INPUT_SET,0,&q);
    unsigned joined=fake_sent;
    wm_thread_request(first,22,CIUKI_USER_INPUT_ATTACH,11,&q); /* caller need not be the first argument */
    assert(q.focus==101 && q.active==101 && q.capture==101 && !q.keys[16]);
    int notified=0;
    for(unsigned i=joined;i<fake_sent;i++)if(fake_messages[i].data[1]==DESK_V3_THREAD_INPUT &&
        !desk_get32(fake_messages[i].data+4) && fake_destinations[i]==d.clients[second].channel) {
        struct ciuki_user_input state;memcpy(&state,fake_messages[i].data+16,sizeof(state));
        notified|=state.tid==22 && state.focus==101;
    }
    assert(notified);
    /* fx-q3fps30: both members learn that the group is shared. */
    assert(!q.mask && wm_thread_notice(second,22,joined)==0);
    /* A native key and its text are sent to the focused member's channel. */
    desk_focus(&d,two);unsigned before=fake_sent;key(30,1);desk_route_text(&d,'a');
    for(int i=0;i<DESK_CLIENTS;i++)desk_flush(&d,i);
    int key_seen=0,text_seen=0;
    for(unsigned i=before;i<fake_sent;i++)if(fake_messages[i].data[1]==DESK_V3_THREAD_EVENT) {
        struct desk_packet p;assert(desk_parse(&fake_messages[i],0,NULL,&p));
        assert(fake_destinations[i]==d.clients[first].channel && p.index==11 && p.values[0]==101);
        key_seen|=p.event.type==CIUKI_INPUT_KEY && p.event.code==30;
        text_seen|=p.event.type==CIUKI_INPUT_TEXT && p.event.code=='a';
    }
    assert(key_seen && text_seen);
    unsigned parted=fake_sent;
    wm_thread_request(second,22,CIUKI_USER_INPUT_DETACH,11,&q);assert(!q.focus && !q.active && !q.capture);
    /* fx-q3fps30: the detaching thread by its answer, the other by its notification. */
    assert(q.mask==CIUKI_USER_INPUT_PRIVATE && wm_thread_notice(first,11,parted)==(int)CIUKI_USER_INPUT_PRIVATE);
    q.mask=15;q.focus=q.active=q.capture=202;q.focus_tid=q.active_tid=q.capture_tid=22;
    wm_thread_request(second,22,CIUKI_USER_INPUT_SET,0,&q);
    wm_thread_request(first,11,CIUKI_USER_INPUT_ATTACH,22,&q);
    assert(q.focus==202 && q.active==202 && q.capture==202 && !q.mask);
    unsigned gone=fake_sent;
    desk_drop_client(&d,second);
    assert(wm_thread_notice(first,11,gone)==(int)CIUKI_USER_INPUT_PRIVATE);   /* fx-q3fps30: the peer's exit */
    wm_thread_request(first,11,CIUKI_USER_INPUT_GET,0,&q);assert(!q.focus && !q.active && !q.capture);
    step("registered queues, shared state, native key/text routing, detach and process-channel exit");
    wm_end();assert(!d.thread_inputs);
    puts("PASS fx-w32gaps desktop server: authenticated two-process wire, native input, exit cleanup and redraw");
}
