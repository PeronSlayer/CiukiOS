/* SPDX-License-Identifier: MIT
 * fx-sshchk round 5: Folder Options live where Windows keeps them,
 * HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced (Hidden,
 * ShowSuperHidden, HideFileExt, ShowAttribCol) with the click style in
 * Explorer\ShellState and the window mode in Explorer\CabinetState\Settings
 * (apps/desktop/explorer_settings.h). Files' fm_view_load/fm_view_save run
 * here against the real w32srv registry model (apps/w32srv): the user's
 * files.view migrates once, values a Windows program wrote are read, the bits
 * Folder Options does not own are kept, a refusal is reported, an unreachable
 * registry falls back to files.view, and the machine copy an earlier release
 * wrote is adopted without being changed. The values are then decoded the way
 * Wine's SHELL32 reads them (dlls/shell32/shellord.c SHGetSettings, with
 * third_party/wine/patches/0047 for SSF_SHOWSUPERHIDDEN), so both front-ends
 * see one set of values.
 * Usage: explorer_settings_test <phase> <work>; phases: alice (own
 * files.view), bob (the machine copy). */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../../apps/files/model.h"
#include "../../../apps/files/operations.h"
#include "../../../apps/desktop/explorer_settings.h"
#include "../../../apps/desktop/mouse_settings.h"
#include "../../../apps/desktop/foreground_settings.h"   /* fx-xprocwin round 3 */
#include "../../../apps/w32srv/registry.h"

static int v_stat(void *c, const char *p, struct fm_meta *m)
{
    (void)c; struct stat s; if (stat(p,&s)) return -errno;
    memset(m,0,sizeof(*m)); m->type=S_ISDIR(s.st_mode)?FM_DIR:S_ISREG(s.st_mode)?FM_FILE:FM_OTHER; m->size=(uint64_t)s.st_size; return 0;
}
static int v_mkdir(void *c, const char *p) { (void)c; return mkdir(p,0700) ? -errno : 0; }
static int v_rename(void *c, const char *a, const char *b) { (void)c; return rename(a,b) ? -errno : 0; }
static int v_unlink(void *c, const char *p) { (void)c; return unlink(p) ? -errno : 0; }
static int v_open(void *c, const char *p, int create)
{ (void)c; int fd=open(p,create ? O_WRONLY|O_CREAT|O_EXCL : O_RDONLY,0600); return fd<0 ? -errno : fd; }
static int v_read(void *c, int fd, void *b, unsigned n) { (void)c; ssize_t r=read(fd,b,n); return r<0 ? -errno : (int)r; }
static int v_write(void *c, int fd, const void *b, unsigned n) { (void)c; ssize_t r=write(fd,b,n); return r<0 ? -errno : (int)r; }
static int v_sync(void *c, int fd) { (void)c; return fsync(fd) ? -errno : 0; }
static int v_close(void *c, int fd) { (void)c; return close(fd) ? -errno : 0; }
static const struct fm_vfs posix={NULL,NULL,v_stat,v_mkdir,v_rename,v_unlink,NULL,v_open,v_read,v_write,v_sync,v_close,NULL,NULL,NULL,NULL,NULL, .link_target = NULL};

