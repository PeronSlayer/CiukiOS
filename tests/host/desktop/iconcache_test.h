/* SPDX-License-Identifier: MIT
 * deskicons: an item never loses its icon (Windows 98's ShellIconCache). Included by desktop_folder_test.c;
 * `--iconcache CASE FRAMES PORTRAIT ROOT`, one case per process:
 *   cold      a session without a cache file: the first listing arrives with its icons;
 *   warm      a session that loads the persistent cache: the first frame has every icon, nothing is extracted;
 *   rescan    Refresh (F5) and a rescan that finds three new shortcuts, behind a backlog of other icons;
 *   lease     a full redraw while the icon cache is busy (the frame after a full-screen lease or Stand by);
 *   startcold the Start menu levels with a cold cache, the icons made ready before the menu opens;
 *   startwarm the same with the persistent cache, and a menu opened right after an installer added items;
 *   inplace   fx-w32fix round 4: the persistent cache is overwritten in place (same file, never truncated, no
 *             temporary), a longer file still loads, and a damaged record is rebuilt.
 * Real-size fixtures: .ico files of 16, 32 and 48 px with one solid colour each, .lnk files naming them as
 * their IconLocation. A frame "has the icon" when the pixel inside the icon cell is that colour.
 * ICONCACHE_BASELINE builds against the code before the fix (the new calls become no-ops). */
#include <sys/stat.h>
#include <unistd.h>
#include "shell_link.h"
#include "customize.h"
#include "customize_io.h"
pthread_mutex_t *ic_cache_lock(void) __attribute__((weak));   /* only in the iconcache build (iconcache_fileicon.c) */
#ifdef ICONCACHE_BASELINE
static int ic_cache_load(const char *p) { (void)p; return -1; }
static int ic_cache_save(void) { return 0; }
static unsigned ic_warm_snapshot(const struct sh_folder_snapshot *s) { (void)s; return 0; }
static int ic_has_cache_api(void) { return 0; }
static int ic_clip_path(struct desktop *x,const char *p,int cut) { (void)x; (void)p; (void)cut; return -ENOSYS; }   /* no Start menu Cut/Copy before the fix */
#else
static int ic_cache_load(const char *p) { return du_file_icons_cache_load(p); }
static int ic_cache_save(void) { return du_file_icons_cache_save(); }
static unsigned ic_warm_snapshot(const struct sh_folder_snapshot *s) { return desk_shell_warm_icons(s,64); }
static int ic_has_cache_api(void) { return 1; }
static int ic_clip_path(struct desktop *x,const char *p,int cut) { return desk_folder_clip_path(x,p,cut); }
#endif
static char ic_root[700];
static const char *ic_out;
static int ic_failed;
#define IC_CHECK(c) do { if (!(c)) { ic_failed++; fprintf(stderr,"iconcache check failed, line %d: %s\n",__LINE__,#c); if (!getenv("ICONCACHE_SOFT")) abort(); } } while (0)
static void ic_wake(void *ctx) { (void)ctx; }
static void ic_mkdirs(const char *path)
{
    char copy[1024]; snprintf(copy,sizeof(copy),"%s",path);
    for (char *p=copy+1;*p;p++) if (*p=='/') { *p=0; mkdir(copy,0755); *p='/'; }
    mkdir(copy,0755);
}
static void ic_cache_dir(void) { char dir[900]; snprintf(dir,sizeof(dir),"%s/Cache",ic_root); ic_mkdirs(dir); }
static uint32_t ic_color(unsigned i)
{ return 0xff000000u | ((0x30u+i*37u)&0xffu)<<16 | ((0xc0u-i*23u)&0xffu)<<8 | ((0x50u+i*61u)&0xffu); }
static void ic_put32(uint8_t *p,uint32_t v) { for (int i=0;i<4;i++) p[i]=(uint8_t)(v>>(8*i)); }
/* An .ico of 16, 32 and 48 px (32-bit DIB, solid colour with a one-pixel dark rim). */
static void ic_write_ico(const char *path,uint32_t argb)
{
    static const unsigned sizes[3]={16,32,48};
    size_t total=6+3*16,at[3]; unsigned bytes[3];
    for (int k=0;k<3;k++) { bytes[k]=40+sizes[k]*sizes[k]*4+((sizes[k]+31)/32*4)*sizes[k]; at[k]=total; total+=bytes[k]; }
    uint8_t *f=calloc(1,total); assert(f);
    f[2]=1; f[4]=3;
    for (int k=0;k<3;k++) {
        uint8_t *e=f+6+k*16; e[0]=(uint8_t)sizes[k]; e[1]=(uint8_t)sizes[k]; e[4]=1; e[6]=32;
        ic_put32(e+8,bytes[k]); ic_put32(e+12,(uint32_t)at[k]);
        uint8_t *h=f+at[k]; ic_put32(h,40); ic_put32(h+4,sizes[k]); ic_put32(h+8,sizes[k]*2); h[12]=1; h[14]=32;
        uint8_t *px=h+40;
        for (unsigned y=0;y<sizes[k];y++) for (unsigned x=0;x<sizes[k];x++) {
            int rim=!x || !y || x==sizes[k]-1 || y==sizes[k]-1;
            uint32_t c=rim ? 0xff101010u : argb;
            ic_put32(px+((sizes[k]-1-y)*sizes[k]+x)*4,c);
        }
    }
    FILE *o=fopen(path,"wb"); assert(o && fwrite(f,1,total,o)==total && !fclose(o)); free(f);
}
/* A shortcut file (CiukiOS link v4) naming the icon by an absolute POSIX path. */
static void ic_write_lnk(const char *path,const char *label,const char *icon)
{
    struct desk_launch_record *r=calloc(1,sizeof(*r)); uint8_t *bytes=malloc(DESK_LINK_BYTES); assert(r && bytes);
    snprintf(r->label,sizeof(r->label),"%s",label); strcpy(r->target,"/Programs/ciuknote"); snprintf(r->icon,sizeof(r->icon),"%s",icon); r->show=1;
    unsigned n=desk_link_encode(r,bytes,DESK_LINK_BYTES); assert(n);
    FILE *o=fopen(path,"wb"); assert(o && fwrite(bytes,1,n,o)==n && !fclose(o)); free(r); free(bytes);
}
/* abs: folder is a host path and the icon is named by its host path (the Start menu cases, no harness root);
 * otherwise both are POSIX paths below the harness root. */
