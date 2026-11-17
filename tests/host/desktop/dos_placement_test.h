/* Execute both sides of the versioned placement wire protocol in the real
 * desktop model. SPDX-License-Identifier: MIT */
static int dp_create(const struct ciuki_desktop_placement *p)
{
    struct desktop *d=&shutdown_desktop;int i=0;
    while(i<DESK_CLIENTS && d->clients[i].channel>=0)i++;
    assert(i<DESK_CLIENTS);fake_channel(FAKE_SLOT_CHANNEL(i));assert(desk_add_client(d,FAKE_SLOT_CHANNEL(i))==i);
    struct ciuki_message m;desk_message(&m,DESK_HELLO,4);m.data[0]=2;m.data[2]=DESK_PLACEMENT_MINOR;m.sender_pid=700+(unsigned)i;
    desk_receive(d,i,&m);d->clients[i].dosbox=1;
    fake_surface(FAKE_SLOT_SURFACE(i),160,80,0xabcdef);
    desk_message(&m,DESK_CREATE_WINDOW,16+3+28+(p ? 24 : 0));m.data[0]=2;m.data[2]=DESK_PLACEMENT_MINOR;m.sender_pid=700+(unsigned)i;
    desk_put32(m.data+4,160);desk_put32(m.data+8,80);desk_put32(m.data+12,3);memcpy(m.data+16,"DOS",3);
    if(p){unsigned n=16+3+28;desk_put32(m.data+n,CIUKI_DESKTOP_PLACEMENT_VERSION);
        desk_put32(m.data+n+4,(uint32_t)p->x);desk_put32(m.data+n+8,(uint32_t)p->y);
        desk_put32(m.data+n+12,(uint32_t)p->normal_x);desk_put32(m.data+n+16,(uint32_t)p->normal_y);desk_put32(m.data+n+20,p->show);}
    m.fd_count=1;m.fds[0]=FAKE_SLOT_SURFACE(i);desk_receive(d,i,&m);assert(d->clients[i].window);return i;
}
static struct ciuki_desktop_placement dp_state(int i)
{
    struct desk_packet packet=es_last(i,DESK_CONFIGURE);
    assert(packet.placement_version==1 && packet.width==160 && packet.height==80);
    return packet.placement;
}
static void dp_cancel_dos_warning(struct desktop *d)
{
    /* Exercise the real close/No path; leave no modal window behind. */
    for(int i=0;i<DESK_CLIENTS;i++)if(d->clients[i].internal==DESK_INTERNAL_MESSAGE) {
        desk_request_close(d,i);break;
    }
    assert(!d->dosmode.state && !d->sh.confirm);
}
static void test_dos_placement(void)
{
    dm_setup();unsigned first=fake_sent;
    (void)shutdown_client(699,"Legacy",1,2);
    assert(fake_sent>first && fake_messages[first].data[1]==DESK_CONFIGURE);
    shutdown_cleanup();
    dm_setup();struct desktop *d=&shutdown_desktop;
    struct ciuki_desktop_placement saved={0,DESK_TOPBAR,80,90,3};
    int i=dp_create(&saved);struct desk_client *c=&d->clients[i];
    assert(c->zoomed && c->minimized && c->restore.x==80 && c->restore.y==90);
    struct ciuki_desktop_placement p=dp_state(i);assert(p.show==3 && p.normal_x==80 && p.normal_y==90);
    desk_minimize(d,i);p=dp_state(i);assert(p.show==2);
    assert(desk_can_zoom(c) && !c->resizable);
    struct desk_box zoom=desk_shade_box(c);
    assert(desk_title_code(d,zoom.x+zoom.w/2,zoom.y+zoom.h/2)==i*4+3);
    desk_zoom(d,i);p=dp_state(i);assert(p.show==0 && p.x==80 && p.y==90);
    desk_move(d,i,120,130);p=dp_state(i);assert(p.x==120 && p.normal_x==120 && p.y==130);
    desk_minimize(d,i);saved=dp_state(i);assert(saved.show==1);
    desk_drop_client(d,i);i=dp_create(&saved);p=dp_state(i);assert(p.show==1 && p.x==120 && p.y==130);
    desk_minimize(d,i);desk_move(d,i,99999,-99999);p=dp_state(i);
    assert(p.x>=0 && p.x<640 && p.y==DESK_TOPBAR);
    struct ciuki_message m;desk_message(&m,DESK_CONFIGURE,40);m.data[0]=2;m.data[2]=2;
    desk_put32(m.data+4,160);desk_put32(m.data+8,80);desk_put32(m.data+16,DESK_CONFIGURE_COMMITTED);
    desk_put32(m.data+36,4);struct desk_packet packet;assert(!desk_parse(&m,0,NULL,&packet));
    desk_put32(m.data+36,0);assert(desk_parse(&m,0,NULL,&packet));m.data[2]=1;assert(!desk_parse(&m,0,NULL,&packet));
    const char *alias="C:\\SHORT~1\\TEST.EXE",*key="C:\\LongName\\TEST.EXE";
    unsigned a=(unsigned)strlen(alias),k=(unsigned)strlen(key);
    desk_message(&m,DESK_DOS_MODE,20+a+k);m.data[0]=2;m.data[2]=2;m.sender_pid=700+(unsigned)i;
    desk_put32(m.data+4,7);desk_put32(m.data+8,DESK_DOS_MODE_WARN);desk_put32(m.data+12,a);
    memcpy(m.data+16,alias,a);desk_put32(m.data+16+a,k);memcpy(m.data+20+a,key,k);
    c=&d->clients[i];c->dosbox=0;desk_receive(d,i,&m);assert(es_last(i,DESK_TASK_RESULT).result==-EPERM);
    c->dosbox=1;desk_receive(d,i,&m);assert(es_last(i,DESK_TASK_RESULT).result==0);
    assert(!strcmp(d->dosmode.profile_key,key) && !strcmp(d->dosmode.command,alias));
    dp_cancel_dos_warning(d);
    /* Carry Start in through the actual decoder and authorized handler. */
    const char *directory="C:\\GAMEDATA";unsigned at=20+a+k,b=(unsigned)strlen(directory);
    m.length=at+4+b;desk_put32(m.data+at,b);memcpy(m.data+at+4,directory,b);
    assert(desk_parse(&m,1,NULL,&packet) && !strcmp(packet.startup_directory,directory));
    c->dosbox=0;desk_receive(d,i,&m);assert(es_last(i,DESK_TASK_RESULT).result==-EPERM);
    c->dosbox=1;desk_receive(d,i,&m);assert(es_last(i,DESK_TASK_RESULT).result==0);
    assert(!strcmp(d->dosmode.directory,directory) && !strcmp(d->dosmode.profile_key,key));
    dp_cancel_dos_warning(d);
    /* Never treat a malformed/truncated new tail as the old profile-only form. */
    struct ciuki_message good=m;
    for(unsigned length=at+1;length<good.length;length++) {
        m=good;m.length=length;memset(m.data+length,0,sizeof(m.data)-length);
        assert(!desk_parse(&m,1,NULL,&packet));
    }
    m=good;desk_put32(m.data+at,0);assert(!desk_parse(&m,1,NULL,&packet));
    desk_put32(m.data+at,97);assert(!desk_parse(&m,1,NULL,&packet));
    m=good;m.data[at+4]='\n';assert(!desk_parse(&m,1,NULL,&packet));
    m=good;m.data[at+4]='%';desk_receive(d,i,&m);
    assert(es_last(i,DESK_TASK_RESULT).result==-EINVAL && !d->dosmode.state);
    /* A later global restart must not inherit the previous explicit cwd. */
    assert(!desk_dosmode_request(d,"",1) && !d->dosmode.directory[0]);dp_cancel_dos_warning(d);
    m=good;
    m.data[2]=0;assert(!desk_parse(&m,1,NULL,&packet));
    shutdown_cleanup();
    puts("PASS fx-bc placement: negotiated CREATE/CONFIGURE, move/minimize/maximize/relaunch, normal position survives maximization, clamp and invalid/old wire rejection");
}
