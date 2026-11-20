/* SPDX-License-Identifier: MIT -- production desktop input replay. */
static void w98func2_transport(void)
{
    setup();int a=window_new(42,"files");desk_focus(&d,a);
    struct desk_box content=desk_content(&d.clients[a]);unsigned start=fake_sent;
    key(DU_KEY_LALT,1);left(content.x+40,content.y+40);key(DU_KEY_LALT,0);desk_flush(&d,a);
    int alt_down=0,button=0,alt_up=0;
    for(unsigned k=start;k<fake_sent;k++) {
        struct desk_packet p;assert(desk_parse(&fake_messages[k],0,NULL,&p));
        if(p.opcode==DESK_KEY && p.event.code==DU_KEY_LALT) {
            if(p.event.value)alt_down=1;else {assert(button);alt_up=1;}
        }
        if(p.opcode==DESK_BUTTON && p.event.value) {assert(alt_down);button=1;}
    }
    assert(alt_down && button && alt_up);
    int b=window_new(43,"files");desk_move(&d,a,20,80);desk_move(&d,b,420,80);desk_focus(&d,a);
    key(DU_KEY_LALT,1);content=desk_content(&d.clients[a]);left(content.x+30,content.y+30);
    start=fake_sent;content=desk_content(&d.clients[b]);left(content.x+30,content.y+30);key(DU_KEY_LALT,0);desk_flush(&d,b);
    int transferred=0;
    for(unsigned k=start;k<fake_sent;k++)if(fake_destinations[k]==d.clients[b].channel) {
        struct desk_packet p;assert(desk_parse(&fake_messages[k],0,NULL,&p));
        if(p.opcode==DESK_KEY && p.event.code==DU_KEY_LALT && p.event.value)transferred=1;
        if(p.opcode==DESK_BUTTON && p.event.value)assert(transferred);
    }
    assert(transferred);desk_drop_client(&d,b);desk_focus(&d,a);

    struct desk_client *c=&d.clients[a];c->version=DESK_V3_VERSION;c->v3_id=c->window_id;c->v3_generation=1;c->v3_win32_hwnd=0x1234;
    struct desk_box task=desk_task_button(&d,a);start=fake_sent;
    right(task.x+4,task.y+4);desk_flush(&d,a);int menu=0;
    for(unsigned k=start;k<fake_sent;k++) {
        struct desk_packet p;assert(desk_parse(&fake_messages[k],0,NULL,&p));
        if(p.opcode==DESK_V3_SYSTEM_MENU) {assert(p.window_id==c->v3_id && p.generation==1);menu++;assert(!desk_parse(&fake_messages[k],1,NULL,&p));}
    }
    assert(menu==1 && !d.sh.levels);c->version=2;clean();
    puts("PASS fx-w98func2 Alt-click forwards Alt before the application button and balances release");
}
static void w98func2_windows(void)
{
    setup();int a=window_new(42,"files"),b=window_new(43,"calc"),c=window_new(44,"ciuknote");
    desk_focus(&d,a);desk_shell_message(&d,"Modal","Owned dialog",0);int dialog=d.focus;
    assert(d.clients[dialog].owner_id==d.clients[a].window_id);
    key(DU_KEY_LALT,1);tap(DU_KEY_TAB);assert(d.sh.switch_list[d.sh.switch_pick]!=a);key(DU_KEY_LALT,0);assert(d.focus!=dialog);
    desk_focus(&d,a);desk_minimize(&d,b);
    key(DU_KEY_LSHIFT,1);key(DU_KEY_LALT,1);tap(DU_KEY_TAB);
    int pick=d.sh.switch_list[d.sh.switch_pick];key(DU_KEY_LALT,0);key(DU_KEY_LSHIFT,0);
    assert(pick!=a && d.focus==desk_modal_target(&d,pick));
    desk_drop_client(&d,dialog);desk_focus(&d,c);
    if(d.clients[b].minimized)desk_minimize(&d,b);
    desk_focus(&d,c);desk_minimize(&d,a);int iconic=d.clients[a].minimized;
    key(DU_KEY_LSHIFT,1);alt(DU_KEY_ESC);key(DU_KEY_LSHIFT,0);
    assert(d.clients[a].minimized==iconic); /* reverse traversal never restores icons */
    if(d.clients[a].minimized)desk_minimize(&d,a);
    desk_arrange(&d,DESK_ARRANGE_CASCADE);struct desk_box placed=d.clients[b].frame;
    key(DU_KEY_LSHIFT,1);win(KEY_M);key(DU_KEY_LSHIFT,0);
    assert(!memcmp(&placed,&d.clients[b].frame,sizeof(placed)) && desk_arrange_undo_kind(&d)==DESK_ARRANGE_CASCADE);
    /* A tool window has no task button and cannot be minimized by Win+M. */
    d.clients[c].owned_sub=1;desk_focus(&d,b);win(0x20);
    assert(d.sh.desktop_raised && !d.clients[c].minimized && !desk_scene_visible(&d,&d.clients[c]));
    assert(desk_hit(&d,d.clients[c].frame.x+20,d.clients[c].frame.y+50)<0);
    frame_matches("desktop covers tool window");
    desk_move(&d,c,500,80);frame_matches("covered window move cannot copy over desktop");
    d.clients[c].native_flags=DESK_NATIVE_TOPMOST;assert(desk_scene_visible(&d,&d.clients[c]));
    d.clients[c].native_flags=0;

    win(0x20);assert(!d.sh.desktop_raised && desk_scene_visible(&d,&d.clients[c]));
    clean();puts("PASS fx-w98func2 modal/reverse/iconic switching, Show Desktop scene and Minimize-only restore");
}
static void w98func2_editors(void)
{
    setup();int run=desk_internal_open(&d,DESK_INTERNAL_RUN);assert(run>=0);
    strcpy(d.sh.run_text,"alpha beta");d.sh.run_length=10;d.sh.run->cursor=10;d.sh.run->select_all=0;
    key(DU_KEY_LCTRL,1);key(DU_KEY_LSHIFT,1);tap(DU_KEY_LEFT);key(DU_KEY_LSHIFT,0);key(DU_KEY_LCTRL,0);
    assert(d.sh.text_editor && d.sh.text_editor->widgets[0].anchor==10 && d.sh.text_editor->widgets[0].cursor==6);
    with(DU_KEY_LCTRL,0x2e);assert(!strcmp(du_clipboard_get(),"beta"));
    with(DU_KEY_LCTRL,0x2d);assert(!strcmp(d.sh.run_text,"alpha "));
    with(DU_KEY_LCTRL,0x2c);assert(!strcmp(d.sh.run_text,"alpha beta"));
    with(DU_KEY_LCTRL,0x1e);foreign_clip_text("shared text");with(DU_KEY_LCTRL,0x2f);assert(!strcmp(d.sh.run_text,"shared text"));
    struct du_rect field=d.sh.text_editor->widgets[0].box;
    d.now_ns+=1000000000ull;left(field.x+12,field.y+10);d.now_ns+=20000000ull;left(field.x+12,field.y+10);
    struct du_widget *w=&d.sh.text_editor->widgets[0];assert(w->cursor!=w->anchor && !(w->anchor==0 && w->cursor==strlen(w->text)));
    right(field.x+12,field.y+10);assert(d.sh.text_editor->popup);tap(DU_KEY_ESC);assert(!d.sh.text_editor->popup && d.clients[run].window);
    tap(KEY_MENU);assert(d.sh.text_editor->popup);tap(DU_KEY_ESC);
    desk_drop_client(&d,run);d.sh.folder=calloc(1,sizeof(*d.sh.folder));assert(d.sh.folder);d.sh.folder->editing=-1;d.now_ns+=1000000000ull;left(d.sh.icons[0].box.x+d.sh.icons[0].box.w/2,d.sh.icons[0].box.y+20);tap(DU_KEY_F2);
    assert(d.sh.icon_editing==0);with(DU_KEY_LCTRL,0x1e);du_clipboard_set("My renamed computer");with(DU_KEY_LCTRL,0x2f);
    assert(!strcmp(d.sh.icon_edit,"My renamed computer"));with(DU_KEY_LCTRL,0x2c);assert(strcmp(d.sh.icon_edit,"My renamed computer"));
    with(DU_KEY_LCTRL,0x2f);tap(DU_KEY_ENTER);assert(!strcmp(d.sh.icons[0].label,"My renamed computer"));
    free(d.sh.folder);d.sh.folder=NULL;
    clean();puts("PASS fx-w98func2 Run/rename shared edits: word selection, clipboard, Undo, double click and context menus");
}
static void w98func2_shutdown_clock_paging(void)
{
    setup();int shut=desk_internal_open(&d,DESK_INTERNAL_SHUTDOWN);assert(shut>=0);
    tap(DU_KEY_TAB);assert(d.sh.shutdown_ui && d.sh.shutdown_ui->dialog.focus==0);
    tap(DU_KEY_TAB);assert(d.sh.shutdown_ui->dialog.focus==1);tap(DU_KEY_ENTER);
    assert(!d.clients[shut].window && !d.sh.want_power);
    shut=desk_internal_open(&d,DESK_INTERNAL_SHUTDOWN);tap(DU_KEY_UP);
    int selected=d.sh.shutdown_sel;tap(DU_KEY_UP);assert(d.sh.shutdown_sel!=selected); /* wraps the radio group */
    with(DU_KEY_LSHIFT,DU_KEY_TAB);assert(d.sh.shutdown_ui->dialog.focus==2);tap(DU_KEY_ENTER);
    assert(!strcmp(launched,"help") && !d.sh.want_power);tap(DU_KEY_ESC);assert(!d.clients[shut].window);
    struct desk_box clock=desk_shell_clock_box(&d);point(clock.x+4,clock.y+4);d.now_ns+=2000000000ull;desk_shell_tick(&d);
    assert(d.sh.tooltip==1);unsigned before=launch_count;
    left(clock.x+4,clock.y+4);d.now_ns+=20000000ull;left(clock.x+4,clock.y+4);
    assert(launch_count==before+1 && !strcmp(launched,"control") && !strcmp(launched_arg,"--panel=datetime"));
    int first=window_new(50,"files");for(int k=0;k<10;k++)window_new(51+k,"calc");
    d.width=180;int cap,page;assert(desk_task_pages(&d,&cap,&page)>1);
    struct desk_box pager=desk_task_pager(&d,-1);left(pager.x+3,pager.y+3);
    assert(d.sh.task_page_manual);int old=d.sh.task_page;
    event(CIUKI_INPUT_WHEEL,0,-1,0);assert(d.sh.task_page!=old || old==desk_task_pages(&d,&cap,&page)-1);
    while(d.sh.task_page) {pager=desk_task_pager(&d,-1);left(pager.x+3,pager.y+3);}
    assert(desk_task_button(&d,first).w);d.width=W;
    clean();puts("PASS fx-w98func2 shutdown Tab/Shift+Tab/radios/buttons/Esc, clock tooltip/Date-Time and mouse/wheel task paging");
}
#include "../../../sdk/win32/include/w32/server.h"
static int w98_document_stat(void *ctx,const char *path,struct fm_meta *m)
{(void)ctx;if(strcmp(path,"/Documents/Recent.w98"))return -ENOENT;*m=(struct fm_meta){.type=FM_FILE,.size=5};return 0;}
static uint32_t w98_registry(const void *wire,uint32_t bytes,void *output,uint32_t cap,uint32_t *used)
{
    (void)bytes;const struct w32r_request *q=wire;const char *path=(const char *)(q+1),*value=NULL;
    struct w32r_reply *r=output;*r=(struct w32r_reply){.version=1};*used=sizeof(*r);
    if(q->op==W32R_OPEN) {
        r->key=!strcmp(path,".w98")?1:!strcmp(path,"w98.document\\shell")?2:!strcmp(path,"w98.document\\shell\\open\\command")?3:0;
        if(!r->key)r->error=2;
    } else if(q->op==W32R_QUERY) {
        value=q->key==1?"w98.document":q->key==2?"open":"\"/Programs/windows.exe\" \"%1\"";
        r->type=1;r->data_bytes=(uint32_t)(strlen(value)+1)*2;assert(cap>=sizeof(*r)+r->data_bytes);
        unsigned char *p=(unsigned char *)(r+1);for(unsigned k=0;k<=strlen(value);k++){p[k*2]=(unsigned char)value[k];p[k*2+1]=0;}
        *used+=r->data_bytes;
    } else assert(q->op==W32R_CLOSE);
    return 0;
}
static int w98_document_launch(const struct desk_launch_record *r)
{assert(!strcmp(r->target,"/Programs/windows.exe") && strstr(r->arguments,"Recent.w98"));return 42;}
static void w98func2_start_documents(void)
{
    setup();g20_snapshot();d.sh.custom->entries[0].folder=SH_ROOT_PROGRAMS;
    strcpy(d.sh.custom->entries[0].path,"/Documents/Selected folder");
    desk_menu_open(&d,SH_MENU_START,0,0);struct sh_menu *m=&d.sh.menus[0];
    right(m->box.x+60,g20_menu_y(m,0));g20_menu_click("Explore");
    assert(!strcmp(launched,"files") && !strcmp(launched_arg,"--explore /Documents/Selected folder"));
    d.sh.cfg.recent_count=1;strcpy(d.sh.cfg.recent[0],"/Documents/Recent.w98");
    desk_menu_open(&d,SH_MENU_DOCUMENTS,20,20);d.sh.menus[0].hot=0;tap(DU_KEY_ENTER);
    assert(!strcmp(d.sh.custom_open,"/Documents/Recent.w98"));
    struct fm_vfs fs={.stat_path=w98_document_stat};fm_registry_exchange=w98_registry;
    assert(!sh_open_path(&fs,d.sh.custom_open,w98_document_launch));fm_registry_exchange=NULL;
    free(d.sh.custom);d.sh.custom=NULL;clean();
    puts("PASS fx-w98func2 raw Start Explore selects folder in Explorer view and Documents uses registered Win32 association");
}
/* runbox-fix: the QEMU runner types a Run command one key at a time (US layout,
 * Shift around upper case and ':'), with the Welcome window open behind Run. */
