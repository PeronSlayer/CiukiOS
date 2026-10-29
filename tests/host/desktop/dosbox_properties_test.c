/* G17 production client/model tests; only VM/channel hardware is replaced.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/desktop/protocol.h"
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <unistd.h>
#undef ILL_ILLOPC
#undef FPE_INTDIV
#undef SEGV_MAPERR
#undef SEGV_ACCERR
#undef BUS_ADRALN
#include <signal.h>
#include <assert.h>
#include <time.h>
#include "../../../apps/dosbox/program.h"
static int model_clock(clockid_t,struct timespec *);
#define clock_gettime model_clock
#define main dosbox_program_main
#include "../../../apps/dosbox/dosbox.c"
#undef main
#undef clock_gettime

/* G5's independent RPC/selection implementation has its own production
 * fixture. Model its lifecycle here to exercise toolbar arbitration. */
static int system_marking,system_pasting;
int dos_clip_marking(void) { return system_marking; }
int dos_clip_pasting(void) { return system_pasting; }
int dos_clip_action(unsigned action)
{ assert(action==0 || action==2); system_marking=0; return 0; }
static uint64_t tick;
static unsigned input_events, queue_full, focus_refused, calls, marking, sensitivity, background, fs;
static struct dosbox_key observed[10000];
static int graphics, fs_refuse;
static int model_clock(clockid_t id,struct timespec *t)
{ assert(id==CLOCK_MONOTONIC); t->tv_sec=(time_t)(tick/1000); t->tv_nsec=(long)(tick%1000)*1000000; return 0; }
int ciuki_dosvm(uint32_t op,struct ciuki_dosvm_command *c)
{
    assert(c->version==1 && c->size==136 && c->id==7 && c->generation==3); calls++;
    if (op==CIUKI_DOSVM_POLICY) { marking=c->policy.marking; sensitivity=c->policy.idle_sensitivity; return 0; }
    if (op==CIUKI_DOSVM_BACKGROUND) { background=c->focused; return 0; }
    if (op==CIUKI_DOSVM_FULLSCREEN) { fs=fs_refuse ? 0 : c->focused; return 0; }
    /* fx-dosfull: the DOS Box checks the outcome of its request. */
    if (op==CIUKI_DOSVM_STATUS) { c->changed=fs ? CIUKI_DOSVM_FULL_SCREEN : 0; return 0; }
    if (op==CIUKI_DOSVM_TEXT_CHUNK) {
        if (graphics) { errno=EOPNOTSUPP; return -1; }
        assert(marking); c->text_chunk.columns=80; c->text_chunk.rows=25;
        for (unsigned i=0;i<48;i++) {
            unsigned x=c->text_chunk.column+i;
            c->text_chunk.characters[i]=(uint8_t)(x<4 ? (c->text_chunk.row==1 ? "Hi! "[x] : "DOS "[x]) : ' ');
            if (c->text_chunk.row==2 && x==3) c->text_chunk.characters[i]=0x82;
        }
        return 0;
    }
    assert(op==CIUKI_DOSVM_INPUT && c->event.type==CIUKI_INPUT_KEY);
    if (queue_full) { queue_full--; errno=EAGAIN; return -1; }
    if (focus_refused) { focus_refused--; errno=EACCES; return -1; }
    observed[input_events++]=(struct dosbox_key){(uint16_t)c->event.code,(uint8_t)c->event.value,0,0,0}; return 0;
}
static const struct desk_theme test_theme={.face=0xc0c0c0,.ink=0,.select=0x112299,.select_ink=0xffffff};
const struct desk_theme *desk_theme=&test_theme;
void du_fill(struct du_canvas *c,struct du_rect r,uint32_t colour)
{
    assert(r.x>=0 && r.y>=0 && r.x+r.w<=640 && r.y+r.h<=480);
    for (int y=r.y;y<r.y+r.h;y++) for (int x=r.x;x<r.x+r.w;x++) c->pixels[y*640+x]=colour;
}
void du_edge(struct du_canvas *c,struct du_rect r,enum du_edge edge) { (void)c;(void)r;(void)edge; }
void du_icon_draw(struct du_canvas *c,int x,int y,const struct du_icon *i,enum du_icon_mode m)
{ (void)c;(void)x;(void)y;(void)i;(void)m; }
const struct du_icon *du_icon(const char *name,unsigned size) { assert(name && size==16); return NULL; }
int du_text_width(const char *s) { return (int)strlen(s)*7; }
static unsigned labels;
void du_text_fit(struct du_canvas *c,int x,int y,int width,const char *s,uint32_t ink)
{ (void)c;(void)x;(void)y;(void)width;(void)ink; assert(s); labels++; }
int du_text_wrap(struct du_canvas *c,struct du_rect r,const char *s,uint32_t ink)
{ du_text_fit(c,r.x,r.y,r.w,s,ink); return 1; }
static void write_record(const char *path,const void *record,size_t bytes)
{ FILE *f=fopen(path,"wb"); assert(f && fwrite(record,1,bytes,f)==bytes && !fclose(f)); }
static void profile_tests(void)
{
    struct dosbox_profile p,read;
    dosbox_profile_default(&p,"\\CUSTOM\\GAME.EXE -x"); assert(dosbox_profile_valid(&p));
    assert(!dosbox_profile_load(&p));
    char key[97]; assert(!dosbox_program_key("/custom/game.exe -other",key) && !strcmp(key,p.key));
    p.zoom=2; p.memory=1; p.screen=2; p.background=0; p.quickedit=1; p.idle=100;
    strcpy(p.directory,"C:\\DATA"); strcpy(p.batch,"C:\\START.BAT");
    assert(!dosbox_profile_save(&p));
    dosbox_profile_default(&read,"\\custom\\game.exe -y"); assert(dosbox_profile_load(&read)==1 && !memcmp(&read,&p,sizeof(p)));
    char path[192],temp[224]; assert(!dosbox_profile_path(p.key,path,sizeof(path)));
    snprintf(temp,sizeof(temp),"%s.tmp.%lu",path,(unsigned long)getpid());
    write_record(temp,"busy",4); p.zoom=1; assert(dosbox_profile_save(&p)<0 && errno==EEXIST); assert(!unlink(temp));
    dosbox_profile_default(&read,p.command); assert(dosbox_profile_load(&read)==1 && read.zoom==2);
    struct dosbox_profile corrupt=p; corrupt.idle=101;
    write_record(path,&corrupt,sizeof(corrupt));
    dosbox_profile_default(&read,p.command); assert(dosbox_profile_load(&read)<0 && read.idle==50);
    memset(corrupt.command,'x',sizeof(corrupt.command)); write_record(path,&corrupt,sizeof(corrupt));
    assert(dosbox_profile_load(&read)<0 && read.zoom==0);
    write_record(path,&p,sizeof(p)-1); assert(dosbox_profile_load(&read)<0);
    assert(!dosbox_profile_save(&p));
    FILE *f=fopen(path,"ab"); assert(f && fputc('x',f)=='x' && !fclose(f)); assert(dosbox_profile_load(&read)<0);
    corrupt=p; strcpy(corrupt.key,"OTHER.EXE"); write_record(path,&corrupt,sizeof(corrupt));
    assert(dosbox_profile_load(&read)<0 && dosbox_profile_save(&p)<0 && errno==EEXIST);
    assert(!unlink(path));
    strcpy(p.directory,"C:\\DATA & DIR"); assert(!dosbox_profile_valid(&p));
    puts("PASS G17 profiles: arbitrary executables, case/slash/arguments identity, atomic save, defaults, corrupt/oversized/collision rejection");
}
static void write_bytes(const char *path,const void *bytes,size_t n)
{ FILE *f=fopen(path,"wb"); assert(f && (!n || fwrite(bytes,1,n,f)==n) && !fclose(f)); }
/* fx-dosfull: Screen usage defaults, DFP1 migration, the remembered switch,
 * the usage-only save and the key of a program opened from Files. */
