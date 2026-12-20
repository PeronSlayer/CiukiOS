/* SPDX-License-Identifier: MIT
 * Production shell input replay with an injectable FAT-like tree. */
#include "fake.h"
#include "../../../apps/files/link_recovery.h"
#define fake_reset fake_tree_reset
#include "fake_vfs.h"
#undef fake_reset
#include "../../../apps/libdeskui/deskui.h"
#include "../../../apps/files/transfer_ui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
static pthread_mutex_t poll_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t poll_changed=PTHREAD_COND_INITIALIZER;
static int poll_hold, poll_entered, poll_release, poll_error;
static pthread_t poll_frame;
static int copy_hold, copy_entered, copy_release;
static int folder_read(void *ctx,int fd,void *out,unsigned n)
{
    if (n>DESK_LINK_BYTES+1) {
        assert(!pthread_equal(pthread_self(),poll_frame));
        pthread_mutex_lock(&poll_lock);
        if (copy_hold) {
            copy_entered=1; pthread_cond_broadcast(&poll_changed);
            while (!copy_release) pthread_cond_wait(&poll_changed,&poll_lock);
            copy_hold=0;
        }
        pthread_mutex_unlock(&poll_lock);
    }
    return fake_vfs.read(ctx,fd,out,n);
}
static int folder_list(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{
    int e=fake_vfs.list(ctx,path,flags,emit,arg);
    if (!strcmp(path,DESK_FOLDER) && flags==FM_LIST_NAMES_ONLY && !pthread_equal(pthread_self(),poll_frame)) {
        pthread_mutex_lock(&poll_lock);
        if (poll_hold) {
            poll_entered=1; pthread_cond_broadcast(&poll_changed);
            while (!poll_release) pthread_cond_wait(&poll_changed,&poll_lock);
            poll_hold=0;
        }
        if (poll_error) { e=-EIO; poll_error=0; }
        pthread_mutex_unlock(&poll_lock);
    }
    return e;
}
static void poll_folder(struct desktop *desk)
{
    desk_folder_service(desk);
    for (unsigned i=0;desk_folder_busy(desk);i++) {
        assert(i<3000); struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
        desk_folder_service(desk);
    }
    desk_folder_service(desk); /* consume a completion published after the last service */
}
static struct desktop d;
static const char *out;
static char launched[FM_PATH], program[32];
static int launch(struct desktop *desktop, const struct desk_program *p)
{ strcpy(program,p->name); snprintf(launched,sizeof(launched),"%s",desktop->launch_arg ? desktop->launch_arg : ""); return 100; }
static void key(int code) { desk_shell_key(&d,code,1); desk_shell_key(&d,code,0); }
static void capture(const char *name)
{
    if (!strncmp(name,"desktop-",8) || !strncmp(name,"g19-",4)) desk_composite(&d,(struct desk_box){0,0,1024,768});
    else desk_shell_background(&d,(struct desk_box){0,0,1024,768});
    desk_shell_topbar(&d,(struct desk_box){0,0,1024,768});
    desk_shell_overlay(&d,(struct desk_box){0,0,1024,768});
    char path[1024]; snprintf(path,sizeof(path),"%s/%s.xrgb",out,name);
    FILE *f=fopen(path,"wb"); assert(f && fwrite(d.pixels,4,1024*768,f)==1024*768 && !fclose(f));
}
/* A cached repaint must match a fresh wallpaper/icon render, including
 * live rename text and icons moved by the actual input path. */
static void cache_equivalent(void)
{
    size_t bytes=(size_t)d.width*d.height*4;
    uint32_t *cached=malloc(bytes); assert(cached);
    struct desk_box full={0,0,(int)d.width,(int)d.height};
    desk_shell_background(&d,full); memcpy(cached,d.pixels,bytes);
    d.sh.background_valid=0; desk_shell_background(&d,full);
    assert(!memcmp(cached,d.pixels,bytes)); free(cached);
}
static void command(int command, int index)
{ d.sh.folder->command=command; d.sh.folder->index=index; desk_folder_service(&d); }
static int named(const char *name)
{ for (int i=3;i<d.sh.icon_count;i++) if (!strcmp(d.sh.icons[i].label,name)) return i; return -1; }
static void settle(void)
{
    for (unsigned i=0;d.sh.folder->busy;i++) {
        assert(i<5000); d.now_ns+=1000000; desk_folder_service(&d);
        struct timespec t={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&t,NULL);
    }
}
#include "folder_transfer_test.h"
static void close_message(void)
{ for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].internal) desk_drop_client(&d,i); }
/* G2: the Recycle Bin. A Delete asks first (Windows 98 wording); Enter answers Yes. */
static void confirm(void) { assert(d.sh.confirm); key(DU_KEY_ENTER); assert(!d.sh.confirm); }
static void delete_command(int index) { command(DF_DELETE,index); confirm(); settle(); }
static int in_bin(const char *original)
{
    struct fm_model *m=calloc(1,sizeof(*m)); assert(m); fm_init(m,&fake_vfs);
    assert(!fm_navigate(m,FM_RECYCLE)); int found=0; char name[FM_NAME];
    for (unsigned i=0;i<m->count;i++) { rb_item_name(rb_entry_item(m,&m->entries[i]),name); found+=!strcmp(name,original); }
    fm_destroy(m); free(m); return found;
}
/* fx-w98audit: an installed program's shortcut kept outside the Desktop
 * folder (the cached link snapshot) has Delete in its menu and on the Del key;
 * it goes to the Recycle Bin after the usual question, like any file. */
