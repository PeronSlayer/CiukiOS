/* fx-taskmgr: real desktop admission, task protocol and launch identity.
 * Included after desktop_test.c's setup/client/cleanup helpers.
 * SPDX-License-Identifier: MIT */
static void taskmgr_title_message(struct ciuki_message *m, unsigned opcode, const char *title)
{
    unsigned n=(unsigned)strlen(title), offset=opcode==DESK_CREATE_WINDOW ? 16 : 8;
    request(m,opcode,offset+n); m->data[0]=DESK_SHELL_VERSION;
    if (opcode==DESK_CREATE_WINDOW) {
        desk_put32(m->data+4,100); desk_put32(m->data+8,80);
        m->fd_count=1; m->fds[0]=11;
    }
    desk_put32(m->data+offset-4,n); memcpy(m->data+offset,title,n);
}
static void test_taskmgr_utf8(void)
{
    static const char *const titles[]={"Task Manager", "Gestione attività", "日本語", "Ciuki 🐕"};
    static const char *const invalid[]={"\xc0\xaf", "\xe0\x80\xaf", "\xed\xa0\x80", "\xf4\x90\x80\x80",
        "\xc3", "\x80", "\xc2\x80", "a\n", "a\x7f"};
    struct ciuki_message m; struct desk_packet p;
    for (unsigned t=0;t<sizeof(titles)/sizeof(titles[0]);t++) {
        setup(640,480); fake_channel(10); int i=desk_add_client(&d,10); assert(i>=0);
        request(&m,DESK_HELLO,4); m.data[0]=DESK_SHELL_VERSION; desk_receive(&d,i,&m);
        fake_surface(11,100,80,0x123456);
        taskmgr_title_message(&m,DESK_CREATE_WINDOW,titles[t]); desk_receive(&d,i,&m);
        assert(d.clients[i].channel==10 && d.clients[i].window && d.focus==i);
        assert(!strcmp(d.clients[i].title,titles[t]));
        for (unsigned op=0;op<2;op++) {
            unsigned opcode=op ? DESK_SET_TITLE : DESK_CREATE_WINDOW;
            taskmgr_title_message(&m,opcode,titles[t]);
            for (unsigned v=0;v<sizeof(invalid)/sizeof(invalid[0]);v++) {
                struct ciuki_message bad; taskmgr_title_message(&bad,opcode,invalid[v]);
                assert(!desk_parse(&bad,1,&d.clients[i].info,&p));
            }
            unsigned offset=op ? 8 : 16;
            m.data[offset]=0; assert(!desk_parse(&m,1,&d.clients[i].info,&p));
        }
        taskmgr_title_message(&m,DESK_SET_TITLE,titles[(t+1)%4]); desk_receive(&d,i,&m);
        assert(d.clients[i].window && !strcmp(d.clients[i].title,titles[(t+1)%4]));
        if (t==0) strcpy(d.clients[i].application_path,"/Programs/Suite/custom");
        if (t==1) {
            memset(d.clients[i].application_path,'a',DESK_ARG_MAX);
            memcpy(d.clients[i].application_path,"/Programs/",10);
            memset(d.clients[i].title,'W',DESK_TITLE_MAX);
            d.clients[i].title[DESK_TITLE_MAX]=0;
        }
        /* The list preserves the same UTF-8 as the actual window caption. */
        for (int k=0;k<DESK_CLIENTS;k++) desk_flush(&d,k);
        unsigned start=fake_sent; desk_task_windows(&d,i,19); desk_flush(&d,i);
        unsigned listed=0;
        for (unsigned k=start;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_WINDOW_INFO) {
            assert(desk_parse(&fake_messages[k],0,NULL,&p)); listed++;
            assert(p.window_id==d.clients[i].window_id && p.pid==42);
            if(t!=1)assert(!strcmp(p.title,d.clients[i].title));
            assert(!strcmp(p.argument,d.clients[i].application_path));
            if (t==1) assert(fake_messages[k].length==CIUKI_MESSAGE_PAYLOAD_MAX && strlen(p.title)==60);
            if (t==0) {
                struct ciuki_message bad=fake_messages[k];
                unsigned tail=32+(unsigned)strlen(p.title);
                bad.length--; assert(!desk_parse(&bad,0,NULL,&p));
                bad=fake_messages[k]; desk_put32(bad.data+tail,DESK_ARG_MAX+1); assert(!desk_parse(&bad,0,NULL,&p));
                bad=fake_messages[k]; bad.data[tail+4]='x'; assert(!desk_parse(&bad,0,NULL,&p));
                bad=fake_messages[k]; bad.data[tail+5]=0; assert(!desk_parse(&bad,0,NULL,&p));
            }
        }
        assert(listed==1);
        if(t==1) {
            /* A full launch-path tail leaves only 60 caption bytes. Cut
             * before the two-byte vowel at byte 59, not inside it. */
            memset(d.clients[i].title,'W',59);memcpy(d.clients[i].title+59,"èXX",5);
            unsigned begin=fake_sent;desk_task_windows(&d,i,20);desk_flush(&d,i);
            unsigned checked=0;
            for(unsigned k=begin;k<fake_sent;k++)if(fake_messages[k].data[1]==DESK_WINDOW_INFO) {
                assert(desk_parse(&fake_messages[k],0,NULL,&p));
                assert(strlen(p.title)==59 && !memcmp(p.title,d.clients[i].title,59));checked++;
            }
            assert(checked==1);
        }
        cleanup();
    }
    puts("PASS fx-taskmgr native captions: translated UTF-8 CREATE/SET_TITLE, invalid encodings and controls refused, list round trip");
}
static unsigned taskmgr_launches;
static int taskmgr_launch(struct desktop *desktop,const struct desk_program *p)
{ assert(desktop==&d && !strcmp(p->name,"tasks")); taskmgr_launches++; return 91; }
static void test_taskmgr_single_instance(void)
{
    setup(640,480); desk_shell_enable(&d); d.launch=taskmgr_launch; taskmgr_launches=0;
    strcpy(d.programs[0].name,"tasks"); strcpy(d.programs[0].path,"/Programs/tasks"); d.program_count=1;
    assert(desk_task_launch(&d,"tasks",NULL)==91 && taskmgr_launches==1);
    int other=client(12,13,100,80,0), t=client(10,11,100,80,0);
    d.clients[t].taskman=1; strcpy(d.clients[t].application,"tasks");
    desk_focus(&d,other);
    assert(desk_task_launch(&d,"tasks",NULL)==42 && d.focus==t && taskmgr_launches==1);
    desk_minimize(&d,t); assert(d.clients[t].minimized);
    const char *args[]={"--test=tasks"};
    assert(desk_task_launch_args(&d,"/Programs/tasks",args,1)==42 && !d.clients[t].minimized && d.focus==t);
    desk_collapse(&d,t); assert(d.clients[t].collapsed);
    assert(desk_task_launch(&d,"/Programs/tasks",NULL)==42 && !d.clients[t].collapsed && d.focus==t);
    assert(taskmgr_launches==1);
    /* A queued spawn has no PID/window yet. Repeats are acknowledged without
     * spawning or leaving a requester waiting for a second completion. */
    desk_drop_client(&d,t); fake_channel(10); t=desk_add_client(&d,10); assert(t>=0);
    d.clients[t].taskman=1; d.clients[t].spawn_pending=1;
    desk_launch_origin(&d,DESK_LAUNCH_RUN,"tasks"); d.launch_deferred=1;
    assert(!desk_task_launch(&d,"tasks",NULL) && !d.launch_deferred && taskmgr_launches==1);
    assert(!d.launch_request.origin && !d.launch_arg && !d.launch_argv[0]);
    assert(!desk_task_launch_args(&d,"tasks",args,1) && taskmgr_launches==1);
    d.clients[t].spawn_pending=0; d.clients[t].pid=92;
    assert(desk_task_launch(&d,"tasks",NULL)==92 && taskmgr_launches==1);
    d.power.state=1; assert(desk_task_launch(&d,"tasks",NULL)==-EBUSY); d.power.state=0;
    /* Closing or disconnected owners must not suppress a replacement. */
    d.clients[t].closing=1; assert(desk_task_launch(&d,"tasks",NULL)==91 && taskmgr_launches==2);
    desk_drop_client(&d,t); assert(desk_task_launch(&d,"tasks",NULL)==91 && taskmgr_launches==3);
    /* A title/application string alone never grants the launch-bound role. */
    strcpy(d.clients[other].application,"tasks");
    assert(desk_task_launch(&d,"tasks",NULL)==91 && taskmgr_launches==4);
    cleanup(); puts("PASS fx-taskmgr single instance: name/path/vector, focus/restore/unshade, pending spawn, retry, launch-bound role");
}
static void test_taskmgr_large_list(void)
{
    setup(640,480); int root=client(10,11,100,80,0);
    d.clients[root].version=DESK_SHELL_VERSION; /* WINDOW_INFO is a v2 service */
    for (int k=1;k<DESK_CLIENTS;k++) {
        /* V3's extra top-level windows share one transport and need no fd. */
        struct desk_client *c=&d.clients[k]; c->channel=10; c->v3_peer=(unsigned)root+1;
        c->window=1; c->window_id=1000+(unsigned)k; c->pid=90;
        strcpy(c->title,"Snapshot");
    }
    desk_flush(&d,root); unsigned begin=fake_sent;
    fake_block=1; desk_task_windows(&d,root,45); desk_flush(&d,root);
    assert(d.clients[root].task_snapshot && fake_sent==begin);
    /* A window changes after capture, before the tail reaches the ring. */
    strcpy(d.clients[DESK_CLIENTS-1].title,"Changed");
    fake_block=0;
    for (unsigned k=0;k<12;k++) desk_flush(&d,root);
    assert(!d.clients[root].task_snapshot);
    unsigned seen=0;
    for (unsigned k=begin;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_WINDOW_INFO) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p));
        assert(p.serial==45 && p.count==DESK_CLIENT_SLOTS && p.index==seen++);
        if (p.index) assert(!strcmp(p.title,"Snapshot"));
    }
    assert(seen==DESK_CLIENT_SLOTS);
    /* Retrying and disconnecting discard only the bounded unsent snapshot. */
    fake_block=1; desk_task_windows(&d,root,46); desk_task_windows(&d,root,47);
    fake_block=0; begin=fake_sent;
    for (unsigned k=0;k<12;k++) desk_flush(&d,root);
    seen=0;
    for (unsigned k=begin;k<fake_sent;k++) if (fake_messages[k].data[1]==DESK_WINDOW_INFO && desk_get32(fake_messages[k].data+4)==47) seen++;
    assert(seen==DESK_CLIENT_SLOTS && !d.clients[root].task_snapshot);
    fake_block=1; desk_task_windows(&d,root,48); assert(d.clients[root].task_snapshot);
    cleanup(); puts("PASS fx-taskmgr list capacity: 320 immutable rows across the bounded FIFO, backpressure, retry, disconnect cleanup");
}
