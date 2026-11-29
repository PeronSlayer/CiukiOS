/* G17 production client/model tests; only VM/channel hardware is replaced.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/desktop/protocol.h"
#include "../../../apps/desktop/win32_adapter.h"
#include "dos_alias_fixture.h"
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
static int system_marking,system_pasting,system_actions;
int dos_clip_marking(void) { return system_marking; }
int dos_clip_pasting(void) { return system_pasting; }
int dos_clip_action(unsigned action)
{ assert(action==0 || action==2 || action==3);system_actions=action;system_marking=0;if(action==3)system_pasting=1;return 0; }
void dos_clip_focus(int focus){(void)focus;}
void dos_clip_policy(int fast){(void)fast;}
/* fx-pif: the profile is the source of the menu's QuickEdit and Exclusive mode. */
static int clip_quick_edit,clip_exclusive;
void dos_clip_modes(int quick_edit,int exclusive) { clip_quick_edit=quick_edit; clip_exclusive=exclusive; }
int dos_clip_exclusive(void) { return clip_exclusive; }
int dos_clip_quick_edit(void) { return clip_quick_edit; }
void dos_clip_tick(int focus){(void)focus;}
int dos_clip_error(void){return 0;}
/* fx-pif: DOS_POLICY messages to the desktop, read back with the desktop's parser. */
static struct desk_packet policy,sent_packet; static unsigned policies;
int ciuki_channel_send(int fd,const struct ciuki_message *m,uint32_t flags)
{
    (void)flags; assert(fd==3);
    struct ciuki_surface_info surface={sizeof(surface),640,480,640*4,CIUKI_SURFACE_XRGB8888,640*480*4};
    struct desk_packet p; assert(desk_parse(m,1,m->data[1]==DESK_CREATE_WINDOW ? &surface : NULL,&p));
    sent_packet=p;
    if (p.opcode==DESK_DOS_POLICY) { policy=p; policies++; }
    return 0;
}
static uint64_t tick;
static unsigned startup_launches;
static unsigned input_events, queue_full, focus_refused, calls, marking, sensitivity, background, fs, guest_keys;
static unsigned exclusive_foreground;
static struct dosbox_key observed[10000];
static int graphics, fs_refuse;
/* fx-pif: the visible text cells the TEXT operation returns (80 x 25, 16
 * scan lines per cell, as the VGA model reports mode 3). */
static uint8_t text_cells[80*25];
static unsigned text_calls;
/* fx-pif: a synthetic TrueType face (libfont's interface): upm 2048, the
 * Liberation Mono advance 1229 and line 1705/-615; glyph = code point. 'A'
 * is a filled box, U+2580 (upper half block) the upper half of the cell. */
