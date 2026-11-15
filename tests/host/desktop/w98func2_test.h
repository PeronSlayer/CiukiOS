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