static struct wr_server registry;
static int registry_down, refuse_create;
static unsigned creates;
static uint32_t exchange(const void *in, uint32_t n, void *out, uint32_t cap, uint32_t *used)
{
    if (registry_down) return 1062;   /* ERROR_SERVICE_NOT_ACTIVE: no Win32 service */
    struct w32r_request q; assert(n>=sizeof(q)); memcpy(&q,in,sizeof(q));
    if (q.op==W32R_CREATE) creates++;
    if (refuse_create && q.op==W32R_CREATE) {   /* a key the caller may not write */
        struct w32r_reply r={.version=W32R_VERSION,.error=5}; memcpy(out,&r,sizeof(r)); *used=sizeof(r); return 0;
    }
    size_t size=0; uint32_t e=wr_dispatch(&registry,42,in,n,out,cap,&size); *used=(uint32_t)size; return e;
}
/* Raw registry access, as a Win32 program's RegSetValueEx/RegQueryValueEx would. */
static uint32_t reg_key(const char *path)
{ uint32_t k=0; assert(!desk_explorer_key(exchange,W32R_CREATE,path,&k)); return k; }
static void reg_set(const char *path, const char *name, unsigned type, const void *data, unsigned bytes)
{ uint32_t k=reg_key(path); assert(!desk_explorer_set(exchange,k,name,type,data,bytes)); desk_explorer_close(exchange,k); }
static void reg_dword(const char *path, const char *name, unsigned type, uint32_t v)
{ uint8_t b[4]; desk_explorer_put_le32(b,v); reg_set(path,name,type,b,4); }
static void reg_delete(const char *path, const char *name)
{
    uint32_t k=reg_key(path); struct w32r_reply r;
    int e=desk_explorer_call(exchange,W32R_DELETE_VALUE,k,"",name,0,NULL,0,&r,NULL,0,NULL);
    assert(!e || e==-ENOENT); desk_explorer_close(exchange,k);
}
/* 0 and the value, 1 absent. */
static int reg_get(const char *path, const char *name, uint8_t *out, unsigned cap, unsigned *got, uint32_t *type)
{
    uint32_t k=0; int e=desk_explorer_key(exchange,W32R_OPEN,path,&k);
    if (e==-ENOENT) return 1;
    assert(!e); e=desk_explorer_value(exchange,k,name,out,cap,got,type); desk_explorer_close(exchange,k);
    assert(e>=0); return e;
}
static uint32_t reg_dword_get(const char *name)
{
    uint8_t b[8]; unsigned got=0; uint32_t type=0;
    assert(!reg_get(DESK_EXPLORER_ADVANCED,name,b,sizeof(b),&got,&type) && got==4 && type==4);   /* REG_DWORD, as Windows writes them */
    return desk_explorer_le32(b);
}

/* Wine's reader (shellord.c SHGetSettings + 0047 SHGetSetSettings): what a
 * Win32 program's shell view and Open dialog see. */
struct wine_view { int all_objects, sys_files, super_hidden, show_extensions, attrib_col; };
static struct wine_view wine_read(void)
{
    struct wine_view w={0,0,0,0,0}; uint8_t b[8]; unsigned got; uint32_t type, v;
    if (!reg_get(DESK_EXPLORER_ADVANCED,"HideFileExt",b,sizeof(b),&got,&type)) w.show_extensions=desk_explorer_le32(b)==0;
    if (!reg_get(DESK_EXPLORER_ADVANCED,"ShowAttribCol",b,sizeof(b),&got,&type)) w.attrib_col=desk_explorer_le32(b)!=0;
    if (!reg_get(DESK_EXPLORER_ADVANCED,"Hidden",b,sizeof(b),&got,&type)) {
        v=desk_explorer_le32(b);
        if (v==1) w.all_objects=1; else if (v==2) w.sys_files=1;
    }
    if (!reg_get(DESK_EXPLORER_ADVANCED,"ShowSuperHidden",b,sizeof(b),&got,&type) && got==4 && (type==4 || type==3))
        w.super_hidden=desk_explorer_le32(b)!=0;
    return w;
}

static char work[512], own[600], machine_copy[600];
static int exists(const char *path) { struct stat s; return !stat(path,&s); }
static void write_text(const char *path, const char *text)
{ FILE *f=fopen(path,"wb"); assert(f && fputs(text,f)>=0 && !fclose(f)); }
static int text_is(const char *path, const char *want)
{
    char got[128]={0}; FILE *f=fopen(path,"rb"); if (!f) return 0;
    size_t n=fread(got,1,sizeof(got)-1,f); fclose(f); got[n]=0; return !strcmp(got,want);
}
static void model_is(const struct fm_model *m, int attributes, int hidden, int system, int ext, int attrib, int single, int separate)
{
    assert(m->show_hidden==hidden && m->hide_system==system && m->hide_extensions==ext && attributes==attrib &&
           m->single_click==single && m->separate_windows==separate);
}