static void usage_tests(void)
{
    struct dosbox_profile p,read; char path[192],key[97];
    dosbox_profile_default(&p,"\\GAMES\\X.EXE -y"); assert(p.magic==DOSBOX_PROFILE_MAGIC && p.screen==DOSBOX_SCREEN_GRAPHICS);
    dosbox_profile_default(&p,""); assert(!strcmp(p.key,"@PROMPT") && p.screen==DOSBOX_SCREEN_WINDOW);
    /* A DFP1 program record had no usage of its own: Window becomes the new
     * default; explicit full screen is kept; the prompt keeps its window. */
    static const struct { const char *command; uint32_t before, after; int valid; } old[]={
        {"\\OLD\\GAME.EXE",DOSBOX_SCREEN_WINDOW,DOSBOX_SCREEN_GRAPHICS,1},{"\\OLD\\GAME.EXE",DOSBOX_SCREEN_FULL,DOSBOX_SCREEN_FULL,1},
        {"\\OLD\\GAME.EXE",DOSBOX_SCREEN_EXCLUSIVE,DOSBOX_SCREEN_EXCLUSIVE,1},{"\\OLD\\GAME.EXE",DOSBOX_SCREEN_GRAPHICS,0,0},
        {"",DOSBOX_SCREEN_WINDOW,DOSBOX_SCREEN_WINDOW,1}};
    for (unsigned i=0;i<sizeof(old)/sizeof(*old);i++) {
        dosbox_profile_default(&p,old[i].command); p.magic=DOSBOX_PROFILE_MAGIC_V1; p.screen=old[i].before; p.zoom=1;
        assert(!dosbox_profile_path(p.key,path,sizeof(path))); write_bytes(path,&p,sizeof(p));
        dosbox_profile_default(&read,old[i].command);
        if (old[i].valid) assert(dosbox_profile_load(&read)==1 && read.magic==DOSBOX_PROFILE_MAGIC && read.screen==old[i].after && read.zoom==1);
        else assert(dosbox_profile_load(&read)<0 && read.screen==DOSBOX_SCREEN_GRAPHICS);
        assert(!unlink(path));
    }
    /* Windows 98 reopens a program in the mode the user last chose. */
    assert(dosbox_usage_after(DOSBOX_SCREEN_WINDOW,1,1)==DOSBOX_SCREEN_GRAPHICS && dosbox_usage_after(DOSBOX_SCREEN_WINDOW,1,0)==DOSBOX_SCREEN_FULL);
    assert(dosbox_usage_after(DOSBOX_SCREEN_GRAPHICS,1,1)==DOSBOX_SCREEN_GRAPHICS && dosbox_usage_after(DOSBOX_SCREEN_GRAPHICS,1,0)==DOSBOX_SCREEN_FULL);
    assert(dosbox_usage_after(DOSBOX_SCREEN_FULL,1,1)==DOSBOX_SCREEN_FULL && dosbox_usage_after(DOSBOX_SCREEN_EXCLUSIVE,1,0)==DOSBOX_SCREEN_EXCLUSIVE);
    for (uint32_t u=0;u<=DOSBOX_SCREEN_MAX;u++) assert(dosbox_usage_after(u,0,1)==DOSBOX_SCREEN_WINDOW && dosbox_usage_after(u,0,0)==DOSBOX_SCREEN_WINDOW);
    /* The usage-only save: no stored command (the launcher's stays), other fields kept. */
    assert(!dosbox_profile_usage_save("\\GAMES\\X.EXE",DOSBOX_SCREEN_WINDOW));
    dosbox_profile_default(&read,"\\games\\x.exe -other");
    assert(dosbox_profile_load(&read)==1 && !read.command[0] && read.screen==DOSBOX_SCREEN_WINDOW && read.close_on_exit==1 && read.idle==50);
    assert(!dosbox_profile_path(read.key,path,sizeof(path)) && !unlink(path));
    dosbox_profile_default(&p,"\\GAMES\\Y.EXE -a"); p.zoom=2; strcpy(p.directory,"C:\\GAMES"); assert(!dosbox_profile_save(&p));
    assert(!dosbox_profile_usage_save("\\GAMES\\Y.EXE",DOSBOX_SCREEN_FULL));
    dosbox_profile_default(&read,"\\GAMES\\Y.EXE");
    assert(dosbox_profile_load(&read)==1 && !strcmp(read.command,"\\GAMES\\Y.EXE -a") && read.zoom==2 && !strcmp(read.directory,"C:\\GAMES") && read.screen==DOSBOX_SCREEN_FULL);
    assert(dosbox_profile_usage_save("\\GAMES\\Y.EXE",DOSBOX_SCREEN_MAX+1)<0 && errno==EINVAL);
    assert(dosbox_profile_usage_save("\\games\\y.exe",DOSBOX_SCREEN_WINDOW)<0 && errno==EINVAL);   /* keys only */
    assert(!dosbox_profile_path(read.key,path,sizeof(path)) && !unlink(path));
    /* Files: the command the desktop types for a native path names the profile. */
    assert(!dosbox_native_key("/GAMES/doom/doom.exe",key) && !strcmp(key,"C:\\GAMES\\DOOM\\DOOM.EXE"));
    assert(!dosbox_native_key("/mnt/d/SETUP.EXE",key) && !strcmp(key,"D:\\SETUP.EXE"));
    assert(dosbox_native_key("/Program Files/a.exe",key)<0 && dosbox_native_key("C:\\A.EXE",key)<0);
    /* Which files are DOS programs (apps/desktop/win32_launch.c desk_w32_identify). */
    char file[192]; unsigned char mz[128]={'M','Z'};
    snprintf(file,sizeof(file),DOSBOX_SETTINGS_DIR "/dos.exe"); write_bytes(file,mz,64); assert(dosbox_dos_program(file)==1); assert(!unlink(file));
    mz[60]=64; memcpy(mz+64,"PE\0\0",4);
    snprintf(file,sizeof(file),DOSBOX_SETTINGS_DIR "/pe.exe"); write_bytes(file,mz,sizeof(mz)); assert(dosbox_dos_program(file)==0); assert(!unlink(file));
    snprintf(file,sizeof(file),DOSBOX_SETTINGS_DIR "/tool.com"); write_bytes(file,"\xb4\x4c\xcd\x21",4); assert(dosbox_dos_program(file)==1); assert(!unlink(file));
    snprintf(file,sizeof(file),DOSBOX_SETTINGS_DIR "/RUN.Bat"); write_bytes(file,"@echo off\r\n",11); assert(dosbox_dos_program(file)==1); assert(!unlink(file));
    snprintf(file,sizeof(file),DOSBOX_SETTINGS_DIR "/empty.com"); write_bytes(file,"",0); assert(dosbox_dos_program(file)==0); assert(!unlink(file));
    snprintf(file,sizeof(file),DOSBOX_SETTINGS_DIR "/notes.txt"); write_bytes(file,"text",4); assert(dosbox_dos_program(file)==0); assert(!unlink(file));
    snprintf(file,sizeof(file),DOSBOX_SETTINGS_DIR "/missing.exe"); assert(dosbox_dos_program(file)<0 && errno==ENOENT);
    puts("PASS fx-dosfull usage: program default graphics full screen, prompt window, DFP1 migration, remembered switch, usage-only save keeps the launcher command, Files key and DOS program identification");
}
static void launch_tests(void)
{
    struct dosbox_profile p; dosbox_profile_default(&p,"\\CUSTOM\\GAME.EXE -x");
    strcpy(p.directory,"C:\\DATA"); strcpy(p.batch,"C:\\START.BAT");
    struct dosbox_key *keys=calloc(DOSBOX_PROFILE_KEYS,sizeof(*keys)); assert(keys);
    int n=dosbox_profile_keys(&p,keys,DOSBOX_PROFILE_KEYS); assert(n>0);
    unsigned ends=0; for (int i=0;i<n;i++) {
        if (keys[i].line_end) ends++;
        assert(keys[i].group<=i && keys[i].main<(unsigned)n && keys[i].main>=keys[i].group);
        unsigned resume=dosbox_resume(keys,(unsigned)n,(unsigned)i); assert(resume<=(unsigned)n);
    }
    assert(ends==4); /* drive, CD, batch, executable */
    assert(dosbox_profile_keys(&p,keys,4)<0);
    free(keys);
    puts("PASS G17 launch: working drive/folder, startup batch, final command, bounded input, rebased focus resume groups");
}
static int event(unsigned type,int code,int value,int value2)
{
    struct ciuki_input_event e={.type=type,.code=code,.value=value,.value2=value2};
    int action=-1; assert(db_input(&window,&e,&action)); return action;
}
static void ui_tests(void)
{
    dosbox_profile_default(&window.profile,"CUSTOM.EXE"); db_properties(&window);
    assert(window.properties && window.page==0);
    assert(event(CIUKI_INPUT_TEXT,'X',0,0)==DB_NONE); assert(strstr(window.draft.command,"EXEX"));
    event(CIUKI_INPUT_KEY,CIUKI_KEY_ESCAPE,1,0); assert(!window.properties && !strcmp(window.profile.command,"CUSTOM.EXE"));
    db_properties(&window);
    for (unsigned i=0;i<DB_FIELD_COUNT;i++) if (!db_text_field(i)) {
        db_page(&window,(int)db_fields[i].page); window.field=(int)i;
        uint32_t before=*db_value(&window.draft,i);
        event(CIUKI_INPUT_KEY,CIUKI_KEY_RIGHT,1,0); assert(*db_value(&window.draft,i)==(before+1)%(db_fields[i].maximum+1));
    }
    assert(event(CIUKI_INPUT_KEY,CIUKI_KEY_ENTER,1,0)==DB_APPLY && !window.properties);
    assert(!window_action(DB_APPLY,7,3,0) && sensitivity==51 && background==1);
    static uint32_t guest[640*480],pixels[640*480];
    for (unsigned i=0;i<640*480;i++) guest[i]=i;
    struct du_canvas canvas={pixels,640,480,{0,0,640,480}};
    for (unsigned page=0;page<5;page++) { db_properties(&window); db_page(&window,(int)page); db_paint(&window,&canvas,guest); assert(!window.dirty); }
    assert(labels>100); window.properties=0; window.notice[0]=0; window.profile.zoom=0;
    db_paint(&window,&canvas,guest); assert(pixels[28*640]==guest[0] && pixels[479*640+639]==guest[(451*480/452)*640+639]);
    uint32_t src[15]={0},damage[15]={0}; src[17/32]|=1u<<(17%32);
    guest[17*640]=0xabcdef; db_paint_rows(&window,&canvas,guest,src,damage);
    for (unsigned y=28;y<480;y++) assert(!!(damage[y/32]&(1u<<(y%32)))==((y-28)*480/452==17));
    window.properties=1; memset(damage,0,sizeof(damage)); db_paint_rows(&window,&canvas,guest,src,damage);
    for (unsigned i=0;i<15;i++) assert(!damage[i]);
    /* 101-b: compare every viewport pixel with the scalar coordinate rule,
     * including clamped scrolling, zoom, selection and sparse source dirt. */
    window.properties=0;
    for (unsigned zoom=0;zoom<3;zoom++) for (unsigned selected=0;selected<2;selected++) {
        window.profile.zoom=zoom; window.scroll_x=zoom ? 137 : 0; window.scroll_y=zoom ? 173 : 0;
        window.marking=window.selected=(int)selected; window.columns=80; window.rows=25;
        window.x0=43; window.x1=12; window.y0=21; window.y1=4;
        memset(pixels,0xa5,sizeof(pixels)); memset(src,0,sizeof(src)); memset(damage,0,sizeof(damage));
        for (unsigned y=0;y<480;y+=3) src[y/32]|=1u<<(y%32);
        db_paint_rows(&window,&canvas,guest,src,damage);
        for (int y=28;y<480;y++) {
            int sy=db_source_y(&window,y), changed=!!(src[sy/32]&(1u<<(sy%32)));
            assert(!!(damage[y/32]&(1u<<(y%32)))==changed);
            for (int x=0;x<640;x++) {
                int sx=db_source_x(&window,x); uint32_t expected=0xa5a5a5a5;
                if (changed) {
                    expected=guest[sy*640+sx];
                    if (selected && sx*80/640>=12 && sx*80/640<=43 && sy*25/480>=4 && sy*25/480<=21)
                        expected^=0xffffff;
                }
                assert(pixels[y*640+x]==expected);
            }
        }
    }
    window.profile.zoom=0; window.scroll_x=window.scroll_y=0; window.marking=window.selected=0;
    if (getenv("CIUKI_101_VIEW_BENCH")) {
        memset(src,0xff,sizeof(src));
        for (unsigned zoom=0;zoom<3;zoom++) {
            window.profile.zoom=zoom;
            struct timespec start,end; assert(!clock_gettime(CLOCK_MONOTONIC,&start));
            for (unsigned frame=0;frame<64;frame++) db_paint_rows(&window,&canvas,guest,src,NULL);
            assert(!clock_gettime(CLOCK_MONOTONIC,&end));
            uint64_t ns=(uint64_t)(end.tv_sec-start.tv_sec)*1000000000u+end.tv_nsec-start.tv_nsec;
            printf("101-video viewport=%u frames=64 ns_per_frame=%llu pixel=%u\n",zoom,
                   (unsigned long long)(ns/64),pixels[479*640+639]);
            fflush(stdout);
        }
        window.profile.zoom=0;
    }
    /* Win98-style toolbar: ids by position, hover tooltip, sheet hit-testing. */
    assert(db_tool_at(4,10)==DB_TOOL_ZOOM && db_tool_at(112,10)==DB_TOOL_MARK && db_tool_at(185,10)==-1);
    assert(db_tool_at(224,10)==DB_TOOL_PROPS && db_tool_at(290,10)==DB_TOOL_FONT && db_tool_at(300,10)==-1);
    window.properties=0; window.dirty=0; event(CIUKI_INPUT_MOTION,0,136,10); assert(window.hover==DB_TOOL_COPY+1 && window.dirty && db_tip_visible(&window));
    event(CIUKI_INPUT_MOTION,0,300,10); assert(!window.hover);
    window.properties=1; window.page=3; window.field=0;
    {   int x=db_button_rect(1).x+3,y=db_button_rect(1).y+3;
        event(CIUKI_INPUT_MOTION,0,x,y); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); assert(!window.properties);
        db_properties(&window); event(CIUKI_INPUT_MOTION,0,DB_TAB_X+DB_TAB_W*4+5,DB_TAB_Y+5);
        event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); assert(window.page==4);
        unsigned idle=0; for (unsigned i=0;i<DB_FIELD_COUNT;i++) if (db_kind(i)==DB_KIND_SLIDER) idle=i;
        struct du_rect t=db_control(idle);
        event(CIUKI_INPUT_MOTION,0,t.x+6+(t.w-12)/2,t.y+10); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0);
        assert(window.draft.idle==50);
        event(CIUKI_INPUT_MOTION,0,t.x+t.w,t.y+10); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); assert(window.draft.idle==100);
        window.properties=0;
    }
    window.properties=0;
    window.mouse_x=20; window.mouse_y=10;
    event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0);
    event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,0,0);
    assert(window.font_menu && window.font_choice==0);
    event(CIUKI_INPUT_KEY,CIUKI_KEY_DOWN,1,0);
    assert(event(CIUKI_INPUT_KEY,CIUKI_KEY_ENTER,1,0)==DB_APPLY && !window.font_menu && window.profile.zoom==1);
    event(CIUKI_INPUT_WHEEL,0,INT32_MIN,0); assert(window.scroll_y==28);
    event(CIUKI_INPUT_WHEEL,0,INT32_MAX,0); assert(!window.scroll_y);
    /* The toolbar's Full screen at a text screen from a Window usage: the
     * user's choice, remembered as the whole session (fx-dosfull). */
    assert(window.profile.screen==DOSBOX_SCREEN_WINDOW);
    assert(!window_action(DB_FULLSCREEN,7,3,0) && fs==1 && window.profile.screen==DOSBOX_SCREEN_FULL);
    { struct dosbox_profile stored; dosbox_profile_default(&stored,"CUSTOM.EXE");
      assert(dosbox_profile_load(&stored)==1 && stored.screen==DOSBOX_SCREEN_FULL && stored.zoom==1); }
    /* A refusal (QEMU's readback, f3-29) keeps the window and the usage;
     * the toolbar's user sees why. */
    fs=0; window.notice[0]=0; fs_refuse=1; window.profile.screen=DOSBOX_SCREEN_WINDOW;
    assert(!window_action(DB_FULLSCREEN,7,3,0) && !fs && window.profile.screen==DOSBOX_SCREEN_WINDOW);
    assert(!strcmp(window.notice,"Full screen is unavailable on this display."));
    { struct dosbox_profile stored; dosbox_profile_default(&stored,"CUSTOM.EXE");
      assert(dosbox_profile_load(&stored)==1 && stored.screen==DOSBOX_SCREEN_FULL); }
    fs_refuse=0; window.notice[0]=0;
    char path[192]; assert(!dosbox_profile_path(window.profile.key,path,sizeof(path)) && !unlink(path));
    puts("PASS G17 UI: all five pages, every editable setting, Cancel/Apply/OK, modal input, full/incremental scaled view, exclusive policy");
}
static void clipboard_tests(void)
{
    dosbox_profile_default(&window.profile,"CUSTOM.EXE");
    window.mouse_x=16; window.mouse_y=48;
    assert(!db_mark(&window,7,3) && marking && window.columns==80 && window.rows==25);
    window.x0=0; window.y0=1; window.x1=79; window.y1=2;
    assert(!db_copy(&window,7,3) && !marking && !strcmp(du_clipboard_get(),"Hi!\r\nDOS\xc3\xa9"));
    graphics=1; assert(db_mark(&window,7,3)<0 && !marking); graphics=0;
    assert(db_paste_keys("bad\xc3\xa9",paste_keys,DOSBOX_PASTE_KEYS)<0);
    assert(db_paste_keys("a\x01",paste_keys,DOSBOX_PASTE_KEYS)<0);
    assert(db_paste_keys("abc",paste_keys,4)<0);
    paste_count=(unsigned)db_paste_keys("A\r\nb\tc",paste_keys,DOSBOX_PASTE_KEYS); paste_next=0;
    assert(paste_count==12); tick=100;
    system_pasting=1; assert(!paste_step(7,3,1) && !paste_next && !input_events);
    system_pasting=0; system_marking=1;
    assert(!paste_step(7,3,1) && !paste_next && !input_events);
    assert(!window_action(DB_COPY,7,3,0) && !system_marking);
    queue_full=1;
    assert(!paste_step(7,3,1) && paste_next==0 && input_events==0);
    focus_refused=1; assert(!paste_step(7,3,1) && !paste_next);
    assert(!paste_step(7,3,0) && !paste_next);
    window.profile.fast_paste=1; assert(!paste_step(7,3,1) && paste_next==paste_count);
    assert(input_events==paste_count && observed[0].code==CIUKI_KEY_LEFTSHIFT);
    unsigned enters=0; for (unsigned i=0;i<input_events;i++) if (observed[i].code==CIUKI_KEY_ENTER && observed[i].down) enters++;
    assert(enters==1);
    puts("PASS G17 clipboard: Mark/freeze, graphics refusal, chunked rectangular CP437 to UTF-8, CRLF/trim, ASCII paste, queue/focus backpressure");
}
/* fx-dosmode (dosmode.h): validation, persistence and the CONFIG.SYS /
 * AUTOEXEC.BAT mapping onto the fixed unified CiukiDOS session. */