static struct ciuki_font_face *fake_face=(struct ciuki_font_face *)&tick;
static int font_present=1;
static unsigned font_rasters;
int ciuki_font_open(const char *path,struct ciuki_font_face **out)
{ assert(!strcmp(path,DB_TEXTFONT_PATH)); if (!font_present) { errno=ENOENT; return -1; } *out=fake_face; return 0; }
int ciuki_font_get_metrics(struct ciuki_font_face *f,struct ciuki_font_metrics *m)
{ assert(f==fake_face); memset(m,0,sizeof(*m)); m->units_per_em=2048; m->ascent=1705; m->descent=-615; return 0; }
int ciuki_font_lookup(struct ciuki_font_face *f,uint32_t c,unsigned *g)
{ assert(f==fake_face); *g=c=='A' || c=='0' || c==0x2580 ? c : 0; return 0; }
int ciuki_font_hmetrics(struct ciuki_font_face *f,unsigned g,int *a,int *b)
{ assert(f==fake_face && g=='0'); *a=1229; *b=0; return 0; }
static uint8_t glyph_coverage[64*64];
int ciuki_font_raster(struct ciuki_font_face *f,unsigned g,unsigned em,struct ciuki_font_bitmap *b)
{
    assert(f==fake_face && em>=64); font_rasters++;
    unsigned px=em/64; memset(glyph_coverage,255,sizeof(glyph_coverage));
    /* libfont: top is the first row's offset from the baseline (negative above it). */
    if (g=='A') *b=(struct ciuki_font_bitmap){px/2,px*3/4,64,1,-(int)(px*3/4),0,glyph_coverage};
    else *b=(struct ciuki_font_bitmap){px,px/2,64,0,-(int)(px*1705/2048),0,glyph_coverage};   /* top of the line box */
    return 0;
}
void ciuki_font_bitmap_free(struct ciuki_font_bitmap *b) { (void)b; }
static int model_clock(clockid_t id,struct timespec *t)
{ assert(id==CLOCK_MONOTONIC); t->tv_sec=(time_t)(tick/1000); t->tv_nsec=(long)(tick%1000)*1000000; return 0; }
/* fx-bc-dos2: PRIVATE_FILE reads the private C: fixture (dos2_test.h). */
static int dos2_private_file(struct ciuki_dosvm_command *c);
int ciuki_dosvm(uint32_t op,struct ciuki_dosvm_command *c)
{
    if(op==CIUKI_DOSVM_PRIVATE_FILE)return dos2_private_file(c);
    if(op==CIUKI_DOSVM_SESSION){c->text.code_page=437;
        if(c->text.capacity){assert(c->text.buffer==(uint32_t)(uintptr_t)startup_guest_directory);strcpy(startup_guest_directory,"E:\\DATA");}return 0;}
    assert(c->version==1 && c->size==136 && c->id==7 && c->generation==3); calls++;
    if(op==CIUKI_DOSVM_LAUNCH){startup_launches++;return 0;}
    if (op==CIUKI_DOSVM_POLICY) { marking=c->policy.marking; sensitivity=c->policy.idle_sensitivity; guest_keys=c->policy.guest_keys; exclusive_foreground=c->policy.exclusive_foreground; return 0; }
    if (op==CIUKI_DOSVM_TEXT) {
        if (graphics) { errno=EOPNOTSUPP; return -1; }
        /* The i686 record holds a 32-bit pointer: on this host it names tt.cells. */
        assert(c->text.buffer==(uint32_t)(uintptr_t)tt.cells && c->text.capacity>=sizeof(text_cells)); text_calls++;
        memcpy(tt.cells,text_cells,sizeof(text_cells));
        c->text.columns=80; c->text.rows=25; c->text.cell_height=16; return 0;
    }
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
struct du_rect du_intersection(struct du_rect a,struct du_rect b)
{
    int64_t x=a.x>b.x ? a.x : b.x, y=a.y>b.y ? a.y : b.y;
    int64_t right=(int64_t)a.x+a.w, bottom=(int64_t)a.y+a.h;
    if ((int64_t)b.x+b.w<right) right=(int64_t)b.x+b.w;
    if ((int64_t)b.y+b.h<bottom) bottom=(int64_t)b.y+b.h;
    if (a.w<=0 || a.h<=0 || b.w<=0 || b.h<=0 || right<=x || bottom<=y)
        return (struct du_rect){0,0,0,0};
    return (struct du_rect){(int)x,(int)y,(int)(right-x),(int)(bottom-y)};
}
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
        assert(!dosbox_profile_path(p.key,path,sizeof(path))); write_bytes(path,&p,DOSBOX_PROFILE_V2_BYTES);   /* a DFP1 record */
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
    assert(dosbox_profile_load(&read)==1 && !read.command[0] && read.saved_screen==DOSBOX_SCREEN_WINDOW && read.close_on_exit==1 && read.idle==50);
    assert(!dosbox_profile_path(read.key,path,sizeof(path)) && !unlink(path));
    dosbox_profile_default(&p,"\\GAMES\\Y.EXE -a"); p.zoom=2; strcpy(p.directory,"C:\\GAMES"); assert(!dosbox_profile_save(&p));
    assert(!dosbox_profile_usage_save("\\GAMES\\Y.EXE",DOSBOX_SCREEN_FULL));
    dosbox_profile_default(&read,"\\GAMES\\Y.EXE");
    assert(dosbox_profile_load(&read)==1 && !strcmp(read.command,"\\GAMES\\Y.EXE -a") && read.zoom==2 && !strcmp(read.directory,"C:\\GAMES") && read.saved_screen==DOSBOX_SCREEN_FULL);
    assert(dosbox_profile_usage_save("\\GAMES\\Y.EXE",DOSBOX_SCREEN_MAX+1)<0 && errno==EINVAL);
    assert(dosbox_profile_usage_save("\\games\\y.exe",DOSBOX_SCREEN_WINDOW)<0 && errno==EINVAL);   /* keys only */
    assert(!dosbox_profile_path(read.key,path,sizeof(path)) && !unlink(path));
    /* Files: the command the desktop types for a native path names the profile. */
    assert(!dosbox_native_key("/GAMES/doom/doom.exe",key) && !strcmp(key,"C:\\GAMES\\DOOM\\DOOM.EXE"));
    assert(!dosbox_native_key("/mnt/d/SETUP.EXE",key) && !strcmp(key,"D:\\SETUP.EXE"));
    assert(!dosbox_native_key("/Program Files/a.exe",key) && !strcmp(key,"C:\\PROGRAM FILES\\A.EXE"));
    assert(dosbox_native_key("C:\\A.EXE",key)<0);
    /* The Properties store and the real aliased-launch preparation must
     * select the same record, including policy and MS-DOS-mode restrictions. */
    const char *targets[]={"/GAMES/LongFolder/GAME.EXE","/Program Files/long application.exe","/mnt/d/Program Files/long application.exe"};
    for(unsigned i=0;i<sizeof(targets)/sizeof(*targets);i++){
        assert(!dosbox_native_key(targets[i],key) && !dosbox_profile_default_key(&p,key));
        p.ems=2048;p.xms=DOSBOX_MEMORY_NONE;p.mouse_exclusive=1;p.fast_paste=1;p.dosmode.enabled=1;
        assert(!dosbox_profile_save(&p));
        struct desk_launch_record launch={.label="Game",.show=1};strcpy(launch.target,targets[i]);
        strcpy(launch.directory,"C:\\Working Directory");strcpy(launch.arguments,"/keep \"two words\"");
        struct desk_dos_startup plan;assert(!desk_w32_dos_prepare(&launch,&plan));
        assert(strcmp(plan.executable,plan.profile) && !strcmp(plan.profile,key));
        assert(!dosbox_profile_default_key(&read,plan.profile) && dosbox_profile_load(&read)==1);
        assert(read.ems==2048 && read.xms==DOSBOX_MEMORY_NONE && read.mouse_exclusive && read.fast_paste && read.dosmode.enabled);
        assert(!strcmp(plan.arguments,launch.arguments) && !strcmp(plan.directory,"D:\\WORKIN~3"));
        assert(!dosbox_profile_mouse_save(plan.profile,1,0) && !dosbox_profile_usage_save(plan.profile,DOSBOX_SCREEN_WINDOW));
        assert(dosbox_profile_load(&read)==1 && read.quickedit && !read.mouse_exclusive && read.saved_screen==DOSBOX_SCREEN_WINDOW && read.dosmode.enabled);
        assert(!dosbox_profile_path(key,path,sizeof(path)) && !unlink(path));
    }
    puts("PASS Properties save -> aliased DOS launch: original long/spaced path identity, removable drive, memory/mouse/execution and DOS-mode policy");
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
    startup=(struct dosbox_startup){.executable="D:\\PROGRA~7\\LONGAP~9.EXE",.arguments="/keep \"two words\"",.directory="E:\\DATA",.pipe=0};
    strcpy(p.command,"C:\\OTHER.EXE /saved");strcpy(p.directory,"C:\\OTHER");p.batch[0]=0;
    unsigned prefix=99;
    n=dosbox_startup_profile_keys(&startup,&p,autorun,DOSBOX_PROFILE_KEYS,&prefix);assert(n>0 && !prefix);
    autorun_count=(unsigned)n;autorun_next=0;autorun_at=0;autorun_wait_prompt=1;
    unsigned lines=0;
    for(unsigned k=0;k<autorun_count;k++)if(autorun[k].line_end && ++lines==2){startup_command_at=k+1;break;}
    tick=100;
    while(autorun_next<startup_command_at){tick+=20;assert(!autorun_step(7,3,1,1));}
    assert(autorun_next==startup_command_at);
    /* The guest reports a different cwd: no executable key is admitted.
     * fx-instexit: the directory is read again at the next prompts for
     * DOSBOX_DIRECTORY_SETTLE_MS (a guest still inside CD enters it and the
     * launch goes on, below); after that the launch is given up and the main
     * loop is told (autorun_cancelled), so the window never stays on its
     * start panel and a waiting caller gets the reason. */
    startup.directory="E:\\MISSING";unsigned before=input_events;tick+=20;uint64_t first=tick;
    assert(!autorun_step(7,3,1,1) && autorun_next==startup_command_at && input_events==before && !autorun_cancelled && autorun_wait_prompt);
    assert(!autorun_step(7,3,1,0) && autorun_next==startup_command_at);          /* only at a prompt */
    while(tick-first<DOSBOX_DIRECTORY_SETTLE_MS-20){tick+=20;assert(!autorun_step(7,3,1,1) && autorun_next==startup_command_at && !autorun_cancelled);}
    tick+=20;
    assert(!autorun_step(7,3,1,1) && autorun_next==autorun_count && input_events==before && !autorun_launch_armed && autorun_cancelled);
    /* A directory the guest enters a moment after the first read: the command is typed. */
    autorun_cancelled=0;startup_mismatch_at=0;autorun_next=startup_command_at;autorun_wait_prompt=1;tick+=20;
    assert(!autorun_step(7,3,1,1) && autorun_next==startup_command_at && startup_mismatch_at);
    startup.directory="E:\\DATA";
    while(autorun_next<autorun_count){tick+=20;assert(!autorun_step(7,3,1,1));}
    assert(startup_launches==1 && autorun_launch_sent && autorun_launch_armed && !strcmp(startup_guest_directory,startup.directory));
    assert(!autorun_cancelled);
    startup=(struct dosbox_startup){0};autorun_next=autorun_count=0;autorun_launch_sent=autorun_launch_armed=0;input_events=0;startup_mismatch_at=0;
    puts("PASS fx-os-session DOS startup: drive/CD before absolute executable; a guest cwd mismatch that lasts cancels before executable input, one that settles does not");
    puts("PASS G17 launch: working drive/folder, startup batch, final command, bounded input, rebased focus resume groups");
}
static int event(unsigned type,int code,int value,int value2)
{
    struct ciuki_input_event e={.type=type,.code=code,.value=value,.value2=value2};
    int action=-1; assert(db_input(&window,&e,&action)); return action;
}
/* Independent reference in unreduced 452/480 coverage units. */
static uint32_t fit_reference(const uint32_t *guest, unsigned x, unsigned y)
{
    unsigned begin=y*480, end=(y+1)*480, sums[3]={0};
    for (unsigned sy=begin/452;sy*452<end;sy++) {
        unsigned lo=sy*452>begin ? sy*452 : begin;
        unsigned hi=(sy+1)*452<end ? (sy+1)*452 : end;
        uint32_t p=guest[sy*640+x];
        for (unsigned c=0;c<3;c++) sums[c]+=((p>>(c*8))&255u)*(hi-lo);
    }
    return ((sums[0]+240)/480)|(((sums[1]+240)/480)<<8)|(((sums[2]+240)/480)<<16);
}
static int fit_dirty(const uint32_t *source, unsigned y)
{
    for (unsigned sy=y*480/452;sy*452<(y+1)*480;sy++)
        if (source[sy/32]&(1u<<(sy%32))) return 1;
    return 0;
}
static void ui_tests(void)
{
    dosbox_profile_default(&window.profile,"CUSTOM.EXE"); db_properties(&window);
    assert(window.properties && window.page==0);
    assert(event(CIUKI_INPUT_TEXT,'X',0,0)==DB_NONE); assert(strstr(window.draft.command,"EXEX"));
    event(CIUKI_INPUT_KEY,CIUKI_KEY_ESCAPE,1,0); assert(!window.properties && !strcmp(window.profile.command,"CUSTOM.EXE"));
    db_properties(&window);
    for (unsigned i=0;i<DB_FIELD_COUNT;i++) if (!db_text_field(i) && db_focusable(i)) {
        db_page(&window,(int)db_fields[i].page); window.field=(int)i;
        uint32_t before=*db_value(&window.draft,i); unsigned choice=db_choice(&window.draft,i);
        event(CIUKI_INPUT_KEY,CIUKI_KEY_RIGHT,1,0);
        uint32_t after=*db_value(&window.draft,i);
        switch (db_kind(i)) {
        case DB_KIND_COMBO: assert(db_choice(&window.draft,i)==(choice+1)%(db_fields[i].maximum+1)); break;
        case DB_KIND_BIT: assert(after==(before^db_fields[i].maximum)); break;
        case DB_KIND_HOTKEY: assert(after==(0x27u|((DOSBOX_HOTKEY_CONTROL|DOSBOX_HOTKEY_ALT|DOSBOX_HOTKEY_EXT)<<8))); break;
        case DB_KIND_BUTTON: assert(after==before); break;
        default: assert(after==(before+1)%(db_fields[i].maximum+1)); break;
        }
    }
    assert(event(CIUKI_INPUT_KEY,CIUKI_KEY_ENTER,1,0)==DB_APPLY && !window.properties);
    dos_channel=3; policies=0;
    assert(!window_action(DB_APPLY,7,3,0) && sensitivity==51 && background==1);
    /* fx-pif: every Windows shortcut key cleared reaches the program; the
     * desktop gets the policy (Ctrl+Alt+Right, exclusive mouse; Run stays this
     * launch's, the stored Minimised applies at the next launch). */
    assert(guest_keys==CIUKI_DOSVM_KEYS && policies==1 && policy.values[0]==0 && policy.values[2]==policy_run &&
           policy.values[1]==(0x27u|0xE00u) && policy.flags==DESK_DOS_EXCLUSIVE && clip_exclusive && clip_quick_edit);
    dos_channel=-1;
    static uint32_t guest[640*480],pixels[640*480];
    for (unsigned i=0;i<640*480;i++) guest[i]=i;
    struct du_canvas canvas={pixels,640,480,{0,0,640,480}};
    for (unsigned page=0;page<5;page++) { db_properties(&window); db_page(&window,(int)page); db_paint(&window,&canvas,guest); assert(!window.dirty); }
    assert(labels>100); window.properties=0; window.notice[0]=0; window.profile.zoom=0; window.profile.toolbar=1;
    db_paint(&window,&canvas,guest); assert(pixels[28*640]==fit_reference(guest,0,0) && pixels[479*640+639]==fit_reference(guest,639,451));
    uint32_t src[15]={0},damage[15]={0}; src[17/32]|=1u<<(17%32);
    guest[17*640]=0xabcdef; db_paint_rows(&window,&canvas,guest,src,damage);
    for (unsigned y=28;y<480;y++) assert(!!(damage[y/32]&(1u<<(y%32)))==fit_dirty(src,y-28));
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
            int sy=db_source_y(&window,y), changed=zoom ? !!(src[sy/32]&(1u<<(sy%32))) : fit_dirty(src,(unsigned)y-28);
            assert(!!(damage[y/32]&(1u<<(y%32)))==changed);
            for (int x=0;x<640;x++) {
                int sx=db_source_x(&window,x); uint32_t expected=0xa5a5a5a5;
                if (changed) {
                    expected=zoom ? guest[sy*640+sx] : fit_reference(guest,(unsigned)sx,(unsigned)y-28);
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
    window.properties=0;window.profile.restore_settings=1;window.profile.scroll_x=window.profile.scroll_y=0;
    assert(!dosbox_profile_save(&window.profile));
    window.mouse_x=20; window.mouse_y=10;
    event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0);
    event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,0,0);
    assert(window.font_menu && window.font_choice==0);
    event(CIUKI_INPUT_KEY,CIUKI_KEY_DOWN,1,0);
    assert(event(CIUKI_INPUT_KEY,CIUKI_KEY_ENTER,1,0)==DB_VIEW && !window.font_menu && window.profile.zoom==1);
    assert(!window_action(DB_VIEW,7,3,0));
    event(CIUKI_INPUT_WHEEL,0,INT32_MIN,0); assert(window.scroll_y==28);
    event(CIUKI_INPUT_WHEEL,0,INT32_MAX,0); assert(!window.scroll_y);
    /* The toolbar's Full screen at a text screen from a Window usage: the
     * user's choice, remembered as the whole session (fx-dosfull). */
    assert(window.profile.screen==DOSBOX_SCREEN_WINDOW);
    assert(!window_action(DB_FULLSCREEN,7,3,0) && fs==1 && window.profile.screen==DOSBOX_SCREEN_FULL);
    { struct dosbox_profile stored; dosbox_profile_default(&stored,"CUSTOM.EXE");
      assert(dosbox_profile_load(&stored)==1 && stored.saved_screen==DOSBOX_SCREEN_FULL && stored.saved_zoom==1); }
    /* A refusal (QEMU's readback, f3-29) keeps the window and the usage;
     * the toolbar's user sees why. */
    fs=0; window.notice[0]=0; fs_refuse=1; window.profile.screen=DOSBOX_SCREEN_WINDOW;
    assert(!window_action(DB_FULLSCREEN,7,3,0) && !fs && window.profile.screen==DOSBOX_SCREEN_WINDOW);
    assert(!strcmp(window.notice,"Full screen is unavailable on this display."));
    { struct dosbox_profile stored; dosbox_profile_default(&stored,"CUSTOM.EXE");
      assert(dosbox_profile_load(&stored)==1 && stored.saved_screen==DOSBOX_SCREEN_FULL); }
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
    system_pasting=0;autorun_count=autorun_next=0;
    assert(!window_action(DB_PASTE,7,3,0) && system_actions==3 && system_pasting);
    system_actions=0;assert(!window_action(DB_PASTE,7,3,0) && !system_actions);
    system_pasting=0;system_marking=1;
    assert(!window_action(DB_COPY,7,3,0) && !system_marking && system_actions==2);
    puts("PASS G17 clipboard: toolbar dispatches to the shared Unicode/OEM paste engine; Mark, chunked copy and queue arbitration");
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
    dosbox_profile_default(&window.profile,"\\GAMES\\X.EXE");
    db_properties(&window);
    /* Tab from the Program page's last field reaches Advanced...; Enter opens it. */
    unsigned last=0;
    for (unsigned i=0;i<DB_FIELD_COUNT;i++) if (!db_fields[i].page && db_focusable(i)) { key(CIUKI_KEY_TAB); last=i; }
    assert(window.advanced_focus && !window.advanced);
    text("Z"); assert(!strchr(window.draft.batch,'Z') && !strchr(window.draft.command,'Z'));
    key(CIUKI_KEY_TAB); assert(!window.advanced_focus && window.field==0);
    window.field=(int)last; key(CIUKI_KEY_TAB); assert(window.advanced_focus);
    key(CIUKI_KEY_ENTER); assert(window.advanced && window.properties && window.advanced_field==DB_ADV_MODE);
    /* CPU compatibility is independent of the unchecked MS-DOS mode. */
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_VME);
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_OK);
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_CANCEL);
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_SUGGEST);   /* fx-bc-dos2: Windows' first control */
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_MODE);
    key(CIUKI_KEY_SPACE); assert(window.dosmode_draft.enabled);
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_WARN);
    key(CIUKI_KEY_SPACE); assert(!window.dosmode_draft.warn);
    key(CIUKI_KEY_TAB); key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_CUSTOM);
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_VME);   /* the files wait for "Specify a new" */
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
    key(CIUKI_KEY_ESCAPE); assert(!window.advanced && window.properties && !window.draft.dosmode.enabled && !window.profile.dosmode.enabled);
    db_advanced_open(&window); assert(!window.dosmode_draft.enabled);
    window.dosmode_draft=draft; window.advanced_field=DB_ADV_OK; key(CIUKI_KEY_ENTER);
    assert(!window.advanced && window.draft.dosmode.enabled && window.draft.dosmode.custom && !window.profile.dosmode.enabled);
    assert(!strcmp(window.notice,"CiukiDOS mode settings are saved with OK or Apply."));
    /* The sheet's OK stores the program profile and its MS-DOS mode. */
    assert(event(CIUKI_INPUT_KEY,CIUKI_KEY_ENTER,1,0)==DB_APPLY && !window.properties && window.profile.dosmode.enabled);
    struct dosbox_profile saved; dosbox_profile_default(&saved,"\\GAMES\\X.EXE");
    assert(dosbox_profile_load(&saved)==1);
    struct dosbox_dosmode stored=saved.dosmode;
    assert(stored.enabled && !stored.warn && stored.custom && !strcmp(stored.autoexec,"PATH C:\\GAMES\nGOTO START"));
    /* Both pages form one transaction. Advanced OK then sheet Cancel must
     * discard both edits, including when Files opens the standalone sheet. */
    window.standalone=1; db_properties(&window); window.draft.xms=2048;
    db_advanced_open(&window); window.dosmode_draft.enabled=0; db_advanced_ok(&window);
    assert(!window.draft.dosmode.enabled && window.profile.dosmode.enabled);
    key(CIUKI_KEY_ESCAPE); assert(!window.properties);
    db_properties(&window);
    assert(window.draft.xms==saved.xms && window.draft.dosmode.enabled && window.standalone);
    /* A failed atomic replace keeps the active profile and disk unchanged. */
    window.draft.xms=2048; db_advanced_open(&window);
    window.dosmode_draft.enabled=0; db_advanced_ok(&window);
    char profile_path[192], temp[224];
    assert(!dosbox_profile_path(saved.key,profile_path,sizeof(profile_path)));
    snprintf(temp,sizeof(temp),"%s.tmp.%lu",profile_path,(unsigned long)getpid());
    write_record(temp,"busy",4);
    assert(db_apply(&window,1)==DB_NONE && window.properties && !memcmp(&window.profile,&saved,sizeof(saved)));
    struct dosbox_profile unchanged; dosbox_profile_default(&unchanged,saved.command);
    assert(dosbox_profile_load(&unchanged)==1 && !memcmp(&unchanged,&saved,sizeof(saved)));
    assert(!unlink(temp)); key(CIUKI_KEY_ESCAPE); window.standalone=0;
    /* Mouse: Advanced... button, MS-DOS mode box, Cancel. */
    db_properties(&window); struct du_rect b=db_advanced_button();
    event(CIUKI_INPUT_MOTION,0,b.x+3,b.y+3); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); assert(window.advanced);
    struct du_rect r=db_adv_rect(DB_ADV_MODE);
    event(CIUKI_INPUT_MOTION,0,r.x+3,r.y+3); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); assert(!window.dosmode_draft.enabled);
    r=db_adv_rect(DB_ADV_CANCEL);
    event(CIUKI_INPUT_MOTION,0,r.x+3,r.y+3); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); assert(!window.advanced && window.profile.dosmode.enabled);
    window.properties=0;
    /* The DOS prompt has no MS-DOS mode of its own (Restart in MS-DOS mode). */
    dosbox_profile_default(&window.profile,"");
    db_properties(&window); db_advanced_open(&window);
    assert(!db_adv_enabled(&window,DB_ADV_MODE) && window.advanced_field==DB_ADV_CANCEL);
    window.advanced_field=DB_ADV_MODE; key(CIUKI_KEY_SPACE); assert(!window.dosmode_draft.enabled);
    db_paint(&window,&canvas,guest);
    key(CIUKI_KEY_ESCAPE); window.properties=0;
    char path[192]; assert(!dosbox_dosmode_path(stored.key,path,sizeof(path)) && access(path,F_OK) && errno==ENOENT);
    assert(!dosbox_profile_path("\\GAMES\\X.EXE",path,sizeof(path)) && !unlink(path));
    puts("PASS fx-dosmode Advanced Program Settings: Tab/Enter/mouse, greyed choices, bounded typing, Esc/Cancel keep the stored settings, OK retains actual real-mode boot files, sheet OK stores, DOS prompt excluded");
}
/* fx-dosmode-merge: all older profile versions and their DFM1 companion
 * migrate to one record. A saved DFP4 owns the entire sheet thereafter. */