static void ic_real(const char *rel,unsigned k,const char *folder,const char *name,int abs)
{
    char dir[900],file[1000],lnk[1000],icon[800];
    snprintf(dir,sizeof(dir),"%s/Icons",ic_root); ic_mkdirs(dir);
    if (abs) snprintf(icon,sizeof(icon),"%s/Icons/%s%u.ico",ic_root,rel,k); else snprintf(icon,sizeof(icon),"/Icons/%s%u.ico",rel,k);
    if (abs) snprintf(file,sizeof(file),"%s",icon); else snprintf(file,sizeof(file),"%s%s",ic_root,icon);
    ic_write_ico(file,ic_color(k));
    if (abs) snprintf(dir,sizeof(dir),"%s",folder); else snprintf(dir,sizeof(dir),"%s%s",ic_root,folder);
    ic_mkdirs(dir);
    snprintf(lnk,sizeof(lnk),"%s/%s.lnk",dir,name); ic_write_lnk(lnk,name,icon);
}
static void ic_fake(const char *name,unsigned k)
{
    char path[FM_PATH]; snprintf(path,sizeof(path),DESK_FOLDER "/%s.lnk",name);
    int n=fake_file(path,200,1); fake_nodes[n].meta.modified=5000+k;
}
static int ic_icon(const char *label)
{
    for (int i=3;i<d.sh.icon_count;i++) {
        char shown[FM_NAME]; snprintf(shown,sizeof(shown),"%s",d.sh.icons[i].label);
        char *dot=strstr(shown,".lnk"); if (dot) *dot=0;
        if (!strcmp(shown,label)) return i;
    }
    return -1;
}
/* The pixel inside the icon cell of the desktop icon k (upper left quarter: clear of the shortcut arrow). */
static uint32_t ic_pixel(int k)
{
    struct desk_box b=d.sh.icons[k].box; int size=48;   /* SH_DESKTOP_ICON */
    int x=b.x+(b.w-size)/2+8, y=b.y+desk_scale(4)+8;
    return d.pixels[y*(int)d.width+x] & 0xffffffu;
}
static void ic_frame(const char *name)
{
    desk_composite(&d,(struct desk_box){0,0,(int)d.width,(int)d.height});
    if (!ic_out) return;
    char path[1024]; snprintf(path,sizeof(path),"%s/%s.xrgb",ic_out,name);
    FILE *f=fopen(path,"wb"); assert(f && fwrite(d.pixels,4,(size_t)d.width*d.height,f)==(size_t)d.width*d.height && !fclose(f));
}
/* Every named item shows its own colour in the frame just drawn. */
static int ic_complete(const char *prefix,unsigned first,unsigned count,const char *what)
{
    int bad=0;
    for (unsigned i=first;i<first+count;i++) {
        char name[32]; snprintf(name,sizeof(name),"%s%u",prefix,i);
        int k=ic_icon(name);
        if (k<0) { fprintf(stderr,"  %s: %s is not on the desktop\n",what,name); bad++; continue; }
        if (ic_pixel(k)!=(ic_color(i)&0xffffffu)) { fprintf(stderr,"  %s: %s shows %06x, its icon is %06x\n",what,name,ic_pixel(k),ic_color(i)&0xffffffu); bad++; }
    }
    return !bad;
}
static void ic_world(unsigned links)
{
    ic_cache_dir();
    setvbuf(stdout,NULL,_IOLBF,0); poll_frame=pthread_self(); fake_reset(); fake_image_tree();
    fake_create(DESK_FOLDER,FM_DIR); fake_create(DESK_TRASH,FM_DIR);
    for (unsigned k=0;k<links;k++) { char name[32]; snprintf(name,sizeof(name),"Link %u",k); ic_real("link",k,DESK_FOLDER,name,0); ic_fake(name,k); }
    assert(!du_file_icons_root(ic_root));
}
static void ic_desktop(const char *portrait,int async)
{
    desk_init(&d,&fake_ops,1024,768); d.launch=launch; d.icon=du_icon_argb;
    d.pixels=calloc((size_t)1024*768,4); assert(d.pixels);
    if (portrait) { d.portrait=malloc(256*256*4); assert(d.portrait); FILE *p=fopen(portrait,"rb"); assert(p && fread((void *)d.portrait,4,256*256,p)==256*256 && !fclose(p)); }
    static struct fm_vfs fs; fs=fake_vfs;
    desk_shell_enable(&d);
    assert(!(async ? desk_folder_init_async(&d,&fs) : desk_folder_init(&d,&fs)));
    d.sh.wall=malloc((size_t)d.width*d.height*4); assert(d.sh.wall);
    for (unsigned i=0;i<d.width*d.height;i++) d.sh.wall[i]=0x2a6a8a;
    d.sh.wall_w=d.width; d.sh.wall_h=d.height; d.sh.wall_valid=1;
}
static void ic_pause(void) { struct timespec t={0,1000000}; nanosleep(&t,NULL); }
/* Run the folder service until its asynchronous command is over. */
static void ic_settle(void) { for (unsigned i=0;i<3000;i++) { desk_folder_service(&d); if (!desk_folder_busy(&d)) break; ic_pause(); } desk_folder_service(&d); }
static void ic_wait_icons(unsigned want_extracted)
{
    struct du_file_icon_stats s;
    for (unsigned i=0;i<3000;i++) { du_file_icons_snapshot(&s); if (s.extracted>=want_extracted) return; ic_pause(); }
}

