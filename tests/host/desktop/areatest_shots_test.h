/* fx-areashots: the desktop side of the area self-test's screenshots, through
 * the production request handler (areatest_desk.c) and the production shell
 * (shell.c):
 *  - DESK_AT_WINDOW carries the window's screenshot rectangle (desk_outer);
 *  - DESK_AT_MENU_SHOW opens the real Start menu and the chain of submenus the
 *    driver's census named, closes it, and refuses a bad depth, a bad kind, a
 *    chain the live menu does not have, a client that is not the driver and a
 *    machine that is powering down.
 * Included by shell_launch_test.c (spawn seam); run with --areatest-shots.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/areatest/pointer.h"
#include "../../../apps/files/folder_window.h"
struct shots_folder_sender {struct desktop *desktop;int slot;};
static int shots_folder_queue(void *context,const struct ciuki_message *message)
{
    struct shots_folder_sender *s=context;struct ciuki_message delivered=*message;
    delivered.sender_pid=s->desktop->clients[s->slot].pid;
    desk_receive(s->desktop,s->slot,&delivered);return 0;
}
static struct ciuki_message *shots_last_reply(struct desktop *d, int i)
{
    struct desk_client *c = &d->clients[i];
    assert(c->tx_count);
    return &c->tx[(c->tx_head + c->tx_count - 1) % DESK_TX_MAX];
}
/* One AREATEST request and its reply: the result; *payload and *n the reply's bytes. */
static int32_t shots_ask(struct desktop *d, int i, uint32_t op, uint32_t a, uint32_t b, uint32_t c, const uint8_t **payload, unsigned *n)
{
    static uint32_t serial;
    struct desk_packet p;
    memset(&p, 0, sizeof(p));
    p.opcode = DESK_AREATEST; p.serial = ++serial; p.request = op;
    p.values[0] = a; p.values[1] = b; p.values[2] = c;
    d->clients[i].tx_count = 0;
    desk_areatest_request(d, i, &p);
    struct ciuki_message *m = shots_last_reply(d, i);
    assert(m->data[1] == DESK_AREATEST_RESULT && desk_get32(m->data + 4) == serial && desk_get32(m->data + 8) == op);
    if (n) *n = desk_get32(m->data + 16);
    if (payload) *payload = m->data + 20;
    return (int32_t)desk_get32(m->data + 12);
}
static int32_t shots_show(struct desktop *d, int i, unsigned depth, int kind, const unsigned path[AT_SHOW_DEPTH])
{
    unsigned p[AT_SHOW_DEPTH] = {0};
    for (unsigned k = 0; path && k < AT_SHOW_DEPTH; k++) p[k] = path[k];
    return shots_ask(d, i, DESK_AT_MENU_SHOW, depth | ((uint32_t)kind << 8), p[0] | (p[1] << 16), p[2] | (p[3] << 16), NULL, NULL);
}
/* The SUBMENU entries of a menu as the driver's census reads them: index and the menu kind each names. */
static unsigned shots_submenus(struct desktop *d, int i, int kind, unsigned index[64], int arg[64])
{
    unsigned found = 0;
    const uint8_t *row; unsigned n;
    int count = shots_ask(d, i, DESK_AT_MENU, (uint32_t)kind, 0, 0, &row, &n);
    for (int k = 0; k < count && found < 64; k++) {
        assert(shots_ask(d, i, DESK_AT_MENU, (uint32_t)kind, (uint32_t)k, 0, &row, &n) == count);
        char text[DESK_AT_PAYLOAD_MAX + 1]; memcpy(text, row, n); text[n] = 0;
        char *f[7] = {0}; char *at = text; unsigned nf = 0;
        while (nf < 7) { f[nf++] = at; char *tab = strchr(at, '\t'); if (!tab) break; *tab = 0; at = tab + 1; }
        if (nf < 7) continue;
        unsigned action = (unsigned)strtoul(f[2], NULL, 10), flags = (unsigned)strtoul(f[4], NULL, 10);
        if (flags & SH_ITEM_SEPARATOR) continue;
        if (action == SH_ACT_SUBMENU) { index[found] = (unsigned)k; arg[found] = (int)strtol(f[3], NULL, 10); found++; }
    }
    return found;
}
#include "areatest_pointer_prepare_test.h"
static void test_areatest_shots(void)
{
    static struct desktop d;
    fake_reset(); desk_init(&d, &fake_ops, 1024, 768); desk_shell_enable(&d);
    fake_channel(12); int i = desk_add_client(&d, 12); assert(i >= 0);
    d.clients[i].selftest = 1; d.clients[i].pid = 899;
    const uint8_t *payload; unsigned n;
    assert(shots_ask(&d,i,DESK_AT_OBSERVE,9,0,0,&payload,&n)==0 && n==9 && !memcmp(payload,"faultio=0",9));
    assert(d.sh.icon_count>=4);
    for(int k=0;k<d.sh.icon_count;k++)d.sh.icons[k].box=(struct desk_box){4+k*40,4,32,48};
    assert(shots_ask(&d,i,DESK_AT_OBSERVE,6,0,0,&payload,&n)==0 && strstr((const char *)payload,"systemicons=1 iconmask=15"));
    const char *computer=d.sh.icons[0].icon;d.sh.icons[0].icon=NULL;
    assert(shots_ask(&d,i,DESK_AT_OBSERVE,6,0,0,&payload,&n)==0 && strstr((const char *)payload,"systemicons=0"));
    d.sh.icons[0].icon=computer;

    /* the window rectangle: five words as before, then x, y, w, h of desk_outer (then fx-areafix1's quiet, carets, ping) */
    fake_channel(13); int w = desk_add_client(&d, 13); assert(w >= 0);
    d.clients[w].window = 1; d.clients[w].window_id = 77; d.clients[w].pid = 900;
    d.clients[w].frame = (struct desk_box){120, 80, 400, 300};
    /* A desktop-owned console represents its CUI process in both window
     * queries. It must not be confused with the desktop's AutoPlay prompt. */
    d.clients[w].internal=DESK_INTERNAL_CONSOLE;d.clients[w].console_view=(void *)&d;
    assert(!shots_ask(&d,i,DESK_AT_WINDOW,77,0,0,&payload,&n) && desk_get32(payload)==900);
    d.clients[i].tx_count=0;desk_task_windows(&d,i,42);
    int found_console=0;
    for(unsigned q=0;q<d.clients[i].tx_count;q++) {
        const struct ciuki_message *m=&d.clients[i].tx[(d.clients[i].tx_head+q)%DESK_TX_MAX];
        if(m->data[1]==DESK_WINDOW_INFO && desk_get32(m->data+16)==77) {
            assert(desk_get32(m->data+20)==900);found_console=1;
        }
    }
    assert(found_console);
    d.clients[w].internal=0;d.clients[w].console_view=NULL;d.clients[i].tx_count=0;
    /* fx-cxrtstnw: synthetic pointer uses real hit testing, focus, capture
     * and caption dragging, including swapped physical buttons. */
    d.clients[w].resizable=1;
    test_areatest_pointer_prepare(&d,i,w);
    d.now_ns=1000000000ull;
    assert(shots_ask(&d,i,DESK_AT_POINTER,0,1024,0,NULL,NULL)==-ERANGE);
    assert(shots_ask(&d,i,DESK_AT_POINTER,3,1,0,NULL,NULL)==-EINVAL);
    assert(shots_ask(&d,i,DESK_AT_TARGET,1,77,0,&payload,&n)==0 && n==16);
    int px=(int32_t)desk_get32(payload),py=(int32_t)desk_get32(payload+4);
    assert(shots_ask(&d,i,DESK_AT_POINTER,0,(uint32_t)px,(uint32_t)py,NULL,NULL)==0);
    assert(d.mouse_x==px && d.mouse_y==py);
    struct desk_box original=d.clients[w].frame;
    d.sh.cfg.mouse_swap=1;
    assert(shots_ask(&d,i,DESK_AT_POINTER,1,1,0,NULL,NULL)==0 && d.focus==w);
    d.now_ns+=50000000ull;
    assert(shots_ask(&d,i,DESK_AT_POINTER,0,(uint32_t)(px+20),(uint32_t)(py+10),NULL,NULL)==0);
    assert(shots_ask(&d,i,DESK_AT_POINTER,1,0,0,NULL,NULL)==0);
    assert(d.clients[w].frame.x==original.x+20 && d.clients[w].frame.y==original.y+10 && !d.buttons);
    d.clients[w].frame=original; d.sh.cfg.mouse_swap=0;
    assert(shots_ask(&d,i,DESK_AT_OBSERVE,0,77,0,&payload,&n)==0);
    assert(strstr((const char *)payload,"fault=0 details=0"));
    d.v3_dialog_kind=1;d.v3_dialog_pid=d.clients[w].pid;d.v3_details_open=1;
    strcpy(d.v3_details,"Exception: c000001d\nEIP: 00401000");
    assert(shots_ask(&d,i,DESK_AT_OBSERVE,0,77,0,&payload,&n)==0 && strstr((const char *)payload,"fault=1 details=1"));
    d.v3_dialog_pid++;
    assert(shots_ask(&d,i,DESK_AT_OBSERVE,0,77,0,&payload,&n)==0 && strstr((const char *)payload,"fault=0 details=0"));
    d.v3_dialog_kind=0;d.v3_dialog_pid=0;d.v3_details_open=0;d.v3_details[0]=0;
    assert(n && strstr((const char *)payload,"start=0 taskbar=0"));
    /* Bounds observations read the actual constrained content, never a
     * remembered requested size; missing/zoomed windows cannot pass. */
    struct desk_box content=desk_content(&d.clients[w]);
    d.clients[w].min_width=content.w;d.clients[w].min_height=content.h;
    d.clients[w].max_width=content.w+40;d.clients[w].max_height=content.h+40;
    assert(shots_ask(&d,i,DESK_AT_OBSERVE,4,77,0,&payload,&n)==0 && strstr((const char *)payload,"at_min=1 at_max=0 bounded=1"));
    d.clients[w].zoomed=1;
    assert(shots_ask(&d,i,DESK_AT_OBSERVE,4,77,0,&payload,&n)==0 && strstr((const char *)payload,"at_min=0 at_max=0"));
    d.clients[w].zoomed=0;
    d.clients[w].min_width=1;d.clients[w].min_height=1;
    d.clients[w].max_width=content.w;d.clients[w].max_height=content.h;
    assert(shots_ask(&d,i,DESK_AT_OBSERVE,4,77,0,&payload,&n)==0 && strstr((const char *)payload,"at_min=0 at_max=1 bounded=0"));
    assert(shots_ask(&d,i,DESK_AT_OBSERVE,4,999,0,&payload,&n)==-ENOENT);
    assert(shots_ask(&d,i,DESK_AT_TARGET,ATP_CLOSE,77,0,&payload,&n)==0 && n==16);
    struct desk_box close=desk_close_box(&d.clients[w]);
    assert((int)desk_get32(payload)==close.x+close.w/2 && (int)desk_get32(payload+4)==close.y+close.h/2);
    d.clients[i].selftest=0;
    assert(shots_ask(&d,i,DESK_AT_POINTER,1,1,0,NULL,NULL)==-EPERM);
    d.clients[i].selftest=1;
    /* Arrangement scoping must leave a pre-existing user's window and
     * the entire prior Undo record byte-identical. */
    d.clients[i].pid=42;
    fake_channel(16);int unrelated=desk_add_client(&d,16);assert(unrelated>=0);
    d.clients[unrelated].window=1;d.clients[unrelated].window_id=88;d.clients[unrelated].pid=901;
    d.clients[unrelated].frame=(struct desk_box){500,300,260,180};
    struct desk_box untouched=d.clients[unrelated].frame;
    struct desk_box blocked_close=desk_close_box(&d.clients[w]);
    uint64_t old_order=d.clients[unrelated].order;
    d.clients[unrelated].frame=blocked_close;d.clients[unrelated].order=UINT64_MAX;
    assert(shots_ask(&d,i,DESK_AT_TARGET,ATP_CLOSE,77,0,&payload,&n)==-EBUSY);
    d.clients[unrelated].frame=untouched;d.clients[unrelated].order=old_order;
    static struct desk_arrange_undo old_undo;old_undo=d.arrange;
    d.clients[w].min_width=d.clients[w].min_height=100;
    d.clients[w].max_width=d.clients[w].max_height=2048;
    d.clients[w].step_width=d.clients[w].step_height=1;
    assert(shots_ask(&d,i,DESK_AT_SCOPE,0,0,0,NULL,NULL)==0);
    assert(shots_ask(&d,i,DESK_AT_SCOPE,1,77,0,NULL,NULL)==0);
    /* Native child-folder launches preserve the private test journal;
     * Shift-close may close claimed ancestors, never an owner's folder. */
    d.clients[w].program=DESK_APP_FILES;d.clients[w].folder_valid=1;
    d.clients[w].hello=1;d.clients[w].version=DESK_SHELL_VERSION;
    strcpy(d.clients[w].folder_path,"/Documents/SelfTest/AreaTest");
    d.clients[unrelated].program=DESK_APP_FILES;d.clients[unrelated].folder_valid=1;
    strcpy(d.clients[unrelated].folder_path,"/Documents");
    d.launch=launch_program;d.authority_fd=-1;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1};elf[16]=2;elf[18]=3;elf[20]=1;elf[40]=52;
    desk_program_add(&d,"files",elf,sizeof(elf));
    struct shots_folder_sender sender={&d,w};
    expect_files_private=1;expect_files_arg="/Documents/SelfTest/AreaTest/sub";
    int before_spawn=pid_source;
    assert(!files_folder_send("/Documents/SelfTest/AreaTest/sub",DESK_FOLDER_OPEN,123,shots_folder_queue,&sender));
    assert(pid_source==before_spawn+1);expect_files_private=0;expect_files_arg=NULL;
    desk_close_folder_parents(&d,w);
    assert(d.clients[w].closing && !d.clients[unrelated].closing);d.clients[w].closing=0;
    assert(shots_ask(&d,i,DESK_AT_OBSERVE,5,77,0,&payload,&n)==0 && strstr((const char *)payload,"placement=0"));
    fake_channel(17);int peer=desk_add_client(&d,17);assert(peer>=0);
    d.clients[peer].window=1;d.clients[peer].window_id=99;d.clients[peer].pid=902;
    d.clients[peer].frame=d.clients[w].frame;d.clients[peer].frame.x+=18;d.clients[peer].frame.y+=18;
    assert(shots_ask(&d,i,DESK_AT_SCOPE,1,99,0,NULL,NULL)==0);
    assert(shots_ask(&d,i,DESK_AT_OBSERVE,5,77,0,&payload,&n)==0 && strstr((const char *)payload,"placement=1"));
    d.clients[peer].frame.y++;
    assert(shots_ask(&d,i,DESK_AT_OBSERVE,5,77,0,&payload,&n)==0 && strstr((const char *)payload,"placement=0"));
    desk_drop_client(&d,peer);
    assert(desk_arrange(&d,DESK_ARRANGE_CASCADE)==1);
    assert(!memcmp(&untouched,&d.clients[unrelated].frame,sizeof(untouched)));
    assert(desk_minimize_all(&d)==1 && !d.clients[unrelated].minimized);
    assert(shots_ask(&d,i,DESK_AT_SCOPE,2,0,0,NULL,NULL)==0);
    assert(!memcmp(&old_undo,&d.arrange,sizeof(old_undo)));
    d.clients[w].frame=original;d.clients[w].minimized=0;d.clients[w].zoomed=0;
    desk_drop_client(&d,unrelated);
    d.clients[w].caret_damages = 3; d.clients[w].ping_pending = 0;
    assert(shots_ask(&d, i, DESK_AT_WINDOW, 77, 0, 0, &payload, &n) == 0 && n == 60);   /* fx-areafix1's three words, fx-areafix2's three follow the rectangle */
    struct desk_box want = desk_outer(&d.clients[w]);
    assert(desk_get32(payload) == 900 && (int32_t)desk_get32(payload + 20) == want.x && (int32_t)desk_get32(payload + 24) == want.y &&
           (int32_t)desk_get32(payload + 28) == want.w && (int32_t)desk_get32(payload + 32) == want.h);
    assert(desk_get32(payload + 40) == 3 && desk_get32(payload + 44) == 0);   /* fx-areafix1: caret blinks, PING answered */
    assert(want.w >= 400 && want.h >= 300);                              /* the shadow only adds */
    assert(desk_get32(payload + 48) == 0 && desk_get32(payload + 52) == 0 && desk_get32(payload + 56) == 0);   /* nothing covers it */
    assert(shots_ask(&d, i, DESK_AT_WINDOW, 78, 0, 0, &payload, &n) == -ESRCH);
    /* fx-cxrtw32dos: query the actual state without activating/restoring the
     * window. Keep the original 60-byte reply and its rectangle unchanged. */
    d.clients[w].zoomed = 1;
    d.clients[w].v3_style |= DESK_V3_TOPMOST;
    assert(shots_ask(&d, i, DESK_AT_WINDOW, 77, 0, 0, &payload, &n) == 0 && n == 60);
    assert((desk_get32(payload + 16) & (DESK_AT_WINDOW_MAXIMIZED | DESK_AT_WINDOW_TOPMOST)) ==
           (DESK_AT_WINDOW_MAXIMIZED | DESK_AT_WINDOW_TOPMOST));
    d.clients[w].zoomed = 0; d.clients[w].v3_style &= ~DESK_V3_TOPMOST;
    d.clients[i].window = 1; d.clients[i].window_id = 76;
    d.clients[i].owner_id = 77;
    assert(shots_ask(&d, i, DESK_AT_WINDOW, 77, 0, 0, &payload, &n) == 0);
    assert(desk_get32(payload + 16) & DESK_AT_WINDOW_BLOCKED);
    d.clients[i].owner_id = 0; d.clients[i].window = 0;
    assert(shots_ask(&d, i, DESK_AT_WINDOW, 77, 0, 0, &payload, &n) == 0);
    assert(!(desk_get32(payload + 16) & (DESK_AT_WINDOW_MAXIMIZED | DESK_AT_WINDOW_TOPMOST | DESK_AT_WINDOW_BLOCKED)));
    /* fx-areafix2 item 1: unrelated windows above it that overlap it are
     * reported (trial upd12j's AutoPlay prompt over every checked window);
     * its own process's windows, windows it owns and windows below it are not. */
    int notice = desk_internal_notice(&d, DESK_INTERNAL_AUTOPLAY); assert(notice >= 0);   /* the AutoPlay prompt */
    d.clients[notice].frame = (struct desk_box){200, 150, 300, 200};
    fake_channel(14); int same = desk_add_client(&d, 14); assert(same >= 0);
    d.clients[same].window = 1; d.clients[same].window_id = 79; d.clients[same].pid = 900;
    d.clients[same].frame = (struct desk_box){140, 100, 200, 100};
    fake_channel(15); int lower = desk_add_client(&d, 15); assert(lower >= 0);
    d.clients[lower].window = 1; d.clients[lower].window_id = 80; d.clients[lower].pid = 901;
    d.clients[lower].frame = (struct desk_box){140, 100, 200, 100};
    fake_channel(16); int apart = desk_add_client(&d, 16); assert(apart >= 0);
    d.clients[apart].window = 1; d.clients[apart].window_id = 81; d.clients[apart].pid = 902;
    d.clients[apart].frame = (struct desk_box){700, 500, 100, 100};   /* above, but elsewhere */
    d.clients[lower].order = 9; d.clients[w].order = 10; d.clients[same].order = 11; d.clients[apart].order = 12;
    d.clients[notice].order = 8;                                              /* below it: not covering */
    assert(shots_ask(&d, i, DESK_AT_WINDOW, 77, 0, 0, &payload, &n) == 0 && n == 60 && desk_get32(payload + 48) == 0);
    d.clients[notice].order = 13;                                             /* above it */
    assert(shots_ask(&d, i, DESK_AT_WINDOW, 77, 0, 0, &payload, &n) == 0 && desk_get32(payload + 48) == 1 &&
           desk_get32(payload + 52) == d.clients[notice].window_id && desk_get32(payload + 56) == d.self_pid);
    d.clients[notice].owner_id = 77;                                          /* a dialog it owns is part of it */
    assert(shots_ask(&d, i, DESK_AT_WINDOW, 77, 0, 0, &payload, &n) == 0 && desk_get32(payload + 48) == 0);
    d.clients[notice].owner_id = 0;
    desk_drop_client(&d, notice);
    d.clients[same].window = d.clients[lower].window = d.clients[apart].window = 0;

    /* the Start menu alone, then every submenu the census names, then the ones below them */
    assert(shots_show(&d, i, 0, 0, NULL) == 1 && d.sh.levels == 1 && d.sh.menus[0].kind == SH_MENU_START && d.menu_open);
    assert(shots_show(&d, i, 0, SH_MENU_START, NULL) == 1);              /* the kind may be named */
    unsigned index[64], below[64]; int arg[64], below_arg[64];
    unsigned top = shots_submenus(&d, i, 0, index, arg), deep = 0;
    assert(top >= 3);
    for (unsigned k = 0; k < top; k++) {
        unsigned path[AT_SHOW_DEPTH] = {index[k]};
        assert(shots_show(&d, i, 1, arg[k], path) == 2);
        assert(d.sh.levels == 2 && d.sh.menus[1].kind == arg[k] && d.menu_open);
        const struct desk_box a = d.sh.menus[0].box, b = d.sh.menus[1].box;
        assert(b.x >= 0 && b.y >= 0 && b.x + b.w <= (int)d.width && b.y + b.h <= (int)d.height && a.w > 0 && b.w > 0);   /* the picture shows both */
        unsigned inner = shots_submenus(&d, i, arg[k], below, below_arg);
        for (unsigned j = 0; j < inner; j++) {
            unsigned path2[AT_SHOW_DEPTH] = {index[k], below[j]};
            assert(shots_show(&d, i, 2, below_arg[j], path2) == 3 && d.sh.levels == 3 && d.sh.menus[2].kind == below_arg[j]);
            deep++;
        }
    }
    assert(deep >= 1);

    /* closing */
    assert(shots_ask(&d, i, DESK_AT_MENU_SHOW, AT_SHOW_CLOSE, 0, 0, NULL, NULL) == 0 && d.sh.levels == 0 && !d.menu_open);
    assert(shots_ask(&d, i, DESK_AT_MENU_SHOW, AT_SHOW_CLOSE, 0, 0, NULL, NULL) == 0);   /* closing a closed menu is fine */

    /* refusals leave no menu open */
    unsigned first[AT_SHOW_DEPTH] = {index[0]};
    assert(shots_show(&d, i, 1, arg[0] == SH_MENU_DOCUMENTS ? SH_MENU_PROGRAMS : SH_MENU_DOCUMENTS, first) == -ENOENT && d.sh.levels == 0);   /* not that submenu */
    assert(shots_show(&d, i, 5, SH_MENU_PROGRAMS, first) == -EINVAL && d.sh.levels == 0);                                               /* too deep */
    assert(shots_show(&d, i, 1, 40000, first) == -EINVAL && d.sh.levels == 0);                                                          /* not a census kind */
    assert(shots_show(&d, i, 1, 9999, first) == -ENOENT && d.sh.levels == 0);                                                           /* a folder kind the chain does not reach */
    assert(shots_show(&d, i, 1, SH_MENU_TASK, first) == -EINVAL && d.sh.levels == 0);                                                   /* a context menu is not */
    assert(shots_show(&d, i, 0, SH_MENU_PROGRAMS, NULL) == -EINVAL && d.sh.levels == 0);                                                /* depth 0 is Start */
    unsigned far[AT_SHOW_DEPTH] = {5000};
    assert(shots_show(&d, i, 1, SH_MENU_PROGRAMS, far) == -ENOENT && d.sh.levels == 0);                                                 /* no such entry */
    unsigned plain[AT_SHOW_DEPTH] = {0}; int found_plain = 0;
    for (unsigned k = 0; k < 20 && !found_plain; k++) {
        int is_submenu = 0;
        for (unsigned j = 0; j < top; j++) if (index[j] == k) is_submenu = 1;
        if (!is_submenu) { plain[0] = k; found_plain = 1; }
    }
    assert(found_plain && shots_show(&d, i, 1, SH_MENU_PROGRAMS, plain) == -ENOENT && d.sh.levels == 0);                                /* not a submenu entry */

    /* only the driver the desktop started for the request */
    d.clients[i].selftest = 0;
    assert(shots_ask(&d, i, DESK_AT_MENU_SHOW, 0, 0, 0, NULL, NULL) == -EPERM && d.sh.levels == 0);
    d.clients[i].selftest = 1;
    d.power.state = 1;
    assert(shots_show(&d, i, 0, 0, NULL) == -EBUSY && d.sh.levels == 0);
    d.power.state = 0;
    drop_all(&d); desk_render_release(&d); fake_reset();
    printf("PASS areashots desktop: window rectangle in DESK_AT_WINDOW, DESK_AT_MENU_SHOW opens %u top and %u nested levels and refuses the rest\n", top, deep);
}
