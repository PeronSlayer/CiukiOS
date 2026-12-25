/* SPDX-License-Identifier: MIT
 * Execute the driver's actual preparation against production desktop requests.
 * Only its synchronous channel/wait boundary is adapted to the host. */
struct app {
    struct desktop *desktop; int driver;
    struct { uint32_t pid,flags; } rows[DESK_CLIENTS]; unsigned list_count;
    uint8_t payload[DESK_AT_PAYLOAD_MAX]; unsigned payload_n;
    unsigned switches, inputs;
};
struct winstate { unsigned over; };
static struct { struct { uint32_t pid,window; } o; uint32_t dialog; int dragging;
    unsigned modifiers,screen_w,screen_h; } ui;
static int ui_ours(const struct app *a,uint32_t pid) { (void)a; return pid==ui.o.pid; }
static int windows(struct app *a)
{
    struct desktop *d=a->desktop; a->list_count=0; d->clients[a->driver].tx_count=0;
    desk_task_windows(d,a->driver,77);
    struct desk_client *c=&d->clients[a->driver];
    for (unsigned k=0;k<c->tx_count;k++) {
        struct ciuki_message *m=&c->tx[(c->tx_head+k)%DESK_TX_MAX];
        if (m->data[1]!=DESK_WINDOW_INFO) continue;
        unsigned n=a->list_count++;
        a->rows[n].pid=desk_get32(m->data+20); a->rows[n].flags=desk_get32(m->data+24);
    }
    return (int)a->list_count;
}
static int switch_to(struct app *a,uint32_t window)
{
    a->switches++;
    struct ciuki_message m; desk_message(&m,DESK_SWITCH_TO,12);
    m.data[0]=DESK_SHELL_VERSION; desk_put32(m.data+4,88); desk_put32(m.data+8,window);
    m.sender_pid=a->desktop->clients[a->driver].pid;
    a->desktop->clients[a->driver].tx_count=0; desk_receive(a->desktop,a->driver,&m);
    struct ciuki_message *reply=shots_last_reply(a->desktop,a->driver);
    assert(reply->data[1]==DESK_TASK_RESULT && desk_get32(reply->data+8)==DESK_SWITCH_TO);
    return (int32_t)desk_get32(reply->data+12);
}
static void sleep_ms(struct app *a,unsigned ms) { a->desktop->now_ns+=(uint64_t)ms*1000000; }
static int at_call(struct app *a,unsigned op,unsigned x,unsigned y,unsigned z,unsigned timeout)
{
    (void)timeout; const uint8_t *payload; unsigned n;
    if (op==DESK_AT_INPUT) a->inputs++;
    int e=shots_ask(a->desktop,a->driver,op,x,y,z,&payload,&n);
    a->payload_n=n; if (n) memcpy(a->payload,payload,n); return e;
}
static int window_state(struct app *a,uint32_t window,struct winstate *s)
{
    int e=at_call(a,DESK_AT_WINDOW,window,0,0,2000);
    if (!e && a->payload_n==60) s->over=desk_get32(a->payload+48);
    return e;
}
#include "../../../apps/areatest/ui_pointer_prepare.inc"
static void test_areatest_pointer_prepare(struct desktop *d,int driver,int target)
{
    struct app a={.desktop=d,.driver=driver};
    d->clients[driver].hello=1; d->clients[driver].version=DESK_SHELL_VERSION;
    memset(&ui,0,sizeof(ui)); ui.o.pid=d->clients[target].pid; ui.o.window=d->clients[target].window_id;
    int prompt=desk_internal_notice(d,DESK_INTERNAL_AUTOPLAY); assert(prompt>=0);
    d->clients[prompt].frame=d->clients[target].frame; desk_focus(d,prompt);
    struct desk_box b=desk_content(&d->clients[target]);
    assert(desk_hit(d,b.x+20,b.y+20)==prompt);
    ui.modifiers=3;
    assert(!at_call(&a,DESK_AT_INPUT,CIUKI_INPUT_KEY,29,1,2000));
    assert(!at_call(&a,DESK_AT_INPUT,CIUKI_INPUT_KEY,42,1,2000));
    int x,y;
    assert(!ui_client_point(&a,20,20,&x,&y));
    assert(d->focus==target && desk_hit(d,x,y)==target && a.switches);
    assert(d->layout_ctrl && d->layout_shift && d->keys[29] && d->keys[42] && ui.modifiers==3 && d->clients[prompt].window);
    /* The target can keep focus while an ordinary prompt covers it. This
     * executes the coverage-triggered raise, independently of ui_focus. */
    d->clients[prompt].order=++d->order;
    unsigned raised=a.switches;
    assert(!ui_client_point(&a,20,20,&x,&y) && a.switches==raised+1);
    assert(d->keys[29] && d->keys[42] && desk_hit(d,x,y)==target);
    /* Starting a held drag sends the real button press; preparation must not
     * activate anything, reassert keys or release capture while it is held. */
    assert(!at_call(&a,DESK_AT_POINTER,0,(unsigned)x,(unsigned)y,2000));
    assert(!at_call(&a,DESK_AT_POINTER,1,1,0,2000)); ui.dragging=1;
    unsigned switches=a.switches,inputs=a.inputs;
    assert(!ui_client_point(&a,25,25,&x,&y));
    assert(a.switches==switches && a.inputs==inputs && d->buttons && d->layout_ctrl && d->layout_shift);
    /* Put AutoPlay back above the drop point without changing the drag. The
     * production TARGET coverage guard must refuse it; no hidden click. */
    d->clients[prompt].order=UINT64_MAX;
    assert(ui_client_point(&a,25,25,&x,&y)==-EBUSY);
    assert(a.switches==switches && a.inputs==inputs && d->buttons && d->clients[prompt].window);
    assert(!at_call(&a,DESK_AT_POINTER,1,0,0,2000)); ui.dragging=0;
    assert(!at_call(&a,DESK_AT_INPUT,CIUKI_INPUT_KEY,29,0,2000));
    assert(!at_call(&a,DESK_AT_INPUT,CIUKI_INPUT_KEY,42,0,2000));
    ui.modifiers=0; desk_drop_client(d,prompt); desk_focus(d,target);
    puts("PASS fx-u13stfiles production pointer preparation: AutoPlay raise, held modifiers, held drag, covered drop refusal");
}