/* The desktop's clipboard store query (clipboard.c is not linked here): -1 unknown. */
static int w98audit_clip=-1;
int desk_clip_has_format(struct desktop *desk, unsigned format)
{ (void)desk; assert(format==DESK_CF_HDROP); return w98audit_clip; }
static int w98audit_links(struct desktop *desk, struct desk_link_entry *out, unsigned cap)
{
    (void)desk; assert(cap>=1);
    if (fake_lookup("/Documents/Shared/Vendor Tool.lnk")<0) return 0;
    memset(out,0,sizeof(*out));
    strcpy(out->launch.label,"Vendor Tool"); strcpy(out->launch.target,"/Programs/files"); out->launch.show=1;
    strcpy(out->source,"/Documents/Shared/Vendor Tool.lnk"); out->desktop=1;
    return 1;
}
static int w98audit_link_icon(void)
{ for (int i=3;i<d.sh.icon_count;i++) if (d.sh.icons[i].action==SH_ACT_WIN32_LINK) return i; return -1; }
static int menu_actions(const struct sh_menu *m,int action)
{ int n=0; for (int k=0;k<m->count;k++) n+=m->items[k].action==action; return n; }
static void w98audit_installed_link_case(void)
{
    fake_create("/Documents/Shared",FM_DIR); fake_file("/Documents/Shared/Vendor Tool.lnk",40,3);
    if (d.sh.levels) desk_menu_close(&d);
    d.v3_links_list=w98audit_links; d.v3_links_next=0; desk_links_refresh(&d);
    int icon=w98audit_link_icon(); assert(icon>=3 && d.v3_link_count==1);
    d.sh.menu_owner=icon; desk_menu_open(&d,SH_MENU_ICON,450,200);
    int del=-1; for (int i=0;i<d.sh.menus[0].count;i++) if (d.sh.menus[0].items[i].action==SH_ACT_LINK_DELETE) del=i;
    assert(del>=0 && d.sh.menus[0].items[del].arg==0 && !strcmp(d.sh.menus[0].items[del].label,"Delete"));
    d.sh.menus[0].hot=del; key(DU_KEY_ENTER);
    assert(d.sh.confirm==SH_CONFIRM_DELETE); key(DU_KEY_ESC); assert(!d.sh.confirm);   /* No keeps it */
    assert(fake_lookup("/Documents/Shared/Vendor Tool.lnk")>=0);
    /* Del on the selected icon: the same question; Yes sends it to the bin. */
    for (int i=0;i<d.sh.icon_count;i++) d.sh.icons[i].selected=0;
    d.sh.icon_selected=icon; d.sh.icons[icon].selected=1; desk_focus(&d,-1);
    key(DU_KEY_DELETE); confirm(); settle();
    assert(fake_lookup("/Documents/Shared/Vendor Tool.lnk")<0 && in_bin("Vendor Tool.lnk"));
    d.v3_links_next=0; desk_links_refresh(&d); assert(w98audit_link_icon()<0 && !d.v3_link_count);
    /* Undo follows the shared Undo stack (the delete recorded a step); Paste
     * follows CF_HDROP on the desktop's clipboard store. */
    d.now_ns+=2000000000ull; poll_folder(&d); d.now_ns+=2000000000ull; poll_folder(&d);
    assert(d.sh.folder->undo_state==1);
    w98audit_clip=0; desk_menu_open(&d,SH_MENU_DESKTOP,300,300);
    int paste=-1,undo=-1;
    for (int i=0;i<d.sh.menus[0].count;i++) {
        if (d.sh.menus[0].items[i].action==SH_ACT_FILE && d.sh.menus[0].items[i].arg==DF_PASTE) paste=i;
        if (d.sh.menus[0].items[i].action==SH_ACT_FILE && d.sh.menus[0].items[i].arg==DF_UNDO) undo=i;
    }
    assert(paste>=0 && undo>=0 && (d.sh.menus[0].items[paste].flags&SH_ITEM_DISABLED) && (d.sh.menus[0].items[paste+1].flags&SH_ITEM_DISABLED));
    assert(!(d.sh.menus[0].items[undo].flags&SH_ITEM_DISABLED)); desk_menu_close(&d);
    assert(!fake_vfs.unlink(NULL,FM_UNDO_FILE));
    d.now_ns+=2000000000ull; poll_folder(&d); d.now_ns+=2000000000ull; poll_folder(&d);
    assert(d.sh.folder->undo_state==0);
    w98audit_clip=1; desk_menu_open(&d,SH_MENU_DESKTOP,300,300);
    assert(!(d.sh.menus[0].items[paste].flags&SH_ITEM_DISABLED) && (d.sh.menus[0].items[undo].flags&SH_ITEM_DISABLED)); desk_menu_close(&d);
    w98audit_clip=-1;
    /* The Start menu's installed shortcut item offers Delete; a persisted synthetic source does not. */
    struct desk_link_entry *saved=d.v3_links; unsigned saved_count=d.v3_link_count;
    static struct desk_link_entry items[2];
    memset(items,0,sizeof(items)); strcpy(items[0].source,"/Documents/Start Menu/Programs/App.lnk");
    strcpy(items[1].source,"/System/shell/game.lnk"); items[1].desktop=2;
    d.v3_links=items; d.v3_link_count=2;
    d.sh.menu_owner=0; desk_menu_open(&d,SH_MENU_LINK_ITEM,20,60);
    assert(menu_actions(&d.sh.menus[0],SH_ACT_LINK_DELETE)==1 && menu_actions(&d.sh.menus[0],SH_ACT_START_SHORTCUT)==1); desk_menu_close(&d);
    d.sh.menu_owner=1; desk_menu_open(&d,SH_MENU_LINK_ITEM,20,60);
    assert(!menu_actions(&d.sh.menus[0],SH_ACT_LINK_DELETE)); desk_menu_close(&d);   /* deskicons: Send To and Create Shortcut remain */
    d.v3_links=saved; d.v3_link_count=saved_count; d.v3_links_list=NULL;
    puts("PASS fx-w98audit installed shortcuts: Delete in the desktop icon and Start menu item menus, Del key, Recycle Bin question; desktop Undo follows the Undo stack, Paste follows CF_HDROP");
}
#include "desktop_dnd_test.h"
#include "desktop_recycle_test.h"
#include "desktop_g19_test.h"
#include "desktop_arrange_test.h"
#include "deskstall_test.h"
#include "deskicons_test.h"
#include "iconcache_test.h"
#include "renameedit_test.h"
#include "deskitems_test.h"
#include "cxdeskicons_test.h"
static void w98audit_installed_link_case(void);
/* ---- fx-bigfolders: a Desktop folder of 10,000 items over the host file system (the fake tree holds 160 nodes).
 * Before, the desktop's poll stopped at 4,096 entries (-E2BIG), the icons at FM_ENTRIES + 4 + DESK_LINKS and each icon
 * was a 1.86 KB record; now every item is an icon and a file added among them is found by the next poll. */
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#define BIG_DESKTOP 10000u
static char big_root[512];
static int big_path(const char *path, char *out) { return snprintf(out, FM_PATH + 512, "%s%s", big_root, path) >= FM_PATH + 512 ? -ENAMETOOLONG : 0; }
static void big_meta(const struct stat *st, struct fm_meta *m)
{ memset(m, 0, sizeof(*m)); m->type = S_ISDIR(st->st_mode) ? FM_DIR : FM_FILE; m->size = (uint64_t)st->st_size; m->modified = st->st_mtime; m->ino = st->st_ino; m->mode = st->st_mode; }
static int bv_list(void *ctx, const char *path, unsigned flags, fm_emit emit, void *arg)
{
    (void)ctx; (void)flags; char p[FM_PATH + 512], full[FM_PATH + 1024]; int r = big_path(path, p); if (r) return r;
    DIR *dir = opendir(p); if (!dir) return -errno;
    struct dirent *e;
    while (!r && (e = readdir(dir))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        struct stat st; snprintf(full, sizeof(full), "%s/%s", p, e->d_name); if (stat(full, &st)) continue;
        struct fm_meta m; big_meta(&st, &m); r = emit(e->d_name, &m, arg);
    }
    closedir(dir); return r;
}
static int bv_stat(void *ctx, const char *path, struct fm_meta *m)
{ (void)ctx; char p[FM_PATH + 512]; struct stat st; if (big_path(path, p)) return -ENAMETOOLONG; if (stat(p, &st)) return -errno; big_meta(&st, m); return 0; }
static int bv_mkdir(void *ctx, const char *path) { (void)ctx; char p[FM_PATH + 512]; if (big_path(path, p)) return -ENAMETOOLONG; return mkdir(p, 0755) ? -errno : 0; }
static int bv_rename(void *ctx, const char *a, const char *b)
{ (void)ctx; char p[FM_PATH + 512], q[FM_PATH + 512]; if (big_path(a, p) || big_path(b, q)) return -ENAMETOOLONG; return rename(p, q) ? -errno : 0; }
static int bv_unlink(void *ctx, const char *path) { (void)ctx; char p[FM_PATH + 512]; if (big_path(path, p)) return -ENAMETOOLONG; return unlink(p) ? -errno : 0; }
static int bv_rmdir(void *ctx, const char *path) { (void)ctx; char p[FM_PATH + 512]; if (big_path(path, p)) return -ENAMETOOLONG; return rmdir(p) ? -errno : 0; }
static int bv_open(void *ctx, const char *path, int create)
{ (void)ctx; char p[FM_PATH + 512]; if (big_path(path, p)) return -ENAMETOOLONG; int fd = open(p, create ? O_WRONLY | O_CREAT | O_EXCL : O_RDONLY, 0644); return fd < 0 ? -errno : fd; }
static int bv_read(void *ctx, int fd, void *b, unsigned n) { (void)ctx; int r = (int)read(fd, b, n); return r < 0 ? -errno : r; }
static int bv_write(void *ctx, int fd, const void *b, unsigned n) { (void)ctx; int r = (int)write(fd, b, n); return r < 0 ? -errno : r; }
static int bv_sync(void *ctx, int fd) { (void)ctx; (void)fd; return 0; }
static int bv_close(void *ctx, int fd) { (void)ctx; return close(fd) ? -errno : 0; }
static void big_file(const char *guest)
{ char p[FM_PATH + 512]; assert(!big_path(guest, p)); int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644); assert(fd >= 0); assert(!close(fd)); }
static int big_icons(const char *prefix)
{ int n = 0; for (int i = 3; i < d.sh.icon_count; i++) n += !strncmp(d.sh.icons[i].label, prefix, strlen(prefix)); return n; }
static int bigdesktop_case(const char *dir)
{
    snprintf(big_root, sizeof(big_root), "%s/c", dir); assert(!mkdir(big_root, 0755));
    static const char *const dirs[] = {"/Documents", "/Documents/Desktop", "/Documents/Trash", "/Programs"};
    for (unsigned i = 0; i < sizeof(dirs) / sizeof(*dirs); i++) assert(!bv_mkdir(NULL, dirs[i]));
    for (unsigned i = 0; i < BIG_DESKTOP; i++) { char p[64]; snprintf(p, sizeof(p), DESK_FOLDER "/Photo %05u.jpg", i); big_file(p); }
    fake_reset(); desk_init(&d, &fake_ops, 1024, 768); d.launch = launch; d.icon = du_icon_argb;
    d.pixels = calloc(1024 * 768, 4); assert(d.pixels);
    struct fm_vfs fs = {NULL, bv_list, bv_stat, bv_mkdir, bv_rename, bv_unlink, bv_rmdir, bv_open, bv_read, bv_write, bv_sync, bv_close, NULL, NULL, NULL, NULL, NULL, .link_target = NULL};
    desk_shell_enable(&d); assert(!desk_folder_init(&d, &fs));
    int photos = big_icons("Photo ");
    if (photos != (int)BIG_DESKTOP) { fprintf(stderr, "desktop: %d photo icons, want %u (icons %d)\n", photos, BIG_DESKTOP, d.sh.icon_count); return 1; }
    /* the last of the 10,000 is an icon; a file added among them is found by the next poll */
    int pick = -1; for (int i = 3; i < d.sh.icon_count && pick < 0; i++) if (strstr(d.sh.icons[i].label, "Photo 09999")) pick = i;
    assert(pick >= 0);
    big_file(DESK_FOLDER "/Added.txt");
    for (unsigned k = 0; k < 3 && named("Added.txt") < 0 && named("Added") < 0; k++) { d.now_ns += 2000000000ull; poll_folder(&d); }
    if (named("Added.txt") < 0 && named("Added") < 0) { fprintf(stderr, "desktop: the added file was not found by the poll\n"); return 1; }
    assert(big_icons("Photo ") == (int)BIG_DESKTOP);
    /* every icon has a cell; the arrangement keeps them apart past the 4,096 cells of the old grid */
    int overlap = 0;
    for (int i = 3; i + 1 < d.sh.icon_count && !overlap; i++) {
        const struct desk_box *a = &d.sh.icons[i].box, *b = &d.sh.icons[i + 1].box;
        overlap = a->x == b->x && a->y == b->y;
    }
    assert(!overlap);
    printf("PASS fx-bigfolders desktop: %u items are %u icons, a file added among them is found by the poll, no two adjacent icons share a cell\n",
           BIG_DESKTOP + 1, BIG_DESKTOP + 1);
    /* fx-bigfolders round 2: the grid search (Line Up, drops, new icons) is not O(icons x cells): 10,000 cells wanted at one
     * point beside 10,001 icons are found at once, each free and distinct */
    {
        unsigned want = BIG_DESKTOP; int (*xy)[2] = calloc(want, sizeof(*xy)); assert(xy);
        for (unsigned k = 0; k < want; k++) { xy[k][0] = 8; xy[k][1] = 40; }
        struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
        desk_shell_icon_cells(&d, xy, want);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        double ms = (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
        for (unsigned k = 1; k < want; k++) assert(xy[k][0] != xy[k - 1][0] || xy[k][1] != xy[k - 1][1]);
        for (int i = 3; i < d.sh.icon_count; i += 997) for (unsigned k = 0; k < want; k += 13)
            assert(xy[k][0] != d.sh.icons[i].box.x + d.sh.icon_scroll || xy[k][1] != d.sh.icons[i].box.y);
        free(xy);
        printf("PASS fx-bigfolders round 2 desktop grid: %u free cells beside %d icons in %.1f ms (ASan host)\n", want, d.sh.icon_count, ms);
    }
    desk_folder_destroy(&d);
    return 0;
}
int main(int argc,char **argv)
{
    if(argc>=2 && !strcmp(argv[1],"--cxdeskicons")) { cxdeskicons_cases(argc>2 ? argv[2] : NULL,argc>3 ? argv[3] : NULL); return 0; }
    if (argc==3 && !strcmp(argv[1],"--bigdesktop")) return bigdesktop_case(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--captured")) { captured_producer_case(argv[2]); return 0; }
    if (argc==3 && !strcmp(argv[1],"--accepted")) { accepted_command_case(argv[2]); return 0; }
    if (argc==2 && !strcmp(argv[1],"--deferred-commands")) { deferred_command_cases(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--deferred-drag")) { deferred_drag_cases(); return 0; }
    if (argc==2 && !strcmp(argv[1],"--storage-stall")) { deskstall_cases(); return 0; }
    if (argc>=2 && !strcmp(argv[1],"--iconcache")) return iconcache_cases(argc,argv);
    if (argc>=2 && !strcmp(argv[1],"--renameedit")) { renameedit_cases(argc>2 ? argv[2] : NULL,argc>3 ? argv[3] : NULL); return re_failed && !re_soft; }
    if (argc>=2 && !strcmp(argv[1],"--deskitems")) { deskitems_cases(argc>2 ? argv[2] : NULL,argc>3 ? argv[3] : NULL); return 0; }
    if (argc>=2 && !strcmp(argv[1],"--deskicons")) { deskicons_cases(argc>2 ? argv[2] : NULL,argc>3 ? argv[3] : NULL); return di_failed && !di_soft; }
    setvbuf(stdout,NULL,_IOLBF,0); assert(argc==3); poll_frame=pthread_self(); out=argv[1]; fake_reset(); fake_image_tree();
    fake_create(DESK_FOLDER,FM_DIR); fake_create(DESK_TRASH,FM_DIR);
    fake_create(DESK_FOLDER "/Projects",FM_DIR); fake_file(DESK_FOLDER "/readme.txt",5,20);
    fake_file(DESK_FOLDER "/Scene.BMP",58,1);
    desk_init(&d,&fake_ops,1024,768); d.launch=launch; d.icon=du_icon_argb;
    uint8_t elf[84]={0x7f,'E','L','F',1,1,1}; /* register known programs directly, independent of ELF inspection */
    (void)elf;
    const char *names[]={"files","ciuknote","paint","viewer","quickview"};
    for (unsigned i=0;i<5;i++) { strcpy(d.programs[i].name,names[i]); snprintf(d.programs[i].path,sizeof(d.programs[i].path),"/Programs/%s",names[i]); } d.program_count=5;
    d.pixels=calloc(1024*768,4); assert(d.pixels);
    d.portrait=malloc(256*256*4); assert(d.portrait);
    FILE *p=fopen(argv[2],"rb"); assert(p && fread((void *)d.portrait,4,256*256,p)==256*256 && !fclose(p));
    struct fm_vfs fs=fake_vfs; fs.list=folder_list; fs.read=folder_read;
    desk_shell_enable(&d); assert(!desk_folder_init(&d,&fs));
    assert(d.sh.icon_count==7 && !strcmp(d.sh.icons[0].label,"My Computer") && !strcmp(d.sh.icons[1].label,"My Documents") && !strcmp(d.sh.icons[2].label,"Recycle Bin") && !strcmp(d.sh.icons[2].argument,"Recycle Bin"));
    assert(named("Pictures")<0);
    d.pictures_exists=1; desk_folder_changed(&d);
    int pictures=d.sh.icon_count-2;
    assert(d.sh.icon_count==8 && !strcmp(d.sh.icons[pictures].label,"Pictures"));
    assert(!strcmp(d.sh.icons[pictures].argument,"/Documents/Pictures"));
    d.sh.icon_selected=0; key(DU_KEY_F2); assert(d.sh.icon_editing==0);
    snprintf(d.sh.icon_edit,sizeof(d.sh.icon_edit),"My Computer"); key(DU_KEY_ENTER);
    assert(!strcmp(d.sh.icons[0].label,"My Computer"));
    static char icon_cfg[CFG_TEXT_MAX]; static struct ciuki_settings icon_parsed;
    size_t icon_cfg_n=cfg_format(&d.sh.cfg,icon_cfg,sizeof(icon_cfg)); assert(icon_cfg_n);
    cfg_defaults(&icon_parsed); assert(!cfg_parse(&icon_parsed,icon_cfg,icon_cfg_n));
    char renamed_system[64]; assert(cfg_icon_label(&icon_parsed,"/Computer",renamed_system,sizeof(renamed_system)) && !strcmp(renamed_system,"My Computer"));
    cfg_icon_label_forget(&d.sh.cfg,"/Computer"); d.sh.icon_count=0; desk_shell_apply(&d);
    d.sh.cfg.icon_sort=3; desk_folder_changed(&d);
    for (unsigned k=1;k<d.sh.folder->model.count;k++)
        assert(d.sh.folder->model.entries[k-1].meta.modified<=d.sh.folder->model.entries[k].meta.modified);
    assert(d.sh.icon_count==8); d.sh.cfg.icon_sort=0; desk_folder_changed(&d); pictures=d.sh.icon_count-2;
    d.sh.icon_selected=pictures; key(DU_KEY_F2); key(DU_KEY_DELETE);
    assert(d.sh.folder->editing<0 && d.sh.folder->command==DF_NONE);
    key(DU_KEY_ENTER); assert(!strcmp(program,"files") && !strcmp(launched,"/Documents/Pictures"));
    d.sh.menu_owner=pictures; desk_menu_open(&d,SH_MENU_ICON,500,200);
    /* fx-props: shortcut icons offer Find Target (Open, Find Target..., separator, Properties). */
    assert(d.sh.menus[0].count==4 && !strcmp(d.sh.menus[0].items[1].label,"Find Target...")); key(DU_KEY_ESC);
    assert(named("Projects")>=3 && named("readme.txt")>=3); capture("listing");
    /* Scripted New > Folder replay through real shell menu keyboard input. */
    d.mouse_x=300; d.mouse_y=220; assert(desk_shell_button(&d,CIUKI_BUTTON_RIGHT,1)); capture("new-menu");
    /* fx-area-shell: the Windows 98 menu has New after the separators; arrows skip separators and greyed items. */
    { int row=-1; for (int i=0;i<d.sh.menus[0].count;i++) if (d.sh.menus[0].items[i].action==SH_ACT_SUBMENU && d.sh.menus[0].items[i].arg==SH_MENU_NEW) row=i;
      assert(row>=0); for (unsigned k=0;k<16 && d.sh.menus[0].hot!=row;k++) key(DU_KEY_DOWN); assert(d.sh.menus[0].hot==row); }
    key(DU_KEY_ENTER); assert(d.sh.levels==2 && d.sh.menus[1].kind==SH_MENU_NEW);
    key(DU_KEY_ENTER); desk_folder_service(&d);
    assert(fake_lookup(DESK_FOLDER "/New Folder")>=0 && d.sh.folder->editing>=0); capture("new-folder"); key(DU_KEY_ESC);
    command(DF_FOLDER,-1); assert(fake_lookup(DESK_FOLDER "/New Folder (2)")>=0); key(DU_KEY_ESC);
    command(DF_TEXT,-1); assert(fake_lookup(DESK_FOLDER "/New Text Document.txt")>=0); key(DU_KEY_ESC);
    command(DF_TEXT,-1); assert(fake_lookup(DESK_FOLDER "/New Text Document (2).txt")>=0); key(DU_KEY_ESC);
    fake_short_io=1; command(DF_BITMAP,-1); fake_short_io=0;
    int bmp=fake_lookup(DESK_FOLDER "/New Bitmap Image.bmp"); assert(bmp>=0 && fake_nodes[bmp].meta.size==58 && !memcmp(fake_nodes[bmp].data,"BM",2)); key(DU_KEY_ESC);
    command(DF_BITMAP,-1); assert(fake_lookup(DESK_FOLDER "/New Bitmap Image (2).bmp")>=0); key(DU_KEY_ESC);
    command(DF_SHORTCUT,-1); assert(d.sh.folder->wizard==1 && fake_lookup(DESK_FOLDER "/New Shortcut.lnk")<0);
    strcpy(d.sh.folder->shortcut_target,"/Programs/files"); desk_folder_shortcut_action(&d,3);
    assert(d.sh.folder->wizard==2); strcpy(d.sh.folder->shortcut_name,"New Shortcut");
    desk_folder_shortcut_action(&d,3); desk_folder_service(&d);
    int shortcut_node=fake_lookup(DESK_FOLDER "/New Shortcut.lnk");
    assert(shortcut_node>=0 && !d.sh.folder->wizard);
    static struct desk_launch_record shortcut_record;
    assert(desk_link_decode(fake_nodes[shortcut_node].data,(unsigned)fake_nodes[shortcut_node].meta.size,&shortcut_record));
    assert(!strcmp(shortcut_record.label,"New Shortcut") && !strcmp(shortcut_record.target,"/Programs/files"));
    {
    /* fx-deskurgent: a shortcut never shows ".lnk" (Windows 98 NeverShowExt). The icon keeps the file name
     * (it keys the saved position and the rename) and draws the display form: its label pixels equal the
     * ones of a plain file with the same name minus ".lnk". */
    {
        fake_file(DESK_FOLDER "/New Shortcut",5,20); command(DF_REFRESH,-1); settle();
        int lnk=named("New Shortcut.lnk"), plain=named("New Shortcut");
        assert(lnk>=3 && plain>=3 && desk_shortcut_hides_extension("a.LNK") && !desk_shortcut_hides_extension(".lnk") && !desk_shortcut_hides_extension("a.lnks"));
        d.sh.icon_selected=-1; for (int k=0;k<d.sh.icon_count;k++) d.sh.icons[k].selected=0;
        d.sh.background_valid=0; desk_composite(&d,(struct desk_box){0,0,1024,768});
        struct desk_box a=d.sh.icons[lnk].box, b=d.sh.icons[plain].box;
        assert(a.w==b.w && a.h==b.h && a.h>40);
        unsigned white_a=0, white_b=0;
        for (int y=a.h-30;y<a.h-4;y++) for (int x=0;x<a.w;x++) {
            int wa=(d.pixels[(a.y+y)*1024+a.x+x]&0xffffffu)==0xffffffu, wb=(d.pixels[(b.y+y)*1024+b.x+x]&0xffffffu)==0xffffffu;
            white_a+=wa; white_b+=wb;
            if (wa!=wb) { fprintf(stderr,"label differs at %d,%d: the shortcut shows its extension\n",x,y); abort(); }
        }
        if (!(white_a>8 && white_a==white_b)) fprintf(stderr,"white a=%u b=%u box h=%d\n",white_a,white_b,a.h);
        assert(white_a>8 && white_a==white_b);
        /* Rename: the editor holds the name without ".lnk"; the typed name gets it back. */
        d.sh.icon_selected=lnk; key(DU_KEY_F2); assert(d.sh.folder->editing==lnk-3 && !strcmp(d.sh.folder->edit,"New Shortcut"));
        strcpy(d.sh.folder->edit,"Kept Shortcut"); key(DU_KEY_ENTER); desk_folder_service(&d); settle();
        assert(fake_lookup(DESK_FOLDER "/Kept Shortcut.lnk")>=0 && fake_lookup(DESK_FOLDER "/New Shortcut.lnk")<0 && fake_lookup(DESK_FOLDER "/Kept Shortcut.lnk.lnk")<0);
        int kept=named("Kept Shortcut.lnk"); d.sh.icon_selected=kept; key(DU_KEY_F2);
        strcpy(d.sh.folder->edit,"Typed.lnk"); key(DU_KEY_ENTER); desk_folder_service(&d); settle();
        assert(fake_lookup(DESK_FOLDER "/Typed.lnk")>=0 && fake_lookup(DESK_FOLDER "/Typed.lnk.lnk")<0);
        /* Put the fixture back for the scenes below. */
        d.sh.icon_selected=named("Typed.lnk"); key(DU_KEY_F2); strcpy(d.sh.folder->edit,"New Shortcut"); key(DU_KEY_ENTER); desk_folder_service(&d); settle();
        assert(fake_lookup(DESK_FOLDER "/New Shortcut.lnk")>=0);
        fake_nodes[fake_lookup(DESK_FOLDER "/New Shortcut")].live=0; command(DF_REFRESH,-1); settle();
        assert(named("New Shortcut")<0 && named("New Shortcut.lnk")>=3);
        puts("PASS fx-deskurgent: desktop shortcuts hide .lnk (label pixels, rename in and out)");
    }
    }
    int n=named("New Folder"); d.sh.icon_selected=n; key(DU_KEY_F2); assert(d.sh.folder->editing==n-3);
    strcpy(d.sh.folder->edit,"bad:name"); key(DU_KEY_ENTER); desk_folder_service(&d); assert(d.sh.folder->editing>=0 && fake_lookup(DESK_FOLDER "/New Folder")>=0); close_message();
    strcpy(d.sh.folder->edit,"trailing."); key(DU_KEY_ENTER); desk_folder_service(&d); assert(d.sh.folder->editing>=0); close_message();
    strcpy(d.sh.folder->edit,"Projects"); key(DU_KEY_ENTER); desk_folder_service(&d); assert(d.sh.folder->editing>=0); close_message();
    strcpy(d.sh.folder->edit,"Renamed = Folder"); key(DU_KEY_ENTER); desk_folder_service(&d);
    assert(fake_lookup(DESK_FOLDER "/Renamed = Folder")>=0 && d.sh.folder->editing<0); capture("renamed");
    n=named("Renamed = Folder"); struct desk_box b=d.sh.icons[n].box;
    d.mouse_x=b.x+40; d.mouse_y=b.y+20; d.now_ns=2000000000ull; desk_shell_button(&d,1,1);
    d.mouse_x=400; d.mouse_y=350; desk_shell_motion(&d); desk_shell_button(&d,1,0);
    int x,y,gx,gy; dnd_cell(360,330,&gx,&gy);   /* fx-deskicons: the drop snaps to the nearest free cell */
    assert(cfg_icon_position_at(&d.sh.cfg,"Renamed = Folder",d.width,d.height,&x,&y) && x==gx && y==gy);
    static char text[CFG_TEXT_MAX]; static struct ciuki_settings parsed;
    size_t len=cfg_format(&d.sh.cfg,text,sizeof(text)); assert(len); cfg_defaults(&parsed); assert(!cfg_parse(&parsed,text,len));
    assert(cfg_icon_position_at(&parsed,"Renamed = Folder",d.width,d.height,&x,&y) && x==gx && y==gy);
    d.sh.cfg=parsed; desk_folder_changed(&d); n=named("Renamed = Folder"); assert(d.sh.icons[n].box.x==gx); capture("positions");
    /* Rename carries the position to the new name. */
    desk_folder_rename(&d,n); strcpy(d.sh.folder->edit,"Moved name"); key(DU_KEY_ENTER); desk_folder_service(&d); n=named("Moved name"); assert(d.sh.icons[n].box.x==gx);
    d.sh.icon_selected=n; key(DU_KEY_ENTER); assert(!strcmp(program,"files") && !strcmp(launched,DESK_FOLDER "/Moved name"));
    /* G6: desktop Alt+Enter and context Properties route to the same sheet. */
    d.focus=-1; desk_shell_key(&d,DU_KEY_LALT,1); key(DU_KEY_ENTER); desk_shell_key(&d,DU_KEY_LALT,0);
    assert(!strcmp(program,"files") && !strcmp(launched,"--properties=" DESK_FOLDER "/Moved name"));
    d.sh.menu_owner=n; desk_menu_open(&d,SH_MENU_ICON,500,200);
    int properties_item=-1;
    for (int i=0;i<d.sh.menus[0].count;i++) if (!strcmp(d.sh.menus[0].items[i].label,"Properties")) properties_item=i;
    assert(properties_item>=0); d.sh.menus[0].hot=properties_item; key(DU_KEY_ENTER);
    assert(!strcmp(program,"files") && !strcmp(launched,"--properties=" DESK_FOLDER "/Moved name"));
    puts("PASS G6 desktop Properties: Alt+Enter and context menu share the Files sheet path");
    d.sh.icon_selected=named("Scene.BMP"); key(DU_KEY_ENTER); assert(!strcmp(program,"viewer"));
    d.sh.menu_owner=d.sh.icon_selected; desk_menu_open(&d,SH_MENU_OPEN_WITH,500,200);
    int paint_item=-1;
    for (int i=0;i<d.sh.menus[0].count;i++) if (!strcmp(d.sh.menus[0].items[i].label,"CiukPaint")) paint_item=i;
    assert(paint_item>=0);
    for (int i=0;i<=paint_item;i++) key(DU_KEY_DOWN);
    key(DU_KEY_ENTER); assert(!strcmp(program,"paint") && !strcmp(launched,DESK_FOLDER "/Scene.BMP"));
    /* FM-32: Quick View on a picture's icon menu starts /Programs/quickview with the file; folders have none,
     * and a multiple selection disables it (one file is previewed at a time). */
    for (int k=0;k<d.sh.icon_count;k++) d.sh.icons[k].selected=0;
    d.sh.menu_owner=d.sh.icon_selected; desk_menu_open(&d,SH_MENU_ICON,500,200);
    int quick_item=-1;
    for (int i=0;i<d.sh.menus[0].count;i++) if (!strcmp(d.sh.menus[0].items[i].label,"Quick View")) quick_item=i;
    assert(quick_item>=0 && !(d.sh.menus[0].items[quick_item].flags & SH_ITEM_DISABLED));
    d.sh.menus[0].hot=quick_item; key(DU_KEY_ENTER);
    assert(!strcmp(program,"quickview") && !strcmp(launched,DESK_FOLDER "/Scene.BMP"));
    d.sh.icons[named("readme.txt")].selected=1; d.sh.menu_owner=d.sh.icon_selected; desk_menu_open(&d,SH_MENU_ICON,500,200);
    for (int i=0;i<d.sh.menus[0].count;i++) if (!strcmp(d.sh.menus[0].items[i].label,"Quick View")) assert(d.sh.menus[0].items[i].flags & SH_ITEM_DISABLED);
    key(DU_KEY_ESC); d.sh.icons[named("readme.txt")].selected=0;
    d.sh.menu_owner=named("Moved name"); desk_menu_open(&d,SH_MENU_ICON,500,200);
    for (int i=0;i<d.sh.menus[0].count;i++) assert(strcmp(d.sh.menus[0].items[i].label,"Quick View"));
    key(DU_KEY_ESC);
    puts("PASS FM-32 desktop Quick View: pictures and text offer it, folders do not");
    d.sh.icon_selected=named("readme.txt"); key(DU_KEY_ENTER); assert(!strcmp(program,"ciuknote"));
    d.sh.icon_selected=named("Moved name"); key(DU_KEY_DELETE); desk_folder_service(&d);
    assert(!strcmp(d.sh.message_title,"Confirm Folder Delete") && !strcmp(d.sh.message_text,"Are you sure you want to remove the folder 'Moved name' and move all its contents to the Recycle Bin?"));
    capture("confirm-delete"); confirm(); settle();
    assert(fake_lookup(DESK_FOLDER "/Moved name")<0 && fake_lookup("/RECYCLED/Dc1")>=0 && in_bin("Moved name")==1);
    command(DF_FOLDER,-1); key(DU_KEY_ESC); n=named("New Folder"); delete_command(n-3);
    fake_create(DESK_FOLDER "/Moved name",FM_DIR); command(DF_REFRESH,-1); delete_command(named("Moved name")-3); assert(in_bin("Moved name")==2 && in_bin("New Folder")==1); capture("trash");
    /* Shared clipboard and incremental copy/move with short I/O. */
    struct fm_model *other=calloc(1,sizeof(*other)); assert(other); fm_init(other,&fake_vfs); assert(!fm_navigate(other,"/Documents"));
    assert(!fm_create(other,"Incoming.txt",0)); assert(!fm_clipboard(other,0) && !fm_clipboard_save(other));
    command(DF_PASTE,-1); settle(); assert(fake_lookup(DESK_FOLDER "/Incoming.txt")>=0 && fake_lookup("/Documents/Incoming.txt")>=0);
    assert(!fm_create(other,"Dragged.txt",0)); assert(!fm_clipboard(other,1) && !fm_clipboard_save(other));
    d.mouse_x=700; d.mouse_y=600; desk_folder_drop(&d,0,0); settle(); assert(fake_lookup(DESK_FOLDER "/Dragged.txt")>=0 && fake_lookup("/Documents/Dragged.txt")<0);
    /* A Files drop onto a desktop folder uses that directory. */
    assert(!fm_create(other,"Into folder.txt",0) && !fm_clipboard(other,0) && !fm_clipboard_save(other));
    int projects=named("Projects"); assert(projects>=3); d.mouse_x=d.sh.icons[projects].box.x+30; d.mouse_y=d.sh.icons[projects].box.y+30;
    desk_folder_drop(&d,0,1); settle(); assert(fake_lookup(DESK_FOLDER "/Projects/Into folder.txt")>=0 && fake_lookup("/Documents/Into folder.txt")>=0);
    /* Desktop-to-folder move through the actual shell drag/release path. */
    int incoming=named("Incoming.txt"); projects=named("Projects"); assert(incoming>=3);
    b=d.sh.icons[incoming].box; d.mouse_x=b.x+30; d.mouse_y=b.y+30; desk_shell_button(&d,1,1);
    d.mouse_x=d.sh.icons[projects].box.x+30; d.mouse_y=d.sh.icons[projects].box.y+30;
    desk_shell_motion(&d); desk_shell_button(&d,1,0); settle();
    assert(fake_lookup(DESK_FOLDER "/Projects/Incoming.txt")>=0 && fake_lookup(DESK_FOLDER "/Incoming.txt")<0);
    /* Production compositor broker: desktop -> Files, Files -> desktop,
     * authenticated sender and strict packet shape. */
    fake_channel(10); int client=desk_add_client(&d,10); assert(client>=0);
    struct desk_client *c=&d.clients[client]; c->hello=1; c->window=1; c->version=2; c->minor=1; c->pid=42;
    c->program=DESK_APP_FILES; c->frame=(struct desk_box){500,100,400,300}; strcpy(c->title,"Files");
    d.mouse_x=650; d.mouse_y=200; d.sh.icon_selected=named("readme.txt");
    unsigned sent=fake_sent; desk_folder_drop(&d,-1,1); desk_flush(&d,client);
    assert(fake_sent>sent && fake_messages[fake_sent-1].data[1]==DESK_FILE_DROP && fake_destinations[fake_sent-1]==10);
    static struct desk_packet packet; assert(desk_parse(&fake_messages[fake_sent-1],0,NULL,&packet) && packet.flags==1);
    assert(!fm_create(other,"Broker.txt",0) && !fm_clipboard(other,0) && !fm_clipboard_save(other));
    static struct ciuki_message msg; desk_message(&msg,DESK_FILE_DROP,16); msg.data[0]=2; msg.data[2]=1; msg.sender_pid=42;
    struct desk_box content=desk_content(c); desk_put32(msg.data+4,1); desk_put32(msg.data+8,(uint32_t)(300-content.x)); desk_put32(msg.data+12,(uint32_t)(600-content.y));
    c->program=0; desk_receive(&d,client,&msg); assert(!d.sh.folder->busy);
    c->program=DESK_APP_FILES; desk_receive(&d,client,&msg); settle(); assert(fake_lookup(DESK_FOLDER "/Broker.txt")>=0);
    desk_put32(msg.data+4,2); assert(!desk_parse(&msg,1,NULL,&packet)); msg.fd_count=1; msg.fds[0]=11; assert(!desk_parse(&msg,1,NULL,&packet));
    desk_drop_client(&d,client);
    struct fm_model *snapshot=calloc(1,sizeof(*snapshot)); assert(snapshot); fm_init(snapshot,&fake_vfs);
    assert(!fm_navigate(snapshot,"/Documents") && !fm_create(snapshot,"Old cut.txt",0) && !fm_clipboard(snapshot,1) && !fm_clipboard_save(snapshot));
    assert(!fm_create(other,"Latest copy.txt",0) && !fm_clipboard(other,0) && !fm_clipboard_save(other));
    assert(!fm_clipboard_consume(snapshot)); fake_short_io=1; assert(!fm_clipboard_load(snapshot)); fake_short_io=0;
    assert(snapshot->clipboard_count==1 && !strcmp(snapshot->clipboard[0],"/Documents/Latest copy.txt"));
    fake_nodes[fake_lookup("/Documents/Latest copy.txt")].live=0;
    command(DF_PASTE,-1); settle();
    /* fx-17: the failure names the item with Explorer's reason text. */
    assert(strstr(d.sh.message_text,"Cannot copy 'Latest copy.txt':\nThe file or folder cannot be found.") && !strstr(d.sh.message_text,"(-2)")); close_message();
    /* Shutdown cancels the job before the shell stops serving filesystem work. */
    fake_file("/Documents/Cancel.txt",30000,10); assert(!fm_refresh(other));
    assert(fm_select_name(other,"Cancel.txt",0)>=0 && !fm_clipboard(other,0) && !fm_clipboard_save(other));
    /* The copy must still be pending when shutdown asks it to cancel. */
    pthread_mutex_lock(&poll_lock); copy_hold=1; copy_entered=copy_release=0; pthread_mutex_unlock(&poll_lock);
    command(DF_PASTE,-1); assert(d.sh.folder->busy);
    d.sh.want_power=2; desk_folder_service(&d);
    pthread_mutex_lock(&poll_lock); copy_release=1; pthread_cond_broadcast(&poll_changed); pthread_mutex_unlock(&poll_lock);
    settle(); d.sh.want_power=0;
    pthread_mutex_lock(&poll_lock); copy_hold=0; pthread_mutex_unlock(&poll_lock);
    assert(!d.sh.folder->busy && d.sh.folder->job.state==FM_CANCELLED && fake_lookup("/Documents/Cancel.txt")>=0);
    folder_transfer_cases(other);
    fx19_desktop_cases();
    recycle_desktop_cases();
    fm_destroy(snapshot); free(snapshot);
    fm_destroy(other); free(other);
    /* Line up snaps without placing two icons in the same grid cell. */
    desk_menu_open(&d,SH_MENU_DESKTOP,500,300); key(DU_KEY_DOWN); key(DU_KEY_DOWN); key(DU_KEY_ENTER);
    for (int a=0;a<d.sh.icon_count;a++) {
        struct desk_box b=d.sh.icons[a].box;
        assert((b.x-8)%b.w==0 && (b.y-DESK_TOPBAR-10)%b.h==0);
        for (int c=0;c<a;c++) assert(b.x!=d.sh.icons[c].box.x || b.y!=d.sh.icons[c].box.y);
    }
    /* Arrange resets saved positions through the context action. */
    desk_menu_open(&d,SH_MENU_DESKTOP,500,300); key(DU_KEY_DOWN); key(DU_KEY_ENTER);
    assert(!cfg_icon_position_at(&d.sh.cfg,"Moved name",d.width,d.height,&x,&y)); capture("arranged");
    /* A Desktop entry called Pictures has an independent position and actions. */
    fake_file(DESK_FOLDER "/Pictures",1,0); command(DF_REFRESH,-1);
    pictures=d.sh.icon_count-2; int file_pictures=named("Pictures");
    assert(file_pictures>=3 && file_pictures<pictures);
    assert(cfg_icon_move_at(&d.sh.cfg,"Pictures",d.width,d.height,200,200));
    assert(cfg_icon_move_at(&d.sh.cfg,"/Pictures",d.width,d.height,400,400)); desk_shell_apply(&d);
    assert(d.sh.icons[file_pictures].box.x==200 && d.sh.icons[pictures].box.x==400);
    d.sh.icon_selected=pictures; key(DU_KEY_F2); key(DU_KEY_DELETE);
    assert(d.sh.folder->editing<0 && d.sh.folder->command==DF_NONE);
    d.sh.menu_owner=pictures; desk_menu_open(&d,SH_MENU_ICON,500,200);
    assert(d.sh.menus[0].count==4 && !strcmp(d.sh.menus[0].items[1].label,"Find Target...")); key(DU_KEY_ESC);
    d.sh.menu_owner=file_pictures; desk_menu_open(&d,SH_MENU_ICON,500,200);
    assert(d.sh.menus[0].count>3); key(DU_KEY_ESC);
    delete_command(file_pictures-3);
    assert(fake_lookup(DESK_FOLDER "/Pictures")<0 && in_bin("Pictures")==1);
    d.pictures_exists=0; desk_folder_changed(&d); assert(named("Pictures")<0);
    d.sh.wall=malloc((size_t)d.width*d.height*4); assert(d.sh.wall);
    for (unsigned i=0;i<d.width*d.height;i++) d.sh.wall[i]=0x234567;
    d.sh.wall_w=d.width; d.sh.wall_h=d.height; d.sh.wall_valid=1;
    cache_equivalent(); assert(d.sh.background_valid);
    n=named("readme.txt"); assert(n>=3);
    desk_folder_rename(&d,n); cache_equivalent();
    key(0x1e); cache_equivalent(); key(DU_KEY_ESC); cache_equivalent();
    b=d.sh.icons[n].box; d.mouse_x=b.x+30; d.mouse_y=b.y+20;
    d.now_ns=10000000000ull; desk_shell_button(&d,1,1);
    d.mouse_x=650; d.mouse_y=600; desk_shell_motion(&d); desk_shell_button(&d,1,0);
    dnd_cell(620,580,&gx,&gy); assert(d.sh.icons[n].box.x==gx); cache_equivalent();
    puts("PASS desktop folder wallpaper cache: live rename, cancel and icon drag match fresh render");
    /* Periodic scans preserve an unchanged model and notice external edits. */
    struct fm_entry *original=d.sh.folder->model.entries;
    d.now_ns+=1000000000ull; poll_folder(&d);
    assert(d.sh.folder->model.entries==original);
    fake_file(DESK_FOLDER "/External.txt",7,1);
    d.now_ns+=1000000000ull; poll_folder(&d); assert(named("External.txt")>=3);
    int external=fake_lookup(DESK_FOLDER "/External.txt"); assert(external>=0);
    fake_nodes[external].meta.size=8; fake_nodes[external].meta.modified++;
    d.now_ns+=1000000000ull; poll_folder(&d);
    assert(d.sh.folder->model.entries[named("External.txt")-3].meta.size==8);
    fake_nodes[external].live=0;
    d.now_ns+=1000000000ull; poll_folder(&d); assert(named("External.txt")==-1);
    /* A failed enumeration keeps the model; successful retry sees the edit. */
    original=d.sh.folder->model.entries; fake_file(DESK_FOLDER "/Retry.txt",1,0);
    pthread_mutex_lock(&poll_lock); poll_error=1; pthread_mutex_unlock(&poll_lock);
    d.now_ns+=1000000000ull; poll_folder(&d);
    assert(d.sh.folder->model.entries==original && named("Retry.txt")==-1);
    d.now_ns+=1000000000ull; poll_folder(&d); assert(named("Retry.txt")>=3);
    /* fx-sshchk round 3 decision 6: the desktop's icons follow the user's Folder Options as Files does;
     * round 6, as Windows: hidden items only with "Show hidden files", hidden system items only with "Hide
     * protected operating system files" off (on by default), items with the system attribute alone always;
     * a change made in Files (or over SSH) reaches the desktop at its next poll. */
    {
        int secret=fake_file(DESK_FOLDER "/Secret.txt",3,0),boot=fake_file(DESK_FOLDER "/Boot.sys",3,0);
        int guard=fake_file(DESK_FOLDER "/Guard.dat",3,0);
        assert(secret>=0 && boot>=0 && guard>=0);
        fake_nodes[secret].meta.attributes=CIUKI_ATTR_HIDDEN; fake_nodes[boot].meta.attributes=CIUKI_ATTR_SYSTEM;
        fake_nodes[guard].meta.attributes=CIUKI_ATTR_HIDDEN|CIUKI_ATTR_SYSTEM;
        d.now_ns+=1000000000ull; poll_folder(&d); assert(named("Secret.txt")==-1 && named("Boot.sys")>=3 && named("Guard.dat")==-1);
        struct fm_model view; fm_init(&view,&fs); view.show_hidden=1; view.hide_system=1; assert(!fm_view_save(&view,0));
        d.now_ns+=1000000000ull; poll_folder(&d); assert(named("Secret.txt")>=3 && named("Boot.sys")>=3 && named("Guard.dat")==-1);
        assert(d.sh.folder->model.show_hidden==1 && d.sh.folder->model.hide_system==1);
        view.show_hidden=0; view.hide_system=0; assert(!fm_view_save(&view,1)); fm_destroy(&view);
        d.now_ns+=1000000000ull; poll_folder(&d); assert(named("Secret.txt")==-1 && named("Boot.sys")>=3 && named("Guard.dat")>=3);
        fake_nodes[secret].live=0; fake_nodes[boot].live=0; fake_nodes[guard].live=0;
        d.now_ns+=1000000000ull; poll_folder(&d); assert(named("Boot.sys")==-1 && named("Guard.dat")==-1);
        puts("PASS desktop folder: icons follow Folder Options (hidden, hidden system, system-alone items as Windows) like Files, re-read when the store changes");
    }
    /* A completed old poll must not overwrite a newer explicit command. */
    fake_file(DESK_FOLDER "/Stale.txt",1,0);
    pthread_mutex_lock(&poll_lock); poll_hold=1; poll_release=poll_entered=0; pthread_mutex_unlock(&poll_lock);
    d.now_ns+=1000000000ull; desk_folder_service(&d);
    for (unsigned i=0;;i++) {
        pthread_mutex_lock(&poll_lock); int entered=poll_entered; pthread_mutex_unlock(&poll_lock);
        if (entered) break;
        assert(i<3000); struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
    }
    command(DF_TEXT,-1); key(DU_KEY_ESC); original=d.sh.folder->model.entries;
    pthread_mutex_lock(&poll_lock); poll_release=1; pthread_cond_broadcast(&poll_changed); pthread_mutex_unlock(&poll_lock);
    poll_folder(&d);
    assert(d.sh.folder->model.entries==original && named("Stale.txt")>=3);
    puts("PASS F2-79 folder: unchanged buffer retained, async add/resize/remove, failed poll/retry and stale command result rejection");
    /* fx-17 (T23 trial of e831e685): a move from the read-only stick
     * (E:) into the desktop folder copied the song, failed to delete the
     * source and reported a failed operation. A move whose original cannot
     * be deleted keeps both copies and says so (cut + paste: a move). */
    close_message();
    if (fake_lookup("/mnt")<0) fake_create("/mnt",FM_DIR);
    fake_create("/mnt/e",FM_DIR); fake_file("/mnt/e/song.mp3",30000,5);
    snprintf(fake_readonly,sizeof(fake_readonly),"/mnt/e");
    struct fm_model *stick=calloc(1,sizeof(*stick)); assert(stick); fm_init(stick,&fake_vfs); assert(!fm_navigate(stick,"/mnt/e"));
    assert(fm_select_name(stick,"song.mp3",0)>=0 && !fm_clipboard(stick,1) && !fm_clipboard_save(stick));
    command(DF_PASTE,-1); settle();
    assert(d.sh.folder->job.kind==FM_MOVE && d.sh.folder->job.state==FM_DONE && d.sh.folder->job.kept==1);
    assert(fake_lookup(DESK_FOLDER "/song.mp3")>=0 && fake_lookup("/mnt/e/song.mp3")>=0 && named("song.mp3")>=3);
    assert(d.sh.message_kind==DU_DLG_ICON_WARNING && !strcmp(d.sh.message_title,"Moving Files"));
    assert(strstr(d.sh.message_text,"'song.mp3' was copied to C:\\Documents\\Desktop, but the original on E: could not be deleted")
           && strstr(d.sh.message_text,"Both copies are kept") && !strstr(d.sh.message_text,"Cannot"));
    /* The cut stays on the clipboard: the original was not moved. */
    assert(!fm_clipboard_load(stick) && stick->cut && stick->clipboard_count==1);
    close_message(); fake_readonly[0]=0; fm_destroy(stick); free(stick);
    puts("PASS fx-17 desktop move from a read-only stick: both copies kept, warning names the file and the drive, cut retained");
    fake_file("/mnt/e/keep-one.txt",9,1); fake_file("/mnt/e/keep-two.txt",11,2);
    char *retained[]={"/mnt/e/keep-one.txt","/mnt/e/keep-two.txt"};
    snprintf(fake_readonly,sizeof(fake_readonly),"/mnt/e");
    assert(!desk_folder_transfer(&d,retained,2,DESK_FOLDER,FM_EFFECT_MOVE,0,1,700,320)); settle();
    assert(d.sh.folder->job.state==FM_DONE && d.sh.folder->job.kept==2 && strstr(d.sh.message_text,"Both copies are kept"));
    for (unsigned k=0;k<2;k++) {
        close_message(); desk_folder_service(&d);
        assert(strstr(d.sh.message_text,k ? "keep-two.txt" : "keep-one.txt") && d.sh.message_kind==DU_DLG_ICON_WARNING);
    }
    assert(!d.sh.folder->job.kept_pending);
    assert(fake_lookup(retained[0])>=0 && fake_lookup(retained[1])>=0 &&
           fake_lookup(DESK_FOLDER "/keep-one.txt")>=0 && fake_lookup(DESK_FOLDER "/keep-two.txt")>=0);
    close_message(); fake_readonly[0]=0;
    puts("PASS fx-dnd2 DD-7 desktop drop: both copies kept; acknowledgement names each retained original");

    /* G8 uses the same persistent inverse as Files, through the folder worker. */
    fake_file(DESK_FOLDER "/g8.txt",2,1); command(DF_REFRESH,-1);
    int g8=named("g8.txt"); assert(g8>=3);
    strcpy(d.sh.folder->edit,"g8-renamed.txt"); command(DF_RENAME,g8-3);
    assert(fake_lookup(DESK_FOLDER "/g8-renamed.txt")>=0);
    command(DF_UNDO,-1); settle(); assert(fake_lookup(DESK_FOLDER "/g8.txt")>=0);
    command(DF_SHORTCUT,named("g8.txt")-3);
    assert(fake_lookup(DESK_FOLDER "/Shortcut to g8.txt.lnk")>=0);
    char *g8_paths[]={DESK_FOLDER "/g8.txt"};
    assert(!desk_folder_transfer(&d,g8_paths,1,DESK_FOLDER,FM_EFFECT_LINK,0,0,0,0));
    assert(fake_lookup(DESK_FOLDER "/Shortcut to g8.txt (2).lnk")>=0);
    for (int i=0;i<d.sh.icon_count;i++) d.sh.icons[i].selected=0;
    d.sh.icons[named("g8.txt")].selected=1; d.sh.icons[named("Scene.BMP")].selected=1;
    d.sh.menu_owner=named("g8.txt"); desk_menu_open(&d,SH_MENU_ICON,450,200);
    int copy_to=-1; for (int i=0;i<d.sh.menus[0].count;i++) if (d.sh.menus[0].items[i].action==SH_ACT_FILES_ACTION && d.sh.menus[0].items[i].arg==FILES_COPY_TO) copy_to=i;
    assert(copy_to>=0); d.sh.menus[0].hot=copy_to; key(DU_KEY_ENTER);
    const char *selection_manifest=strchr(launched,'@'); assert(selection_manifest && !strcmp(program,"files"));
    char **g8_selected=NULL; unsigned g8_count=0;
    assert(!fm_shell_selection_read(&fake_vfs,selection_manifest+1,&g8_selected,&g8_count) && g8_count==2);
    fm_drag_free(g8_selected,NULL,g8_count); assert(!fake_vfs.unlink(NULL,selection_manifest+1));
    puts("PASS G8 desktop: rename Undo, Create Shortcut, link drops and multi-selection hand-off without changing clipboard");
    g19_cases();
    arrange_cases();
    fx_bc_program_drop_case();
    fx_bc_printer_drop_case();
    /* The filesystem-backed inline rename follows the same raw input route. */
    fake_file(DESK_FOLDER "/word selection.txt",1,0);command(DF_REFRESH,-1);
    int shared_name=named("word selection.txt");assert(shared_name>=3);d.sh.icon_selected=shared_name;desk_focus(&d,-1);
    struct ciuki_input_event input={.type=CIUKI_INPUT_KEY,.code=DU_KEY_F2,.value=1,.monotonic_ns=d.now_ns};desk_input(&d,&input);
    input.value=0;desk_input(&d,&input);assert(d.sh.folder->editing==shared_name-3);
    input.code=DU_KEY_END;input.value=1;desk_input(&d,&input);input.value=0;desk_input(&d,&input);
    input.code=DU_KEY_LCTRL;input.value=1;desk_input(&d,&input);input.code=DU_KEY_LSHIFT;desk_input(&d,&input);
    input.code=DU_KEY_LEFT;desk_input(&d,&input);input.value=0;desk_input(&d,&input);
    input.code=DU_KEY_LSHIFT;desk_input(&d,&input);input.code=DU_KEY_LCTRL;desk_input(&d,&input);
    assert(d.sh.text_editor && d.sh.text_editor->widgets[0].anchor!=d.sh.text_editor->widgets[0].cursor);
    input.code=DU_KEY_ESC;input.value=1;desk_input(&d,&input);input.value=0;desk_input(&d,&input);
    assert(d.sh.folder->editing<0 && fake_lookup(DESK_FOLDER "/word selection.txt")>=0);
    puts("PASS fx-w98func2 raw filesystem desktop rename uses shared word selection and cancel");
    w98audit_installed_link_case();
    desk_render_release(&d);
    desk_shell_reset(&d);
    fake_assert_clean(); desk_folder_destroy(&d); sh_icons_free(&d); free(d.sh.wall); free((void *)d.portrait); free(d.pixels);
    puts("PASS desktop folder: listing, scripted New Folder, unique folder/text/BMP, FAT rename/errors, Trash collisions, association launches, shared clipboard copy/move, positions/rename/reparse/Arrange, conditional Pictures isolation");
    return 0;
}