static void runner_type(const char *text,uint64_t step_ns)
{
    static const char row[]="1234567890-=\0\0qwertyuiop[]\0\0asdfghjkl;'`\0\\zxcvbnm,./";
    for(const char *p=text;*p;p++) {
        char ch=*p,low=ch>='A' && ch<='Z' ? (char)(ch-'A'+'a') : ch==':' ? ';' : ch;
        int shift=(ch>='A' && ch<='Z') || ch==':',code=0;
        for(unsigned k=0;k<sizeof(row)-1;k++) if(row[k]==low) {code=(int)k+2;break;}
        assert(code);
        if(shift){d.now_ns+=step_ns;key(DU_KEY_LSHIFT,1);}
        d.now_ns+=step_ns;key(code,1);event(CIUKI_INPUT_TEXT,(unsigned char)ch,0,0);d.now_ns+=step_ns;key(code,0);
        if(shift){d.now_ns+=step_ns;key(DU_KEY_LSHIFT,0);}
        /* fx-deskopen: with the clock still (step 0) Run's zoom holds its box, and the frame's
         * damage is presented around it (more rectangles); the fake keeps 64 a step, none read here. */
        fake_presents=0;
        desk_shell_tick(&d);(void)desk_redraw(&d);
    }
}
static void w98func2_runner_typing(void)
{
    static const uint64_t steps[]={0,1000000ull,20000000ull,100000000ull};
    for(unsigned s=0;s<sizeof(steps)/sizeof(steps[0]);s++) {
        setup();int welcome=window_new(42,"files");desk_focus(&d,welcome);
        win(0x13);int run=d.focus;assert(run>=0 && d.clients[run].internal==DESK_INTERNAL_RUN);
        struct desk_run_history h;memset(&h,0,sizeof(h));
        strcpy(h.commands[0],"notepad");strcpy(h.commands[1],"C:\\WINDOWS\\CALC.EXE");strcpy(h.order,"ab");
        if(s&1) {desk_run_history_ready(&d,&h);assert(d.sh.run->select_all);}
        runner_type("C:\\WINDOWS\\CDPLAY",steps[s]);
        if(!(s&1)) desk_run_history_ready(&d,&h); /* the MRU read finishes while the command is typed */
        runner_type("ER.EXE",steps[s]);
        if(strcmp(d.sh.run_text,"C:\\WINDOWS\\CDPLAYER.EXE")) {fprintf(stderr,"runner typing step %llu ns: Run field '%s'\n",(unsigned long long)steps[s],d.sh.run_text);abort();}
        /* Typed and then erased: the late list still leaves the field to the user. */
        for(int k=0;k<23;k++)tap(DU_KEY_BACKSPACE);
        assert(!d.sh.run_length);desk_run_history_ready(&d,&h);assert(!d.sh.run_length && !d.sh.run->select_all);
        runner_type("NOTEPAD",steps[s]);assert(!strcmp(d.sh.run_text,"NOTEPAD"));
        clean();
    }
    puts("PASS runbox-fix runner-speed Shift typing keeps the whole Run command");
}
static void w98func2_cases(void)
{
    w98func2_runner_typing();
    w98func2_transport();w98func2_start_documents();w98func2_windows();w98func2_editors();w98func2_shutdown_clock_paging();
}