static void merged_profile_tests(void)
{
    struct dosbox_profile p, read;
    struct dosbox_dosmode mode;
    char path[192], companion[192];
    static const struct { uint32_t magic; size_t bytes; } old[]={
        {DOSBOX_PROFILE_MAGIC_V1,DOSBOX_PROFILE_V2_BYTES},
        {DOSBOX_PROFILE_MAGIC_V2,DOSBOX_PROFILE_V2_BYTES},
        {DOSBOX_PROFILE_MAGIC_V3,DOSBOX_PROFILE_V3_BYTES}};
    dosbox_profile_default(&p,"\\MERGE\\GAME.EXE -x");
    assert(DOSBOX_PROFILE_MAGIC==0x42504644u && DOSBOX_PROFILE_MAGIC_VA==0x41504644u && DOSBOX_PROFILE_V3_BYTES==468 && DOSBOX_PROFILE_V4_BYTES==2632 &&
           DOSBOX_PROFILE_V5_BYTES==2636 && DOSBOX_PROFILE_V6_BYTES==2640 && DOSBOX_PROFILE_V7_BYTES==2656 && DOSBOX_PROFILE_V8_BYTES==2664 && DOSBOX_PROFILE_V9_BYTES==2704 && DOSBOX_PROFILE_VA_BYTES==2728 && sizeof(p)==2740);
    assert(!dosbox_profile_path(p.key,path,sizeof(path)) && !dosbox_dosmode_path(p.key,companion,sizeof(companion)));
    dosbox_dosmode_default(&mode,p.key); mode.enabled=1; mode.custom=1; mode.warn=0;
    strcpy(mode.config,"FILES=30"); strcpy(mode.autoexec,"PATH C:\\GAME");
    assert(!dosbox_dosmode_save(&mode));
    /* The old mode-only record also works without a program profile. */
    dosbox_profile_default(&read,p.command);
    assert(!dosbox_profile_load(&read) && !memcmp(&read.dosmode,&mode,sizeof(mode)) && read.windows_keys==DOSBOX_WINDOWS_KEYS);
    for (unsigned i=0;i<sizeof(old)/sizeof(*old);i++) {
        p.magic=old[i].magic; p.screen=DOSBOX_SCREEN_WINDOW; p.zoom=2;
        p.hotkey='G'|0x600u; p.run=DOSBOX_RUN_MINIMIZED; p.xms=4096; p.font=DOSBOX_FONT_TRUETYPE;
        write_record(path,&p,old[i].bytes);
        dosbox_profile_default(&read,p.command);
        assert(dosbox_profile_load(&read)==1 && read.magic==DOSBOX_PROFILE_MAGIC && read.zoom==2 &&
               !strcmp(read.command,p.command) && !memcmp(&read.dosmode,&mode,sizeof(mode)));
        assert(read.screen==(i ? DOSBOX_SCREEN_WINDOW : DOSBOX_SCREEN_GRAPHICS));
        assert(read.hotkey==(i==2 ? p.hotkey : 0) && read.xms==(i==2 ? 4096u : 0u) &&
               read.run==(i==2 ? DOSBOX_RUN_MINIMIZED : DOSBOX_RUN_NORMAL) && read.font==(i==2 ? DOSBOX_FONT_TRUETYPE : DOSBOX_FONT_RASTER));
        if (i==2) {
            struct dosbox_hotkey_entry keys[4];
            assert(dosbox_profile_hotkeys(keys,4)==1 && keys[0].hotkey==p.hotkey && !strcmp(keys[0].command,p.command));
        }
    }
    /* An old profile without a companion gets MS-DOS mode defaults. */
    assert(!unlink(companion));
    dosbox_profile_default(&read,p.command);
    assert(dosbox_profile_load(&read)==1 && dosbox_dosmode_default_record(&read.dosmode));
    /* Malformed, foreign and truncated companions cannot become commands. */
    struct dosbox_dosmode bad=mode; bad.enabled=2; write_record(companion,&bad,sizeof(bad));
    dosbox_profile_default(&read,p.command);
    assert(dosbox_profile_load(&read)<0 && !read.hotkey && dosbox_dosmode_default_record(&read.dosmode));
    bad=mode; strcpy(bad.key,"OTHER.EXE"); write_record(companion,&bad,sizeof(bad));
    assert(dosbox_profile_load(&read)<0);
    write_record(companion,&mode,sizeof(mode)-1); assert(dosbox_profile_load(&read)<0);
    /* DFP4 is authoritative, including an explicitly disabled mode. */
    p=read; p.dosmode=mode; p.hotkey='G'|0x600u; p.xms=4096; p.dosmode.enabled=0;
    assert(!dosbox_profile_save(&p));
    dosbox_profile_default(&read,p.command);
    assert(dosbox_profile_load(&read)==1 && !memcmp(&read,&p,sizeof(p)));
    assert(!dosbox_dosmode_save(&mode));  /* a stale enabled DFM1 cannot restore the flag */
    assert(dosbox_profile_load(&read)==1 && !read.dosmode.enabled && read.dosmode.custom);
    assert(!dosbox_profile_usage_save(p.key,DOSBOX_SCREEN_FULL) && !dosbox_profile_mouse_save(p.key,1,1));
    assert(dosbox_profile_load(&read)==1 && read.saved_screen==DOSBOX_SCREEN_FULL && read.quickedit && read.mouse_exclusive &&
           read.hotkey==p.hotkey && read.xms==p.xms && !memcmp(&read.dosmode,&p.dosmode,sizeof(mode)));
    /* The nested key must name this executable; damaged flags are refused. */
    p=read; strcpy(p.dosmode.key,"OTHER.EXE"); assert(!dosbox_profile_valid(&p) && dosbox_profile_save(&p)<0);
    p=read; p.dosmode.custom=3; assert(!dosbox_profile_valid(&p));
    assert(!unlink(path) && !unlink(companion));
    puts("PASS fx-dosmode merged profile: DFP1/DFP2/DFP3 and mode-only DFM1 migration, old hotkeys, DFP4 authority, corrupt companions, usage/mouse preservation");
}
/* fx-pif: the DFP3 fields, their Windows 98 defaults and bounds, the
 * shortcut key rules, persistence and DFP2/DFP1 migration. */
static void pif_profile_tests(void)
{
    struct dosbox_profile p,read; char path[192],text[48];
    dosbox_profile_default(&p,"\\WOLF3D\\WOLF3D.EXE");
    assert(p.magic==DOSBOX_PROFILE_MAGIC && !p.hotkey && p.run==DOSBOX_RUN_NORMAL && !p.conventional && !p.ems && !p.xms &&
           !p.dpmi && p.font==DOSBOX_FONT_RASTER && p.screen_saver==1 && !p.mouse_exclusive && p.windows_keys==CIUKI_DOSVM_KEYS);
    assert(DOSBOX_PROFILE_V3_BYTES==DOSBOX_PROFILE_V2_BYTES+10*4 && DOSBOX_PROFILE_V2_BYTES==428);
    assert(sizeof(p)==DOSBOX_PROFILE_V3_BYTES+sizeof(p.dosmode)+sizeof(p.disable_vme)+sizeof(p.hide_windows)+sizeof(p.com)+sizeof(p.environment)+sizeof(p.use_hma)+64+12);   /* fx-bc-dos2: protect, suggest, realmode */
    /* Shortcut keys: Windows HOTKEYF, the desktop's US key positions. */
    assert(dosbox_hotkey_make(CIUKI_KEY_D,0,0,0)==('D'|0x600u));                     /* a plain key gets Ctrl+Alt */
    assert(dosbox_hotkey_make(CIUKI_KEY_D,1,1,0)==('D'|0x300u));                     /* Ctrl+Shift+D */
    assert(dosbox_hotkey_make(CIUKI_KEY_LEFT,0,1,0)==(0x25u|0xA00u));                /* E0 key: HOTKEYF_EXT */
    assert(dosbox_hotkey_make(CIUKI_KEY_F12,0,0,1)==(0x7Bu|0x400u));
    assert(dosbox_hotkey_make(CIUKI_KEY_7,0,1,1)==('7'|0x600u));
    assert(!dosbox_hotkey_make(CIUKI_KEY_ESCAPE,0,1,1) && !dosbox_hotkey_make(CIUKI_KEY_ENTER,0,1,1) && !dosbox_hotkey_make(CIUKI_KEY_TAB,0,1,1) &&
           !dosbox_hotkey_make(CIUKI_KEY_PRINTSCREEN,0,1,1) &&
           !dosbox_hotkey_make(CIUKI_KEY_BACKSPACE,0,1,1) && !dosbox_hotkey_make(CIUKI_KEY_DELETE,0,1,1));   /* Ctrl+Alt+Del stays the system's */
    assert(dosbox_hotkey_make(CIUKI_KEY_SPACE,0,0,1)==(' '|0x400u));                 /* as the desktop's shortcut box */
    assert(dosbox_hotkey_make(CIUKI_KEY_DELETE,0,1,0)==(0x2Eu|0xA00u));
    for (unsigned code=1;code<0x160;code++) { uint32_t h=dosbox_hotkey_make(code,0,0,0); assert(!h || (dosbox_hotkey_valid(h) && dosbox_hotkey_code(h&255)==code)); }
    assert(!dosbox_hotkey_valid('D') && !dosbox_hotkey_valid('D'|0x100u) && !dosbox_hotkey_valid(0x0Du|0x600u) &&
           !dosbox_hotkey_valid(0x25u|0x600u) && !dosbox_hotkey_valid('D'|0xE00u) && !dosbox_hotkey_valid(0x1000u|'D') &&
           !dosbox_hotkey_valid(0x2Eu|0xE00u) && dosbox_hotkey_valid(0) && dosbox_hotkey_valid('Z'|0x700u));
    dosbox_hotkey_text('D'|0x600u,text,sizeof(text)); assert(!strcmp(text,"Ctrl+Alt+D"));
    dosbox_hotkey_text(0x7Bu|0x500u,text,sizeof(text)); assert(!strcmp(text,"Alt+Shift+F12"));
    dosbox_hotkey_text(0x25u|0xA00u,text,sizeof(text)); assert(!strcmp(text,"Ctrl+Left"));
    dosbox_hotkey_text(0,text,sizeof(text)); assert(!strcmp(text,"None"));
    dosbox_hotkey_text(' '|0x600u,text,sizeof(text)); assert(!strcmp(text,"Ctrl+Alt+Space"));
    /* Validation bounds of every new field. */
    static const struct { size_t at; uint32_t bad; } bounds[]={
        {offsetof(struct dosbox_profile,hotkey),'D'}, {offsetof(struct dosbox_profile,run),3},
        {offsetof(struct dosbox_profile,conventional),120}, {offsetof(struct dosbox_profile,conventional),170},
        {offsetof(struct dosbox_profile,conventional),640}, {offsetof(struct dosbox_profile,ems),500},
        {offsetof(struct dosbox_profile,ems),32768}, {offsetof(struct dosbox_profile,xms),65535},
        {offsetof(struct dosbox_profile,dpmi),DOSBOX_MEMORY_NONE}, {offsetof(struct dosbox_profile,dpmi),3000},
        {offsetof(struct dosbox_profile,font),2}, {offsetof(struct dosbox_profile,screen_saver),2},
        {offsetof(struct dosbox_profile,mouse_exclusive),2}, {offsetof(struct dosbox_profile,windows_keys),0x10},
        {offsetof(struct dosbox_profile,windows_keys),0x1000}};
    for (unsigned i=0;i<sizeof(bounds)/sizeof(*bounds);i++) {
        read=p; memcpy((unsigned char *)&read+bounds[i].at,&bounds[i].bad,4); assert(!dosbox_profile_valid(&read));
        assert(dosbox_profile_save(&read)<0 && errno==EINVAL);
    }
    for (unsigned i=0;i<DOSBOX_CHOICES(dosbox_conventional_choices);i++) { read=p; read.conventional=dosbox_conventional_choices[i]; assert(dosbox_profile_valid(&read)); }
    for (unsigned i=0;i<DOSBOX_CHOICES(dosbox_ems_choices);i++) { read=p; read.ems=read.xms=dosbox_ems_choices[i]; assert(dosbox_profile_valid(&read)); }
    for (unsigned i=0;i<DOSBOX_CHOICES(dosbox_dpmi_choices);i++) { read=p; read.dpmi=dosbox_dpmi_choices[i]; assert(dosbox_profile_valid(&read)); }
    /* Persistence: every field round-trips through the atomic save. */
    p.hotkey='W'|0x600u; p.run=DOSBOX_RUN_MAXIMIZED; p.conventional=400; p.ems=2048; p.xms=DOSBOX_MEMORY_NONE; p.dpmi=4096;
    p.font=DOSBOX_FONT_TRUETYPE; p.screen_saver=0; p.mouse_exclusive=1; p.windows_keys=CIUKI_DOSVM_KEYS&~CIUKI_DOSVM_KEY_ALT_ENTER;
    assert(!dosbox_profile_save(&p));
    dosbox_profile_default(&read,"\\wolf3d\\wolf3d.exe -x"); assert(dosbox_profile_load(&read)==1 && !memcmp(&read,&p,sizeof(p)));
    assert(!dosbox_profile_path(p.key,path,sizeof(path)));
    { unsigned char big[sizeof(p)+4]={0}; memcpy(big,&p,sizeof(p)); write_record(path,big,sizeof(big)); }
    assert(dosbox_profile_load(&read)<0);                                              /* oversized */
    write_record(path,&p,sizeof(p)-4); assert(dosbox_profile_load(&read)<0);           /* truncated DFP3 */
    /* A DFP2 record: the Windows 98 defaults of the new fields; DFP1 too. */
    struct dosbox_profile old; dosbox_profile_default(&old,"\\WOLF3D\\WOLF3D.EXE"); old.magic=DOSBOX_PROFILE_MAGIC_V2; old.zoom=2;
    memset((unsigned char *)&old+DOSBOX_PROFILE_V2_BYTES,0x5A,sizeof(old)-DOSBOX_PROFILE_V2_BYTES);
    write_record(path,&old,DOSBOX_PROFILE_V2_BYTES);
    dosbox_profile_default(&read,"\\WOLF3D\\WOLF3D.EXE"); read.hotkey='Q'|0x600u;
    assert(dosbox_profile_load(&read)==1 && read.magic==DOSBOX_PROFILE_MAGIC && read.zoom==2 && !read.hotkey && !read.run &&
           !read.conventional && !read.ems && read.screen_saver==1 && read.windows_keys==CIUKI_DOSVM_KEYS && !read.mouse_exclusive);
    old.magic=DOSBOX_PROFILE_MAGIC_V1; old.screen=DOSBOX_SCREEN_WINDOW; write_record(path,&old,DOSBOX_PROFILE_V2_BYTES);
    assert(dosbox_profile_load(&read)==1 && read.magic==DOSBOX_PROFILE_MAGIC && read.screen==DOSBOX_SCREEN_GRAPHICS && read.windows_keys==CIUKI_DOSVM_KEYS);
    old.magic=DOSBOX_PROFILE_MAGIC; write_record(path,&old,DOSBOX_PROFILE_V2_BYTES); assert(dosbox_profile_load(&read)<0);  /* DFP3 magic, DFP2 size */
    /* A DFP2 record of another program at this name is a collision. */
    old.magic=DOSBOX_PROFILE_MAGIC_V2; strcpy(old.key,"\\OTHER.EXE"); write_record(path,&old,DOSBOX_PROFILE_V2_BYTES);
    assert(dosbox_profile_save(&p)<0 && errno==EEXIST);
    assert(!unlink(path));
    /* The window menu's mouse toggles keep the launcher's command and the other fields. */
    assert(!dosbox_profile_mouse_save("\\WOLF3D\\WOLF3D.EXE",1,1));
    dosbox_profile_default(&read,"\\WOLF3D\\WOLF3D.EXE");
    assert(dosbox_profile_load(&read)==1 && !read.command[0] && read.quickedit==1 && read.mouse_exclusive==1 && read.screen==DOSBOX_SCREEN_GRAPHICS);
    assert(!dosbox_profile_save(&p) && !dosbox_profile_mouse_save(p.key,0,0));
    assert(dosbox_profile_load(&read)==1 && !strcmp(read.command,p.command) && !read.mouse_exclusive && read.dpmi==4096 && read.hotkey==p.hotkey);
    assert(dosbox_profile_mouse_save(p.key,2,0)<0 && errno==EINVAL);
    assert(!unlink(path));
    puts("PASS fx-pif profile: DFP3 defaults, shortcut key rules (HOTKEYF, E0, Ctrl+Alt added, reserved keys), field bounds, atomic round trip, DFP2/DFP1 migration, mouse-only save");
}
/* A Windows 95/98 PIF built by hand from the documented layout (Wine
 * winevdm.c; smsoft.ru "The PIF file format"), not by the exporter. */