static void alice(struct fm_model *m)
{
    int attributes=0;
    /* 1. The user's files.view (show hidden, hide protected, extensions shown, Attributes column,
     *    single-click, separate windows) migrates once into the registry and is removed. */
    write_text(own,"CiukiFilesView1\n110111\n");
    fm_registry_exchange=exchange;
    assert(!fm_view_load(m,&attributes)); model_is(m,attributes,1,1,0,1,1,1);
    assert(!exists(own));
    assert(reg_dword_get("Hidden")==1 && reg_dword_get("ShowSuperHidden")==0 && reg_dword_get("HideFileExt")==0 && reg_dword_get("ShowAttribCol")==1);
    uint8_t b[64]; unsigned got=0; uint32_t type=0;
    assert(!reg_get(DESK_EXPLORER_KEY,"ShellState",b,sizeof(b),&got,&type) && type==3 && got==36 && desk_explorer_le32(b)==36);
    assert(desk_explorer_le32(b+4)==(DESK_SS_SHOWALLOBJECTS|DESK_SS_SHOWEXTENSIONS|DESK_SS_SHOWATTRIBCOL|DESK_SS_SHOWCOMPCOLOR));   /* single-click: no fDoubleClickInWebView */
    assert(!reg_get(DESK_EXPLORER_CABINET,"Settings",b,sizeof(b),&got,&type) && type==3 && got==12);
    assert(b[0]==12 && b[1]==0 && b[2]==2 && b[3]==0 && desk_explorer_le32(b+4)==(0x0002u|0x0008u|0x0100u|DESK_CS_NEWWINDOWMODE) && desk_explorer_le32(b+8)==96);
    struct wine_view w=wine_read();
    assert(w.all_objects && !w.sys_files && !w.super_hidden && w.show_extensions && w.attrib_col);
    /* 2. Read back from the registry alone. */
    fm_init(m,&posix); attributes=0;
    assert(!fm_view_load(m,&attributes)); model_is(m,attributes,1,1,0,1,1,1); assert(!exists(own));
    /* 3. Values a Windows program wrote. Windows 98's Hidden 0 ("Do not show hidden or system
     *    files", REG_BINARY as 9x hives keep it) with no ShowSuperHidden. */
    reg_delete(DESK_EXPLORER_ADVANCED,"ShowSuperHidden"); reg_dword(DESK_EXPLORER_ADVANCED,"Hidden",3,0);
    reg_dword(DESK_EXPLORER_ADVANCED,"HideFileExt",3,1);
    assert(!fm_view_load(m,&attributes) && !m->show_hidden && m->hide_system && m->hide_extensions);
    reg_dword(DESK_EXPLORER_ADVANCED,"Hidden",4,2);                     /* "Do not show hidden files" */
    assert(!fm_view_load(m,&attributes) && !m->show_hidden && m->hide_system);   /* round 6: hidden system items are hidden items */
    reg_dword(DESK_EXPLORER_ADVANCED,"Hidden",4,1);                     /* Windows 98 "Show all files" */
    assert(!fm_view_load(m,&attributes) && m->show_hidden && !m->hide_system);
    reg_dword(DESK_EXPLORER_ADVANCED,"Hidden",4,2);
    reg_dword(DESK_EXPLORER_ADVANCED,"ShowSuperHidden",4,0);            /* XP's "Hide protected operating system files" */
    assert(!fm_view_load(m,&attributes) && !m->show_hidden && m->hide_system);
    reg_dword(DESK_EXPLORER_ADVANCED,"Hidden",4,1); reg_dword(DESK_EXPLORER_ADVANCED,"ShowSuperHidden",4,1);
    assert(!fm_view_load(m,&attributes) && m->show_hidden && !m->hide_system);
    uint8_t two[2]={1,0}; reg_set(DESK_EXPLORER_ADVANCED,"HideFileExt",3,two,2);   /* the wrong shape: ignored */
    m->hide_extensions=1; assert(!fm_view_load(m,&attributes) && m->hide_extensions==1);
    reg_dword(DESK_EXPLORER_ADVANCED,"HideFileExt",4,0);
    /* 4. A save keeps every ShellState and CabinetState bit Folder Options does not own. */
    uint8_t state[36]; memset(state,0xab,sizeof(state)); desk_explorer_put_le32(state,36);
    desk_explorer_put_le32(state+4,0x0010u|DESK_SS_SHOWALLOBJECTS);     /* fShowCompColor and Show all files */
    reg_set(DESK_EXPLORER_KEY,"ShellState",3,state,sizeof(state));
    uint8_t cabinet[12]={12,0,2,0, 0x0a,0x01,0,0, 50,0,0,0};              /* other flags, fMenuEnumFilter 50 */
    cabinet[4]|=DESK_CS_NEWWINDOWMODE; reg_set(DESK_EXPLORER_CABINET,"Settings",3,cabinet,sizeof(cabinet));
    m->show_hidden=0; m->hide_system=0; m->hide_extensions=1; m->single_click=0; m->separate_windows=0;
    assert(!fm_view_save(m,0));
    assert(reg_dword_get("Hidden")==2 && reg_dword_get("ShowSuperHidden")==1 && reg_dword_get("HideFileExt")==1 && reg_dword_get("ShowAttribCol")==0);
    assert(!reg_get(DESK_EXPLORER_KEY,"ShellState",b,sizeof(b),&got,&type) && got==36);
    assert(desk_explorer_le32(b+4)==(0x0010u|DESK_SS_SHOWSYSFILES|DESK_SS_SHOWSUPERHIDDEN|DESK_SS_DOUBLECLICKINWEBVIEW));
    for (unsigned k=8;k<36;k++) assert(b[k]==0xab);
    assert(!reg_get(DESK_EXPLORER_CABINET,"Settings",b,sizeof(b),&got,&type) && got==12);
    assert(desk_explorer_le32(b+4)==0x010au && b[8]==50);                /* NEWWINDOWMODE cleared, the rest kept */
    w=wine_read();
    assert(!w.all_objects && w.sys_files && w.super_hidden && !w.show_extensions && !w.attrib_col);
    assert(!exists(own));
    assert(reg_dword_get("ShowCompColor")==1 && !m->plain_ntfs);
    m->plain_ntfs=1; assert(!fm_view_save(m,0) && reg_dword_get("ShowCompColor")==0);
    assert(!reg_get(DESK_EXPLORER_KEY,"ShellState",b,sizeof(b),&got,&type) && !(desk_explorer_le32(b+4)&DESK_SS_SHOWCOMPCOLOR));
    fm_init(m,&posix); assert(!fm_view_load(m,&attributes) && m->plain_ntfs);
    uint8_t color[4]={1,0,0,0}; reg_set(DESK_EXPLORER_ADVANCED,"ShowCompColor",4,color,4);
    assert(!fm_view_load(m,&attributes) && !m->plain_ntfs);
    color[0]=0; reg_set(DESK_EXPLORER_ADVANCED,"ShowCompColor",4,color,4);
    assert(!fm_view_load(m,&attributes) && m->plain_ntfs);
    color[0]=1; reg_set(DESK_EXPLORER_ADVANCED,"ShowCompColor",4,color,4);
    m->plain_ntfs=0;
    puts("PASS fx-uismall ShowCompColor: default on, REG_DWORD on/off round trip, external registry changes");
    /* 5. A registry that refuses the write: reported, and no files.view written behind it. */
    refuse_create=1; m->show_hidden=1;
    assert(fm_view_save(m,0)==-EACCES && !exists(own) && reg_dword_get("Hidden")==2);
    refuse_create=0;
    /* 6. No registry reachable (no Win32 service): files.view stays the store. */
    registry_down=1; m->show_hidden=1; m->hide_system=1;
    assert(!fm_view_save(m,1) && text_is(own,"CiukiFilesView1\n11110010\n"));   /* round 6: the rule digit */
    fm_init(m,&posix); attributes=0; int registry=7;
    assert(!fm_view_load_store(m,&attributes,&registry) && !registry); model_is(m,attributes,1,1,1,1,0,0);   /* the desktop retries */
    /* round 6: a copy written before the Windows rule keeps the hidden system items hidden while hidden
     * items are hidden (it hid them through "Show hidden files"); a round-6 copy is read as written */
    write_text(own,"CiukiFilesView1\n001000\n"); fm_init(m,&posix); attributes=0;
    assert(!fm_view_load_store(m,&attributes,&registry) && !registry); model_is(m,attributes,0,1,1,0,0,0);
    write_text(own,"CiukiFilesView1\n0010\n"); fm_init(m,&posix); attributes=0;
    assert(!fm_view_load_store(m,&attributes,&registry) && !registry); model_is(m,attributes,0,1,1,0,0,0);
    write_text(own,"CiukiFilesView1\n0010001\n"); fm_init(m,&posix); attributes=0;
    assert(!fm_view_load_store(m,&attributes,&registry) && !registry); model_is(m,attributes,0,0,1,0,0,0);
    write_text(own,"CiukiFilesView1\n0010002\n"); fm_init(m,&posix); attributes=0;
    assert(fm_view_load_store(m,&attributes,&registry)==-EINVAL);
    fm_init(m,&posix); assert(m->hide_system==1 && !m->show_hidden);   /* Windows' defaults */
    write_text(own,"CiukiFilesView1\n1111001\n");
    /* ... and when it is back, the registry (which holds Folder Options) wins; the stale copy is
     *    retired at the next save. */
    registry_down=0; fm_init(m,&posix); attributes=0;
    assert(!fm_view_load_store(m,&attributes,&registry) && registry==1); model_is(m,attributes,0,0,1,0,0,0);
    assert(!fm_view_save(m,attributes) && !exists(own));
    puts("explorer-settings alice");
}

