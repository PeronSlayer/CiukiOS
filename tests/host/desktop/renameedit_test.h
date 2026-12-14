/* SPDX-License-Identifier: MIT
 * fx-renameedit: the desktop's inline rename drawn on real data, driven through the shell's input route
 * (F2, typed text, Backspace, Shift+Home, Left, Esc, Enter, a click elsewhere) in six themes over a patterned
 * wallpaper. Every step repaints only the damage the shell reported, like the compositor, and compares the
 * result with a full repaint: a difference is stale pixels on the screen. The editor box is checked against
 * the Windows 98 label edit (opaque, inside the work area, centred under its icon, the label's width,
 * the initial selection without the extension). RENAMEEDIT_SOFT=1 reports failed checks without stopping
 * (the frames of the code before the fix). */
static int re_failed, re_soft, re_frames;
static const char *re_out;
#define RE_CHECK(c) do { if (!(c)) { re_failed++; fprintf(stderr,"renameedit check failed, line %d: %s\n",__LINE__,#c); if (!re_soft) abort(); } } while (0)
static void re_input(int type, int code, int value)
{
    d.now_ns+=20000000ull;
    struct ciuki_input_event ev={.type=type,.code=code,.value=value,.monotonic_ns=d.now_ns};
    desk_input(&d,&ev);
}
static void re_key(int code) { re_input(CIUKI_INPUT_KEY,code,1); re_input(CIUKI_INPUT_KEY,code,0); }
static void re_shift_key(int code)
{ re_input(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,1); re_key(code); re_input(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,0); }
/* Text as the shell receives it from the keyboard layer (one code point per event, any script). */
static void re_type(const char *s)
{
    for (size_t i=0;s[i];) {
        unsigned cp=(unsigned char)s[i], n=1;
        if (cp>=0xf0) { cp&=7; n=4; } else if (cp>=0xe0) { cp&=15; n=3; } else if (cp>=0xc0) { cp&=31; n=2; }
        for (unsigned k=1;k<n;k++) cp=cp<<6|((unsigned char)s[i+k]&63);
        i+=n; d.now_ns+=20000000ull;
        d.sh.text_insert=cp; (void)desk_shell_key(&d,0,1); d.sh.text_insert=0;
    }
}
static void re_render(struct desk_box b)
{
    desk_shell_background(&d,b); desk_shell_topbar(&d,b); desk_shell_overlay(&d,b);
}
/* The screen after the damage of the last steps only, compared with a full repaint of the same state. */
static void re_frame(const char *name)
{
    desk_shell_tick(&d);
    struct desk_box screen={0,0,(int)d.width,(int)d.height};
    for (unsigned i=0;i<d.damage.count;i++) {
        struct desk_box b;
        if (desk_intersect(d.damage.boxes[i],screen,&b)) re_render(b);
    }
    d.damage.count=0;
    size_t bytes=(size_t)d.width*d.height*4;
    uint32_t *seen=d.pixels; d.pixels=malloc(bytes); assert(d.pixels);
    memcpy(d.pixels,seen,bytes); re_render(screen);
    unsigned stale=0; int x0=INT32_MAX,y0=INT32_MAX,x1=-1,y1=-1;
    for (int y=0;y<(int)d.height;y++) for (int x=0;x<(int)d.width;x++) {
        size_t at=(size_t)y*d.width+(size_t)x;
        if (d.pixels[at]!=seen[at]) { stale++; if (x<x0) x0=x; if (y<y0) y0=y; if (x>x1) x1=x; if (y>y1) y1=y; }
    }
    if (stale) fprintf(stderr,"  %s: %u stale pixels in %d,%d %dx%d\n",name,stale,x0,y0,x1-x0+1,y1-y0+1);
    RE_CHECK(!stale);
    free(d.pixels); d.pixels=seen;   /* the screen as shown is what the next steps start from */
    if (re_out) {
        char path[1024]; snprintf(path,sizeof(path),"%s/%s.xrgb",re_out,name);
        FILE *f=fopen(path,"wb"); assert(f && fwrite(d.pixels,4,(size_t)d.width*d.height,f)==(size_t)d.width*d.height && !fclose(f));
    }
    re_frames++;
}
static const struct du_widget *re_editor(void)
{
    if (d.sh.icon_editing>=0) return d.sh.text_editors[1] && d.sh.text_editors[1]->count ? &d.sh.text_editors[1]->widgets[0] : NULL;
    if (d.sh.folder && d.sh.folder->editing>=0) return d.sh.text_editors[2] && d.sh.text_editors[2]->count ? &d.sh.text_editors[2]->widgets[0] : NULL;
    return NULL;
}
/* The Windows 98 label edit: inside the work area, centred under its icon unless an edge moved it, never
 * wider than the icon cell, tall enough for every line of its text, opaque (one ground colour inside the
 * frame wherever no text, selection or caret is drawn: checked as the frame row inside the box). */
