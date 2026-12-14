/* SPDX-License-Identifier: MIT
 * fx-19: desktop multi-selection, rubber band, keyboard selection and the
 * shell drag session (desktop and Files sources; desktop, folder icon,
 * Trash, Files, WM_DROPFILES and taskbar targets) through the production
 * shell, folder, input and client code. Included by desktop_folder_test.c. */
static void dnd_click(int x, int y, unsigned modifiers, int button)
{
    d.sh.modifiers=modifiers; d.mouse_x=x; d.mouse_y=y; d.now_ns+=1000000000ull;
    desk_shell_button(&d,button,1); desk_shell_button(&d,button,0); d.sh.modifiers=0;
}
static void dnd_at(const char *name, int *x, int *y)
{ int k=named(name); if(k<0){fprintf(stderr,"missing desktop object: %s\n",name);for(int i=0;i<d.sh.icon_count;i++)fprintf(stderr,"  icon: %s\n",d.sh.icons[i].label);} assert(k>=0); *x=d.sh.icons[k].box.x+48; *y=d.sh.icons[k].box.y+30; }
static int dnd_marked(const char *name) { int k=named(name); assert(k>=0); return desk_shell_icon_marked(&d,k); }
static int dnd_count(void) { int n=0; for (int k=0;k<d.sh.icon_count;k++) n+=desk_shell_icon_marked(&d,k); return n; }
static void dnd_move(int x, int y) { d.mouse_x=x; d.mouse_y=y; desk_shell_motion(&d); }
/* fx-deskicons: the grid cell nearest to an icon cell's corner (a tie goes to the upper-left cell). */
static void dnd_cell(int x, int y, int *gx, int *gy)
{
    int cw=d.sh.icons[0].box.w,ch=d.sh.icons[0].box.h,top=DESK_TOPBAR+10;
    int c=x>8 ? (x-8+(cw-1)/2)/cw : 0, r=y>top ? (y-top+(ch-1)/2)/ch : 0;
    *gx=8+c*cw; *gy=top+r*ch;
}
static void dnd_layout(void)
{
    static const char *names[]={"dnd-a.txt","dnd-b.txt","dnd-c.txt","DndFolder"};
    static const int xy[][2]={{300,200},{400,200},{300,300},{600,200}};
    for (unsigned i=0;i<4;i++) assert(cfg_icon_move_at(&d.sh.cfg,names[i],d.width,d.height,xy[i][0],xy[i][1]));
    command(DF_REFRESH,-1); desk_folder_changed(&d);
    for (unsigned i=0;i<4;i++) { int k=named(names[i]); assert(k>=0 && d.sh.icons[k].box.x==xy[i][0]); }
}
static void dnd_files(void)
{
    static const char *names[]={DESK_FOLDER "/dnd-a.txt",DESK_FOLDER "/dnd-b.txt",DESK_FOLDER "/dnd-c.txt"};
    for (unsigned i=0;i<3;i++) if (fake_lookup(names[i])<0) fake_file(names[i],10+i,(unsigned char)i);
    if (fake_lookup(DESK_FOLDER "/DndFolder")<0) fake_create(DESK_FOLDER "/DndFolder",FM_DIR);
    dnd_layout();
}
static int last_message(int client, unsigned opcode, struct desk_packet *p)
{
    desk_flush(&d,client);
    for (int i=(int)fake_sent-1;i>=0;i--) if (fake_messages[i].data[1]==opcode) { assert(desk_parse(&fake_messages[i],0,NULL,p)); return 1; }
    return 0;
}
static void fx19_desktop_cases(void)
{
    close_message(); for (int k=0;k<d.sh.icon_count;k++) d.sh.icons[k].selected=0;
    d.sh.icon_selected=-1; d.sh.focus_unselected=0;
    assert(cfg_icons_arrange_at(&d.sh.cfg,d.width,d.height)); /* isolate the marquee area from preceding manual drags */
    dnd_files();
    int ax,ay,bx,by,cx,cy,fx,fy; dnd_at("dnd-a.txt",&ax,&ay); dnd_at("dnd-b.txt",&bx,&by); dnd_at("dnd-c.txt",&cx,&cy); dnd_at("DndFolder",&fx,&fy);
    /* Click, Ctrl+click adds, Ctrl+click on a selected icon toggles it at release, Shift+click selects the rectangle. */
    dnd_click(ax,ay,0,1); assert(dnd_count()==1 && dnd_marked("dnd-a.txt"));
    dnd_click(bx,by,DU_CTRL,1); assert(dnd_count()==2 && dnd_marked("dnd-b.txt"));
    dnd_click(ax,ay,DU_CTRL,1); assert(dnd_count()==1 && !dnd_marked("dnd-a.txt") && d.sh.icon_selected==named("dnd-a.txt"));
    dnd_click(bx,by,0,1); dnd_click(cx,cy,DU_SHIFT,1);
    assert(dnd_marked("dnd-a.txt") && dnd_marked("dnd-b.txt") && dnd_marked("dnd-c.txt") && !dnd_marked("DndFolder"));
    /* A press on a selected icon keeps the selection; the click applies at release. */
    d.now_ns+=1000000000ull; d.mouse_x=ax; d.mouse_y=ay; desk_shell_button(&d,1,1); assert(dnd_count()==3);
    desk_shell_button(&d,1,0); assert(dnd_count()==1 && dnd_marked("dnd-a.txt"));
    puts("PASS fx-19 desktop selection: click, Ctrl toggle (deferred on a selected icon), Shift rectangle from the anchor, press keeps the selection");

    /* Rubber band from empty space: plain replaces, Ctrl toggles, Shift adds. */
    d.now_ns+=1000000000ull; d.mouse_x=290; d.mouse_y=470; desk_shell_button(&d,1,1);     assert(d.sh.band); assert(dnd_count()==0);
    dnd_move(300,350); dnd_move(350,250);
    assert(dnd_marked("dnd-a.txt") && dnd_marked("dnd-c.txt") && !dnd_marked("dnd-b.txt") && !dnd_marked("DndFolder"));
    capture("desktop-fx19-marquee"); cache_equivalent();
    desk_shell_button(&d,1,0); assert(!d.sh.band && dnd_count()==2);
    d.sh.modifiers=DU_CTRL; d.now_ns+=1000000000ull; d.mouse_x=290; d.mouse_y=470; desk_shell_button(&d,1,1); dnd_move(350,250); desk_shell_button(&d,1,0);
    assert(dnd_count()==0);
    dnd_click(bx,by,0,1);
    d.sh.modifiers=DU_SHIFT; d.now_ns+=1000000000ull; d.mouse_x=290; d.mouse_y=470; desk_shell_button(&d,1,1); dnd_move(350,250); desk_shell_button(&d,1,0);
    d.sh.modifiers=0; assert(dnd_count()==3 && dnd_marked("dnd-b.txt"));
    dnd_click(700,500,0,1); assert(dnd_count()==0);
    puts("PASS fx-19 desktop rubber band: dotted XOR band, plain/Ctrl toggle/Shift add, empty click clears, cached layer matches a fresh render");

    /* Keyboard: Ctrl+A, arrows, Shift+arrows, Ctrl+arrows and Ctrl+Space. */
    d.sh.icon_selected=named("dnd-a.txt"); d.sh.focus_unselected=0; d.sh.anchor=d.sh.icon_selected;
    desk_shell_key(&d,0x1d,1); key(0x1e); desk_shell_key(&d,0x1d,0); assert(dnd_count()==d.sh.icon_count);
    key(DU_KEY_RIGHT); assert(dnd_count()==1 && dnd_marked("dnd-b.txt"));
    desk_shell_key(&d,0x2a,1); key(DU_KEY_LEFT); desk_shell_key(&d,0x2a,0); assert(dnd_marked("dnd-a.txt") && dnd_marked("dnd-b.txt") && dnd_count()==2);
    desk_shell_key(&d,0x1d,1); key(DU_KEY_DOWN); assert(d.sh.icon_selected==named("dnd-c.txt") && !dnd_marked("dnd-c.txt"));
    key(DU_KEY_SPACE); desk_shell_key(&d,0x1d,0); assert(dnd_marked("dnd-c.txt") && dnd_count()==3);
    puts("PASS fx-19 desktop keyboard selection: Ctrl+A, arrows, Shift+arrows, Ctrl+arrows, Ctrl+Space");
    key(DU_KEY_SPACE); assert(!dnd_marked("dnd-c.txt") && dnd_count()==2);
    key(DU_KEY_SPACE); assert(dnd_marked("dnd-c.txt") && dnd_count()==3);
    int anchor=d.sh.anchor;
    d.sh.modifiers=DU_CTRL; key(DU_KEY_END);
    assert(d.sh.icon_selected==d.sh.icon_count-1 && d.sh.anchor==anchor && dnd_count()==3);
    d.sh.modifiers=DU_CTRL|DU_SHIFT; key(DU_KEY_HOME);
    assert(d.sh.icon_selected==0 && d.sh.anchor==anchor && dnd_marked("dnd-c.txt"));
    d.sh.modifiers=0;
    dnd_click(bx,by,0,1); d.sh.anchor=-1;
    dnd_click(cx,cy,DU_SHIFT,1);
    assert(d.sh.anchor==named("dnd-b.txt") && dnd_marked("dnd-b.txt") && dnd_marked("dnd-c.txt"));
    dnd_click(bx,by,0,1); dnd_click(cx,cy,DU_CTRL|DU_SHIFT,1);
    assert(d.sh.anchor==named("dnd-b.txt") && dnd_marked("dnd-c.txt"));
    puts("PASS fx-select desktop: Space toggles, Ctrl+Home/End focus, Ctrl+Shift ranges preserve the anchor");

    /* An off-screen desktop column becomes reachable during a stationary
     * marquee at the edge; scrolling back keeps the logical origin. */
    int k=named("dnd-c.txt"), old_x=d.sh.icons[k].box.x;
    d.sh.icons[k].box.x=(int)d.width+40;
    dnd_click(700,500,0,1);
    d.mouse_x=700; d.mouse_y=450; desk_shell_button(&d,1,1); assert(d.sh.band);
    dnd_move((int)d.width-1,250);
    for (int t=0;t<8;t++) { d.now_ns+=60000000ull; desk_shell_tick(&d); }
    assert(d.sh.icon_scroll>0 && dnd_marked("dnd-c.txt"));
    int origin=d.sh.band_x0+d.sh.icon_scroll;
    dnd_move(0,250);
    for (int t=0;t<8;t++) { d.now_ns+=60000000ull; desk_shell_tick(&d); }
    assert(!d.sh.icon_scroll && d.sh.band_x0==origin);
    desk_shell_button(&d,1,0); d.sh.icons[k].box.x=old_x; d.sh.background_valid=0;
    puts("PASS fx-select desktop marquee: timed edge scrolling and stable logical origin");

    /* Delete acts on the whole selection: one Recycle Bin job, one confirmation. */
    dnd_click(ax,ay,0,1); dnd_click(bx,by,DU_CTRL,1); key(DU_KEY_DELETE); desk_folder_service(&d);
    assert(!strcmp(d.sh.message_title,"Confirm Multiple File Delete") && strstr(d.sh.message_text,"send these 2 items to the Recycle Bin")); confirm(); settle();
    assert(fake_lookup(DESK_FOLDER "/dnd-a.txt")<0 && fake_lookup(DESK_FOLDER "/dnd-b.txt")<0);
    assert(in_bin("dnd-a.txt")==1 && in_bin("dnd-b.txt")==1);
    puts("PASS fx-19 desktop multi-item Delete: one Recycle Bin job and one confirmation for the whole selection");

    /* Drag a multi-selection onto a folder icon: same drive moves; Ctrl copies; the image and cursor follow. */
    dnd_files(); dnd_at("dnd-a.txt",&ax,&ay); dnd_at("dnd-b.txt",&bx,&by); dnd_at("DndFolder",&fx,&fy);
    dnd_click(ax,ay,0,1); dnd_click(bx,by,DU_CTRL,1);
    d.now_ns+=1000000000ull; d.mouse_x=ax; d.mouse_y=ay; desk_shell_button(&d,1,1);
    dnd_move(ax+3,ay+3); assert(!d.sh.dnd.active);
    dnd_move(fx,fy); assert(d.sh.dnd.active && d.sh.dnd.source<0 && d.sh.dnd.count==2 && d.sh.dnd.kind==SH_DROP_ICON);
    desk_cursor_update(&d); assert(d.sh.dnd.effect==FM_EFFECT_MOVE && d.cursor_shape==DESK_CURSOR_DRAG_MOVE && d.sh.dnd.drop_index==named("DndFolder"));
    capture("desktop-fx19-drag");
    desk_shell_key(&d,0x1d,1); desk_cursor_update(&d); assert(d.sh.dnd.effect==FM_EFFECT_COPY && d.cursor_shape==DESK_CURSOR_DRAG_COPY);
    desk_shell_key(&d,0x1d,0); desk_shell_key(&d,0x38,1); desk_cursor_update(&d);
    assert(d.sh.dnd.effect==FM_EFFECT_LINK && d.cursor_shape==DESK_CURSOR_DRAG_LINK);   /* G8 native shortcuts */
    desk_shell_key(&d,0x38,0);
    {   char **paths; char *types; unsigned n; assert(!fm_drag_load(&fake_vfs,&paths,&types,&n) && n==2 && types[0]=='F'); fm_drag_free(paths,types,n); }
    desk_shell_button(&d,1,0); assert(!d.sh.dnd.active); settle();
    assert(fake_lookup(DESK_FOLDER "/DndFolder/dnd-a.txt")>=0 && fake_lookup(DESK_FOLDER "/DndFolder/dnd-b.txt")>=0 &&
           fake_lookup(DESK_FOLDER "/dnd-a.txt")<0);
    /* Onto the Trash icon: delete (move to Trash); Ctrl is refused there. */
    dnd_files(); dnd_at("dnd-c.txt",&cx,&cy); dnd_click(cx,cy,0,1);
    struct desk_box trash=d.sh.icons[2].box;
    d.now_ns+=1000000000ull; d.mouse_x=cx; d.mouse_y=cy; desk_shell_button(&d,1,1); dnd_move(trash.x+48,trash.y+30);
    assert(d.sh.dnd.kind==SH_DROP_TRASH && d.sh.dnd.effect==FM_EFFECT_MOVE);
    desk_shell_key(&d,0x1d,1); assert(d.sh.dnd.effect==FM_EFFECT_NONE); desk_shell_key(&d,0x1d,0);
    desk_shell_button(&d,1,0); assert(fake_lookup(DESK_FOLDER "/dnd-c.txt")>=0 && d.sh.confirm); confirm(); settle();
    assert(fake_lookup(DESK_FOLDER "/dnd-c.txt")<0 && in_bin("dnd-c.txt")==1);
    puts("PASS fx-19 desktop drag: SM_CXDRAG, multi-item move into a folder icon, Ctrl copy cursor, Alt/link cursor, Recycle Bin target, data object");

    /* A stable, accepted desktop folder opens once after the hover delay. */
    dnd_files(); dnd_at("dnd-a.txt",&ax,&ay); dnd_at("DndFolder",&fx,&fy);
    dnd_click(ax,ay,0,1); d.now_ns+=1000000000ull;
    d.mouse_x=ax; d.mouse_y=ay; desk_shell_button(&d,1,1); dnd_move(fx,fy);
    launched[0]=0; d.now_ns+=900000000ull; desk_shell_tick(&d); assert(!launched[0]);
    d.now_ns+=200000000ull; desk_shell_tick(&d);
    assert(!strcmp(launched,DESK_FOLDER "/DndFolder") && d.sh.dnd.folder_opened);
    launched[0]=0; d.now_ns+=2000000000ull; desk_shell_tick(&d); assert(!launched[0]);
    dnd_move(700,320); dnd_move(fx,fy); assert(!d.sh.dnd.folder_opened);
    key(DU_KEY_ESC); desk_shell_button(&d,1,0); d.now_ns+=2000000000ull; desk_shell_tick(&d); assert(!launched[0]);
    puts("PASS fx-dnd2 DD-4 desktop folder hover: delayed, once per hover, rearmed on reentry, Esc cancels the pending open");

    /* Free space repositions the dragged icons by the pointer offset; Esc cancels. */
    dnd_files(); dnd_at("dnd-a.txt",&ax,&ay); dnd_at("dnd-b.txt",&bx,&by);
    dnd_click(ax,ay,0,1); dnd_click(bx,by,DU_CTRL,1);
    d.now_ns+=1000000000ull; d.mouse_x=ax; d.mouse_y=ay; desk_shell_button(&d,1,1); dnd_move(ax+40,ay+260);
    assert(d.sh.dnd.kind==SH_DROP_DESKTOP && d.sh.dnd.effect==FM_EFFECT_MOVE);
    key(DU_KEY_ESC); assert(!d.sh.dnd.active); desk_shell_button(&d,1,0);
    assert(d.sh.icons[named("dnd-a.txt")].box.x==300);
    d.now_ns+=1000000000ull; d.mouse_x=ax; d.mouse_y=ay; desk_shell_button(&d,1,1); dnd_move(ax+40,ay+260); desk_shell_button(&d,1,0);
    /* fx-deskicons: each lands on the free cell nearest to its release point (300+40,200+260 and 400+40,200+260). */
    int x,y,gx,gy; dnd_cell(340,460,&gx,&gy);
    assert(cfg_icon_position_at(&d.sh.cfg,"dnd-a.txt",d.width,d.height,&x,&y) && x==gx && y==gy);
    dnd_cell(440,460,&gx,&gy); if (gx==x) gx+=d.sh.icons[0].box.w;   /* the tie cell is dnd-a's: the next nearest */
    assert(cfg_icon_position_at(&d.sh.cfg,"dnd-b.txt",d.width,d.height,&x,&y) && x==gx && y==gy);
    /* Ctrl over free space copies beside the originals (Copy of). */
    dnd_layout(); dnd_at("dnd-a.txt",&ax,&ay); dnd_click(ax,ay,0,1);
    d.now_ns+=1000000000ull; d.mouse_x=ax; d.mouse_y=ay; desk_shell_button(&d,1,1); dnd_move(ax+300,ay+250);
    desk_shell_key(&d,0x1d,1); assert(d.sh.dnd.effect==FM_EFFECT_COPY); desk_shell_button(&d,1,0); desk_shell_key(&d,0x1d,0); settle();
    assert(fake_lookup(DESK_FOLDER "/Copy of dnd-a.txt")>=0);
    puts("PASS fx-19 desktop reposition: offsets kept and saved, Esc cancels, Ctrl copies beside the originals");

    /* Right-drag ends in the Move/Copy/Shortcut/Cancel menu; the default is the plain effect. */
    dnd_files(); dnd_at("dnd-c.txt",&bx,&by); dnd_at("DndFolder",&fx,&fy);
    d.now_ns+=1000000000ull; d.mouse_x=bx; d.mouse_y=by; desk_shell_button(&d,CIUKI_BUTTON_RIGHT,1); assert(!d.sh.levels);
    dnd_move(fx,fy); assert(d.sh.dnd.active && d.sh.dnd.button==CIUKI_BUTTON_RIGHT);
    desk_shell_button(&d,CIUKI_BUTTON_RIGHT,0);
    assert(d.sh.dnd.menu && d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_DRAG && d.sh.menus[0].count==5);
    assert(!strcmp(d.sh.menus[0].items[0].label,"Move Here") && (d.sh.menus[0].items[0].flags&SH_ITEM_DEFAULT));
    assert(!strcmp(d.sh.menus[0].items[1].label,"Copy Here") && !(d.sh.menus[0].items[1].flags&SH_ITEM_DISABLED));
    assert(!(d.sh.menus[0].items[2].flags&SH_ITEM_DISABLED));
    capture("desktop-fx19-drag-menu");
    key(DU_KEY_DOWN); key(DU_KEY_DOWN); key(DU_KEY_ENTER);
    assert(!d.sh.dnd.active); settle();
    assert(fake_lookup(DESK_FOLDER "/DndFolder/dnd-c.txt")>=0 && fake_lookup(DESK_FOLDER "/dnd-c.txt")>=0);
    /* Escape on the menu is Cancel; a right click without a drag shows the icon menu at release. */
    dnd_layout(); dnd_at("dnd-b.txt",&bx,&by); dnd_at("DndFolder",&fx,&fy);
    d.now_ns+=1000000000ull; d.mouse_x=bx; d.mouse_y=by; desk_shell_button(&d,CIUKI_BUTTON_RIGHT,1); dnd_move(fx,fy);
    desk_shell_button(&d,CIUKI_BUTTON_RIGHT,0); key(DU_KEY_ESC); assert(!d.sh.dnd.active && !d.sh.levels);
    dnd_click(bx,by,0,CIUKI_BUTTON_RIGHT); assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_ICON); key(DU_KEY_ESC);
    puts("PASS fx-19 desktop right-drag: menu with bold default, Copy Here, Shortcut enabled, Esc cancel, release-time icon menu");

    /* The right-drag menu also dispatches the mouse-selected shortcut and
     * explicit Cancel commands. The Recycle Bin exposes only Move Here. */
    for (unsigned choice=0;choice<2;choice++) {
        dnd_layout(); dnd_at("dnd-b.txt",&bx,&by); dnd_at("DndFolder",&fx,&fy);
        d.now_ns+=1000000000ull; d.mouse_x=bx; d.mouse_y=by;
        desk_shell_button(&d,2,1); dnd_move(fx,fy); desk_shell_button(&d,2,0);
        struct sh_menu *menu=&d.sh.menus[0]; assert(d.sh.dnd.menu);
        int row_y=menu->box.y+3+(choice ? 3*menu->row_h+SH_SEPARATOR : 2*menu->row_h)+menu->row_h/2;
        dnd_click(menu->box.x+40,row_y,0,1); assert(!d.sh.dnd.active && !d.sh.levels); settle();
        assert(fake_lookup(DESK_FOLDER "/dnd-b.txt")>=0);
        assert(fake_lookup(DESK_FOLDER "/DndFolder/Shortcut to dnd-b.txt.lnk")>=0);
    }
    dnd_at("dnd-b.txt",&bx,&by); trash=d.sh.icons[2].box;
    d.now_ns+=1000000000ull; d.mouse_x=bx; d.mouse_y=by; d.sh.modifiers=DU_CTRL;
    desk_shell_button(&d,2,1); dnd_move(trash.x+48,trash.y+30); desk_shell_button(&d,2,0);
    assert(d.sh.dnd.menu && d.sh.dnd.effect==FM_EFFECT_MOVE && d.sh.dnd.allowed==FM_EFFECT_MOVE);
    assert((d.sh.menus[0].items[0].flags&SH_ITEM_DEFAULT) && (d.sh.menus[0].items[1].flags&SH_ITEM_DISABLED) && (d.sh.menus[0].items[2].flags&SH_ITEM_DISABLED));
    key(DU_KEY_ESC); d.sh.modifiers=0; assert(!d.sh.dnd.active && !d.sh.levels);
    puts("PASS fx-dnd2 DD-3 desktop right-drag: mouse Create Shortcut/Cancel, source retained, Recycle Bin Move-only menu, Ctrl+Esc cancels");

    /* Desktop to a Files window: DRAG_OVER with client coordinates, the target's DRAG_STATUS sets the cursor, DRAG_DROP carries the effect. */
    fake_channel(30); int files=desk_add_client(&d,30); assert(files>=0);
    struct desk_client *c=&d.clients[files]; c->hello=1; c->window=1; c->version=2; c->minor=1; c->pid=77;
    c->program=DESK_APP_FILES; c->frame=(struct desk_box){560,380,400,300}; strcpy(c->title,"Files");
    struct desk_box content=desk_content(c);
    dnd_layout(); dnd_at("dnd-a.txt",&ax,&ay); dnd_click(ax,ay,0,1);
    d.now_ns+=1000000000ull; d.mouse_x=ax; d.mouse_y=ay; desk_shell_button(&d,1,1); dnd_move(content.x+50,content.y+60);
    struct desk_packet p; assert(d.sh.dnd.kind==SH_DROP_FILES && last_message(files,DESK_DRAG_OVER,&p));
    assert(p.serial==d.sh.dnd.serial && p.flags==0 && p.x==50 && p.y==60 && p.index==0);
    desk_cursor_update(&d); assert(d.cursor_shape==DESK_CURSOR_FORBIDDEN);   /* until the target answers */
    struct ciuki_message msg; desk_message(&msg,DESK_DRAG_STATUS,16); msg.data[0]=2; msg.data[2]=1; msg.sender_pid=77;
    desk_put32(msg.data+4,d.sh.dnd.serial); desk_put32(msg.data+8,FM_EFFECT_MOVE); desk_put32(msg.data+12,FM_EFFECT_COPY|FM_EFFECT_MOVE);
    desk_receive(&d,files,&msg); desk_cursor_update(&d); assert(d.sh.dnd.effect==FM_EFFECT_MOVE && d.cursor_shape==DESK_CURSOR_DRAG_MOVE);
    d.now_ns+=150000000ull; unsigned sent=fake_sent; desk_shell_tick(&d); desk_flush(&d,files); assert(fake_sent>sent);   /* DragOver repeat */
    desk_shell_button(&d,1,0); assert(last_message(files,DESK_DRAG_DROP,&p) && p.flags==FM_EFFECT_MOVE && p.x==50 && p.y==60);
    /* Leaving a Files target sends the leave phase. */
    dnd_click(ax,ay,0,1); d.now_ns+=1000000000ull; d.mouse_x=ax; d.mouse_y=ay; desk_shell_button(&d,1,1);
    dnd_move(content.x+50,content.y+60); dnd_move(700,300); assert(last_message(files,DESK_DRAG_OVER,&p) && p.flags==1);
    key(DU_KEY_ESC);
    puts("PASS fx-19 desktop to Files: DRAG_OVER client coordinates, DRAG_STATUS effect and cursor, 100 ms repeat, DRAG_DROP effect, leave");

    /* Right-drag feedback forwards the modifiers to Files. Its negotiated
     * default and allowed choices remain authoritative: the destination can
     * be on E: even though the source and desktop are on C:. */
    for (unsigned target_case=0; target_case<2; target_case++) {
        unsigned expected=target_case ? FM_EFFECT_MOVE : FM_EFFECT_COPY;
        dnd_click(ax,ay,0,1); d.now_ns+=1000000000ull;
        d.sh.modifiers=DU_CTRL; d.mouse_x=ax; d.mouse_y=ay; desk_shell_button(&d,2,1);
        dnd_move(content.x+50,content.y+60);
        assert(last_message(files,DESK_DRAG_OVER,&p) && p.index==FM_KEY_CTRL);
        desk_shell_drag_status(&d,files,d.sh.dnd.serial,expected,target_case ? FM_EFFECT_MOVE : FM_EFFECTS);
        desk_shell_button(&d,2,0);
        assert(d.sh.dnd.menu && d.sh.dnd.effect==expected);
        assert(d.sh.menus[0].items[target_case ? 0 : 1].flags&SH_ITEM_DEFAULT);
        if (target_case) assert((d.sh.menus[0].items[1].flags&SH_ITEM_DISABLED) && (d.sh.menus[0].items[2].flags&SH_ITEM_DISABLED));
        key(DU_KEY_ESC); d.sh.modifiers=0; assert(!d.sh.dnd.active && !d.sh.levels); desk_flush(&d,files);
    }
    puts("PASS fx-dnd2 DD-3 Files right-drag: Ctrl forwarded, target-negotiated cross-drive Copy default and Recycle Bin Move default, forbidden choices disabled");

    /* Files window as the source: DRAG_BEGIN only with the press routed to it; the shell owns the pointer; drop on the desktop. */
    fake_file("/Documents/FromFiles.txt",12,5);
    { char *paths[]={"/Documents/FromFiles.txt"}; char type='F'; assert(!fm_drag_save(&fake_vfs,paths,&type,1)); }
    desk_message(&msg,DESK_DRAG_BEGIN,12); msg.data[0]=2; msg.data[2]=1; msg.sender_pid=77;
    desk_put32(msg.data+4,1); desk_put32(msg.data+8,1);
    d.focus=-1; d.routed_buttons=0; desk_receive(&d,files,&msg); assert(!d.sh.dnd.active);
    d.focus=files; d.routed_buttons=1; d.buttons=1; d.mouse_x=content.x+20; d.mouse_y=content.y+20;
    desk_receive(&d,files,&msg); assert(d.sh.dnd.active && d.sh.dnd.source==files);
    /* fx-inuse round 2: the drop point exactly (unscaled MouseKeys motion; fx-mouseaccel accelerates hardware counts) */
    struct ciuki_input_event motion={.type=CIUKI_INPUT_MOTION,.source=DESK_ACCESS_SOURCE,.value=700-d.mouse_x,.value2=320-d.mouse_y};
    sent=fake_sent; desk_input(&d,&motion); desk_flush(&d,files);
    for (unsigned i=sent;i<fake_sent;i++) assert(fake_messages[i].data[1]!=DESK_MOTION);
    assert(d.sh.dnd.kind==SH_DROP_DESKTOP && d.sh.dnd.effect==FM_EFFECT_MOVE && d.cursor_shape==DESK_CURSOR_DRAG_MOVE);
    struct ciuki_input_event up={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=0};
    sent=fake_sent; desk_input(&d,&up); desk_flush(&d,files);
    int ended=0, routed=0;
    for (unsigned i=sent;i<fake_sent;i++) {
        if (fake_messages[i].data[1]==DESK_DRAG_END) { assert(desk_parse(&fake_messages[i],0,NULL,&p) && p.flags==FM_EFFECT_MOVE); ended=1; }
        if (fake_messages[i].data[1]==DESK_BUTTON) routed=1;
    }
    assert(ended && routed && !d.sh.dnd.active); settle();
    assert(fake_lookup(DESK_FOLDER "/FromFiles.txt")>=0 && fake_lookup("/Documents/FromFiles.txt")<0);
    dnd_cell(700-48,320-24,&gx,&gy);   /* fx-deskicons: the free cell nearest to the drop point */
    assert(cfg_icon_position_at(&d.sh.cfg,"FromFiles.txt",d.width,d.height,&x,&y) && x==gx && y==gy);
    puts("PASS fx-19 Files source: DRAG_BEGIN authority, shell-owned pointer (no client motion), desktop drop at the pointer, DRAG_END effect and routed release");

    /* WM_DROPFILES applications: ACCEPT_FILES, the copy cursor, DROP_FILES and activation. */
    fake_channel(31); int note=desk_add_client(&d,31); assert(note>=0);
    struct desk_client *n=&d.clients[note]; n->hello=1; n->window=1; n->version=2; n->minor=1; n->pid=78; n->frame=(struct desk_box){120,420,300,200};
    strcpy(n->title,"CiukNote");
    desk_message(&msg,DESK_ACCEPT_FILES,8); msg.data[0]=2; msg.data[2]=1; msg.sender_pid=78; desk_put32(msg.data+4,1); desk_receive(&d,note,&msg);
    assert(n->accept_files);
    struct desk_box nc=desk_content(n);
    dnd_layout(); dnd_at("dnd-a.txt",&ax,&ay); dnd_click(ax,ay,0,1);
    d.now_ns+=1000000000ull; d.mouse_x=ax; d.mouse_y=ay; desk_shell_button(&d,1,1); dnd_move(nc.x+10,nc.y+15);
    desk_cursor_update(&d); assert(d.sh.dnd.kind==SH_DROP_APP && d.cursor_shape==DESK_CURSOR_DRAG_COPY);
    desk_shell_button(&d,1,0); assert(last_message(note,DESK_DROP_FILES,&p) && p.x==10 && p.y==15 && d.focus==note);
    assert(fake_lookup(DESK_FOLDER "/dnd-a.txt")>=0);   /* the application opens it; nothing moves */
    puts("PASS fx-19 WM_DROPFILES target: DragAcceptFiles, copy cursor, DROP_FILES client coordinates, activation, no transfer");

    /* fx-explorerperf round 4: a compressed folder's drag (its object a promise naming the item) dropped on a WM_DROPFILES
     * window: the drag is live at once, the drop asks the source for the data (DRAG_END copy) and DROP_FILES follows,
     * at the release point, when the copies replace the promise. */
    { char *items[]={"/Documents/z.zip/inner.txt"}; char type='F'; assert(!fm_drag_save_promise(&fake_vfs,5151,items,&type,1)); }
    desk_message(&msg,DESK_DRAG_BEGIN,12); msg.data[0]=2; msg.data[2]=1; msg.sender_pid=77; desk_put32(msg.data+4,1); desk_put32(msg.data+8,1);
    d.focus=files; d.routed_buttons=1; d.buttons=1; d.mouse_x=content.x+20; d.mouse_y=content.y+20;
    desk_receive(&d,files,&msg); settle(); assert(d.sh.dnd.active && d.sh.dnd.virtual_items && d.sh.dnd.source==files);
    dnd_move(nc.x+10,nc.y+15); assert(d.sh.dnd.kind==SH_DROP_APP && d.sh.dnd.effect==FM_EFFECT_COPY);
    unsigned drops=0; for (unsigned i=0;i<fake_sent;i++) if (fake_destinations[i]==31 && fake_messages[i].data[1]==DESK_DROP_FILES) drops++;
    sent=fake_sent; d.buttons=0; desk_shell_button(&d,1,0); desk_flush(&d,files); desk_flush(&d,note);
    int asked=0, early=0;
    for (unsigned i=sent;i<fake_sent;i++) {
        if (fake_destinations[i]==30 && fake_messages[i].data[1]==DESK_DRAG_END && desk_parse(&fake_messages[i],0,NULL,&p) && p.flags==FM_EFFECT_COPY) asked=1;
        if (fake_destinations[i]==31 && fake_messages[i].data[1]==DESK_DROP_FILES) early=1;
    }
    assert(asked && !early && !d.sh.dnd.active && d.sh.dnd_render.pending);
    fake_file("/tmp/inner.txt",7,5);
    { char *paths[]={"/tmp/inner.txt"}; char type='F'; assert(!fm_drag_publish(&fake_vfs,5151,paths,&type,1)); }
    d.mouse_x=40; d.mouse_y=40; d.now_ns=d.sh.dnd_render.at+1; desk_shell_tick(&d); settle(); desk_flush(&d,note);
    unsigned after=0; for (unsigned i=0;i<fake_sent;i++) if (fake_destinations[i]==31 && fake_messages[i].data[1]==DESK_DROP_FILES) after++;
    assert(after==drops+1 && last_message(note,DESK_DROP_FILES,&p) && p.x==10 && p.y==15 && d.focus==note && !d.sh.dnd_render.pending);
    puts("PASS fx-explorerperf round 4 a compressed-folder drag dropped on a WM_DROPFILES window asks for the data, then DROP_FILES at the release point");

    /* Taskbar: resting on a button brings its window forward; dropping there explains why it cannot. */
    desk_minimize(&d,note); assert(d.clients[note].minimized);
    struct desk_box button=desk_task_button(&d,note); assert(button.w);
    dnd_click(ax,ay,0,1); d.now_ns+=1000000000ull; d.mouse_x=ax; d.mouse_y=ay; desk_shell_button(&d,1,1);
    dnd_move(button.x+10,button.y+button.h/2); assert(d.sh.dnd.kind==SH_DROP_TASK && d.sh.dnd.hover_task==note);
    d.now_ns+=1100000000ull; desk_shell_tick(&d); assert(!d.clients[note].minimized && d.focus==note);
    desk_shell_button(&d,1,0); assert(strstr(d.sh.message_text,"button on the taskbar")); close_message();
    puts("PASS fx-19 taskbar during a drag: hover restores the window after one second, a drop explains the rule");

    /* Strict packet shapes for the new opcodes. */
    desk_message(&msg,DESK_DRAG_BEGIN,12); msg.data[0]=2; desk_put32(msg.data+4,3); desk_put32(msg.data+8,1); assert(!desk_parse(&msg,1,NULL,&p));
    desk_put32(msg.data+4,1); desk_put32(msg.data+8,0); assert(!desk_parse(&msg,1,NULL,&p));
    desk_put32(msg.data+8,4097); assert(!desk_parse(&msg,1,NULL,&p)); desk_put32(msg.data+8,2); assert(desk_parse(&msg,1,NULL,&p) && !desk_parse(&msg,0,NULL,&p));
    desk_message(&msg,DESK_DRAG_STATUS,16); msg.data[0]=2; desk_put32(msg.data+4,5); desk_put32(msg.data+8,3); assert(!desk_parse(&msg,1,NULL,&p));
    desk_put32(msg.data+8,2); desk_put32(msg.data+12,1); assert(!desk_parse(&msg,1,NULL,&p));
    desk_put32(msg.data+12,3); assert(desk_parse(&msg,1,NULL,&p));
    desk_message(&msg,DESK_ACCEPT_FILES,8); msg.data[0]=2; desk_put32(msg.data+4,2); assert(!desk_parse(&msg,1,NULL,&p));
    desk_message(&msg,DESK_DRAG_DROP,20); msg.data[0]=2; desk_put32(msg.data+4,1); desk_put32(msg.data+16,0); assert(!desk_parse(&msg,0,NULL,&p));
    desk_put32(msg.data+16,1); assert(desk_parse(&msg,0,NULL,&p) && !desk_parse(&msg,1,NULL,&p));
    desk_drop_client(&d,note); desk_drop_client(&d,files);
    puts("PASS fx-19 protocol: DRAG_BEGIN/STATUS/DROP/ACCEPT_FILES shapes, direction and ranges");
}
static void fx_bc_program_drop_case(void)
{
    close_message();
    d.sh.cfg.icon_auto_arrange=0;d.sh.icon_scroll=0;
    /* Win98's program-default exception must reach the real shell cursor and
     * transfer, not only the model helper. Do not move the source program. */
    fake_file(DESK_FOLDER "/drop-program.EXE",8,1);
    assert(cfg_icon_move_at(&d.sh.cfg,"drop-program.EXE",d.width,d.height,800,200));dnd_files();
    int px,py,fx,fy;dnd_at("drop-program.EXE",&px,&py);dnd_at("DndFolder",&fx,&fy);
    dnd_click(px,py,0,1);d.now_ns+=1000000000ull;d.mouse_x=px;d.mouse_y=py;
    desk_shell_button(&d,1,1);dnd_move(fx,fy);desk_cursor_update(&d);
    assert(d.sh.dnd.kind==SH_DROP_ICON && d.sh.dnd.effect==FM_EFFECT_LINK && d.cursor_shape==DESK_CURSOR_DRAG_LINK);
    desk_shell_button(&d,1,0);settle();
    assert(fake_lookup(DESK_FOLDER "/drop-program.EXE")>=0 && fake_lookup(DESK_FOLDER "/DndFolder/Shortcut to drop-program.EXE.lnk")>=0);
    puts("PASS fx-bc executable drop: default shortcut cursor, real link creation and original program preserved");
}