static size_t fixture_pif(uint8_t *f, int vmm)
{
    memset(f,0,1200);
    f[1]=0x78; memset(f+2,' ',30); memcpy(f+2,"Wolfenstein 3-D",15);
    dosbox_pif_w16(f+0x20,640); memcpy(f+0x24,"C:\\WOLF3D\\WOLF3D.EXE",20); f[0x63]=0x10;
    memcpy(f+0x65,"C:\\WOLF3D",9); memcpy(f+0xA5,"-basic",6);
    unsigned at=0x171, r386=at+0x16, vmm_at=r386+0x16+0x68;
    memcpy(f+at,"MICROSOFT PIFEX",16); dosbox_pif_w16(f+at+16,r386); dosbox_pif_w16(f+at+20,0x171);
    memcpy(f+r386,"WINDOWS 386 3.0",16); dosbox_pif_w16(f+r386+16,vmm ? vmm_at : 0xFFFF);
    dosbox_pif_w16(f+r386+18,r386+0x16); dosbox_pif_w16(f+r386+20,0x68);
    uint8_t *d=f+r386+0x16;
    dosbox_pif_w16(d,vmm ? 600 : 0xFFFF); dosbox_pif_w16(d+8,vmm ? 4096 : 500); dosbox_pif_w16(d+12,vmm ? 0 : 0xFFFF);
    /* background, full screen, Alt+Tab and PrtSc to the program, idle,
     * shortcut key, fast paste, maximised (WINDOWS 386 3.0 PfW386Flags). */
    dosbox_pif_w32(d+0x10,0x2u|0x8u|0x20u|0x400u|0x1000u|0x4000u|0x20000u|0x200000u|(vmm ? 0 : 0x8000u));
    dosbox_pif_w16(d+0x18,0x11); dosbox_pif_w16(d+0x1A,4|8); dosbox_pif_w16(d+0x1C,0x0F);   /* Ctrl+Alt+W */
    memcpy(d+0x28,"-nowait",7);
    if (!vmm) return vmm_at;
    memcpy(f+vmm_at,"WINDOWS VMM 4.0",16); dosbox_pif_w16(f+vmm_at+16,0xFFFF);
    dosbox_pif_w16(f+vmm_at+18,vmm_at+0x16); dosbox_pif_w16(f+vmm_at+20,0x1AC);
    uint8_t *v=f+vmm_at+0x16;
    dosbox_pif_w16(v+0xAA,0x2u|0x10u|0x20u);       /* background, no exit warning, no screen saver */
    dosbox_pif_w16(v+0xB6,75); dosbox_pif_w16(v+0xB8,0x1);
    dosbox_pif_w16(v+0xC4,0x0u|0x20u|0x400u|0x800u); /* no fast paste; Alt+Tab, PrtSc, Ctrl+Esc to the program */
    dosbox_pif_w16(v+0xD6,0x2u);                    /* QuickEdit on, exclusive mouse */
    dosbox_pif_w16(v+0xDE,0x1Cu|0x800u);            /* TrueType current */
    memcpy(v+0x156,"C:\\WOLF3D\\START.BAT",19);
    dosbox_pif_w16(v+0x1A8,6000);                   /* DPMI 6000 KB: the 4096 choice */
    return vmm_at+0x16+0x1AC;
}
static void pif_codec_tests(void)
{
    uint8_t f[1200], out[DOSBOX_PIF_BYTES]; struct dosbox_profile p,q;
    size_t n=fixture_pif(f,1);
    dosbox_profile_default(&p,"C:\\WOLF3D\\WOLF3D.EXE");
    assert(!dosbox_pif_import(f,n,&p));
    assert(!strcmp(p.command,"C:\\WOLF3D\\WOLF3D.EXE -nowait") && !strcmp(p.directory,"C:\\WOLF3D") && !strcmp(p.batch,"C:\\WOLF3D\\START.BAT"));
    assert(p.close_on_exit && p.background && !p.warn && !p.screen_saver && p.idle==75 && p.screen==DOSBOX_SCREEN_FULL &&
           !p.fast_paste && p.quickedit && p.mouse_exclusive && p.font==DOSBOX_FONT_TRUETYPE && p.run==DOSBOX_RUN_MAXIMIZED &&
           p.conventional==600 && p.ems==4096 && p.xms==DOSBOX_MEMORY_NONE && p.dpmi==4096 && !p.memory && p.hotkey==('W'|0x600u));
    assert(p.windows_keys==(CIUKI_DOSVM_KEYS&~(CIUKI_DOSVM_KEY_ALT_TAB|CIUKI_DOSVM_KEY_PRTSC|CIUKI_DOSVM_KEY_CTRL_ESC)));
    /* A Windows 3.1 PIF (no VMM 4.0 record): the 386 record alone. */
    n=fixture_pif(f,0);
    dosbox_profile_default(&q,"C:\\WOLF3D\\WOLF3D.EXE"); assert(!dosbox_pif_import(f,n,&q));
    assert(!q.conventional && q.ems==1024 && !q.xms && q.memory==1 && q.fast_paste && q.background && q.warn && q.screen_saver &&
           q.idle==50 && !q.batch[0] && q.font==DOSBOX_FONT_RASTER && !q.quickedit && q.hotkey==('W'|0x600u) &&
           q.windows_keys==(CIUKI_DOSVM_KEYS&~(CIUKI_DOSVM_KEY_ALT_TAB|CIUKI_DOSVM_KEY_PRTSC)));
    /* Another program's PIF: its settings, not its command line. */
    n=fixture_pif(f,1); dosbox_profile_default(&q,"C:\\GAMES\\KEEN1.EXE"); assert(!dosbox_pif_import(f,n,&q));
    assert(!strcmp(q.command,"C:\\GAMES\\KEEN1.EXE") && q.ems==4096);
    /* Malformed: magic, record past the end, a chain loop, bounds. */
    n=fixture_pif(f,1); f[0x171]='X'; dosbox_profile_default(&q,"C:\\WOLF3D\\WOLF3D.EXE"); struct dosbox_profile before=q;
    assert(dosbox_pif_import(f,n,&q)<0 && errno==EINVAL && !memcmp(&q,&before,sizeof(q)));
    n=fixture_pif(f,1); dosbox_pif_w16(f+0x187+20,0x400); assert(dosbox_pif_import(f,n,&q)<0 && errno==EINVAL);
    n=fixture_pif(f,1); dosbox_pif_w16(f+0x187+16,0x187); assert(dosbox_pif_import(f,n,&q)<0 && errno==EINVAL);
    n=fixture_pif(f,1); dosbox_pif_w16(f+0x187+16,(unsigned)n-4); assert(dosbox_pif_import(f,n,&q)<0 && errno==EINVAL);
    assert(dosbox_pif_import(f,0x180,&q)<0 && dosbox_pif_import(f,DOSBOX_PIF_MAX+1,&q)<0);
    n=fixture_pif(f,1); memset(f+0x65,'A',64); assert(!dosbox_pif_import(f,n,&q) && !q.directory[0]);  /* unterminated folder: default */
    /* Export: the documented layout, then the import returns the profile. */
    assert(dosbox_pif_export(&p,NULL,out)==(int)DOSBOX_PIF_BYTES && DOSBOX_PIF_BYTES==995);
    assert(!memcmp(out+0x171,"MICROSOFT PIFEX",16) && !memcmp(out+0x187,"WINDOWS 286 3.0",16) &&
           !memcmp(out+0x1A3,"WINDOWS 386 3.0",16) && !memcmp(out+0x221,"WINDOWS VMM 4.0",16));
    assert(!memcmp(out+2,"WOLF3D                        ",30) && !memcmp(out+0x24,"C:\\WOLF3D\\WOLF3D.EXE",21) && out[0x63]==0x10);
    /* fWinLie at 01C9h, where Chappell finds it in Windows 95 PIFs. */
    assert(!!(dosbox_pif_u32(out+0x1C9)&DOSBOX_PIF_WINLIE)==!!p.hide_windows && (dosbox_pif_u32(out+0x1C9)&DOSBOX_PIF_MAXIMIZED));
    assert(dosbox_pif_u16(out+0x1B9+0x18)==0x11 && dosbox_pif_u16(out+0x1B9+0x1A)==12 && dosbox_pif_u16(out+0x1B9+0x1C)==0x0F);
    assert(!memcmp(out+0x1B9+0x28,"-nowait",8) && dosbox_pif_u16(out+0x237+0x1A8)==4096 && dosbox_pif_u16(out+0x1B9+12)==0);
    dosbox_profile_default(&q,"C:\\WOLF3D\\WOLF3D.EXE"); assert(!dosbox_pif_import(out,sizeof(out),&q) && !memcmp(&q,&p,sizeof(p)));
    p.hide_windows=1;
    p.screen=DOSBOX_SCREEN_GRAPHICS; p.conventional=0; p.ems=0; p.xms=0; p.dpmi=0; p.hotkey=0x25u|0xE00u; p.run=DOSBOX_RUN_MINIMIZED;
    p.font=DOSBOX_FONT_RASTER; p.windows_keys=CIUKI_DOSVM_KEYS; p.quickedit=0; p.mouse_exclusive=0; p.memory=1;
    assert(dosbox_pif_export(&p,"Wolf",out)>0 && !memcmp(out+2,"Wolf ",5) && dosbox_pif_u16(out+0x1B9+8)==0xFFFF);
    dosbox_profile_default(&q,"C:\\WOLF3D\\WOLF3D.EXE"); assert(!dosbox_pif_import(out,sizeof(out),&q) && !memcmp(&q,&p,sizeof(p)));
    p.environment=4096;p.use_hma=0;
    assert(dosbox_pif_export(&p,NULL,out)>0 && dosbox_pif_u16(out+0x237+0x1a6)==4096 && (dosbox_pif_u32(out+0x1c9)&0x2000));
    dosbox_profile_default(&q,p.key);assert(!dosbox_pif_import(out,sizeof(out),&q) && q.environment==4096 && !q.use_hma);
    struct dosbox_profile kept=q;dosbox_pif_w16(out+0x237+0x1a6,65535);
    assert(dosbox_pif_import(out,sizeof(out),&q)<0 && !memcmp(&q,&kept,sizeof(q)));
    dosbox_profile_default(&q,""); assert(dosbox_pif_export(&q,NULL,out)<0 && errno==EINVAL);   /* the prompt has no program */
    puts("PASS fx-pif codec: Windows 98 and 3.1 PIF import (every mapped field), foreign PIF, malformed and looping chains refused, 995-byte export with fWinLie at 01C9h, round trip");
}
static void mkpath(const char *path) { assert(!mkdir(path,0755) || errno==EEXIST); }
/* The PIF beside the program: case-insensitive lookup, first-launch import,
 * written on request; the profiles' shortcut keys for the desktop. */
