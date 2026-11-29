/* SPDX-License-Identifier: MIT
 * fx-deskicons: the classic desktop icon functions, driven by input events through desk_input: drag and
 * drop onto the grid (one icon, a multiple selection, an occupied cell), saved positions, a new icon,
 * Line Up Icons, Arrange Icons, Auto Arrange, icon spacing and icon size (the grid is re-spaced, columns
 * and rows kept), rubber band, Ctrl/Shift selection and the arrow keys.
 * DESKICONS_SOFT=1 reports failed checks without stopping (the frames of the code before the fix). */
static int di_failed, di_soft;
#define DI_CHECK(c) do { if (!(c)) { di_failed++; fprintf(stderr,"deskicons check failed, line %d: %s\n",__LINE__,#c); if (!di_soft) abort(); } } while (0)
static void di_event(int type, int code, int value, int value2)
{
    d.now_ns+=20000000ull;
    struct ciuki_input_event ev={.type=type,.code=code,.value=value,.value2=value2,.monotonic_ns=d.now_ns};
    desk_input(&d,&ev);
}
/* fx-inuse round 2: screen-pixel destinations with the unscaled MouseKeys motion (desktop_test.c pointer());
 * since fx-mouseaccel a relative hardware count gets Windows 98 acceleration and a one-event move overshot. */