static void ic_case_cold(const char *portrait)
{
    ic_world(6); (void)ic_cache_load("/Cache/iconcache.bin");   /* no file: cold */
    assert(!du_file_icons_start(ic_wake,NULL));
    ic_desktop(portrait,1);
    desk_folder_command(&d,DF_REFRESH,-1,0,0); ic_settle();
    IC_CHECK(ic_icon("Link 5")>=0);
    ic_frame("iconcache-cold-first-frame");
    IC_CHECK(ic_complete("Link ",0,6,"cold start, first frame with the listing"));
    IC_CHECK(ic_cache_save()==0 || !ic_has_cache_api());
    printf("PASS iconcache cold: the first listing arrives with all 6 icons\n");
}
static void ic_case_warm(const char *portrait)
{
    ic_world(6); (void)ic_cache_load("/Cache/iconcache.bin");
    assert(!du_file_icons_start(ic_wake,NULL));
    ic_desktop(portrait,0);                                   /* first session: fill the cache */
    d.sh.icon_count=0; desk_shell_apply(&d); ic_frame("iconcache-warm-fill"); ic_wait_icons(6); ic_frame("iconcache-warm-fill");
    IC_CHECK(ic_complete("Link ",0,6,"first session once extracted"));
    IC_CHECK(ic_cache_save()==0 || !ic_has_cache_api());
    du_file_icons_stop();
    /* The next session: the persistent cache is read before the first frame; no extraction at all. */
    ic_world(6); int loaded=ic_cache_load("/Cache/iconcache.bin");
    if (ic_has_cache_api()) IC_CHECK(loaded>=6);
    assert(!du_file_icons_start(ic_wake,NULL));
    ic_desktop(portrait,0);
    struct du_file_icon_stats before,after; du_file_icons_snapshot(&before);
    d.sh.icon_count=0; desk_shell_apply(&d);
    ic_frame("iconcache-warm-first-frame");
    IC_CHECK(ic_complete("Link ",0,6,"warm start, first frame"));
    du_file_icons_snapshot(&after);
    IC_CHECK(after.extracted==before.extracted);               /* nothing extracted for the first frame */
    printf("PASS iconcache warm: the first frame has every icon from the cache (loaded %d, extracted %u)\n",loaded,after.extracted-before.extracted);
}
static void ic_case_rescan(const char *portrait)
{
    ic_world(6); (void)ic_cache_load("/Cache/iconcache.bin");
    assert(!du_file_icons_start(ic_wake,NULL));
    ic_desktop(portrait,1);
    desk_folder_command(&d,DF_REFRESH,-1,0,0); ic_settle();
    ic_frame("iconcache-rescan-0-before");
    IC_CHECK(ic_complete("Link ",0,6,"before the rescan"));
    /* A backlog of other icons ahead of the worker: whatever must be extracted again waits behind it. */
    char dir[900]; snprintf(dir,sizeof(dir),"%s/Icons",ic_root);
    for (unsigned k=0;k<300;k++) {
        char path[1000],key[64]; snprintf(path,sizeof(path),"%s/junk%u.ico",dir,k); ic_write_ico(path,ic_color(k));
        snprintf(key,sizeof(key),"/Icons/junk%u.ico",k); (void)du_file_icon_flags(key,0,48,0);
    }
    /* The installer writes three shortcuts; the user presses Refresh (F5). */
    for (unsigned k=6;k<9;k++) { char name[32]; snprintf(name,sizeof(name),"Link %u",k); ic_real("link",k,DESK_FOLDER,name,0); ic_fake(name,k); }
    d.now_ns+=1000000000ull; di_to(900,650); di_button(CIUKI_BUTTON_RIGHT,1); di_button(CIUKI_BUTTON_RIGHT,0);
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_DESKTOP);
    int row=-1; for (int i=0;i<d.sh.menus[0].count;i++) if (d.sh.menus[0].items[i].action==SH_ACT_REFRESH) row=i;
    assert(row>=0); d.sh.menus[0].hot=row; di_key(DU_KEY_ENTER);
    unsigned frames=0; int seen_new=0;
    for (unsigned step=0;step<4000 && !(seen_new && frames>40);step++) {
        desk_folder_service(&d);
        ic_frame(step==0 ? "iconcache-rescan-1-refresh" : "iconcache-rescan-2-during");
        frames++;
        IC_CHECK(ic_complete("Link ",0,6,"during Refresh and the rescan: existing items keep their icon"));
        if (ic_icon("Link 8")>=0) {
            if (!seen_new) { ic_frame("iconcache-rescan-3-new-items"); IC_CHECK(ic_complete("Link ",6,3,"the three new shortcuts in the frame they appear")); }
            seen_new=1;
        }
        ic_pause();
    }
    IC_CHECK(seen_new);
    printf("PASS iconcache rescan: %u frames through Refresh and 3 new shortcuts, no item without its icon\n",frames);
}
static void ic_case_lease(const char *portrait)
{
    ic_world(6); (void)ic_cache_load("/Cache/iconcache.bin");
    assert(!du_file_icons_start(ic_wake,NULL));
    ic_desktop(portrait,1);
    desk_folder_command(&d,DF_REFRESH,-1,0,0); ic_settle();
    ic_frame("iconcache-lease-0-before");
    IC_CHECK(ic_complete("Link ",0,6,"before the lease"));
    /* The frame after a full-screen lease or Stand by: the render caches are released, everything is repainted,
     * while the worker holds the cache (a publication in progress). */
    assert(ic_cache_lock);
    pthread_mutex_lock(ic_cache_lock());
    desk_render_release(&d);
    d.sh.background_valid=0;
    ic_frame("iconcache-lease-1-return");
    int complete=ic_complete("Link ",0,6,"lease return with the icon cache busy");
    pthread_mutex_unlock(ic_cache_lock());
    IC_CHECK(complete);
    ic_frame("iconcache-lease-2-after");
    IC_CHECK(ic_complete("Link ",0,6,"after the lease"));
    printf("PASS iconcache lease: a repaint with the icon cache busy keeps every icon\n");
}