static void pif_file_tests(void)
{
    char folder[256], name[32], path[320]; uint8_t f[1200];
    mkpath(DOSBOX_PIF_ROOT); mkpath(DOSBOX_PIF_ROOT "/wolf3d"); mkpath(DOSBOX_PIF_ROOT "/mnt"); mkpath(DOSBOX_PIF_ROOT "/mnt/d");
    write_record(DOSBOX_PIF_ROOT "/wolf3d/Wolf3d.exe","MZ",2);
    assert(dosbox_pif_locate("C:\\WOLF3D\\WOLF3D.EXE",folder,sizeof(folder),name,sizeof(name))==0 &&
           !strcmp(folder,DOSBOX_PIF_ROOT "/wolf3d/") && !strcmp(name,"WOLF3D.PIF"));
    size_t n=fixture_pif(f,1); write_record(DOSBOX_PIF_ROOT "/wolf3d/wolf3d.Pif",f,n);
    assert(dosbox_pif_locate("C:\\WOLF3D\\WOLF3D.EXE",folder,sizeof(folder),name,sizeof(name))==1 && !strcmp(name,"wolf3d.Pif"));
    assert(dosbox_pif_locate("C:\\NOWHERE\\X.EXE",folder,sizeof(folder),name,sizeof(name))<0 && errno==ENOENT);
    assert(dosbox_pif_locate("\\WOLF3D\\WOLF3D.EXE",folder,sizeof(folder),name,sizeof(name))<0 && errno==EINVAL);
    assert(dosbox_pif_locate("D:\\SETUP.EXE",folder,sizeof(folder),name,sizeof(name))==0 && !strcmp(folder,DOSBOX_PIF_ROOT "/mnt/d/"));
    struct dosbox_profile p,q; dosbox_profile_default(&p,"C:\\WOLF3D\\WOLF3D.EXE");
    assert(dosbox_pif_adopt(&p,name,sizeof(name))==1 && !strcmp(name,"wolf3d.Pif") && p.dpmi==4096 && p.hotkey==('W'|0x600u));
    dosbox_profile_default(&q,"C:\\WOLF3D\\WOLF3D.EXE"); assert(dosbox_profile_load(&q)==1 && !memcmp(&q,&p,sizeof(p)));
    dosbox_profile_default(&q,"C:\\GAMES\\NOPE.EXE"); assert(dosbox_pif_adopt(&q,name,sizeof(name))==0);   /* no folder */
    dosbox_profile_default(&q,"WOLF3D.EXE"); assert(dosbox_pif_adopt(&q,name,sizeof(name))==0);           /* no full path */
    write_record(DOSBOX_PIF_ROOT "/wolf3d/wolf3d.Pif","bad",3);
    dosbox_profile_default(&q,"C:\\WOLF3D\\WOLF3D.EXE"); assert(dosbox_pif_adopt(&q,name,sizeof(name))<0);
    /* Write on request: the existing name is replaced atomically, then read back. */
    p.idle=20; assert(!dosbox_pif_save(&p,NULL,name,sizeof(name)) && !strcmp(name,"wolf3d.Pif"));
    /* fx-bc-dos2: the bad PIF cannot be merged, so the canonical layout replaces it. */
    int bytes=dosbox_pif_read(DOSBOX_PIF_ROOT "/wolf3d/wolf3d.Pif",f,sizeof(f)); assert(bytes==(int)DOSBOX_PIF_BYTES);
    dosbox_profile_default(&q,"C:\\WOLF3D\\WOLF3D.EXE"); assert(!dosbox_pif_import(f,(size_t)bytes,&q) && !memcmp(&q,&p,sizeof(p)));
    assert(!unlink(DOSBOX_PIF_ROOT "/wolf3d/wolf3d.Pif"));
    assert(!dosbox_pif_save(&p,NULL,name,sizeof(name)) && !strcmp(name,"WOLF3D.PIF"));
    assert(!access(DOSBOX_PIF_ROOT "/wolf3d/WOLF3D.PIF",R_OK));
    snprintf(path,sizeof(path),DOSBOX_PIF_ROOT "/wolf3d/WOLF3D.PIF.tmp.%lu",(unsigned long)getpid()); assert(access(path,F_OK));
    /* The desktop's scan: stored programs with a shortcut key, first key wins. */
    struct dosbox_profile keen; dosbox_profile_default(&keen,"C:\\KEEN\\KEEN1.EXE -x"); keen.hotkey='K'|0x600u; assert(!dosbox_profile_save(&keen));
    struct dosbox_profile dup; dosbox_profile_default(&dup,"C:\\KEEN\\KEEN2.EXE"); dup.hotkey='K'|0x600u; assert(!dosbox_profile_save(&dup));
    struct dosbox_profile none; dosbox_profile_default(&none,"C:\\NONE.EXE"); assert(!dosbox_profile_save(&none));
    struct dosbox_hotkey_entry hot[8]; unsigned count=dosbox_profile_hotkeys(hot,8);
    assert(count==2);
    for (unsigned k=0;k<count;k++) {
        if (hot[k].hotkey==('W'|0x600u)) assert(!strcmp(hot[k].command,"C:\\WOLF3D\\WOLF3D.EXE -nowait") && !strcmp(hot[k].name,"WOLF3D"));
        else assert(hot[k].hotkey==('K'|0x600u) && !strncmp(hot[k].command,"C:\\KEEN\\KEEN",12) && !strncmp(hot[k].name,"KEEN",4));
    }
    assert(dosbox_profile_hotkeys(hot,1)==1);
    char stray[192]; snprintf(stray,sizeof(stray),DOSBOX_SETTINGS_DIR "/dos-program-0000000000000000.cfg");
    write_record(stray,&keen,sizeof(keen)); assert(dosbox_profile_hotkeys(hot,8)==2);   /* not this key's file */
    assert(!unlink(stray));
    const char *keys[]={p.key,keen.key,dup.key,none.key};
    for (unsigned k=0;k<4;k++) { char file[192]; assert(!dosbox_profile_path(keys[k],file,sizeof(file)) && !unlink(file)); }
    /* Resource Kit chapter 25 fallback order; saves always stay adjacent. */
    /* fx-bc-dos2: the PATH step follows the private AUTOEXEC (dos2_test.h). */
    mkpath(DOSBOX_PIF_ROOT "/Windows"); mkpath(DOSBOX_PIF_ROOT "/Windows/Pif");
    write_record(DOSBOX_PIF_ROOT "/Windows/Pif/wolf3d.pif",f,(size_t)bytes);
    assert(!setenv("DOSPATH","D:\\WINDOWS\\PIF",1));   /* the old variable is never consulted */
    assert(dosbox_pif_search(p.key,folder,sizeof(folder),name,sizeof(name))==1 && !strcmp(folder,DOSBOX_PIF_ROOT "/wolf3d/"));
    assert(!unlink(DOSBOX_PIF_ROOT "/wolf3d/WOLF3D.PIF"));
    assert(dosbox_pif_search(p.key,folder,sizeof(folder),name,sizeof(name))==1 && !strcmp(folder,DOSBOX_PIF_ROOT "/Windows/Pif/"));
    dosbox_profile_default(&q,p.key); assert(dosbox_pif_adopt(&q,name,sizeof(name))==1 && q.idle==20);
    assert(!dosbox_profile_path(q.key,path,sizeof(path)) && !unlink(path));
    assert(!unlink(DOSBOX_PIF_ROOT "/Windows/Pif/wolf3d.pif"));
    assert(dosbox_pif_search(p.key,folder,sizeof(folder),name,sizeof(name))==0);
    assert(!unsetenv("DOSPATH"));
    assert(!dosbox_pif_save(&p,NULL,name,sizeof(name)) && !access(DOSBOX_PIF_ROOT "/wolf3d/WOLF3D.PIF",R_OK));
    assert(!unlink(DOSBOX_PIF_ROOT "/wolf3d/WOLF3D.PIF"));
    mkpath(DOSBOX_PIF_ROOT "/Windows/Inf");
    static const char inf[]="; copied fixture, no Windows database\r\n[PIF95]\r\n"
        "wolf3d.exe=%wrong%,,0,0,wrong,missing.dat,0\r\n"
        "wolf3d.exe=%wolf%,,0,0,wolf,Wolf3d.exe,1\r\n"
        "[wrong]\r\nLowMem=160\r\n[wolf]\r\nLowMem=440\r\nEMSMem=4096\r\nXMSMem=None\r\n"
        "Params=\"-test\" ; trailing comment\r\nEnable=cwe,afp,lie,eml\r\nDisable=bgd,asp,xml\r\n";
    write_record(DOSBOX_PIF_ROOT "/Windows/Inf/Apps.inf",inf,sizeof(inf)-1);
    dosbox_profile_default(&q,p.key);
    assert(dosbox_pif_adopt(&q,name,sizeof(name))==1 && !strcmp(name,"APPS.INF"));
    assert(q.conventional==440 && q.ems==4096 && q.xms==DOSBOX_MEMORY_NONE && q.fast_paste && q.close_on_exit && q.hide_windows && q.memory);
    assert(!q.background && !(q.windows_keys&CIUKI_DOSVM_KEY_ALT_SPACE) && !strcmp(q.command,"C:\\WOLF3D\\WOLF3D.EXE -test"));
    assert(!strcmp(q.directory,"C:\\WOLF3D\\") && !dosbox_profile_path(q.key,path,sizeof(path)) && !unlink(path));
    struct dosbox_profile unchanged=q;
    assert(dosbox_inf_import("[PIF95]\nWOLF3D.EXE=Name,,0,0,x\n[x]\nDisable=zzz\n",&q)<0 && errno==ENOTSUP && !memcmp(&q,&unchanged,sizeof(q)));
    assert(dosbox_inf_import("[PIF95]\nWOLF3D.EXE=\"unclosed,,0,0,x\n",&q)<0 && errno==EINVAL);
    assert(dosbox_inf_import("[PIF95]\nWOLF3D.EXE=Name,,0,0,x\n[x]\nLowMem=bad\n",&q)<0 && errno==EINVAL);
    assert(dosbox_inf_import("[PIF95]\nWOLF3D.EXE=Name,,0,0,absent\n",&q)<0 && errno==EINVAL);
    assert(!unlink(DOSBOX_PIF_ROOT "/Windows/Inf/Apps.inf") && !rmdir(DOSBOX_PIF_ROOT "/Windows/Inf"));
    write_record(DOSBOX_PIF_ROOT "/Windows/_default.pif",f,(size_t)bytes);
    dosbox_profile_default(&q,p.key);assert(dosbox_pif_adopt(&q,name,sizeof(name))==1 && !strcmp(name,"_default.pif") && q.idle==20);
    assert(!dosbox_profile_path(q.key,path,sizeof(path)) && !unlink(path));
    assert(!unlink(DOSBOX_PIF_ROOT "/Windows/_default.pif"));
    puts("PASS fx-bc PIF defaults: Apps.inf executable/companion/section/parameters/limits/keys, atomic refusal, migrated _default.pif");
    assert(!rmdir(DOSBOX_PIF_ROOT "/Windows/Pif") && !rmdir(DOSBOX_PIF_ROOT "/Windows"));
    assert(!unlink(DOSBOX_PIF_ROOT "/wolf3d/Wolf3d.exe"));
    assert(!rmdir(DOSBOX_PIF_ROOT "/wolf3d") && !rmdir(DOSBOX_PIF_ROOT "/mnt/d") && !rmdir(DOSBOX_PIF_ROOT "/mnt") && !rmdir(DOSBOX_PIF_ROOT));
    puts("PASS fx-pif files: case-insensitive PIF beside the program, first-launch import saved as the profile, refused PIF keeps defaults, atomic write on request, desktop shortcut-key scan");
}
/* The new Properties controls: the Shortcut key box, value combos, the
 * Windows shortcut key bits, fixed information, Write .PIF and the policy. */