static const struct dosbox_dosmode_line *dm_line(const struct dosbox_dosmode_plan *plan, unsigned file, unsigned number)
{
    for (unsigned i=0;i<plan->count;i++) if (plan->lines[i].file==file && plan->lines[i].number==number) return &plan->lines[i];
    assert(0); return NULL;
}
static void dosmode_tests(void)
{
    struct dosbox_dosmode m,read; char path[192];
    dosbox_dosmode_default(&m,"\\GAMES\\X.EXE");
    assert(dosbox_dosmode_valid(&m) && dosbox_dosmode_default_record(&m) && !m.enabled && m.warn && !m.custom);
    /* Validation: flags, the prompt, NUL, characters, line length and count. */
    m.enabled=2; assert(!dosbox_dosmode_valid(&m)); m.enabled=1; assert(dosbox_dosmode_valid(&m));
    m.custom=3; assert(!dosbox_dosmode_valid(&m)); m.custom=1;
    { struct dosbox_dosmode prompt; dosbox_dosmode_default(&prompt,"@PROMPT"); assert(dosbox_dosmode_valid(&prompt));
      prompt.enabled=1; assert(!dosbox_dosmode_valid(&prompt)); }
    strcpy(m.autoexec,"PATH C:\\DOS\tC:\\UTIL"); assert(dosbox_dosmode_text_error(m.autoexec,DOSBOX_COMMAND_MAX)==1 && !dosbox_dosmode_valid(&m));
    strcpy(m.autoexec,"OK\nCAF\xc3\xa9"); assert(dosbox_dosmode_text_error(m.autoexec,DOSBOX_COMMAND_MAX)==2);
    strcpy(m.autoexec,"A\r\nB"); assert(dosbox_dosmode_text_error(m.autoexec,DOSBOX_COMMAND_MAX)==1);
    memset(m.autoexec,'A',96); m.autoexec[96]=0; assert(!dosbox_dosmode_text_error(m.autoexec,DOSBOX_COMMAND_MAX));
    m.autoexec[96]='A'; m.autoexec[97]=0; assert(dosbox_dosmode_text_error(m.autoexec,DOSBOX_COMMAND_MAX)==1);
    memset(m.config,'B',127); m.config[127]=0; assert(!dosbox_dosmode_text_error(m.config,DOSBOX_DOSMODE_CONFIG_LINE));
    m.config[127]='B'; m.config[128]=0; assert(dosbox_dosmode_text_error(m.config,DOSBOX_DOSMODE_CONFIG_LINE)==1);
    m.autoexec[0]=0; for (unsigned i=0;i<24;i++) strcat(m.autoexec,"X\n");
    assert(!dosbox_dosmode_text_error(m.autoexec,DOSBOX_COMMAND_MAX));            /* 24 lines and a final newline */
    strcat(m.autoexec,"Y"); assert(dosbox_dosmode_text_error(m.autoexec,DOSBOX_COMMAND_MAX)==25);
    memset(m.config,'C',sizeof(m.config)); assert(dosbox_dosmode_text_error(m.config,DOSBOX_DOSMODE_CONFIG_LINE)<0 && !dosbox_dosmode_valid(&m));
    /* Persistence: missing, default (no file), round trip, corrupt, collision. */
    dosbox_dosmode_default(&m,"\\GAMES\\X.EXE"); assert(!dosbox_dosmode_path(m.key,path,sizeof(path)));
    dosbox_dosmode_default(&read,m.key); assert(!dosbox_dosmode_load(&read));
    assert(!dosbox_dosmode_save(&m) && access(path,F_OK) && errno==ENOENT);
    m.enabled=1; m.warn=0; m.custom=1; strcpy(m.config,"FILES=30\nDEVICE=C:\\SB\\CTSB16.SYS"); strcpy(m.autoexec,"SET BLASTER=A220 I5 D1\nPATH C:\\GAMES");
    assert(!dosbox_dosmode_save(&m) && !access(path,F_OK));
    dosbox_dosmode_default(&read,m.key); assert(dosbox_dosmode_load(&read)==1 && !memcmp(&read,&m,sizeof(m)));
    struct dosbox_dosmode reset=m; reset.enabled=0; reset.warn=1; reset.custom=0; reset.config[0]=reset.autoexec[0]=0;
    assert(!dosbox_dosmode_save(&reset) && access(path,F_OK) && errno==ENOENT);   /* back to defaults: forgotten */
    assert(!dosbox_dosmode_save(&m));
    char temp[224]; snprintf(temp,sizeof(temp),"%s.tmp.%lu",path,(unsigned long)getpid());
    write_record(temp,"busy",4); assert(dosbox_dosmode_save(&m)<0 && errno==EEXIST); assert(!unlink(temp));
    struct dosbox_dosmode bad=m; bad.custom=7; write_record(path,&bad,sizeof(bad));
    dosbox_dosmode_default(&read,m.key); assert(dosbox_dosmode_load(&read)<0 && !read.enabled && !read.custom);
    write_record(path,&m,sizeof(m)-1); assert(dosbox_dosmode_load(&read)<0);
    assert(!dosbox_dosmode_save(&m));
    FILE *f=fopen(path,"ab"); assert(f && fputc('x',f)=='x' && !fclose(f)); assert(dosbox_dosmode_load(&read)<0);
    bad=m; strcpy(bad.key,"OTHER.EXE"); write_record(path,&bad,sizeof(bad));
    assert(dosbox_dosmode_load(&read)<0 && dosbox_dosmode_save(&m)<0 && errno==EEXIST);
    assert(dosbox_dosmode_save(&(struct dosbox_dosmode){0})<0 && errno==EINVAL);   /* never an unvalidated record */
    assert(!unlink(path));
    puts("PASS fx-dosmode settings: defaults, flag/prompt/character/line validation, default record forgotten, atomic save, corrupt/truncated/oversized/collision rejection");

    /* Mapping: every directive class onto the session (unified-dos-contract.md). */
    struct dosbox_dosmode_plan plan;
    assert(!dosbox_dosmode_map(NULL,1,&plan) && plan.typed_count==1 && !strcmp(plan.typed[0],DOSBOX_DOSSTART_LINE) && !plan.count);
    dosbox_dosmode_default(&m,"\\GAMES\\X.EXE"); m.enabled=1; m.custom=0; strcpy(m.config,"DEVICE=C:\\SB\\CTSB16.SYS");
    assert(!dosbox_dosmode_map(&m,0,&plan) && !plan.typed_count && !plan.count);      /* Use current MS-DOS configuration */
    m.custom=1;
    strcpy(m.config,
        "REM Sound Blaster game setup\n"            /* 1 ignored */
        "DOS=HIGH,UMB\n"                            /* 2 provided */
        "FILES=30\n"                                /* 3 provided */
        "FILES=60\n"                                /* 4 unsupported */
        "BUFFERS=20,0\n"                            /* 5 provided */
        "DEVICE=C:\\DOS\\HIMEM.SYS /TESTMEM:OFF\n"  /* 6 provided (XMS) */
        "DEVICEHIGH=C:\\DOS\\EMM386.EXE NOEMS\n"    /* 7 provided (EMS/UMB) */
        "DEVICE=C:\\CDROM\\OAKCDROM.SYS /D:MSCD001\n" /* 8 provided (CD) */
        "DEVICE=C:\\MOUSE\\MOUSE.SYS\n"             /* 9 provided (mouse) */
        "DEVICE=C:\\SB16\\DRV\\CTSB16.SYS /UNIT=0\n" /* 10 unsupported (driver) */
        "DEVICE=C:\\DOS\\ANSI.SYS\n"                /* 11 unsupported */
        "SHELL=C:\\COMMAND.COM C:\\ /P\n"           /* 12 unsupported */
        "[MENU]\n"                                  /* 13 unsupported */
        "SET BLASTER=A220 I5 D1 T4\n"               /* 14 applied */
        "BREAK=ON\n"                                /* 15 applied */
        "INSTALLHIGH=C:\\UTIL\\TSR.EXE /X\n"        /* 16 applied (LH) */
        "INSTALL=C:\\DOS\\SHARE.EXE\n"              /* 17 provided */
        "LASTDRIVE=Z\n"                             /* 18 provided */
        "STACKS=9,256\n"                            /* 19 provided */
        "FCBS=4\n"                                  /* 20 provided */
        "FCBS=40\n"                                 /* 21 unsupported */
        "COUNTRY=039,850,C:\\DOS\\COUNTRY.SYS\n"    /* 22 unsupported */
        "DEVICE?=C:\\DOS\\SETVER.EXE\n"             /* 23 unsupported */
        "KEYBUF=64");                               /* 24 unsupported (unknown) */
    strcpy(m.autoexec,
        "@ECHO OFF\n"                               /* 1 ignored */
        "PROMPT $P$G\n"                             /* 2 applied */
        "PATH C:\\DOS;C:\\UTIL\n"                   /* 3 applied */
        "SET TEMP=C:\\TEMP\n"                       /* 4 applied */
        "LH C:\\DOS\\MSCDEX.EXE /D:MSCD001\n"       /* 5 provided */
        "C:\\MOUSE\\MOUSE.COM\n"                    /* 6 provided */
        "LOADHIGH C:\\UTIL\\KEYFIX.COM\n"           /* 7 applied */
        "C:\\DOS\\SMARTDRV.EXE 2048\n"              /* 8 provided */
        "DOSKEY\n"                                  /* 9 provided */
        ":LOOP\n"                                   /* 10 unsupported */
        "GOTO LOOP\n"                               /* 11 unsupported */
        "IF ERRORLEVEL 1 GOTO END\n"                /* 12 unsupported */
        "CALL C:\\GAME\\SETUP.BAT %1\n"             /* 13 unsupported */
        "REM done\n"                                /* 14 ignored */
        ":: comment\n"                              /* 15 ignored */
        "WIN\n"                                     /* 16 unsupported */
        "EXIT\n"                                    /* 17 unsupported */
        "C:\n"                                      /* 18 applied */
        "CD \\GAMES\n"                              /* 19 applied */
        "IF EXIST GO.BAT CALL GO.BAT\n"             /* 20 applied */
        "  echo Ready  \n");                        /* 21 applied, trimmed */
    assert(dosbox_dosmode_valid(&m) && !dosbox_dosmode_map(&m,0,&plan));
    static const uint8_t config[]={0,DOSBOX_DM_IGNORED,DOSBOX_DM_PROVIDED,DOSBOX_DM_PROVIDED,DOSBOX_DM_UNSUPPORTED,DOSBOX_DM_PROVIDED,DOSBOX_DM_PROVIDED,
        DOSBOX_DM_PROVIDED,DOSBOX_DM_PROVIDED,DOSBOX_DM_PROVIDED,DOSBOX_DM_UNSUPPORTED,DOSBOX_DM_UNSUPPORTED,DOSBOX_DM_UNSUPPORTED,DOSBOX_DM_UNSUPPORTED,
        DOSBOX_DM_APPLIED,DOSBOX_DM_APPLIED,DOSBOX_DM_APPLIED,DOSBOX_DM_PROVIDED,DOSBOX_DM_PROVIDED,DOSBOX_DM_PROVIDED,DOSBOX_DM_PROVIDED,
        DOSBOX_DM_UNSUPPORTED,DOSBOX_DM_UNSUPPORTED,DOSBOX_DM_UNSUPPORTED,DOSBOX_DM_UNSUPPORTED};
    static const uint8_t autoexec[]={0,DOSBOX_DM_IGNORED,DOSBOX_DM_APPLIED,DOSBOX_DM_APPLIED,DOSBOX_DM_APPLIED,DOSBOX_DM_PROVIDED,DOSBOX_DM_PROVIDED,
        DOSBOX_DM_APPLIED,DOSBOX_DM_PROVIDED,DOSBOX_DM_PROVIDED,DOSBOX_DM_UNSUPPORTED,DOSBOX_DM_UNSUPPORTED,DOSBOX_DM_UNSUPPORTED,DOSBOX_DM_UNSUPPORTED,
        DOSBOX_DM_IGNORED,DOSBOX_DM_IGNORED,DOSBOX_DM_UNSUPPORTED,DOSBOX_DM_UNSUPPORTED,DOSBOX_DM_APPLIED,DOSBOX_DM_APPLIED,DOSBOX_DM_APPLIED,DOSBOX_DM_APPLIED};
    assert(plan.count==24+21);
    for (unsigned n=1;n<=24;n++) { const struct dosbox_dosmode_line *r=dm_line(&plan,DOSBOX_DM_CONFIG,n); assert(r->status==config[n] && r->reason && r->reason[0]); }
    for (unsigned n=1;n<=21;n++) { const struct dosbox_dosmode_line *r=dm_line(&plan,DOSBOX_DM_AUTOEXEC,n); assert(r->status==autoexec[n] && r->reason && r->reason[0]); }
    assert(strstr(dm_line(&plan,0,6)->reason,"XMS") && strstr(dm_line(&plan,0,7)->reason,"EMS") && strstr(dm_line(&plan,0,8)->reason,"CD-ROM"));
    assert(strstr(dm_line(&plan,0,9)->reason,"mouse") && strstr(dm_line(&plan,0,10)->reason,"device drivers") && strstr(dm_line(&plan,0,4)->reason,"FILES=40"));
    assert(strstr(dm_line(&plan,1,10)->reason,"GOTO") && strstr(dm_line(&plan,1,16)->reason,"EXIT"));
    assert(plan.applied==3+8 && plan.unsupported==9+6 && plan.provided==11+4);
    static const char *const typed[]={"SET BLASTER=A220 I5 D1 T4","BREAK ON","LH C:\\UTIL\\TSR.EXE /X","PROMPT $P$G","PATH C:\\DOS;C:\\UTIL",
        "SET TEMP=C:\\TEMP","LOADHIGH C:\\UTIL\\KEYFIX.COM","C:","CD \\GAMES","IF EXIST GO.BAT CALL GO.BAT","echo Ready"};
    assert(plan.typed_count==sizeof(typed)/sizeof(*typed));
    for (unsigned i=0;i<plan.typed_count;i++) assert(!strcmp(plan.typed[i],typed[i]));
    char report[160]; dosbox_dosmode_report(&plan,report,sizeof(report));
    assert(!strcmp(report,"CONFIG.SYS 4, 10, 11, 12, 13, 21, 22, 23, 24; AUTOEXEC.BAT 10, 11, 12, 13, 16, 17"));
    /* Typed before the program: the lines, then CD and the program (G17). */
    struct dosbox_profile p; dosbox_profile_default(&p,"\\GAMES\\X.EXE -y");
    struct dosbox_key *keys=calloc(DOSBOX_PROFILE_KEYS+DOSBOX_DOSMODE_KEYS,sizeof(*keys)); assert(keys);
    int n=dosbox_dosmode_keys(&plan,&p,keys,DOSBOX_PROFILE_KEYS+DOSBOX_DOSMODE_KEYS); assert(n>0);
    unsigned ends=0; for (int i=0;i<n;i++) {
        if (keys[i].line_end) ends++;
        assert(keys[i].group<=i && keys[i].main<(unsigned)n && keys[i].main>=keys[i].group);
        assert(dosbox_resume(keys,(unsigned)n,(unsigned)i)<=(unsigned)n);
    }
    assert(ends==plan.typed_count+2);
    assert(dosbox_dosmode_keys(&plan,&p,keys,16)<0);
    /* The longest valid configuration still fits the DOS Box's key buffer. */
    for (unsigned i=0;i<23;i++) { memset(m.autoexec+i*42,'%',41); m.autoexec[i*42+41]='\n'; }
    m.autoexec[23*42]=0; m.config[0]=0;
    for (unsigned i=0;i<23;i++) { char line[48]; snprintf(line,sizeof(line),"SET V%02u=%s\n",i,"~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~"); strcat(m.config,line); }
    for (unsigned i=0;i<23;i++) m.autoexec[i*42]='?';
    assert(dosbox_dosmode_valid(&m) && !dosbox_dosmode_map(&m,0,&plan) && plan.typed_count==46);
    assert(dosbox_dosmode_keys(&plan,&p,keys,DOSBOX_PROFILE_KEYS+DOSBOX_DOSMODE_KEYS)>0);
    free(keys);
    puts("PASS fx-dosmode mapping: CONFIG.SYS provided/applied/unsupported (XMS, EMS, CD, mouse, FILES, FCBS, drivers, SHELL, menus), AUTOEXEC.BAT typed/provided/unsupported (control flow, WIN, EXIT), DOSSTART, report, bounded keys");
}
/* fx-dosmode: Program > Advanced... in the DOS Box's own sheet. */
static void text(const char *s) { for (;*s;s++) event(CIUKI_INPUT_TEXT,(unsigned char)*s,0,0); }
static void key(int code) { event(CIUKI_INPUT_KEY,code,1,0); }
static void advanced_tests(void)
{
    memset(&window,0,sizeof(window));
    dosbox_profile_default(&window.profile,"\\GAMES\\X.EXE"); dosbox_dosmode_default(&window.dosmode,window.profile.key);
    db_properties(&window);
    /* Tab from the Program page's last field reaches Advanced...; Enter opens it. */
    for (unsigned i=0;i<4;i++) key(CIUKI_KEY_TAB);
    assert(window.advanced_focus && !window.advanced);
    text("Z"); assert(!strchr(window.draft.batch,'Z') && !strchr(window.draft.command,'Z'));
    key(CIUKI_KEY_TAB); assert(!window.advanced_focus && window.field==0);
    window.field=3; key(CIUKI_KEY_TAB); assert(window.advanced_focus);
    key(CIUKI_KEY_ENTER); assert(window.advanced && window.properties && window.advanced_field==DB_ADV_MODE);
    /* Unchecked MS-DOS mode greys everything else: Tab goes to OK. */
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_OK);
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_CANCEL);
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_MODE);
    key(CIUKI_KEY_SPACE); assert(window.dosmode_draft.enabled);
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_WARN);
    key(CIUKI_KEY_SPACE); assert(!window.dosmode_draft.warn);
    key(CIUKI_KEY_TAB); key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_CUSTOM);
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_OK);   /* the files wait for "Specify a new" */
    window.advanced_field=DB_ADV_CUSTOM; key(CIUKI_KEY_SPACE); assert(window.dosmode_draft.custom);
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_CONFIG);
    text("FILES=30"); key(CIUKI_KEY_ENTER); text("DEVICE=C:\\SB\\CTSB16.SYS");
    assert(!strcmp(window.dosmode_draft.config,"FILES=30\nDEVICE=C:\\SB\\CTSB16.SYS"));
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_AUTOEXEC);
    for (unsigned i=0;i<100;i++) text("A");
    assert(strlen(window.dosmode_draft.autoexec)==DOSBOX_COMMAND_MAX);   /* a typed line stays within the prompt */
    for (unsigned i=0;i<DOSBOX_COMMAND_MAX;i++) key(CIUKI_KEY_BACKSPACE);
    assert(!window.dosmode_draft.autoexec[0]);
    text("PATH C:\\GAMES"); key(CIUKI_KEY_ENTER); text("GOTO START");
    /* Painting with the dialog open stays inside the surface. */
    static uint32_t guest[640*480],pixels[640*480];
    struct du_canvas canvas={pixels,640,480,{0,0,640,480}};
    db_paint(&window,&canvas,guest); assert(!window.dirty);
    /* Esc cancels the dialog only; the stored settings are untouched. */
    struct dosbox_dosmode draft=window.dosmode_draft;
    key(CIUKI_KEY_ESCAPE); assert(!window.advanced && window.properties && !window.dosmode.enabled && !window.dosmode_dirty);
    db_advanced_open(&window); assert(!window.dosmode_draft.enabled);
    window.dosmode_draft=draft; window.advanced_field=DB_ADV_OK; key(CIUKI_KEY_ENTER);
    assert(!window.advanced && window.dosmode_dirty && window.dosmode.enabled && window.dosmode.custom);
    assert(!strcmp(window.notice,"Not supported in CiukiOS MS-DOS mode: CONFIG.SYS 2; AUTOEXEC.BAT 2."));
    /* The sheet's OK stores the program profile and its MS-DOS mode. */
    assert(event(CIUKI_INPUT_KEY,CIUKI_KEY_ENTER,1,0)==DB_APPLY && !window.properties && !window.dosmode_dirty);
    struct dosbox_dosmode stored; dosbox_dosmode_default(&stored,"\\GAMES\\X.EXE");
    assert(dosbox_dosmode_load(&stored)==1 && stored.enabled && !stored.warn && stored.custom && !strcmp(stored.autoexec,"PATH C:\\GAMES\nGOTO START"));
    /* Mouse: Advanced... button, MS-DOS mode box, Cancel. */
    db_properties(&window); struct du_rect b=db_advanced_button();
    event(CIUKI_INPUT_MOTION,0,b.x+3,b.y+3); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); assert(window.advanced);
    struct du_rect r=db_adv_rect(DB_ADV_MODE);
    event(CIUKI_INPUT_MOTION,0,r.x+3,r.y+3); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); assert(!window.dosmode_draft.enabled);
    r=db_adv_rect(DB_ADV_CANCEL);
    event(CIUKI_INPUT_MOTION,0,r.x+3,r.y+3); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); assert(!window.advanced && window.dosmode.enabled);
    window.properties=0;
    /* The DOS prompt has no MS-DOS mode of its own (Restart in MS-DOS mode). */
    dosbox_profile_default(&window.profile,""); dosbox_dosmode_default(&window.dosmode,window.profile.key);
    db_properties(&window); db_advanced_open(&window);
    assert(!db_adv_enabled(&window,DB_ADV_MODE) && window.advanced_field==DB_ADV_CANCEL);
    window.advanced_field=DB_ADV_MODE; key(CIUKI_KEY_SPACE); assert(!window.dosmode_draft.enabled);
    db_paint(&window,&canvas,guest);
    key(CIUKI_KEY_ESCAPE); window.properties=0;
    char path[192]; assert(!dosbox_dosmode_path(stored.key,path,sizeof(path)) && !unlink(path));
    assert(!dosbox_profile_path("\\GAMES\\X.EXE",path,sizeof(path)) && !unlink(path));
    puts("PASS fx-dosmode Advanced Program Settings: Tab/Enter/mouse, greyed choices, bounded typing, Esc/Cancel keep the stored settings, OK names unsupported lines, sheet OK stores, DOS prompt excluded");
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    char clip[192]; snprintf(clip,sizeof(clip),DOSBOX_SETTINGS_DIR "/clipboard");
    assert(!mkdir(DOSBOX_SETTINGS_DIR,0755) || errno==EEXIST); assert(!du_clipboard_path(clip));
    profile_tests(); usage_tests(); launch_tests(); ui_tests(); clipboard_tests(); dosmode_tests(); advanced_tests();
    assert(calls>0);
    assert(!unlink(clip)); du_clipboard_path(NULL); assert(!rmdir(DOSBOX_SETTINGS_DIR));
    puts("PASS G17 DOS program properties and window controls"); return 0;
}