/* Bob has no files.view of his own: the machine copy an earlier release wrote is adopted into his
 * registry; the machine copy (read-only for him) is not changed and no personal copy is made. */
static void bob(struct fm_model *m)
{
    int attributes=0, registry=0; fm_registry_exchange=exchange; creates=0;
    assert(text_is(machine_copy,"CiukiFilesView1\n1001\n"));
    assert(!fm_view_load_store(m,&attributes,&registry) && registry==1); model_is(m,attributes,1,0,0,1,0,0);
    assert(creates && !exists(own) && text_is(machine_copy,"CiukiFilesView1\n1001\n"));
    assert(reg_dword_get("Hidden")==1 && reg_dword_get("ShowSuperHidden")==1 && reg_dword_get("ShowAttribCol")==1);
    /* Adopted once: the next read does not write. */
    creates=0; fm_init(m,&posix); attributes=0;
    assert(!fm_view_load(m,&attributes) && !creates); model_is(m,attributes,1,0,0,1,0,0);
    puts("explorer-settings bob");
}

/* fx-xprocwin round 3: SPI_SETFOREGROUNDLOCKTIMEOUT and
 * SPI_SETFOREGROUNDFLASHCOUNT kept as Windows keeps them,
 * HKCU\Control Panel\Desktop ForegroundLockTimeout and ForegroundFlashCount
 * (REG_DWORD; apps/desktop/foreground_settings.h). */