static void re_box_checks(int k, const char *name)
{
    const struct du_widget *w=re_editor(); RE_CHECK(w!=NULL); if (!w) return;
    struct du_rect b=w->box; struct desk_box cell=d.sh.icons[k].box, work=desk_work_area(&d);
    int inside=b.x>=work.x && b.y>=work.y && b.x+b.w<=work.x+work.w && b.y+b.h<=work.y+work.h;
    if (!inside) fprintf(stderr,"  %s: editor %d,%d %dx%d outside the work area %d,%d %dx%d\n",name,b.x,b.y,b.w,b.h,work.x,work.y,work.w,work.h);
    RE_CHECK(inside);
    int centre=b.x+b.w/2, middle=cell.x+cell.w/2, edge=b.x==work.x || b.x+b.w==work.x+work.w;
    if (!edge && (centre<middle-2 || centre>middle+2)) fprintf(stderr,"  %s: editor centre %d, icon centre %d\n",name,centre,middle);
    RE_CHECK(edge || (centre>=middle-2 && centre<=middle+2));
    /* Round 2: the label's width parity and centring, so each line starts on the label's own pixel column. */
    RE_CHECK(edge || (b.x==cell.x+(cell.w-b.w)/2 && !((b.w^cell.w)&1)));
    RE_CHECK(b.w<=cell.w+8);   /* the label's line width plus the frame, the gap and the caret */
    /* Round 2: the box starts one pixel above the label's top (the icon's size + 6 below the cell's top, as
     * shell.c draws it) and grows downward; only the bottom of the work area moves it up, over its icon. */
    int bottom=b.y+b.h==work.y+work.h;
    int icon=!desk_appearance_active ? 48 : desk_appearance.item[AP_ICON].size;
    if (desk_appearance_active && (desk_appearance.effects&AP_LARGE_ICONS)) icon=icon<48 ? 48 : icon*4/3;
    int label_top=cell.y+desk_scale(icon)+desk_scale(6);
    if (!bottom && b.y!=label_top-1) fprintf(stderr,"  %s: editor top %d, label top %d (cell top %d)\n",name,b.y,label_top,cell.y);
    RE_CHECK(bottom || b.y==label_top-1);
    /* The whole text is shown: a box as tall as its wrapped lines (at most 255 bytes fit inside the work area). */
    RE_CHECK(w->offset==0 || b.h>=work.h/2);
    /* Opaque: the row just inside the top frame is one colour, the edit's ground (no wallpaper through it). */
    uint32_t ground=d.pixels[(size_t)(b.y+1)*d.width+(size_t)(b.x+1)]; int clean=1;
    for (int x=b.x+1;x<b.x+b.w-1;x++) if (d.pixels[(size_t)(b.y+1)*d.width+(size_t)x]!=ground) clean=0;
    if (!clean) fprintf(stderr,"  %s: the editor's ground is not opaque (box %d,%d %dx%d, text top %d, pitch %d, font %d)\n",
                        name,b.x,b.y,b.w,b.h,w->lo,w->line,w->big-1);
    RE_CHECK(clean);
}
static void re_settle(void) { for (int i=0;i<4;i++) { desk_folder_service(&d); settle(); poll_folder(&d); } }
static int re_named(const char *name)
{ for (int i=0;i<d.sh.icon_count;i++) if (!strcmp(d.sh.icons[i].label,name)) return i; return -1; }
static void re_place(const char *name, int x, int y)
{
    int k=re_named(name); assert(k>=0);
    d.sh.icons[k].box.x=x; d.sh.icons[k].box.y=y; d.sh.background_valid=0;
}
static void re_select(int k)
{
    for (int i=0;i<d.sh.icon_count;i++) d.sh.icons[i].selected=0;
    d.sh.icon_selected=k; d.sh.icons[k].selected=1; d.sh.focus_unselected=0; desk_focus(&d,-1);
    d.sh.background_valid=0; desk_damage_add(&d.damage,(struct desk_box){0,0,(int)d.width,(int)d.height},d.width,d.height);
}
static void re_layout(void)
{
    struct desk_box work=desk_work_area(&d); int cw=d.sh.icons[0].box.w, ch=d.sh.icons[0].box.h;
    re_place("Quarterly budget report for the Ciuki adoption fund 2026.txt",work.x+work.w-cw-4,work.y+work.h-ch-4);   /* bottom-right corner */
    re_place("a.txt",work.x+work.w-cw,work.y+10);                                                                     /* right edge */
    re_place("Città di Ciùki è bella.txt",work.x+300,work.y+150);
    re_place("Supercalifragilisticexpialidocious.doc",work.x+420,work.y+150);
    re_place("Games",work.x+540,work.y+150);
}
/* A relisted folder lays the icons out again and the host has no wallpaper file to reload: the test's layout
 * and wallpaper come back after the frame that showed the commit (that frame is compared first). */