/* Review regressions: raw shell input, production editor and form widgets. */
static void revfix_rename_begin(void)
{
    d.sh.folder=calloc(1,sizeof(*d.sh.folder));assert(d.sh.folder);d.sh.folder->editing=-1;
    desk_focus(&d,-1);d.sh.icon_selected=0;tap(DU_KEY_F2);assert(d.sh.icon_editing==0);
}
static void revfix_edit_lifetime(void)
{
    setup();int run=desk_internal_open(&d,DESK_INTERNAL_RUN);
    strcpy(d.sh.run_text,"alpha beta");d.sh.run_length=10;d.sh.run->cursor=10;d.sh.run->select_all=0;
    with(DU_KEY_LCTRL,0x1e);du_clipboard_set("changed text");with(DU_KEY_LCTRL,0x2f);
    key(DU_KEY_LSHIFT,1);tap(DU_KEY_LEFT);tap(DU_KEY_LEFT);key(DU_KEY_LSHIFT,0);
    struct du_widget *rw=&d.sh.text_editor->widgets[0];size_t cursor=rw->cursor,anchor=rw->anchor;
    assert(cursor!=anchor && rw->edit_undo.kind);
    revfix_rename_begin();
    with(DU_KEY_LCTRL,0x1e);du_clipboard_set("renamed computer");with(DU_KEY_LCTRL,0x2f);
    key(DU_KEY_LSHIFT,1);tap(DU_KEY_LEFT);key(DU_KEY_LSHIFT,0);
    struct du_widget *iw=&d.sh.text_editor->widgets[0];size_t ic=iw->cursor,ia=iw->anchor;
    for(int k=0;k<3;k++) {desk_composite(&d,(struct desk_box){0,0,W,H});}
    assert(iw->cursor==ic && iw->anchor==ia && iw->edit_undo.kind);
    assert(rw->cursor==cursor && rw->anchor==anchor && rw->edit_undo.kind);
    with(DU_KEY_LCTRL,0x2c);assert(strcmp(d.sh.icon_edit,"renamed computer"));
    desk_focus(&d,run);with(DU_KEY_LCTRL,0x2c);assert(!strcmp(d.sh.run_text,"alpha beta"));
    free(d.sh.folder);d.sh.folder=NULL;clean();puts("PASS revfix 1 independent Run/rename selection and Undo survive alternating repaint");
}
static void revfix_popup_shortcuts(void)
{
    for(int chord=0;chord<5;chord++) {
        setup();int other=window_new(42,"files"),run=desk_internal_open(&d,DESK_INTERNAL_RUN);(void)other;
        tap(KEY_MENU);assert(d.sh.text_editor && d.sh.text_editor->popup);
        struct du_ui *u=d.sh.text_editor;
        if(chord==0) {alt(DU_KEY_TAB);assert(d.focus!=run);}
        else if(chord==1) {alt(DU_KEY_F4);assert(!d.clients[run].window);u=NULL;}
        else if(chord==2) {with(DU_KEY_LCTRL,DU_KEY_ESC);assert(d.sh.levels);}
        else if(chord==3) {alt(DU_KEY_SPACE);assert(d.sh.levels && d.sh.menus[0].kind==SH_MENU_TASK);}
        else {win(0x12);assert(!strcmp(launched,"files"));}
        if(u)assert(!u->popup);
        clean();
    }
    puts("PASS revfix 5 edit popups yield Alt+Tab, Alt+F4, Ctrl+Esc, Alt+Space and Win+E");
}
static void revfix_menu_priority(void)
{
    for(int shutdown=0;shutdown<2;shutdown++) {
        setup();int index=desk_internal_open(&d,shutdown?DESK_INTERNAL_SHUTDOWN:DESK_INTERNAL_RUN);
        struct desk_box content=desk_content(&d.clients[index]);
        if(!shutdown) {strcpy(d.sh.run_text,"alpha beta");d.sh.run_length=10;d.sh.run->cursor=10;d.sh.run->select_all=0;tap(DU_KEY_LEFT);}
        else tap(DU_KEY_UP);
        struct du_widget *w=shutdown?NULL:&d.sh.text_editor->widgets[0];
        size_t cursor=w?w->cursor:0,anchor=w?w->anchor:0;int sel=d.sh.shutdown_sel;
        alt(DU_KEY_SPACE);assert(d.sh.levels);
        struct sh_menu *m=&d.sh.menus[0];m->box.x=content.x+50;m->box.y=content.y+40;
        /* The menu background overlaps Open / the first shutdown radio. */
        left(content.x+60,content.y+52);
        if(w)assert(w->cursor==cursor && w->anchor==anchor && !w->pressed);
        else assert(d.sh.shutdown_sel==sel && d.sh.shutdown_ui->dialog.capture<0);
        assert(d.sh.levels);clean();
    }
    puts("PASS revfix 6 shell menus own pointer input above Run and Shutdown controls");
}
static void revfix_shutdown_activation(void)
{
    setup();int shut=desk_internal_open(&d,DESK_INTERNAL_SHUTDOWN);tap(DU_KEY_TAB);
    int other=window_new(42,"files");desk_move(&d,other,500,70);desk_focus(&d,other);
    struct du_rect button=d.sh.shutdown_ui->dialog.items[0].box;
    point(button.x+10,button.y+10);event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0);
    assert(d.focus==shut && !d.sh.want_power && d.sh.shutdown_ui->dialog.capture==0);
    point(2,2);event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,0,0);
    assert(!d.sh.want_power && d.clients[shut].window && d.sh.shutdown_ui->dialog.capture<0);
    button=d.sh.shutdown_ui->dialog.items[1].box;left(button.x+10,button.y+10);
    assert(!d.clients[shut].window && !d.sh.want_power);
    clean();puts("PASS revfix 7 activating Shutdown button captures, drag-off cancels, release inside activates");
}
static void revfix_shutdown_frame(void)
{
    setup();int shut=desk_internal_open(&d,DESK_INTERNAL_SHUTDOWN);
    struct desk_box content=desk_content(&d.clients[shut]);
    left(content.x+content.w-12,content.y+8);
    assert(d.clients[shut].window && d.sh.shutdown_ui && !d.sh.shutdown_ui->dialog.dragging);
    left(content.x+20,content.y+8);assert(!d.sh.shutdown_ui->dialog.dragging);
    assert(d.sh.shutdown_ui->dialog.box.y==d.clients[shut].frame.y);
    clean();puts("PASS revfix 8 Shutdown client has no invisible caption or Close target");
}
static void revfix_clip_offer(int owner,unsigned op,unsigned format,unsigned flags,const void *data,unsigned bytes)
{
    static unsigned serial;
    struct desk_clip_wire q={.serial=++serial,.op=op,.format=format,.flags=flags,.bytes=bytes,.token=op==DESK_CLIP_OPEN ? 0x98u : 0};
    struct ciuki_message m;int fd=-1;
    if(bytes) {
        uint32_t width,height;desk_clip_dims(bytes,&width,&height);fd=ciuki_surface_create(width,height,1);
        void *map=fake_ops.map(fd,PROT_READ);assert(map);memcpy(map,data,bytes);
        struct ciuki_surface_info info;assert(!fake_ops.info(fd,&info));fake_ops.unmap(map,info.allocation_bytes);
    }
    assert(!desk_clip_message(&m,2,1,&q,fd));m.data[2]=(uint8_t)d.clients[owner].minor;m.sender_pid=d.clients[owner].pid;
    desk_flush(&d,owner);desk_clip_tick(&d);
    desk_receive(&d,owner,&m);desk_clip_tick(&d);assert(d.clients[owner].window);
}
static int revfix_render_seen(unsigned from,unsigned format)
{
    for(unsigned k=from;k<fake_sent;k++) {
        struct desk_packet p;assert(desk_parse(&fake_messages[k],0,NULL,&p));
        if(p.opcode==DESK_CLIPBOARD_EVENT && p.clip.kind==DESK_CLIP_RENDER && p.clip.format==format)return 1;
    }
    return 0;
}
static void revfix_delayed_paste(void)
{
    for(int rename=0;rename<2;rename++)for(int outcome=0;outcome<7;outcome++) {
        setup();int owner=window_new(42,"files"),run=-1;
        if(rename)revfix_rename_begin();
        else run=desk_internal_open(&d,DESK_INTERNAL_RUN);
        du_clip_bind(desk_clip_local,&d);
        revfix_clip_offer(owner,DESK_CLIP_OPEN,0,0,NULL,0);
        revfix_clip_offer(owner,DESK_CLIP_EMPTY,0,0,NULL,0);
        revfix_clip_offer(owner,DESK_CLIP_PUT,1,DESK_CLIP_DELAYED,NULL,0);
        revfix_clip_offer(owner,DESK_CLIP_PUT,16,DESK_CLIP_DELAYED,NULL,0);
        revfix_clip_offer(owner,DESK_CLIP_CLOSE,0,0,NULL,0);
        with(DU_KEY_LCTRL,0x1e);assert(d.sh.text_editor);struct du_widget *w=&d.sh.text_editor->widgets[0];
        char before[DU_TEXT_MAX];snprintf(before,sizeof(before),"%s",w->text);size_t cursor=w->cursor,anchor=w->anchor;
        unsigned sent=fake_sent;
        if(outcome==0 || outcome==6) {
            tap(KEY_MENU);assert(d.sh.text_editor->popup && !(d.sh.text_editor->text_menu[3].flags&DU_ITEM_DISABLED));
            assert(!desk_clip_local_status(&d));
            /* The keyboard Paste mnemonic uses the same asynchronous route. */
            if(outcome==0)tap(0x19);
            else {
                struct du_popup_box popup;assert(du_menu_popup(d.sh.text_editor,0,&popup));
                left(popup.box.x+20,popup.box.y+3+3*DU_MENU_ITEM_H+DU_MENU_ITEM_H/2);
            }
        } else with(DU_KEY_LCTRL,0x2f);
        assert(desk_clip_local_status(&d)==1 && !strcmp(w->text,before) && w->cursor==cursor && w->anchor==anchor);
        assert(desk_clip_wake(&d,d.now_ns)==d.now_ns+10000000ull);
        desk_flush(&d,owner);desk_clip_tick(&d);assert(revfix_render_seen(sent,1));
        if(outcome==1) {d.now_ns+=DESK_CLIP_RENDER_NS;desk_clip_tick(&d);desk_shell_tick(&d);}
        else if(outcome==2) {desk_drop_client(&d,owner);desk_clip_tick(&d);desk_shell_tick(&d);}
        else if(outcome==3) {tap(0x2d);assert(!strcmp(w->text,"x"));}
        else if(outcome==4) {desk_focus(&d,owner);}
        else if(outcome==5) {if(rename)tap(DU_KEY_ESC);else desk_drop_client(&d,run);}
        if(outcome!=1 && outcome!=2) {
            sent=fake_sent;revfix_clip_offer(owner,DESK_CLIP_PUT,1,DESK_CLIP_RENDERED,"delayed text",13);
            if(outcome==0 || outcome==6)assert(revfix_render_seen(sent,16));
            uint8_t locale[4];desk_put32(locale,0x409);
            revfix_clip_offer(owner,DESK_CLIP_PUT,16,DESK_CLIP_RENDERED,locale,4);
            desk_shell_tick(&d);
        }
        if(outcome==0 || outcome==6) {
            assert(!strcmp(w->text,"delayed text"));with(DU_KEY_LCTRL,0x2c);assert(!strcmp(w->text,before));
        } else if(outcome==1 || outcome==2 || outcome==4) {
            assert(!strcmp(w->text,before) && w->cursor==cursor && w->anchor==anchor);
        } else if(outcome==3)assert(!strcmp(w->text,"x"));
        if(outcome<5 || rename)assert(!d.sh.text_paste);
        if(rename) {free(d.sh.folder);d.sh.folder=NULL;}
        clean();
    }
    puts("PASS revfix 2 delayed Run/rename Paste renders source then locale, preserves failure selection and cancels stale targets");
}
static void revfix_paste_status(void)
{
    setup();desk_internal_open(&d,DESK_INTERNAL_RUN);
    strcpy(d.sh.run_text,"selected");d.sh.run_length=8;d.sh.run->cursor=8;d.sh.run->select_all=1;
    assert(!du_clip_open() && !du_clip_empty() && !du_clip_close());
    with(DU_KEY_LCTRL,0x2f);with(DU_KEY_LCTRL,0x2f);
    assert(!strcmp(d.sh.run_text,"selected")); /* repeated missing-format reads */
    foreign_clip_text("published");assert(!du_clip_open());with(DU_KEY_LCTRL,0x2f);
    assert(!strcmp(d.sh.run_text,"selected"));assert(!du_clip_close()); /* busy opener */
    foreign_clip_text("");with(DU_KEY_LCTRL,0x2f);assert(!d.sh.run_text[0]);
    with(DU_KEY_LCTRL,0x2c);assert(!strcmp(d.sh.run_text,"selected"));
    clean();puts("PASS revfix 2 missing/busy clipboard preserves selection; valid empty text replaces it with Undo");
}
static void revfix_cases(void)
{
    const char *which=getenv("CIUKI_REVFIX_CASE");
    if(!which || !strcmp(which,"1"))revfix_edit_lifetime();
    if(!which || !strcmp(which,"2")) {revfix_delayed_paste();revfix_paste_status();}
    if(!which || !strcmp(which,"5"))revfix_popup_shortcuts();
    if(!which || !strcmp(which,"6"))revfix_menu_priority();
    if(!which || !strcmp(which,"7"))revfix_shutdown_activation();
    if(!which || !strcmp(which,"8"))revfix_shutdown_frame();
}