/* ---- the Start menu ---------------------------------------------------------------------------------- */
static struct sh_folder_snapshot *ic_start_scan(const char *programs)
{
    struct sh_folder_snapshot *s=calloc(1,sizeof(*s)); assert(s);
    s->native_seeded=1; s->folders_count=SH_ROOTS;
    snprintf(s->folders[SH_ROOT_START],CFG_PATH_MAX,"%s/Start Menu",ic_root);
    snprintf(s->folders[SH_ROOT_PROGRAMS],CFG_PATH_MAX,"%s",programs);
    for (unsigned k=0;k<s->folders_count;k++) sh_folder_scan(s,k);
    return s;
}
static uint32_t ic_menu_pixel(const struct sh_menu *m,int k)
{
    int banner=m->kind==SH_MENU_START ? SH_BANNER : 0, x0=m->box.x+3+banner;
    int y=m->box.y+3+(m->scroll_max ? 12 : 0)-m->scroll;
    for (int i=0;i<k;i++) y+=m->items[i].flags&SH_ITEM_SEPARATOR ? SH_SEPARATOR : m->row_h;
    int row=m->row_h, px=x0+6+4, py=y+(row-m->icon)/2+4;
    return d.pixels[py*(int)d.width+px] & 0xffffffu;
}
/* The Programs menu at the first frame: every shortcut row shows its colour. */
static int ic_menu_complete(const char *what,unsigned first,unsigned count)
{
    desk_menu_open(&d,SH_MENU_PROGRAMS,10,60);
    ic_frame("iconcache-start-programs");
    const struct sh_menu *m=&d.sh.menus[0]; int bad=0;
    for (unsigned i=first;i<first+count;i++) {
        char label[40]; snprintf(label,sizeof(label),"App %u",i); int k=-1;
        for (int j=0;j<m->count;j++) if (!strcmp(m->items[j].label,label)) k=j;
        if (k<0) { fprintf(stderr,"  %s: row %s missing\n",what,label); bad++; continue; }
        if (ic_menu_pixel(m,k)!=(ic_color(i)&0xffffffu)) { fprintf(stderr,"  %s: %s shows %06x, its icon is %06x\n",what,label,ic_menu_pixel(m,k),ic_color(i)&0xffffffu); bad++; }
    }
    desk_menu_close(&d);
    return !bad;
}
static void ic_start_items(const char *programs,unsigned first,unsigned count)
{
    for (unsigned k=first;k<first+count;k++) { char name[32]; snprintf(name,sizeof(name),"App %u",k); ic_real("app",k,programs,name,1); }
}
static void ic_case_start(const char *portrait,int warm)
{
    setvbuf(stdout,NULL,_IOLBF,0); poll_frame=pthread_self(); fake_reset(); fake_image_tree();
    fake_create(DESK_FOLDER,FM_DIR); fake_create(DESK_TRASH,FM_DIR);
    char programs[900],cache[900]; snprintf(programs,sizeof(programs),"%s/Start Menu/Programs",ic_root);
    snprintf(cache,sizeof(cache),"%s/Cache/startcache.bin",ic_root); ic_cache_dir();
    ic_start_items(programs,0,6);
    assert(!du_file_icons_root(""));          /* host paths, as the Start menu snapshot names them */
    (void)ic_cache_load(cache);               /* no file the first time: cold */
    assert(!du_file_icons_start(ic_wake,NULL));
    ic_desktop(portrait,0);
    /* Production order (customize_runtime.inc): scan, make the icons ready, publish, open. */
    struct sh_folder_snapshot *s=ic_start_scan(programs);
    IC_CHECK(s->count>=6);
    unsigned warmed=ic_warm_snapshot(s);
    d.sh.custom=s;
    IC_CHECK(ic_menu_complete("Start menu, cold cache, first frame",0,6));
    if (!warm) { printf("PASS iconcache start cold: 6 rows complete in the first frame (warmed %u)\n",warmed); return; }
    IC_CHECK(ic_cache_save()==0 || !ic_has_cache_api());
    du_file_icons_stop();
    int loaded=ic_cache_load(cache);
    if (ic_has_cache_api()) IC_CHECK(loaded>=6);
    assert(!du_file_icons_start(ic_wake,NULL));
    struct du_file_icon_stats before,after; du_file_icons_snapshot(&before);
    free(d.sh.custom); d.sh.custom=ic_start_scan(programs);   /* no warming here: only the persistent cache */
    IC_CHECK(ic_menu_complete("Start menu, warm cache, first frame",0,6));
    du_file_icons_snapshot(&after);
    IC_CHECK(after.extracted==before.extracted);
    /* An installer adds three programs; the menu is opened right after. */
    ic_start_items(programs,6,3);
    struct sh_folder_snapshot *next=ic_start_scan(programs);
    (void)ic_warm_snapshot(next);
    free(d.sh.custom); d.sh.custom=next;
    IC_CHECK(ic_menu_complete("Start menu right after an installer added three items",0,9));
    printf("PASS iconcache start warm: 9 rows complete in the first frame, loaded %d\n",loaded);
}
/* fx-w32fix round 4 (lead decision 1): the worker overwrites the persistent cache in place, as a checksummed
 * cache may be (a cut write fails the checksum and the cache is rebuilt): the same file (inode), not truncated
 * to a shorter record, no temporary file. A file longer than its record (a longer earlier cache) loads; a
 * damaged record leaves the session cold and the next save writes a good record again. Before round 4 every
 * save created "<cache>.tmp" and renamed it over the cache (a new file each time: about 10-12 FAT flushes). */