static void re_restore(void)
{
    d.sh.wall_valid=1; re_layout(); d.damage.count=0;
    re_render((struct desk_box){0,0,(int)d.width,(int)d.height});
}
static void re_theme(const char *theme, const char *scheme)
{
    /* Through the settings record as well: a folder change re-applies the saved look. */
    snprintf(d.sh.cfg.theme,sizeof(d.sh.cfg.theme),"%s",theme); d.sh.cfg.appearance_set=0;
    if (desk_theme_use(theme)) { fprintf(stderr,"no theme %s\n",theme); abort(); }
    if (scheme) { assert(!cfg_scheme_use(&d.sh.cfg,scheme)); d.sh.cfg.appearance_set=1; desk_appearance_apply(&d.sh.cfg.appearance); }
    d.sh.background_valid=0; d.sh.wall_valid=1; d.damage.count=0;
    re_render((struct desk_box){0,0,(int)d.width,(int)d.height});
}
static void re_scenarios(const char *tag, const char *look)
{
    char name[96]; uint32_t window=desk_theme->window, ink=desk_theme->ink;
    #define RE_FRAME(step) do { snprintf(name,sizeof(name),"%s-%s",tag,step); re_frame(name); } while (0)
    re_layout(); re_render((struct desk_box){0,0,(int)d.width,(int)d.height});
    /* A. A long name wrapped on several lines, its icon in the bottom-right corner of the work area. */
    int k=re_named("Quarterly budget report for the Ciuki adoption fund 2026.txt"); re_select(k); RE_FRAME("00-selected");
    re_key(DU_KEY_F2); RE_CHECK(d.sh.folder->editing==k-3); RE_FRAME("01-begin"); re_box_checks(k,"A begin");
    const struct du_widget *w=re_editor();
    if (w) {   /* the name without ".txt" is selected */
        size_t base=strlen("Quarterly budget report for the Ciuki adoption fund 2026");
        if (!(w->anchor==0 && w->cursor==base)) fprintf(stderr,"  A begin: selection %zu..%zu, expected 0..%zu\n",w->anchor,w->cursor,base);
        RE_CHECK(w->anchor==0 && w->cursor==base);
    }
    re_type("Budget"); RE_FRAME("02-typed"); re_box_checks(k,"A typed");
    w=re_editor(); RE_CHECK(w && !strcmp(w->text,"Budget.txt"));
    re_type(" for the long winter of the Ciuki household and friends"); RE_FRAME("03-grown"); re_box_checks(k,"A grown");
    for (int i=0;i<40;i++) re_key(DU_KEY_BACKSPACE);
    RE_FRAME("04-deleted"); re_box_checks(k,"A deleted");
    re_shift_key(DU_KEY_HOME); RE_FRAME("05-selection"); re_box_checks(k,"A selection");
    re_key(DU_KEY_LEFT); re_key(DU_KEY_RIGHT); re_key(DU_KEY_RIGHT); RE_FRAME("06-caret");
    re_key(DU_KEY_ESC); RE_CHECK(d.sh.folder->editing<0); RE_FRAME("07-cancelled");
    RE_CHECK(re_named("Quarterly budget report for the Ciuki adoption fund 2026.txt")==k);
    /* B. A short name at the right edge grows past the icon's width: it wraps, centred, inside the screen. */
    k=re_named("a.txt"); re_select(k); re_key(DU_KEY_F2); RE_FRAME("08-short-begin"); re_box_checks(k,"B begin");
    re_type("a much longer name than the cell"); RE_FRAME("09-short-grown"); re_box_checks(k,"B grown");
    re_key(DU_KEY_ENTER); re_settle(); RE_FRAME("10-committed");
    int renamed=re_named("a much longer name than the cell.txt");
    RE_CHECK(renamed>=3);
    if (renamed>=3) { re_select(renamed); re_key(DU_KEY_F2); re_type("a"); re_key(DU_KEY_ENTER); re_settle(); }
    re_restore();
    /* C. Spaces and accents; a click elsewhere on the desktop commits (the name unchanged closes the edit). */
    k=re_named("Città di Ciùki è bella.txt"); re_select(k); RE_FRAME("11a-accents-selected"); re_key(DU_KEY_F2); RE_FRAME("11-accents"); re_box_checks(k,"C begin");
    re_type("ò"); re_key(DU_KEY_BACKSPACE); re_type("Città di Ciùki è bella"); RE_FRAME("12-accents-typed"); re_box_checks(k,"C typed");
    re_input(CIUKI_INPUT_MOTION,0,0); d.now_ns+=1000000000ull;
    /* fx-integfix11: pixel destination, unscaled MouseKeys motion (fx-mouseaccel scales relative hardware counts). */
    { struct ciuki_input_event m={.type=CIUKI_INPUT_MOTION,.source=DESK_ACCESS_SOURCE,.value=820-d.mouse_x,.value2=400-d.mouse_y,.monotonic_ns=d.now_ns}; desk_input(&d,&m); }
    re_input(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1); re_input(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,0); re_settle();
    RE_CHECK(d.sh.folder->editing<0); RE_FRAME("13-clicked-away"); re_restore();
    /* D. One long word: broken inside the word, as the label. A folder is selected whole. */
    k=re_named("Supercalifragilisticexpialidocious.doc"); re_select(k); re_key(DU_KEY_F2); RE_FRAME("14-long-word"); re_box_checks(k,"D begin");
    re_key(DU_KEY_ESC); RE_FRAME("15-long-word-cancelled");
    k=re_named("Games"); re_select(k); re_key(DU_KEY_F2); w=re_editor();
    RE_CHECK(w && w->anchor==0 && w->cursor==strlen("Games")); RE_FRAME("16-folder"); re_key(DU_KEY_ESC);
    /* E. A system icon (My Computer): the same editor; Enter keeps the new label. */
    re_select(0); RE_FRAME("16a-system-selected"); re_key(DU_KEY_F2); RE_CHECK(d.sh.icon_editing==0); RE_FRAME("17-system-begin"); re_box_checks(0,"E begin");
    re_type("Ciuki's computer with a long label"); RE_FRAME("18-system-typed"); re_box_checks(0,"E typed");
    for (int i=0;i<20;i++) re_key(DU_KEY_BACKSPACE);
    RE_FRAME("19-system-deleted"); re_box_checks(0,"E deleted");
    re_key(DU_KEY_ESC); RE_CHECK(d.sh.icon_editing<0); RE_FRAME("20-system-cancelled");
    RE_CHECK(!strcmp(desk_theme->name,look) && desk_theme->window==window && desk_theme->ink==ink);   /* every scenario ran in its own look */
    #undef RE_FRAME
}
static void renameedit_cases(const char *frames, const char *portrait)
{
    setvbuf(stdout,NULL,_IOLBF,0); re_soft=getenv("RENAMEEDIT_SOFT")!=NULL;
    poll_frame=pthread_self(); out=NULL; re_out=frames; fake_reset(); fake_image_tree();
    fake_create(DESK_FOLDER,FM_DIR); fake_create(DESK_TRASH,FM_DIR); fake_create(DESK_FOLDER "/Games",FM_DIR);
    static const char *const files[]={"Quarterly budget report for the Ciuki adoption fund 2026.txt","a.txt",
        "Città di Ciùki è bella.txt","Supercalifragilisticexpialidocious.doc"};
    for (unsigned i=0;i<4;i++) { char path[FM_PATH]; snprintf(path,sizeof(path),DESK_FOLDER "/%s",files[i]); fake_file(path,10+i,1); }
    desk_init(&d,&fake_ops,1024,768); d.launch=launch; d.icon=du_icon_argb;
    d.pixels=calloc(1024*768,4); assert(d.pixels);
    if (portrait) { d.portrait=malloc(256*256*4); assert(d.portrait); FILE *p=fopen(portrait,"rb"); assert(p && fread((void *)d.portrait,4,256*256,p)==256*256 && !fclose(p)); }
    static struct fm_vfs fs; fs=fake_vfs;
    desk_shell_enable(&d); assert(!desk_folder_init(&d,&fs));
    /* A busy wallpaper (sky gradient, foliage-like checks): stale pixels and a see-through box show on it. */
    d.sh.wall=malloc((size_t)d.width*d.height*4); assert(d.sh.wall);
    for (unsigned y=0;y<d.height;y++) for (unsigned x=0;x<d.width;x++) {
        unsigned sky=40+y*120/d.height, leaf=((x/7+y/5)%3)*28, r=sky/2+leaf, g=sky+leaf/2, b=200-sky/3;
        d.sh.wall[(size_t)y*d.width+x]=(r<<16)|(g<<8)|b;
    }
    d.sh.wall_w=d.width; d.sh.wall_h=d.height; d.sh.wall_valid=1;
    for (unsigned i=0;i<4;i++) assert(re_named(files[i])>=3);
    static const struct { const char *tag, *theme, *scheme; } looks[]={
        {"ciuki-blue","Ciuki Blue",NULL},{"platinum","Platinum",NULL},{"windows-standard","Ciuki Blue","Windows Standard"},
        {"eggplant","Ciuki Blue","Eggplant"},{"hc-black","High Contrast Black",NULL},{"hc-white","High Contrast White",NULL}};
    for (unsigned t=0;t<sizeof(looks)/sizeof(*looks);t++) {
        re_theme(looks[t].theme,looks[t].scheme); re_scenarios(looks[t].tag,desk_theme->name);
        desk_appearance_apply(NULL);
    }
    printf("%s fx-renameedit: %d frames, %d failed checks (inline rename on the desktop: incremental repaint equals a full repaint, "
           "editor opaque, centred, inside the work area, wrapped, label hidden, name selected without its extension)\n",
           re_failed ? "FAIL" : "PASS",re_frames,re_failed);
}