static void pif_ui_tests(void)
{
    memset(&window,0,sizeof(window));
    dosbox_profile_default(&window.profile,"C:\\WOLF3D\\WOLF3D.EXE"); db_properties(&window);
    unsigned hotkey=DB_FIELD_COUNT, ems=DB_FIELD_COUNT, info=DB_FIELD_COUNT, button=DB_FIELD_COUNT, alt_tab=DB_FIELD_COUNT, label=DB_FIELD_COUNT;
    for (unsigned i=0;i<DB_FIELD_COUNT;i++) {
        if (db_kind(i)==DB_KIND_HOTKEY) hotkey=i;
        if (db_fields[i].offset==offsetof(struct dosbox_profile,ems)) ems=i;
        if (db_fields[i].offset==offsetof(struct dosbox_profile,hide_windows)) info=i;
        if (db_kind(i)==DB_KIND_BUTTON) button=i;
        if (db_kind(i)==DB_KIND_LABEL) label=i;
        if (db_kind(i)==DB_KIND_BIT && db_fields[i].maximum==CIUKI_DOSVM_KEY_ALT_TAB) alt_tab=i;
        /* Every control sits inside its page, above the help text. */
        struct du_rect r=db_row(i);
        assert(r.x>=DB_PAGE_X && r.x+r.w<=DB_PAGE_X+DB_PAGE_W && r.y>DB_PAGE_Y && r.y+r.h<DB_PAGE_Y+DB_PAGE_H-DB_HELP_H);
        for (unsigned j=0;j<i;j++) if (db_fields[j].page==db_fields[i].page) { struct du_rect o=db_row(j);
            assert(r.y>=o.y+o.h || o.y>=r.y+r.h || r.x>=o.x+o.w || o.x>=r.x+r.w); }
    }
    assert(hotkey<DB_FIELD_COUNT && ems<DB_FIELD_COUNT && info<DB_FIELD_COUNT && button<DB_FIELD_COUNT && alt_tab<DB_FIELD_COUNT && label<DB_FIELD_COUNT);
    /* The Shortcut key box: modifiers held, Backspace clears, Tab moves on. */
    window.field=(int)hotkey;
    event(CIUKI_INPUT_KEY,CIUKI_KEY_LEFTCTRL,1,0); event(CIUKI_INPUT_KEY,CIUKI_KEY_LEFTSHIFT,1,0);
    event(CIUKI_INPUT_KEY,CIUKI_KEY_K,1,0); assert(window.draft.hotkey==('K'|0x300u));
    event(CIUKI_INPUT_KEY,CIUKI_KEY_LEFTSHIFT,0,0); event(CIUKI_INPUT_KEY,CIUKI_KEY_LEFTCTRL,0,0);
    event(CIUKI_INPUT_KEY,CIUKI_KEY_F6,1,0); assert(window.page==0 && window.draft.hotkey==(0x75u|0x600u));  /* F6 here is a key */
    event(CIUKI_INPUT_TEXT,'x',0,0); assert(window.draft.hotkey==(0x75u|0x600u));
    event(CIUKI_INPUT_KEY,CIUKI_KEY_BACKSPACE,1,0); assert(!window.draft.hotkey);
    event(CIUKI_INPUT_KEY,CIUKI_KEY_D,1,0); assert(window.draft.hotkey==('D'|0x600u));
    event(CIUKI_INPUT_KEY,CIUKI_KEY_TAB,1,0); assert(window.field==(int)hotkey+1);
    /* Tab never stops on labels or fixed information. */
    for (unsigned k=0;k<40;k++) { event(CIUKI_INPUT_KEY,CIUKI_KEY_TAB,1,0); assert(db_focusable((unsigned)window.field) && db_fields[window.field].page==0); }
    /* The prevent-detection checkbox is editable; Write .PIF asks for the export. */
    struct du_rect r=db_control(info); uint32_t magic=window.draft.magic;
    assert(window.draft.hide_windows);
    event(CIUKI_INPUT_MOTION,0,r.x+3,r.y+3); assert(event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0)==DB_NONE && window.draft.magic==magic && !db_checked(&window.draft,info));
    r=db_control(button); event(CIUKI_INPUT_MOTION,0,r.x+5,r.y+5); assert(event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0)==DB_EXPORT_PIF);
    /* EMS combo: Auto, None, 1024 ... 16384, by stored value. */
    db_page(&window,2); window.field=(int)ems;
    for (unsigned k=0;k<DOSBOX_CHOICES(dosbox_ems_choices);k++) { assert(window.draft.ems==dosbox_ems_choices[k]); event(CIUKI_INPUT_KEY,CIUKI_KEY_RIGHT,1,0); }
    assert(!window.draft.ems); event(CIUKI_INPUT_KEY,CIUKI_KEY_LEFT,1,0); assert(window.draft.ems==16384);
    /* Misc: Alt+Tab cleared goes to the program; the label is not a control. */
    db_page(&window,4); r=db_row(alt_tab); event(CIUKI_INPUT_MOTION,0,r.x+20,r.y+5);
    event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); assert(window.draft.windows_keys==(CIUKI_DOSVM_KEYS&~CIUKI_DOSVM_KEY_ALT_TAB));
    r=db_row(label); event(CIUKI_INPUT_MOTION,0,r.x+20,r.y+5); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0);
    assert(window.draft.windows_keys==(CIUKI_DOSVM_KEYS&~CIUKI_DOSVM_KEY_ALT_TAB));
    static uint32_t guest[640*480],pixels[640*480]; struct du_canvas canvas={pixels,640,480,{0,0,640,480}};
    for (unsigned page=0;page<5;page++) { db_page(&window,(int)page); db_paint(&window,&canvas,guest); }
    /* Apply: the kernel gets the keys, the desktop the policy. */
    dos_channel=3; policies=0;
    assert(event(CIUKI_INPUT_KEY,CIUKI_KEY_ENTER,1,0)==DB_APPLY && !window_action(DB_APPLY,7,3,0));
    assert(guest_keys==CIUKI_DOSVM_KEY_ALT_TAB && policies==1 && policy.values[1]==('D'|0x600u) && policy.flags==DESK_DOS_SAVER &&
           policy.values[0]==(CIUKI_DOSVM_KEYS&~CIUKI_DOSVM_KEY_ALT_TAB) && !policy.values[2]);
    /* Write .PIF: a relative program has no folder; a missing folder is reported. */
    window.draft=window.profile; window.notice[0]=0;
    assert(!window_action(DB_EXPORT_PIF,7,3,0) && strstr(window.notice,"Cannot write"));
    strcpy(window.draft.key,"WOLF3D.EXE"); strcpy(window.draft.command,"WOLF3D.EXE");
    dosbox_dosmode_default(&window.draft.dosmode,window.draft.key);
    assert(!window_action(DB_EXPORT_PIF,7,3,0) && strstr(window.notice,"full path"));
    window.draft=window.profile; window.draft.run=9; assert(!window_action(DB_EXPORT_PIF,7,3,0) && strstr(window.notice,"Check the settings"));
    dos_channel=-1;
    char file[192]; assert(!dosbox_profile_path(window.profile.key,file,sizeof(file)) && !unlink(file));
    puts("PASS fx-pif sheet: Shortcut key box, Run/memory/font combos by value, shortcut-key bits, fixed information, Write .PIF, layout inside pages, kernel keys and desktop policy on Apply");
}
static void tt_reset(void)
{ free(tt.glyphs); free(tt.cells); free(tt.frame); memset(&tt,0,sizeof(tt)); }
/* Font page "TrueType": text cells redrawn with the face, colours and the
 * cursor from the VM's raster; graphics, no face and marking keep the raster. */
