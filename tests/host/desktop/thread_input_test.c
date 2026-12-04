/* Two process identities and a shared desktop, no process-private pointers. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../../apps/desktop/thread_input.h"
#include "../../../apps/desktop/protocol.h"
static struct desk_thread_inputs *server;
static struct ciuki_user_input request(unsigned pid,unsigned tid,unsigned action,unsigned peer)
{
    struct ciuki_user_input q={.version=1,.size=sizeof(q),.tid=tid,.action=action,.peer_tid=peer};
    assert(!desk_ti_request(server,pid,tid,pid,&q));return q;
}
int main(void)
{
    server=calloc(1,sizeof(*server));assert(server);
    /* fx-q3fps30: an answer says whether the thread is alone in its group. */
    struct ciuki_user_input q=request(100,11,CIUKI_USER_INPUT_REGISTER,0);
    assert(q.mask==CIUKI_USER_INPUT_PRIVATE && desk_ti_private(server,desk_ti_find(server,11)));
    request(200,22,CIUKI_USER_INPUT_REGISTER,0);
    q=request(100,11,CIUKI_USER_INPUT_GET,0);assert(q.mask==CIUKI_USER_INPUT_PRIVATE);
    q.action=CIUKI_USER_INPUT_SET;q.mask=15;q.focus=101;q.focus_tid=11;
    q.active=102;q.active_tid=11;q.capture=103;q.capture_tid=11;q.keys[16]=128;
    assert(!desk_ti_request(server,100,11,100,&q));
    q=request(100,11,CIUKI_USER_INPUT_ATTACH,22);assert(!q.mask);
    q=request(200,22,CIUKI_USER_INPUT_GET,0);
    assert(q.focus==101 && q.active==102 && q.capture==103 && !q.keys[16] && !q.mask);
    assert(!desk_ti_private(server,desk_ti_find(server,11)) && !desk_ti_private(server,desk_ti_find(server,22)));
    q.action=CIUKI_USER_INPUT_SET;q.mask=15;q.focus=201;q.focus_tid=22;
    q.active=202;q.active_tid=22;q.capture=203;q.capture_tid=22;q.keys[17]=129;
    assert(!desk_ti_request(server,200,22,200,&q));
    q=request(100,11,CIUKI_USER_INPUT_GET,0);
    assert(q.focus==201 && q.active==202 && q.capture==203 && q.keys[17]==129);
    struct ciuki_input_event key={.type=CIUKI_INPUT_KEY,.code=30,.value=1};
    struct ciuki_user_input_event routed;
    assert(desk_ti_route(server,11,&key,&routed)==200 && routed.tid==22 && routed.focus==201);
    assert(!desk_ti_route(server,22,&key,&routed));
    /* A masked keyboard update must retain the other process's focus. */
    q.action=CIUKI_USER_INPUT_SET;q.mask=8;q.focus=0;q.keys[18]=128;
    assert(!desk_ti_request(server,100,11,100,&q));assert(q.focus==201);
    q=request(100,11,CIUKI_USER_INPUT_DETACH,22);assert(q.mask==CIUKI_USER_INPUT_PRIVATE);
    q=request(100,11,CIUKI_USER_INPUT_GET,0);
    assert(!q.focus && !q.active && !q.capture && !q.keys[18] && q.mask==CIUKI_USER_INPUT_PRIVATE);
    q=request(200,22,CIUKI_USER_INPUT_GET,0);assert(q.focus==201 && !q.keys[17] && q.mask==CIUKI_USER_INPUT_PRIVATE);
    /* The flag is the desktop's statement, never a request's. */
    q.action=CIUKI_USER_INPUT_SET;assert(desk_ti_request(server,200,22,200,&q)==-EINVAL);
    request(300,33,CIUKI_USER_INPUT_REGISTER,0);
    request(100,11,CIUKI_USER_INPUT_ATTACH,22);
    request(200,22,CIUKI_USER_INPUT_ATTACH,33);
    request(100,11,CIUKI_USER_INPUT_ATTACH,33);
    request(100,11,CIUKI_USER_INPUT_DETACH,22);
    q=request(100,11,CIUKI_USER_INPUT_CHECK,22);assert(q.mask);
    /* Abrupt process exit, no unregister call from that USER. */
    desk_ti_drop(server,200);
    q=request(100,11,CIUKI_USER_INPUT_GET,0);assert(!q.focus && !q.active && !q.capture && !q.mask);   /* 33 still shares */
    q=request(100,11,CIUKI_USER_INPUT_CHECK,22);assert(!q.mask);
    q=request(100,11,CIUKI_USER_INPUT_CHECK,33);assert(q.mask);
    q.action=CIUKI_USER_INPUT_SET;q.tid=33;
    assert(desk_ti_request(server,100,11,100,&q)==-EACCES);
    q.action=CIUKI_USER_INPUT_REGISTER;q.tid=44;
    assert(desk_ti_request(server,100,11,100,&q)==-EACCES);
    /* Production parser rejects malformed records and descriptors. */
    struct ciuki_message m;struct desk_packet p;
    q=request(100,11,CIUKI_USER_INPUT_GET,0);
    desk_v3_message(&m,DESK_V3_THREAD_INPUT,sizeof(q),1,0,0);memcpy(m.data+16,&q,sizeof(q));
    assert(desk_parse(&m,1,NULL,&p) && p.thread_input.tid==11);
    /* fx-q3fps30: the private flag travels from the desktop only. */
    q.mask=CIUKI_USER_INPUT_PRIVATE;memcpy(m.data+16,&q,sizeof(q));
    assert(desk_parse(&m,0,NULL,&p) && p.thread_input.mask==CIUKI_USER_INPUT_PRIVATE && !desk_parse(&m,1,NULL,&p));
    q.mask=32;memcpy(m.data+16,&q,sizeof(q));assert(!desk_parse(&m,0,NULL,&p));
    q.mask=0;memcpy(m.data+16,&q,sizeof(q));
    m.fd_count=1;assert(!desk_parse(&m,1,NULL,&p));m.fd_count=0;
    m.data[16]=2;assert(!desk_parse(&m,1,NULL,&p));
    routed=(struct ciuki_user_input_event){.version=1,.size=sizeof(routed),.tid=11,.focus=101,.event=key};
    desk_v3_message(&m,DESK_V3_THREAD_EVENT,sizeof(routed),0,0,0);memcpy(m.data+16,&routed,sizeof(routed));
    assert(desk_parse(&m,0,NULL,&p) && p.index==11 && p.values[0]==101 && p.event.code==30);
    assert(!desk_parse(&m,1,NULL,&p));
    desk_ti_drop(server,100);desk_ti_drop(server,300);free(server);
    puts("PASS fx-w32gaps Round 2 cross-process input: focus, activation, capture, keys, detach, graph, process exit, authentication, wire");
    puts("PASS fx-q3load thread input: SHARED only while the group has another member, in answers; ignored in a request");
    return 0;
}