static struct desk_launch_record printer_drop_record;
static int printer_drop_launch(struct desktop *desktop,const struct desk_launch_record *record)
{ (void)desktop;printer_drop_record=*record;return 100; }
static void fx_bc_printer_drop_case(void)
{
    close_message();dnd_files();
    fake_file("/Programs/printers",84,0);fake_nodes[fake_lookup("/Programs/printers")].meta.exec=1;
    struct desk_launch_record link={.label="Office Laser",.target="/Programs/printers",.arguments="\"--printer=1:Office Laser\"",.show=1};
    uint8_t bytes[DESK_LINK_BYTES];unsigned n=desk_link_encode(&link,bytes,sizeof(bytes));assert(n);
    assert(!fm_write_new(&fake_vfs,DESK_FOLDER "/Office Laser.lnk",bytes,n));
    assert(cfg_icon_move_at(&d.sh.cfg,"Office Laser.lnk",d.width,d.height,800,380));command(DF_REFRESH,-1);desk_folder_changed(&d);settle();
    int ax,ay,px,py;dnd_at("dnd-a.txt",&ax,&ay);dnd_at("Office Laser.lnk",&px,&py);
    dnd_click(ax,ay,0,1);d.now_ns+=1000000000ull;d.mouse_x=ax;d.mouse_y=ay;
    desk_shell_button(&d,1,1);dnd_move(px,py);desk_cursor_update(&d);
    assert(d.sh.dnd.kind==SH_DROP_PROGRAM && d.sh.dnd.effect==FM_EFFECT_COPY && d.sh.dnd.drop_index==named("Office Laser.lnk"));
    int (*saved)(struct desktop *,const struct desk_launch_record *)=d.v3_launch;d.v3_launch=printer_drop_launch;
    desk_shell_button(&d,1,0);d.v3_launch=saved;settle();
    assert(!strcmp(printer_drop_record.target,"/Programs/printers") && strstr(printer_drop_record.arguments,"--printer=1:Office Laser") && strstr(printer_drop_record.arguments,"dnd-a.txt"));
    assert(fake_lookup(DESK_FOLDER "/dnd-a.txt")>=0 && fake_lookup(DESK_FOLDER "/Office Laser.lnk")>=0);
    puts("PASS fx-bc desktop printer shortcut: copy-only target feedback, selected queue plus document reaches native broker, source retained");
}