static void di_to(int x, int y)
{
    d.now_ns+=20000000ull;
    struct ciuki_input_event ev={.type=CIUKI_INPUT_MOTION,.source=DESK_ACCESS_SOURCE,.value=x-d.mouse_x,.value2=y-d.mouse_y,.monotonic_ns=d.now_ns};
    desk_input(&d,&ev); assert(d.mouse_x==x && d.mouse_y==y);
}
static void di_button(int button, int down) { di_event(CIUKI_INPUT_BUTTON,button,down,0); }
static void di_key(int code) { di_event(CIUKI_INPUT_KEY,code,1,0); di_event(CIUKI_INPUT_KEY,code,0,0); }
/* Press at an icon (offset from its cell corner), move in steps, release. */
static void di_drag(const char *name, int grab_x, int grab_y, int to_x, int to_y)
{
    int k=named(name); assert(k>=3); struct desk_box b=d.sh.icons[k].box;
    d.now_ns+=1000000000ull; di_to(b.x+grab_x,b.y+grab_y); di_button(CIUKI_BUTTON_LEFT,1);
    int sx=d.mouse_x, sy=d.mouse_y;
    for (int s=1;s<=8;s++) di_to(sx+(to_x-sx)*s/8,sy+(to_y-sy)*s/8);
    di_button(CIUKI_BUTTON_LEFT,0);
}
static void di_click(const char *name, int modifier)
{
    int k=named(name); assert(k>=3); struct desk_box b=d.sh.icons[k].box;
    d.now_ns+=1000000000ull; di_to(b.x+b.w/2,b.y+20);
    if (modifier) di_event(CIUKI_INPUT_KEY,modifier,1,0);
    di_button(CIUKI_BUTTON_LEFT,1); di_button(CIUKI_BUTTON_LEFT,0);
    if (modifier) di_event(CIUKI_INPUT_KEY,modifier,0,0);
}
static int di_col(int k) { return (d.sh.icons[k].box.x-8)/d.sh.icons[k].box.w; }
static int di_row(int k) { return (d.sh.icons[k].box.y-DESK_TOPBAR-10)/d.sh.icons[k].box.h; }
/* Every icon on a grid cell, inside the work area, no two in one cell. */
static int di_grid_clean(void)
{
    int clean=1;
    for (int i=0;i<d.sh.icon_count;i++) {
        struct desk_box b=d.sh.icons[i].box;
        if (b.x<8 || b.y<DESK_TOPBAR+10 || (b.x-8)%b.w || (b.y-DESK_TOPBAR-10)%b.h || b.x+b.w>(int)d.width || b.y+b.h>(int)d.height-DESK_TASKBAR_H) {
            fprintf(stderr,"  off the grid: %s at %d,%d cell %dx%d\n",d.sh.icons[i].label,b.x,b.y,b.w,b.h); clean=0;
        }
        for (int j=0;j<i;j++) if (b.x==d.sh.icons[j].box.x && b.y==d.sh.icons[j].box.y) {
            fprintf(stderr,"  same cell: %s and %s at %d,%d\n",d.sh.icons[i].label,d.sh.icons[j].label,b.x,b.y); clean=0;
        }
    }
    return clean;
}
static int di_overlap(void)
{
    for (int i=0;i<d.sh.icon_count;i++) for (int j=0;j<i;j++) {
        struct desk_box a=d.sh.icons[i].box,b=d.sh.icons[j].box;
        if (a.x<b.x+b.w && b.x<a.x+a.w && a.y<b.y+b.h && b.y<a.y+a.h) { fprintf(stderr,"  overlap: %s and %s\n",d.sh.icons[i].label,d.sh.icons[j].label); return 1; }
    }
    return 0;
}
static void di_frame(const char *name)
{
    char full[64]; snprintf(full,sizeof(full),"desktop-%s",name);
    if (out) capture(full);
}
static void di_reload(void)
{
    static char text[CFG_TEXT_MAX]; static struct ciuki_settings parsed;
    size_t bytes=cfg_format(&d.sh.cfg,text,sizeof(text)); assert(bytes);
    cfg_defaults(&parsed); assert(!cfg_parse(&parsed,text,bytes)); d.sh.cfg=parsed; desk_folder_changed(&d);
}
static void di_menu(int action, int argument)
{
    d.now_ns+=1000000000ull; di_to(900,650); di_button(CIUKI_BUTTON_RIGHT,1); di_button(CIUKI_BUTTON_RIGHT,0);
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_DESKTOP);
    int row=-1;
    for (int i=0;i<d.sh.menus[0].count;i++) if (d.sh.menus[0].items[i].action==action && d.sh.menus[0].items[i].arg==argument) row=i;
    assert(row>=0); d.sh.menus[0].hot=row; di_key(DU_KEY_ENTER);
}
static void deskicons_cases(const char *frames, const char *portrait)
{
    setvbuf(stdout,NULL,_IOLBF,0); di_soft=getenv("DESKICONS_SOFT")!=NULL;
    poll_frame=pthread_self(); out=frames; fake_reset(); fake_image_tree();
    fake_create(DESK_FOLDER,FM_DIR); fake_create(DESK_TRASH,FM_DIR);
    fake_create(DESK_FOLDER "/Games",FM_DIR);
    static const char *const files[]={"alpha.txt","beta.bmp","gamma.txt","delta.txt","Zulu.bin"};
    for (unsigned i=0;i<5;i++) { char path[FM_PATH]; snprintf(path,sizeof(path),DESK_FOLDER "/%s",files[i]); int n=fake_file(path,10+40*(4-i),1); fake_nodes[n].meta.modified=100+7*((i*3)%5); }
    desk_init(&d,&fake_ops,1024,768); d.launch=launch; d.icon=du_icon_argb;
    d.pixels=calloc(1024*768,4); assert(d.pixels);
    if (portrait) { d.portrait=malloc(256*256*4); assert(d.portrait); FILE *p=fopen(portrait,"rb"); assert(p && fread((void *)d.portrait,4,256*256,p)==256*256 && !fclose(p)); }
    static struct fm_vfs fs; fs=fake_vfs;
    desk_shell_enable(&d); assert(!desk_folder_init(&d,&fs));
    d.sh.wall=malloc((size_t)d.width*d.height*4); assert(d.sh.wall);
    for (unsigned i=0;i<d.width*d.height;i++) d.sh.wall[i]=0x2a6a8a;
    d.sh.wall_w=d.width; d.sh.wall_h=d.height; d.sh.wall_valid=1;
    assert(!d.sh.cfg.icon_auto_arrange && named("alpha.txt")>=3 && named("Games")>=3);
    DI_CHECK(di_grid_clean()); di_frame("deskicons-01-initial");

    /* 1. One icon dropped on free space lands on the nearest free cell and is saved. */
    di_drag("alpha.txt",40,20,517,333);
    int a=named("alpha.txt"), x, y, gx, gy; dnd_cell(517-40,333-20,&gx,&gy);
    DI_CHECK(d.sh.icons[a].box.x==gx && d.sh.icons[a].box.y==gy);
    DI_CHECK(cfg_icon_position_at(&d.sh.cfg,"alpha.txt",d.width,d.height,&x,&y) && x==gx && y==gy);
    DI_CHECK(di_grid_clean());
    /* 2. A Ctrl selection of two dropped together: both on free cells, their arrangement kept. */
    di_click("beta.bmp",0); di_click("gamma.txt",0x1d);
    DI_CHECK(desk_shell_icon_marked(&d,named("beta.bmp")) && desk_shell_icon_marked(&d,named("gamma.txt")) && dnd_count()==2);
    int before_dx=d.sh.icons[named("gamma.txt")].box.x-d.sh.icons[named("beta.bmp")].box.x, before_dy=d.sh.icons[named("gamma.txt")].box.y-d.sh.icons[named("beta.bmp")].box.y;
    di_drag("beta.bmp",48,25,700,560);
    DI_CHECK(d.sh.icons[named("gamma.txt")].box.x-d.sh.icons[named("beta.bmp")].box.x==before_dx && d.sh.icons[named("gamma.txt")].box.y-d.sh.icons[named("beta.bmp")].box.y==before_dy);
    DI_CHECK(d.sh.icons[named("beta.bmp")].box.x>500 && di_grid_clean());
    /* 3. Released beside alpha so that the nearest cell is alpha's: the next nearest free cell is taken. */
    struct desk_box taken=d.sh.icons[named("alpha.txt")].box;
    di_drag("delta.txt",20,20,taken.x-10,taken.y+20);
    DI_CHECK(!di_overlap() && di_grid_clean());
    DI_CHECK(d.sh.icons[named("alpha.txt")].box.x==taken.x && d.sh.icons[named("alpha.txt")].box.y==taken.y);
    di_frame("deskicons-02-dragged");
    /* 4. The positions survive a settings save and reload, and a new file never lands on a taken cell. */
    struct desk_box kept[4]; static const char *const moved[]={"alpha.txt","beta.bmp","gamma.txt","delta.txt"};
    for (int i=0;i<4;i++) kept[i]=d.sh.icons[named(moved[i])].box;
    di_reload();
    for (int i=0;i<4;i++) DI_CHECK(!memcmp(&kept[i],&d.sh.icons[named(moved[i])].box,sizeof(kept[i])));
    di_drag("Games",48,25,56,371);   /* the cell the flow gives the next new icon is now taken */
    fake_file(DESK_FOLDER "/new-one.txt",5,1); fake_file(DESK_FOLDER "/new-two.txt",5,1); command(DF_REFRESH,-1);
    DI_CHECK(named("new-one.txt")>=3 && !di_overlap() && di_grid_clean());
    for (int i=0;i<4;i++) DI_CHECK(!memcmp(&kept[i],&d.sh.icons[named(moved[i])].box,sizeof(kept[i])));
    /* 5. Line Up Icons: icons left off the grid (a desktop.cfg of an earlier image) go to the nearest free cells. */
    assert(cfg_icon_move_at(&d.sh.cfg,"alpha.txt",d.width,d.height,333,217));
    assert(cfg_icon_move_at(&d.sh.cfg,"Zulu.bin",d.width,d.height,350,240));
    assert(cfg_icon_move_at(&d.sh.cfg,"new-one.txt",d.width,d.height,611,499));
    d.sh.icon_count=0; desk_shell_apply(&d);
    di_frame("deskicons-03-off-grid");
    struct desk_box stay=d.sh.icons[named("beta.bmp")].box;
    di_menu(SH_ACT_ARRANGE,1);
    DI_CHECK(!di_overlap() && di_grid_clean());
    DI_CHECK(!memcmp(&stay,&d.sh.icons[named("beta.bmp")].box,sizeof(stay)));
    dnd_cell(611,499,&gx,&gy); DI_CHECK(d.sh.icons[named("new-one.txt")].box.x==gx && d.sh.icons[named("new-one.txt")].box.y==gy);
    di_frame("deskicons-04-lined-up");
    /* 6. Arrange Icons by Name, Type, Size and Date pack the grid in that order. */
    arrange_pick(SH_ACT_ICON_SORT,0);
    DI_CHECK(arrange_before("Games","alpha.txt") && arrange_before("alpha.txt","beta.bmp") && arrange_before("delta.txt","gamma.txt") && arrange_before("new-two.txt","Zulu.bin"));
    DI_CHECK(di_grid_clean()); di_frame("deskicons-05-by-name");
    arrange_pick(SH_ACT_ICON_SORT,1); DI_CHECK(arrange_before("Zulu.bin","beta.bmp") && arrange_before("beta.bmp","alpha.txt") && di_grid_clean());
    arrange_pick(SH_ACT_ICON_SORT,2); DI_CHECK(arrange_before("Zulu.bin","delta.txt") && arrange_before("delta.txt","alpha.txt") && di_grid_clean());
    arrange_pick(SH_ACT_ICON_SORT,3); DI_CHECK(di_grid_clean());
    arrange_pick(SH_ACT_ICON_SORT,0);
    /* 7. Icon spacing: the grid is re-spaced at once, every icon keeps its column and row. */
    int n=d.sh.icon_count, cols[64], rows[64]; assert(n<=64);
    di_drag("Zulu.bin",48,25,760,420); DI_CHECK(di_grid_clean());
    for (int k=0;k<n;k++) { cols[k]=di_col(k); rows[k]=di_row(k); }
    d.sh.cfg.icon_spacing_x=110; d.sh.cfg.icon_spacing_y=96; d.sh.icon_count=0; desk_shell_apply(&d);
    DI_CHECK(d.sh.icon_count==n && d.sh.icons[0].box.w==110 && d.sh.icons[0].box.h==96);
    for (int k=0;k<n;k++) DI_CHECK(di_col(k)==cols[k] && di_row(k)==rows[k]);
    DI_CHECK(!di_overlap() && di_grid_clean()); di_frame("deskicons-06-spacing-wide");
    di_reload(); for (int k=0;k<n;k++) DI_CHECK(di_col(k)==cols[k] && di_row(k)==rows[k]);
    d.sh.cfg.icon_spacing_x=96; d.sh.cfg.icon_spacing_y=94; d.sh.icon_count=0; desk_shell_apply(&d);
    for (int k=0;k<n;k++) DI_CHECK(di_col(k)==cols[k] && di_row(k)==rows[k]);
    DI_CHECK(!di_overlap() && di_grid_clean());
    /* 8. Use large icons and a small icon size: the icon changes size, the grid follows, nothing overlaps. */
    ap_default(&d.sh.cfg.appearance,0); desk_skin_appearance(desk_theme,&d.sh.cfg.appearance,d.sh.cfg.desktop_color);
    d.sh.cfg.appearance.effects|=AP_LARGE_ICONS; d.sh.cfg.appearance_set=1; d.sh.icon_count=0; desk_shell_apply(&d);
    DI_CHECK(d.sh.icons[0].box.h>94);
    for (int k=0;k<n;k++) DI_CHECK((di_col(k)==cols[k] && di_row(k)==rows[k]) || rows[k]>=((int)d.height-DESK_BARS-14)/d.sh.icons[0].box.h);   /* a row that no longer fits moves to the nearest free cell */
    DI_CHECK(!di_overlap() && di_grid_clean()); di_frame("deskicons-07-large-icons");
    d.sh.cfg.appearance.effects&=~(unsigned)AP_LARGE_ICONS; d.sh.cfg.appearance.item[AP_ICON].size=32; d.sh.icon_count=0; desk_shell_apply(&d);
    DI_CHECK(!di_overlap() && di_grid_clean()); di_frame("deskicons-08-small-icons");
    d.sh.cfg.appearance_set=0; desk_appearance_apply(NULL); d.sh.icon_count=0; desk_shell_apply(&d);
    DI_CHECK(d.sh.icons[0].box.w==96 && d.sh.icons[0].box.h==94 && !di_overlap() && di_grid_clean());
    /* 9. Auto Arrange keeps the grid packed after an add and a move. */
    arrange_pick(SH_ACT_ICON_AUTO,0); DI_CHECK(d.sh.cfg.icon_auto_arrange);
    fake_file(DESK_FOLDER "/auto-added.txt",3,1); command(DF_REFRESH,-1); arrange_grid();
    struct desk_box packed=d.sh.icons[named("gamma.txt")].box;
    di_drag("gamma.txt",48,25,800,500); DI_CHECK(!memcmp(&packed,&d.sh.icons[named("gamma.txt")].box,sizeof(packed))); arrange_grid();
    arrange_pick(SH_ACT_ICON_AUTO,0); DI_CHECK(!d.sh.cfg.icon_auto_arrange);
    /* 10. Selection: rubber band, Ctrl and Shift clicks, arrow keys, all on the re-arranged grid. */
    di_drag("Zulu.bin",48,25,600,300); di_drag("delta.txt",48,25,700,300);
    struct desk_box z=d.sh.icons[named("Zulu.bin")].box, e=d.sh.icons[named("delta.txt")].box;
    DI_CHECK(z.y==e.y && e.x==z.x+z.w);
    d.now_ns+=1000000000ull; di_to(z.x-20,z.y-10); di_button(CIUKI_BUTTON_LEFT,1);
    di_to(z.x+40,z.y+30); DI_CHECK(d.sh.band); di_to(e.x+e.w-10,e.y+e.h-10);
    di_frame("deskicons-09-rubber-band"); di_button(CIUKI_BUTTON_LEFT,0);
    DI_CHECK(!d.sh.band && dnd_count()==2 && desk_shell_icon_marked(&d,named("Zulu.bin")) && desk_shell_icon_marked(&d,named("delta.txt")));
    di_click("alpha.txt",0); DI_CHECK(dnd_count()==1);
    di_click("beta.bmp",0x1d); DI_CHECK(dnd_count()==2);
    di_click("beta.bmp",0x1d); DI_CHECK(dnd_count()==1 && desk_shell_icon_marked(&d,named("alpha.txt")));
    di_click("alpha.txt",0); di_click("delta.txt",0x2a); DI_CHECK(dnd_count()>=2 && desk_shell_icon_marked(&d,named("delta.txt")));
    d.focus=-1; di_click("Zulu.bin",0); DI_CHECK(d.sh.icon_selected==named("Zulu.bin"));
    di_key(DU_KEY_RIGHT); DI_CHECK(d.sh.icon_selected==named("delta.txt") && dnd_count()==1);
    di_key(DU_KEY_LEFT); DI_CHECK(d.sh.icon_selected==named("Zulu.bin"));
    di_key(DU_KEY_HOME); DI_CHECK(d.sh.icon_selected==0);
    di_key(DU_KEY_DOWN); DI_CHECK(d.sh.icon_selected==1);
    if (di_failed) { printf("FAIL fx-deskicons: %d check(s) failed\n",di_failed); if (!di_soft) abort(); return; }
    puts("PASS fx-deskicons: drop on the nearest free cell (one icon, Ctrl selection, taken cell), saved and reloaded positions, new icons on free cells, Line Up Icons, four sorts, icon spacing and icon size re-space the grid with columns and rows kept, Auto Arrange after add and move, rubber band, Ctrl/Shift clicks, arrow keys");
}