static void mouse_registry_roundtrip(void)
{
    uint32_t values[4]={6,10,1,10},read[4]={0}; unsigned present;
    assert(!desk_mouse_registry_write(exchange,values,15));
    assert(!desk_mouse_registry_read(exchange,read,&present) && present==15 && !memcmp(values,read,sizeof(read)));
    uint8_t bytes[16];unsigned got;uint32_t type;
    assert(!reg_get("Control Panel\\Mouse","MouseSpeed",bytes,sizeof(bytes),&got,&type) && type==1 && got==2 && !memcmp(bytes,"1",2));
    reg_set("Control Panel\\Mouse","MouseThreshold1",1,"2147483647",11);
    reg_set("Control Panel\\Mouse","MouseThreshold2",1,"42949672960",12);
    reg_dword("Control Panel\\Mouse","MouseSpeed",4,2);
    reg_set("Control Panel\\Mouse","MouseSensitivity",1,"21",3);
    assert(!desk_mouse_registry_read(exchange,read,&present) && present==1 && read[0]==INT32_MAX);
    values[2]=2; assert(!desk_mouse_registry_write(exchange,values,15));
    assert(!desk_mouse_registry_read(exchange,read,&present) && present==15 && read[2]==2);
    registry_down=1;assert(desk_mouse_registry_read(exchange,read,&present)==-EPIPE);registry_down=0;
    refuse_create=1;assert(desk_mouse_registry_write(exchange,values,15)==-EACCES);refuse_create=0;
    puts("PASS fx-mouseaccel HKCU decimal REG_SZ roundtrip, malformed values, refused/unreachable store");
}
static void foreground(void)
{
    mouse_registry_roundtrip(); creates=0;
    struct desk_fg_registry v={.timeout_ms=1,.flash_count=1,.present=3};
    assert(!desk_fg_registry_read(exchange,&v) && !v.present);                 /* nothing stored yet */
    struct desk_fg_registry w={.timeout_ms=5000,.flash_count=7};
    assert(!desk_fg_registry_write(exchange,&w,0) && !creates);                 /* an empty mask writes nothing */
    assert(!desk_fg_registry_write(exchange,&w,DESK_FG_REGISTRY_HAS_FLASH));
    assert(!desk_fg_registry_read(exchange,&v) && v.present==DESK_FG_REGISTRY_HAS_FLASH && v.flash_count==7);
    assert(!desk_fg_registry_write(exchange,&w,DESK_FG_REGISTRY_HAS_TIMEOUT|DESK_FG_REGISTRY_HAS_FLASH));
    uint8_t raw[8]; unsigned got=0; uint32_t type=0;
    assert(!reg_get("Control Panel\\Desktop","ForegroundLockTimeout",raw,sizeof(raw),&got,&type) && type==4 && got==4 &&
           desk_explorer_le32(raw)==5000);
    assert(!reg_get("Control Panel\\Desktop","ForegroundFlashCount",raw,sizeof(raw),&got,&type) && type==4 && got==4 &&
           desk_explorer_le32(raw)==7);
    assert(!desk_fg_registry_read(exchange,&v) && v.present==3 && v.timeout_ms==5000 && v.flash_count==7);
    /* Written by a program or a .reg file: the desktop's ranges; a value of
     * another shape is no value. */
    reg_dword("Control Panel\\Desktop","ForegroundLockTimeout",4,0xffffffffu);
    reg_set("Control Panel\\Desktop","ForegroundFlashCount",1,"3",2);
    assert(!desk_fg_registry_read(exchange,&v) && v.present==DESK_FG_REGISTRY_HAS_TIMEOUT && v.timeout_ms==0x7fffffffu);
    reg_dword("Control Panel\\Desktop","ForegroundFlashCount",4,5000);
    assert(!desk_fg_registry_read(exchange,&v) && v.present==3 && v.flash_count==1000);
    reg_delete("Control Panel\\Desktop","ForegroundLockTimeout");
    assert(!desk_fg_registry_read(exchange,&v) && v.present==DESK_FG_REGISTRY_HAS_FLASH);
    /* An unreachable registry and a refused key are reported. */
    registry_down=1;
    assert(desk_fg_registry_read(exchange,&v)==-EPIPE && desk_fg_registry_write(exchange,&w,1)==-EPIPE);
    registry_down=0; refuse_create=1;
    assert(desk_fg_registry_write(exchange,&w,1)==-EACCES);
    refuse_create=0;
    puts("explorer-settings foreground");
}
int main(int argc, char **argv)
{
    assert(argc==3); snprintf(work,sizeof(work),"%s",argv[2]);
    snprintf(own,sizeof(own),"%s",fm_session_file(FM_SESSION_VIEW));
    snprintf(machine_copy,sizeof(machine_copy),"%s/files.view",DESK_MACHINE_SETTINGS_DIR);
    char hive[600]; snprintf(hive,sizeof(hive),"%s/registry-%s",work,argv[1]);
    assert(!mkdir(hive,0700) || errno==EEXIST);
    struct wr_io io; wr_posix_io(&io,hive); assert(wr_init(&registry,&io,0));
    struct fm_model *m=malloc(sizeof(*m)); assert(m); fm_init(m,&posix);
    if (!strcmp(argv[1],"alice")) alice(m);
    else if (!strcmp(argv[1],"bob")) bob(m);
    else if (!strcmp(argv[1],"foreground")) foreground();
    else return 2;
    fm_destroy(m); free(m); fm_registry_exchange=NULL; wr_destroy(&registry);
    return 0;
}