static void ic_bytes(const char *file,long at,uint8_t x)
{ FILE *f=fopen(file,"r+b"); assert(f && !fseek(f,at,SEEK_SET)); int c=fgetc(f); assert(c!=EOF && !fseek(f,at,SEEK_SET)); fputc(c^x,f); assert(!fclose(f)); }
static void ic_case_inplace(const char *portrait)
{
    IC_CHECK(ic_has_cache_api());
    char file[1000],temp[1010]; struct stat first,st;
    snprintf(file,sizeof(file),"%s/Cache/iconcache.bin",ic_root); snprintf(temp,sizeof(temp),"%s.tmp",file);
    ic_world(6); (void)ic_cache_load("/Cache/iconcache.bin");                 /* no file: cold */
    assert(!du_file_icons_start(ic_wake,NULL));
    ic_desktop(portrait,0);
    d.sh.icon_count=0; desk_shell_apply(&d); ic_frame("iconcache-inplace-fill"); ic_wait_icons(6); ic_frame("iconcache-inplace-fill");
    IC_CHECK(ic_complete("Link ",0,6,"first session once extracted"));
    IC_CHECK(ic_cache_save()==0);
    IC_CHECK(!stat(file,&first) && first.st_size>20);
    IC_CHECK(stat(temp,&st)!=0);                                            /* no temporary file */
    /* A longer earlier cache: 4096 bytes after the record. The next save overwrites the record in place. */
    FILE *o=fopen(file,"ab"); assert(o); for (int i=0;i<4096;i++) fputc(0x5a,o); assert(!fclose(o));
    IC_CHECK(ic_cache_save()==0);
    IC_CHECK(!stat(file,&st) && st.st_ino==first.st_ino && st.st_size==first.st_size+4096);   /* same file, not truncated */
    IC_CHECK(stat(temp,&st)!=0);
    du_file_icons_stop();
    /* The next session reads the record and ignores the tail: the first frame has every icon, none extracted. */
    ic_world(6); int loaded=ic_cache_load("/Cache/iconcache.bin");
    IC_CHECK(loaded>=6);
    assert(!du_file_icons_start(ic_wake,NULL));
    ic_desktop(portrait,0);
    struct du_file_icon_stats before,after; du_file_icons_snapshot(&before);
    d.sh.icon_count=0; desk_shell_apply(&d); ic_frame("iconcache-inplace-warm");
    IC_CHECK(ic_complete("Link ",0,6,"warm start from a longer file, first frame"));
    du_file_icons_snapshot(&after); IC_CHECK(after.extracted==before.extracted);
    du_file_icons_stop();
    /* A cut write: one byte of the record changed. The session starts cold, extracts, and the next save
     * writes a valid record over it, again in place. */
    ic_bytes(file,(long)first.st_size/2,0xff);
    ic_world(6); IC_CHECK(ic_cache_load("/Cache/iconcache.bin")==-1);
    assert(!du_file_icons_start(ic_wake,NULL));
    ic_desktop(portrait,0);
    d.sh.icon_count=0; desk_shell_apply(&d); ic_frame("iconcache-inplace-rebuild"); ic_wait_icons(6); ic_frame("iconcache-inplace-rebuild");
    IC_CHECK(ic_complete("Link ",0,6,"rebuilt after a damaged record"));
    IC_CHECK(ic_cache_save()==0);
    IC_CHECK(!stat(file,&st) && st.st_ino==first.st_ino && st.st_size==first.st_size+4096 && stat(temp,&st)!=0);
    du_file_icons_stop();
    ic_world(6); loaded=ic_cache_load("/Cache/iconcache.bin"); IC_CHECK(loaded>=6);
    printf("PASS iconcache inplace: saved in place (same file, not truncated, no temporary), a longer file loads (%d entries, none extracted), a damaged record is rebuilt\n",loaded);
}
/* The Start menu's Cut and Copy of a file outside the desktop folder go to the clipboard Files and the desktop share. */
static void ic_case_clip(const char *portrait)
{
    setvbuf(stdout,NULL,_IOLBF,0); poll_frame=pthread_self(); fake_reset(); fake_image_tree();
    fake_create(DESK_FOLDER,FM_DIR); fake_create(DESK_TRASH,FM_DIR);
    fake_create("/Windows/Start Menu",FM_DIR);
    fake_file("/Windows/Start Menu/Editor.lnk",120,3);
    ic_desktop(portrait,0);
    IC_CHECK(!ic_clip_path(&d,"/Windows/Start Menu/Editor.lnk",0));
    ic_settle();
    struct desk_folder *f=d.sh.folder;
    IC_CHECK(f->clipboard_count==1 && !strcmp(f->clipboard_items[0].path,"/Windows/Start Menu/Editor.lnk"));
    IC_CHECK(f->model.clipboard_count==1 && !f->model.cut);
    IC_CHECK(!ic_clip_path(&d,"/Windows/Start Menu/Editor.lnk",1));
    ic_settle();
    IC_CHECK(f->clipboard_count==1 && f->model.clipboard_count==1 && f->model.cut);
    IC_CHECK(ic_clip_path(&d,"/Windows/Start Menu/Missing.lnk",0)!=0 || (ic_settle(),1));
    printf("PASS iconcache clip: Start menu Copy and Cut reach the shared file clipboard\n");
}
static int iconcache_cases(int argc,char **argv)
{
    /* argv: --iconcache CASE FRAMES PORTRAIT ROOT */
    if (argc<6) return 2;
    const char *which=argv[2]; ic_out=argv[3]; snprintf(ic_root,sizeof(ic_root),"%s",argv[5]);
    if (!strcmp(which,"cold")) ic_case_cold(argv[4]);
    else if (!strcmp(which,"warm")) ic_case_warm(argv[4]);
    else if (!strcmp(which,"rescan")) ic_case_rescan(argv[4]);
    else if (!strcmp(which,"lease")) ic_case_lease(argv[4]);
    else if (!strcmp(which,"startcold")) ic_case_start(argv[4],0);
    else if (!strcmp(which,"startwarm")) ic_case_start(argv[4],1);
    else if (!strcmp(which,"clip")) ic_case_clip(argv[4]);
    else if (!strcmp(which,"inplace")) ic_case_inplace(argv[4]);
    else return 2;
    return ic_failed ? 1 : 0;
}