static void textfont_tests(void)
{
    static uint32_t guest[640*480], pixels[640*480];
    memset(&window,0,sizeof(window)); dosbox_profile_default(&window.profile,"C:\\WOLF3D\\WOLF3D.EXE");
    window.profile.font=DOSBOX_FONT_TRUETYPE;
    for (unsigned i=0;i<640*480;i++) guest[i]=0x0000AA;                 /* blue background, rows 40..439 */
    memset(text_cells,' ',sizeof(text_cells)); text_cells[0]='A'; text_cells[1]=0xDF; text_cells[2]=0xB1;
    /* Cell (0,0) 'A' in yellow on blue: raster pixels inside the box. */
    for (unsigned y=44;y<54;y++) for (unsigned x=1;x<7;x++) guest[y*640+x]=0xFFFF55;
    /* Cell (1,0) upper half block: white over red. */
    for (unsigned y=40;y<56;y++) for (unsigned x=8;x<16;x++) guest[y*640+x]=y<48 ? 0xFFFFFF : 0xAA0000;
    /* The cursor under cell (3,0): BIOS scan lines 14-15 in light grey. */
    for (unsigned y=54;y<56;y++) for (unsigned x=24;x<32;x++) guest[y*640+x]=0xAAAAAA;
    tt_reset();
    const uint32_t *source=text_source(7,3,guest);
    assert(source!=guest && text_calls==1 && tt.glyphs->ready && tt.glyphs->cw==8 && tt.glyphs->ch==16);
    /* Glyph coverage from the face; cell colours from the guest. */
    uint32_t bg=0x0000AA; int glyph=0;
    for (unsigned y=40;y<56;y++) for (unsigned x=0;x<8;x++) {
        uint32_t c=source[y*640+x]; assert(c==bg || c==0xFFFF55); glyph+=c==0xFFFF55; }
    assert(glyph>0);
    for (unsigned x=8;x<16;x++) { assert(source[41*640+x]==0xFFFFFF); assert(source[52*640+x]==0xAA0000); }
    for (unsigned x=24;x<32;x++) assert(source[55*640+x]==0xAAAAAA && source[50*640+x]==0x0000AA);  /* the cursor kept */
    for (unsigned x=0;x<640;x++) assert(source[10*640+x]==guest[10*640+x]);                     /* margins: the guest */
    /* Rebuilt only when the cell size changes. */
    unsigned rasters=font_rasters; (void)text_source(7,3,guest); assert(font_rasters==rasters);
    window.profile.font=DOSBOX_FONT_RASTER; assert(text_source(7,3,guest)==guest);
    window.profile.font=DOSBOX_FONT_TRUETYPE; graphics=1; fs_graphics=0; assert(text_source(7,3,guest)==guest); graphics=0;
    fs_graphics=1; assert(text_source(7,3,guest)==guest); fs_graphics=0;
    system_marking=1; assert(text_source(7,3,guest)==guest); system_marking=0;
    struct du_canvas canvas={pixels,640,480,{0,0,640,480}};
    db_paint_rows(&window,&canvas,text_source(7,3,guest),NULL,NULL); assert(pixels[DOSBOX_TOOLBAR*640]==source[0]);
    /* No face installed: the raster and one notice. */
    uint32_t *keep=malloc(640u*480u*4u); assert(keep); memcpy(keep,source,640u*480u*4u); source=keep;
    font_present=0; tt_reset(); window.notice[0]=0;
    assert(text_source(7,3,guest)==guest && strstr(window.notice,"TrueType") && text_source(7,3,guest)==guest);
    font_present=1; tt_reset(); free(keep);
    /* Geometry the glyphs were not built for is refused, not stretched. */
    struct db_glyphs *g=malloc(sizeof(*g)); assert(g && !db_glyphs_build(g,fake_face,8,16,db_cp437));
    assert(db_text_compose(g,guest,text_cells,40,25,pixels)<0 && db_text_compose(g,guest,text_cells,80,31,pixels)<0);
    assert(db_glyphs_build(g,fake_face,17,16,db_cp437)<0 && db_glyphs_build(g,fake_face,8,33,db_cp437)<0);
    free(g);
    puts("PASS fx-pif TrueType text: VM cells redrawn with the face, cell colours and cursor from the raster, glyph cache per cell size, raster for graphics/marking/no face");
}
#include "dosbox_fit_tests.h"
static void vme_profile_tests(void)
{
    memset(&window,0,sizeof(window)); dosbox_profile_default(&window.profile,"C:\\VME\\TEST.EXE");
    assert(!window.profile.disable_vme);
    char path[192]; assert(!dosbox_profile_path(window.profile.key,path,sizeof(path)));
    /* DFP4 migration preserves the whole record and defaults to native VME. */
    struct dosbox_profile old=window.profile, read;
    old.magic=DOSBOX_PROFILE_MAGIC_V4; old.hotkey='V'|0x600u; old.xms=2048;
    old.dosmode.custom=1; strcpy(old.dosmode.config,"FILES=30");
    write_record(path,&old,DOSBOX_PROFILE_V4_BYTES);
    dosbox_profile_default(&read,old.command);
    assert(dosbox_profile_load(&read)==1 && !read.disable_vme && read.hotkey==old.hotkey && read.xms==old.xms &&
           !memcmp(&read.dosmode,&old.dosmode,sizeof(old.dosmode)));
    window.profile=read; db_properties(&window); db_advanced_open(&window);
    window.advanced_field=DB_ADV_VME; key(CIUKI_KEY_SPACE); assert(window.disable_vme_draft);
    key(CIUKI_KEY_ESCAPE); db_advanced_open(&window); assert(!window.disable_vme_draft);
    /* Advanced OK and sheet Cancel do not persist the draft. */
    window.advanced_field=DB_ADV_VME; key(CIUKI_KEY_SPACE); db_advanced_ok(&window);
    assert(window.draft.disable_vme && !window.profile.disable_vme);
    key(CIUKI_KEY_ESCAPE); db_properties(&window); db_advanced_open(&window);
    assert(!window.disable_vme_draft);
    /* Mouse toggle and nested OK, then sheet OK, persist per executable. */
    struct du_rect r=db_adv_rect(DB_ADV_VME);
    event(CIUKI_INPUT_MOTION,0,r.x+3,r.y+3); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0);
    assert(window.disable_vme_draft); db_advanced_ok(&window); assert(db_apply(&window,1)==DB_APPLY);
    dosbox_profile_default(&read,old.command); assert(dosbox_profile_load(&read)==1 && read.disable_vme);
    struct ciuki_dosvm_command c={0}; dosbox_profile_cpu(&read,&c); assert(c.cpu_flags==CIUKI_DOSVM_CPU_DISABLE_VME);
    /* Existing mouse/screen updates must not lose the CPU compatibility bit. */
    assert(!dosbox_profile_usage_save(read.key,DOSBOX_SCREEN_FULL) && !dosbox_profile_mouse_save(read.key,1,1));
    assert(dosbox_profile_load(&read)==1 && read.disable_vme && read.saved_screen==DOSBOX_SCREEN_FULL && read.quickedit && read.xms==old.xms);
    struct dosbox_profile other; dosbox_profile_default(&other,"C:\\OTHER.EXE");
    assert(!dosbox_profile_load(&other) && !other.disable_vme);
    read.disable_vme=2; assert(!dosbox_profile_valid(&read) && dosbox_profile_save(&read)<0);
    db_properties(&window); db_advanced_open(&window); window.advanced_field=DB_ADV_VME;
    key(CIUKI_KEY_SPACE); assert(!window.disable_vme_draft); db_advanced_ok(&window); assert(db_apply(&window,1)==DB_APPLY);
    assert(dosbox_profile_load(&read)==1 && !read.disable_vme); dosbox_profile_cpu(&read,&c); assert(!c.cpu_flags);
    assert(!unlink(path));
    puts("PASS fx-vme program profile: DFP4 migration, default native, per-program CPU opt-out, keyboard/mouse, nested Cancel/OK, persistence and CREATE flags");
}
static void detection_profile_tests(void)
{
    struct dosbox_profile p,read;
    dosbox_profile_default(&p,"C:\\DETECT\\TEST.EXE");
    char path[192]; assert(!dosbox_profile_path(p.key,path,sizeof(path)));
    p.magic=DOSBOX_PROFILE_MAGIC_V5; p.disable_vme=1; p.hide_windows=0;
    write_record(path,&p,DOSBOX_PROFILE_V5_BYTES);
    dosbox_profile_default(&read,p.command);
    assert(dosbox_profile_load(&read)==1 && read.hide_windows && read.disable_vme);
    read.hide_windows=0; assert(!dosbox_profile_save(&read));
    assert(!dosbox_profile_usage_save(read.key,DOSBOX_SCREEN_FULL) && !dosbox_profile_mouse_save(read.key,1,1));
    dosbox_profile_default(&p,read.command);
    assert(dosbox_profile_load(&p)==1 && !p.hide_windows && p.disable_vme && p.quickedit);
    p.hide_windows=2; assert(!dosbox_profile_valid(&p));
    assert(!unlink(path));
    puts("PASS fx-bc PIF detection: DFP5 migration preserves hidden default, editable flag persists across mouse/screen saves");
}
static void serial_profile_tests(void)
{
    struct dosbox_profile p,q; char path[192]; struct ciuki_dosvm_command c={0};
    dosbox_profile_default(&p,"C:\\MODEM\\TERM.EXE");
    assert(!dosbox_profile_path(p.key,path,sizeof(path)));
    p.magic=DOSBOX_PROFILE_MAGIC_V6; p.hide_windows=0;
    write_record(path,&p,DOSBOX_PROFILE_V6_BYTES);
    dosbox_profile_default(&q,p.command);
    assert(dosbox_profile_load(&q)==1 && !q.hide_windows && !q.com[0]);
    for (unsigned i=0;i<4;i++) q.com[i]=i+2;
    assert(!dosbox_profile_save(&q)); dosbox_profile_default(&p,q.command);
    assert(dosbox_profile_load(&p)==1 && !memcmp(p.com,q.com,sizeof(p.com)));
    dosbox_profile_cpu(&p,&c); assert(c.port_routes==0x5432);
    q.com[0]=CIUKI_DOSVM_COM_SYSTEM_BASE+7;
    assert(dosbox_profile_valid(&q)); dosbox_profile_cpu(&q,&c); assert((c.port_routes&15)==14);
    q.com[0]=15; assert(!dosbox_profile_valid(&q));
    window.profile=p; db_properties(&window); db_page(&window,5);
    assert(window.page==5 && db_fields[window.field].offset==offsetof(struct dosbox_profile,com[0]));
    key(CIUKI_KEY_RIGHT); assert(window.draft.com[0]==3 && window.profile.com[0]==2);
    assert(!unlink(path));
    puts("PASS fx-bc COM profile: DFP6 migration, base-stable per-program routing, bounds, persistence, CREATE and Ports page");
}
static void video_profile_tests(void)
{
    struct dosbox_profile p,q;dosbox_profile_default(&p,"C:\\VIDEO.EXE");
    char path[192];assert(!dosbox_profile_path(p.key,path,sizeof(path)));
    assert(p.toolbar && p.restore_settings && p.fast_rom && p.dynamic_video);
    p.magic=DOSBOX_PROFILE_MAGIC_V8;write_record(path,&p,DOSBOX_PROFILE_V8_BYTES);
    dosbox_profile_default(&q,p.key);assert(dosbox_profile_load(&q)==1 && q.toolbar && q.restore_settings && q.fast_rom && q.dynamic_video);
    p=q;p.toolbar=p.fast_rom=p.dynamic_video=0;p.zoom=1;
    assert(!dosbox_profile_save(&p));
    struct ciuki_dosvm_command c={0};dosbox_profile_cpu(&p,&c);
    assert(c.boot.flags==(CIUKI_DOSVM_BOOT_SLOW_VIDEO|CIUKI_DOSVM_BOOT_RETAIN_VIDEO));
    uint8_t binary[DOSBOX_PIF_BYTES];assert(dosbox_pif_export(&p,"Video",binary)>0);
    dosbox_profile_default(&q,p.key);assert(!dosbox_pif_import(binary,sizeof(binary),&q));
    assert(!q.toolbar && q.restore_settings && !q.fast_rom && !q.dynamic_video);
    p.zoom=2;p.font=DOSBOX_FONT_TRUETYPE;p.screen=DOSBOX_SCREEN_FULL;
    assert(!dosbox_profile_view_save(&p,128,119));
    dosbox_profile_default(&q,p.key);assert(dosbox_profile_load(&q)==1 && q.zoom==1 && !q.font && q.screen==DOSBOX_SCREEN_GRAPHICS);
    unsigned x,y;dosbox_profile_view_restore(&q,&x,&y);
    assert(q.zoom==2 && q.font==DOSBOX_FONT_TRUETYPE && q.screen==DOSBOX_SCREEN_FULL && x==128 && y==96);
    dosbox_profile_default(&q,p.key);assert(dosbox_profile_load(&q)==1);q.restore_settings=0;assert(!dosbox_profile_save(&q));
    p.zoom=0;assert(!dosbox_profile_view_save(&p,0,0));
    assert(!dosbox_profile_usage_save(p.key,DOSBOX_SCREEN_WINDOW));
    assert(dosbox_profile_load(&q)==1 && q.saved_zoom==2 && q.saved_screen==DOSBOX_SCREEN_FULL);
    dosbox_profile_view_restore(&q,&x,&y);assert(q.zoom==1 && !q.font && !x && !y);
    q.restore_settings=1;dosbox_profile_view_restore(&q,&x,&y);assert(q.zoom==2 && x==128 && y==96);
    q.toolbar=2;assert(!dosbox_profile_valid(&q));q.toolbar=0;
    /* Exercise the real sheet, including a launch with a restored font.
     * Merely changing Restore must keep the configured font and saved view. */
    assert(dosbox_profile_load(&q)==1);q.restore_settings=1;assert(!dosbox_profile_save(&q));
    memset(&window,0,sizeof(window));window.profile=q;db_restore_view(&window);
    assert(window.profile.zoom==2 && window.scroll_y==96 && window.base_zoom==1);
    db_properties(&window);window.draft.restore_settings=0;assert(db_apply(&window,1)==DB_APPLY);
    assert(!db_save_profile(&window));
    assert(dosbox_profile_load(&q)==1 && q.zoom==1 && q.saved_view && q.saved_zoom==2 && !q.restore_settings);
    memset(&window,0,sizeof(window));window.profile=q;db_restore_view(&window);
    assert(window.profile.zoom==1 && !window.scroll_y);
    db_properties(&window);window.draft.restore_settings=1;assert(db_apply(&window,1)==DB_APPLY);
    assert(dosbox_profile_load(&q)==1 && q.zoom==1 && q.saved_view);
    memset(&window,0,sizeof(window));window.profile=q;db_restore_view(&window);
    assert(window.profile.zoom==2 && window.scroll_y==96);
    window.profile.zoom=1;assert(!window_action(DB_VIEW,0,0,0));
    assert(window.profile.saved_zoom==1 && window.draft.saved_zoom==1);
    db_properties(&window);window.draft.restore_settings=0;assert(db_apply(&window,1)==DB_APPLY);
    assert(dosbox_profile_load(&q)==1 && q.saved_zoom==1 && q.saved_view && !q.restore_settings);
    db_properties(&window);window.draft.restore_settings=1;assert(db_apply(&window,1)==DB_APPLY);
    window.profile.toolbar=1;window.profile.zoom=1;window.scroll_y=28;
    db_properties(&window);window.draft.toolbar=0;assert(db_apply(&window,1)==DB_APPLY && !window.scroll_y);
    window.profile.toolbar=1;window.profile.zoom=2;window.scroll_y=119;
    db_properties(&window);window.draft.toolbar=0;assert(db_apply(&window,1)==DB_APPLY && window.scroll_y==96);
    assert(!unlink(path));
    memset(&window,0,sizeof(window));dosbox_profile_default(&window.profile,"C:\\VIDEO.EXE");window.profile.toolbar=0;
    static uint32_t source[640*480],pixels[640*480+1];
    for(unsigned i=0;i<640*480;i++)source[i]=i;
    struct du_canvas canvas={pixels,640,480,{0,0,640,480}};pixels[640*480]=0xabcddcba;
    db_paint(&window,&canvas,source);
    assert(!memcmp(pixels,source,sizeof(source)) && pixels[640*480]==0xabcddcba);
    assert(db_source_y(&window,0)==0 && db_source_y(&window,479)==479);
    window.mouse_x=100;window.mouse_y=10;int action=DB_NONE;
    struct ciuki_input_event key={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1};
    assert(!db_input(&window,&key,&action) && action==DB_NONE && !window.pressed);
    puts("PASS fx-bc video profile: DFP8 migration, real controls/PIF/CREATE, remembered view versus defaults, restore off, hidden toolbar full viewport/hit tests");
}
static void environment_profile_tests(void)
{
    struct dosbox_profile p,q;dosbox_profile_default(&p,"C:\\ENV.EXE");
    assert(p.use_hma && !p.environment);
    char path[192];assert(!dosbox_profile_path(p.key,path,sizeof(path)));
    p.magic=DOSBOX_PROFILE_MAGIC_V7;write_record(path,&p,DOSBOX_PROFILE_V7_BYTES);
    dosbox_profile_default(&q,p.key);assert(dosbox_profile_load(&q)==1 && q.use_hma && !q.environment);
    q.environment=4096;q.use_hma=0;assert(!dosbox_profile_save(&q));
    dosbox_profile_default(&p,q.key);assert(dosbox_profile_load(&p)==1 && p.environment==4096 && !p.use_hma);
    struct ciuki_dosvm_command c={0};dosbox_profile_cpu(&p,&c);
    assert(c.boot.environment_bytes==4096 && c.boot.flags==CIUKI_DOSVM_BOOT_NO_HMA);
    p.environment=257;assert(!dosbox_profile_valid(&p));p.environment=4096;p.use_hma=2;assert(!dosbox_profile_valid(&p));
    window.profile=q;db_properties(&window);db_page(&window,2);
    unsigned environment=DB_FIELD_COUNT,hma=DB_FIELD_COUNT;
    for(unsigned i=0;i<DB_FIELD_COUNT;i++){
        if(db_fields[i].offset==offsetof(struct dosbox_profile,environment))environment=i;
        if(db_fields[i].offset==offsetof(struct dosbox_profile,use_hma))hma=i;
    }
    assert(environment<DB_FIELD_COUNT && hma<DB_FIELD_COUNT);
    window.field=(int)environment;key(CIUKI_KEY_LEFT);assert(window.draft.environment==2048 && window.profile.environment==4096);
    window.field=(int)hma;key(CIUKI_KEY_SPACE);assert(window.draft.use_hma && !window.profile.use_hma);
    assert(!unlink(path));
    puts("PASS fx-bc initial environment/HMA: DFP7 migration, bounds, atomic persistence, CREATE inputs and real controls");
}
static void placement_profile_tests(void)
{
    struct dosbox_profile p,q;char path[192];
    dosbox_profile_default(&p,"C:\\GAMES\\PLACED.EXE");
    assert(!dosbox_profile_path(p.key,path,sizeof(path)));
    p.magic=DOSBOX_PROFILE_MAGIC_V9;write_record(path,&p,DOSBOX_PROFILE_V9_BYTES);
    dosbox_profile_default(&q,p.key);assert(dosbox_profile_load(&q)==1 && !q.placement_valid);
    memset(&window,0,sizeof(window));window.profile=q;db_restore_view(&window);
    struct ciuki_desktop_placement place={1,24,123,145,3};db_placement(&window,&place);
    assert(!db_remember_view(&window));
    assert(dosbox_profile_load(&q)==1 && q.placement_valid && q.placement.show==3 && q.placement.normal_x==123);
    dosbox_profile_default(&p,"C:\\GAMES\\OTHER.EXE");assert(!dosbox_profile_load(&p) && !p.placement_valid);
    db_properties(&window);place.normal_x=177;db_placement(&window,&place);assert(db_apply(&window,1)==DB_APPLY);
    assert(dosbox_profile_load(&q)==1 && q.placement.normal_x==177);
    db_properties(&window);window.draft.restore_settings=0;assert(db_apply(&window,1)==DB_APPLY);
    place.normal_x=211;db_placement(&window,&place);assert(!db_remember_view(&window));
    assert(!db_save_profile(&window));assert(dosbox_profile_load(&q)==1 && q.placement.normal_x==177 && !q.restore_settings);
    db_properties(&window);window.draft.restore_settings=1;assert(db_apply(&window,1)==DB_APPLY);
    assert(dosbox_profile_load(&q)==1 && q.placement.normal_x==177 && q.restore_settings);
    window.profile=q;window.profile.placement.show=3;window.profile.restore_settings=1;window.profile.run=0;
    assert(dosbox_profile_run(&window.profile)==DOSBOX_RUN_MINIMIZED);
    struct ciuki_message m;autorun_count=10;
    desk_message(&m,DESK_CREATE_WINDOW,19);desk_put32(m.data+4,640);desk_put32(m.data+8,480);
    desk_put32(m.data+12,3);memcpy(m.data+16,"DOS",3);m.fd_count=1;m.fds[0]=12;
    assert(!send_packet(3,&m) && sent_packet.placement_version==1 && sent_packet.placement.show==2);
    assert(window.profile.placement.show==3); /* persistent state isn't the temporary startup state */
    autorun_count=0;window.profile.placement.show=0;
    assert(dosbox_profile_run(&window.profile)==DOSBOX_RUN_NORMAL);
    window.profile.restore_settings=0;window.profile.run=DOSBOX_RUN_MAXIMIZED;
    assert(dosbox_profile_run(&window.profile)==DOSBOX_RUN_MAXIMIZED);
    assert(!unlink(path));
    puts("PASS fx-bc placement profiles: DFP9 migration, DFPA persistence, original per-program key, open sheet receives latest position, Restore off/on preserves saved placement");
}
#include "dos2_test.h"
static void fx_props_prepare_tests(void)
{
    struct dosbox_profile p;
    assert(!dosbox_properties_prepare(&p,NULL,desk_games[4].command));
    assert(!strcmp(p.key,"\\DUKE3D\\DUKE3D.BAT") && !strcmp(p.command,desk_games[4].command));
    assert(p.screen==DOSBOX_SCREEN_FULL && p.close_on_exit);
    unsigned calls_before=calls;
    window.profile=p; db_properties(&window);
    for (unsigned page=0;page<6;page++) { db_page(&window,page); assert(window.properties && window.page==(int)page); }
    assert(calls==calls_before); /* settings preparation/page changes create no VM */
    uint8_t bytes[1200]; size_t n=fixture_pif(bytes,1);
    char path[320]; snprintf(path,sizeof(path),DOSBOX_SETTINGS_DIR "/Named differently.pif");
    write_record(path,bytes,n);
    assert(!dosbox_properties_prepare(&p,path,NULL));
    assert(strstr(p.key,"WOLF3D.EXE") && p.hotkey==('W'|0x600u) && p.dpmi==4096);
    assert(strstr(p.command,"WOLF3D.EXE"));
    memset(bytes+36,0,63);strcpy((char *)bytes+36,"\\WOLF3D\\WOLF3D.EXE");
    write_record(path,bytes,n);assert(!dosbox_properties_prepare(&p,path,NULL) && !strcmp(p.key,"C:\\WOLF3D\\WOLF3D.EXE"));
    assert(!unlink(path));
    assert(dosbox_properties_prepare(&p,NULL,"bad|command")<0);
    puts("PASS fx-props DOS: Duke game profile identity, six existing pages without a VM, explicitly named PIF target, command, memory and hotkey");
}
/* fx-openwith round 2: the "?" optional-parameters prompt (apps/dosbox/params.h; KB Q137825, Q84668). */
static void ask_tests(void)
{
    char base[64];
    assert(dosbox_params_question("/s ?",base,sizeof(base))==1 && !strcmp(base,"/s"));
    assert(dosbox_params_question("?",base,sizeof(base))==1 && !base[0]);
    assert(dosbox_params_question("PROG  \t ?  ",base,sizeof(base))==1 && !strcmp(base,"PROG"));
    assert(dosbox_params_question("/s?",base,sizeof(base))==0 && dosbox_params_question("/s",base,sizeof(base))==0 &&
           dosbox_params_question("",base,sizeof(base))==0 && dosbox_params_question("a ?b",base,sizeof(base))==0);
    assert(dosbox_params_question("aaaaaaaaaa ?",base,8)==-1);
    assert(dosbox_params_char('a',0) && !dosbox_params_char(';',0) && !dosbox_params_char('%',0) && dosbox_params_char(';',1) &&
           !dosbox_params_char('\r',1) && !dosbox_params_char(0x80,1));
    assert(dosbox_params_room("D:\\A.EXE","")==125 && dosbox_params_room("D:\\A.EXE","/s")==122 && dosbox_params_room(NULL,"")==125);
    char longexe[240]; memset(longexe,'e',200); longexe[200]=0; assert(dosbox_params_room(longexe,"")==53);   /* 254-201 */
    char tail[16]; assert(!dosbox_params_compose("/s","  a b  ",tail,sizeof(tail)) && !strcmp(tail,"/s a b"));
    assert(!dosbox_params_compose("","x",tail,sizeof(tail)) && !strcmp(tail,"x") && !dosbox_params_compose("/s","",tail,sizeof(tail)) && !strcmp(tail,"/s"));
    assert(dosbox_params_compose("/s","0123456789abc",tail,sizeof(tail))==-1);

    /* a desktop launch: the question mark is not typed, the panel waits, OK types the text after the arguments */
    memset(&window,0,sizeof(window)); dosbox_profile_default(&window.profile,"D:\\GAME\\EDIT.EXE");
    startup=(struct dosbox_startup){.executable="D:\\GAME\\EDIT.EXE",.arguments="",.directory="D:\\GAME"};
    ask_kind=1; snprintf(ask_base,sizeof(ask_base),"/s"); startup.arguments=ask_base; autorun_next=autorun_count=0; autorun_cancelled=ask_aborted=0;
    assert(!autorun_build(0) && autorun_count);
    struct dosbox_key before[DOSBOX_PROFILE_KEYS]; unsigned before_count=autorun_count; memcpy(before,autorun,sizeof(before));
    db_ask_open(&window,"EDIT.EXE",dosbox_params_room(startup.executable,ask_base));
    assert(window.ask && window.ask_room==122 && !strcmp(window.ask_title,"EDIT.EXE"));
    autorun_launch_armed=0; assert(!autorun_step(1,1,1,1) && !autorun_next);               /* nothing is typed while the panel is open */
    text("a;b%c>"); assert(!strcmp(window.ask_text,"abc"));                                 /* shell operators are not accepted */
    key(CIUKI_KEY_BACKSPACE); assert(!strcmp(window.ask_text,"ab")); text(" /q");
    /* Windows 98's dialog (WINOA386.MOD dialog 1): the edit line and one default button; the close box is not a tab stop */
    key(CIUKI_KEY_TAB); assert(window.ask_field==DB_ASK_OK); key(CIUKI_KEY_TAB); assert(window.ask_field==DB_ASK_EDIT);
    int action=event(CIUKI_INPUT_KEY,CIUKI_KEY_ENTER,1,0); assert(action==DB_ASK_DONE && !window.ask);
    assert(!window_action(action,0,0,0) && !strcmp(startup.arguments,"/s ab /q") && !autorun_cancelled && !ask_aborted && !autorun_next);
    struct dosbox_startup reference=startup; reference.arguments="/s ab /q"; struct dosbox_key expected[DOSBOX_PROFILE_KEYS]; unsigned prefix=0;
    int n=dosbox_startup_profile_keys(&reference,&window.profile,expected,DOSBOX_PROFILE_KEYS,&prefix); assert(n>0 && (unsigned)n==autorun_count);
    assert(!memcmp(expected,autorun,(unsigned)n*sizeof(*expected)) && (unsigned)n>before_count);
    (void)before;
    /* The close box (Escape) starts nothing; it is the user's own, not a failed launch ("did not start" panel) */
    startup.arguments=ask_base; assert(!autorun_build(0)); db_ask_open(&window,"EDIT.EXE",122); text("x");
    action=event(CIUKI_INPUT_KEY,CIUKI_KEY_ESCAPE,1,0); assert(action==DB_ASK_ABORT && !window.ask);
    assert(!window_action(action,0,0,0) && autorun_next==autorun_count && ask_aborted && !autorun_cancelled); ask_aborted=0;
    /* the clicks go to the buttons, not to the DOS window */
    db_ask_open(&window,"EDIT.EXE",122); struct du_rect ok=db_ask_rect(DB_ASK_OK),close_box=db_ask_rect(DB_ASK_CLOSE);
    assert(ok.x+ok.w<=DB_OFFER_X+DB_OFFER_W && close_box.x+close_box.w<=DB_OFFER_X+DB_OFFER_W && close_box.y<DB_OFFER_Y+22);
    event(CIUKI_INPUT_MOTION,0,close_box.x+3,close_box.y+3); action=event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); assert(action==DB_ASK_ABORT);
    /* Enter in the edit line is the default button; Tab to OK and Space also press it */
    db_ask_open(&window,"EDIT.EXE",122); text("z"); assert(event(CIUKI_INPUT_KEY,CIUKI_KEY_ENTER,1,0)==DB_ASK_DONE && !strcmp(window.ask_text,"z"));
    db_ask_open(&window,"EDIT.EXE",122); key(CIUKI_KEY_TAB); assert(event(CIUKI_INPUT_KEY,CIUKI_KEY_SPACE,1,0)==DB_ASK_DONE);
    db_ask_open(&window,"EDIT.EXE",122); event(CIUKI_INPUT_MOTION,0,ok.x+3,ok.y+3); action=event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); assert(action==DB_ASK_DONE);
    /* a too long answer is refused at the keyboard (the room of a 125-character tail) and OK with nothing typed starts the bare arguments */
    startup.arguments=ask_base; db_ask_open(&window,"EDIT.EXE",5); text("123456789"); assert(strlen(window.ask_text)==5);
    window.ask=0; window.ask_text[0]=0; assert(!ask_apply() && !strcmp(startup.arguments,"/s"));
    /* the panel paints (title, label, edit, OK, close box) without leaving its rectangle */
    static uint32_t pixels[640*480]; struct du_canvas canvas={pixels,640,480,{0,0,640,480}};
    db_ask_open(&window,"EDIT.EXE",122); text("hi"); db_paint_ask(&window,&canvas);
    unsigned painted=0; for (unsigned i=0;i<640*480;i++) painted+=pixels[i]!=0; assert(painted>1000 && !pixels[0] && !pixels[640*479+639]);
    window.ask=0;
    /* a command typed at the prompt (the profile's Cmd line "PROG ?"): the line is typed with the answer, the stored Cmd line keeps its "?" */
    memset(&window,0,sizeof(window)); dosbox_profile_default(&window.profile,"PROG.EXE"); startup=(struct dosbox_startup){0};
    snprintf(window.profile.command,sizeof(window.profile.command),"PROG.EXE ?");
    assert(dosbox_params_question(window.profile.command,ask_base,sizeof(ask_base))==1 && !strcmp(ask_base,"PROG.EXE")); ask_kind=2;
    db_ask_open(&window,"PROG.EXE",dosbox_params_room(NULL,ask_base)); text("/v 2"); window.ask=0;
    autorun_next=autorun_count=0; assert(!ask_apply());
    assert(!strcmp(window.profile.command,"PROG.EXE ?"));
    { struct dosbox_profile p=window.profile; snprintf(p.command,sizeof(p.command),"PROG.EXE /v 2");
      struct dosbox_key typed[DOSBOX_PROFILE_KEYS]; int tn=dosbox_profile_keys(&p,typed,DOSBOX_PROFILE_KEYS);
      assert(tn>0 && (unsigned)tn==autorun_count && !memcmp(typed,autorun,(unsigned)tn*sizeof(*typed))); }
    ask_kind=0; startup=(struct dosbox_startup){0}; autorun_next=autorun_count=0; memset(&window,0,sizeof(window));
    puts("PASS fx-openwith round 2 \"?\" parameters prompt: trailing-? detection, bounded and filtered answer, OK types the answer after the command's own words, Cancel starts nothing, mouse and keys stay out of DOS, stored Cmd line untouched");
}
int main(int argc, char **argv)
{
    for (unsigned i=0;i<DESK_GAME_COUNT;i++) assert(desk_games[i].fullscreen);

    setvbuf(stdout,NULL,_IONBF,0);
    char clip[192]; snprintf(clip,sizeof(clip),DOSBOX_SETTINGS_DIR "/clipboard");
    assert(!mkdir(DOSBOX_SETTINGS_DIR,0755) || errno==EEXIST); assert(!du_clipboard_path(clip));
    profile_tests(); usage_tests(); launch_tests(); ui_tests(); clipboard_tests(); dosmode_tests(); advanced_tests();
    merged_profile_tests(); pif_profile_tests(); pif_codec_tests(); pif_file_tests(); pif_ui_tests(); textfont_tests(); vme_profile_tests(); detection_profile_tests(); serial_profile_tests(); environment_profile_tests();video_profile_tests();placement_profile_tests();
    dos2_tests();
    ask_tests();
    fx_props_prepare_tests();
    fit_tests(argc>1 ? argv[1] : NULL);
    assert(calls>0);
    assert(!unlink(clip)); du_clipboard_path(NULL); assert(!rmdir(DOSBOX_SETTINGS_DIR));
    window.profile.screen=DOSBOX_SCREEN_EXCLUSIVE;
    assert(!db_policy(&window,7,3) && exclusive_foreground==1);
    window.profile.screen=DOSBOX_SCREEN_WINDOW;
    assert(!db_policy(&window,7,3) && !exclusive_foreground);
    puts("PASS G17 DOS program properties and window controls"); return 0;
}
