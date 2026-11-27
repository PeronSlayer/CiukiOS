/* Production keyed persistence against committed/cache VFS boundaries.
 * Each injected cut discards cache state, exactly like a reboot.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <ciuki/kernel.h>
#include <ciuki/display_driver.h>
#include "../../src/kernel/fs/vfs.h"

#define LEGACY "C:/system/settings/accel.cfg"
/* fx-folderids: the declaration grammar is a leaf of the SETTINGS folder; the marker's legacy argument too. */
#define LEGACY_LEAF "accel.cfg"
#define TRIDENT_LEAF "trident.cfg"
#define KEY "C:/system/settings/accel-s3savage-5333-8c2e.cfg"
/* fx-q3cpu round 6: attempt.c names its files through the SETTINGS folder
 * ID (C:/System/Settings without a native layout). Names compare without
 * case, as FAT does, so the fixtures' logical spellings name the same files. */
#define DISPLAY_RETRY_PATH "C:/System/Settings/" DISPLAY_RETRY_LEAF
static struct vfs storage;
static struct fat_volume volume;
static struct {
    char path[80], disk[512], cache[512];
    size_t size, cached;
} files[8];
static unsigned count, step, fail_step, commits, migrations, writes, truncates, retry_logs, retained_logs;
static bool opened, table_open, reenter, short_read, short_write, retry_mode;
static int active;
static unsigned access_flags;
static void (*storage_observer)(void); /* optional; set by including fixtures */
static bool fault(void) { if (storage_observer) storage_observer(); return ++step==fail_step; }

void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap,fmt);
    if (strstr(fmt,"[accel] retry ")) {
        char line[160]; vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
        assert(strstr(line,"driver=") && strstr(line,"cleared=")); retry_logs++; return;
    }
    if (strstr(fmt,"attempt retained")) {
        char line[160]; vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
        assert(strstr(line,"file=C:/System/Settings/") || strstr(line,"file=C:/CiukiOS/System/Settings/")); retained_logs++; return;
    }
    assert(strstr(fmt,"marker migration"));
    assert(!strcmp(va_arg(ap,const char *),"s3savage"));
    assert(va_arg(ap,int)==0x5333 && va_arg(ap,int)==0x8c2e);
    assert(!strcasecmp(va_arg(ap,const char *),LEGACY));
    va_end(ap); migrations++;
}
static int file(const char *path)
{
    for (unsigned i=0;i<count;i++) if (!strcasecmp(files[i].path,path)) return (int)i;
    return -1;
}
int vfs_table_init(struct vfs *v,struct vfs_table *t,unsigned drive)
{
    assert(v==&storage && drive==2 && !table_open);
    if (fault()) return -FS_EIO;
    table_open=true; t->vfs=v; return 0;
}
void vfs_table_destroy(struct vfs_table *t)
{ assert(t->vfs==&storage && table_open && !opened); table_open=false; }
int vfs_stat(struct vfs_table *t,const char *path,struct fat_entry *entry)
{
    assert(t->vfs==&storage && table_open && !opened);
    if (fault()) return -FS_EIO;
    int i=file(path);
    if (i<0) return -FS_ENOENT;
    entry->size=files[i].size; return 0;
}
int vfs_open(struct vfs_table *t,const char *path,unsigned flags,enum vfs_share deny,uint8_t attr)
{
    assert(t->vfs==&storage && table_open && !opened && deny==VFS_DENY_ALL && !attr);
    if (fault()) return -FS_EIO;
    active=file(path);
    if (active<0) {
        if (!(flags&VFS_CREATE)) return -FS_ENOENT;
        assert(count<ARRAY_SIZE(files)); active=(int)count++;
        snprintf(files[active].path,sizeof(files[active].path),"%s",path);
    }
    memcpy(files[active].cache,files[active].disk,sizeof(files[active].cache));
    files[active].cached=files[active].size; opened=true; access_flags=flags; return 0;
}
int vfs_read(struct vfs_table *t,int fd,void *buf,size_t size,size_t *done)
{
    assert(t->vfs==&storage && fd==0 && opened && access_flags==VFS_READ && size<=files[active].size);
    if (fault()) return -FS_EIO;
    *done=short_read ? size-1 : size; memcpy(buf,files[active].disk,*done); return 0;
}
int vfs_write(struct vfs_table *t,int fd,const void *buf,size_t size,size_t *done)
{
    assert(t->vfs==&storage && fd==0 && opened && (access_flags&VFS_WRITE));
    assert(!volume.readonly && size<sizeof(files[active].cache));
    if (fault()) return -FS_EIO;
    writes++; *done=short_write ? size-1 : size;
    memcpy(files[active].cache,buf,*done);
    if (*done>files[active].cached) files[active].cached=*done;
    return 0;
}
int vfs_truncate(struct vfs_table *t,int fd,uint64_t size)
{
    assert(t->vfs==&storage && fd==0 && opened && !size && (access_flags&VFS_WRITE));
    assert(!volume.readonly);
    if (fault()) return -FS_EIO;
    /* Migration may remove legacy data only after the complete replacement
     * reached disk. A begin/clear of other keys never touches the legacy. */
    if (!retry_mode && !strcasecmp(files[active].path,LEGACY)) {
        int i=file(KEY); assert(i>=0 && files[i].size>=files[active].size);
        assert(!memcmp(files[i].disk,files[active].disk,files[active].size));
    }
    truncates++; files[active].cached=0; return 0;
}
int vfs_commit(struct vfs_table *t,int fd)
{
    assert(t->vfs==&storage && fd==0 && opened && (access_flags&VFS_WRITE));
    if (reenter) {
        bool previous=true;
        assert(display_attempt_marker(&storage,"other",1,2,NULL,false,&previous,NULL)==-EBUSY && !previous);
    }
    if (fault()) return -FS_EIO;
    memcpy(files[active].disk,files[active].cache,sizeof(files[active].disk));
    files[active].size=files[active].cached; commits++; return 0;
}
int vfs_close(struct vfs_table *t,int fd)
{
    assert(t->vfs==&storage && fd==0 && opened);
    opened=false; return fault() ? -FS_EIO : 0;
}
static void reset(void)
{
    assert(!opened && !table_open);
    memset(files,0,sizeof(files)); count=step=fail_step=commits=migrations=writes=truncates=retry_logs=retained_logs=0;
    reenter=short_read=short_write=retry_mode=false;
    volume=(struct fat_volume){.mounted=true}; memset(&storage,0,sizeof(storage)); storage.volumes[2]=&volume;
}
static void legacy(const char *text)
{
    snprintf(files[0].path,sizeof(files[0].path),"%s",LEGACY);
    snprintf(files[0].disk,sizeof(files[0].disk),"%s",text);
    files[0].size=strlen(text); count=1;
}
static int begin(bool *previous)
{ return display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,LEGACY_LEAF,false,previous,NULL); }
static void reboot(void)
{
    assert(!opened && !table_open);
    for (unsigned i=0;i<count;i++) memset(files[i].cache,0,sizeof(files[i].cache));
    fail_step=step=0; short_read=short_write=false;
}
/* Registry status and user retry (DM8, lead decision 2026-10-23): the real
 * Savage and Trident declarations, plus a device-keyed pattern (tdfx). */
#define TRIDENT_KEY "C:/system/settings/accel-trident-1023-8820.cfg"
#define TRIDENT_FILE "C:/system/settings/trident.cfg"
static const struct display_driver savage_decl={.id="s3savage",.attempt_files={LEGACY_LEAF}};
static const struct display_driver trident_decl={.id="trident",.attempt_files={TRIDENT_LEAF}};
static const struct display_driver tdfx_decl={.id="tdfx",.attempt_files={"tdfx%04x.cfg"}};
static const struct pci_func savage_pci={.vendor=0x5333,.device=0x8c2e};
static const struct pci_func trident_pci={.vendor=0x1023,.device=0x8820};
static const char savage_request[]="driver=s3savage\npci=5333:8c2e\n";
static const char trident_request[]="driver=trident\npci=1023:8820\n";
static void put(const char *path,const char *text)
{
    int i=file(path);
    if (i<0) { assert(count<ARRAY_SIZE(files)); i=(int)count++; snprintf(files[i].path,sizeof(files[i].path),"%s",path); }
    snprintf(files[i].disk,sizeof(files[i].disk),"%s",text); files[i].size=strlen(text);
}
static size_t size_of(const char *path) { int i=file(path); return i<0 ? 0 : files[i].size; }
static int prepare(const struct display_driver *d,const struct pci_func *p,bool *retained)
{ return display_attempt_prepare(&storage,d,p,false,retained); }
static void registry_status(void)
{
    bool retained=true, previous;
    reset(); assert(!prepare(&savage_decl,&savage_pci,&retained) && !retained && !commits && !writes);
    put(KEY,"accel=attempt\n");
    assert(!prepare(&savage_decl,&savage_pci,&retained) && retained && retained_logs==1 && !commits);
    reset(); legacy("accel=attempt\n"); /* status only: no migration, no write */
    assert(!prepare(&savage_decl,&savage_pci,&retained) && retained && size_of(LEGACY) && !commits && !migrations);

    /* Savage retry: the keyed and legacy markers are cleared, then the
     * request is consumed; Savage's own BEGIN may run again. */
    reset(); retry_mode=true; put(KEY,"accel=attempt\nstatus=deadbeef\n"); legacy("accel=attempt\n");
    put(DISPLAY_RETRY_PATH,savage_request);
    assert(!prepare(&savage_decl,&savage_pci,&retained) && !retained && retry_logs==1);
    assert(!size_of(KEY) && !size_of(LEGACY) && !size_of(DISPLAY_RETRY_PATH));
    retry_mode=false; assert(!begin(&previous) && !previous && size_of(KEY)==14);

    /* Trident: its own file and its keyed marker. A stale shared legacy marker
     * is outside Trident's declaration: never read, never cleared. */
    reset(); legacy("accel=attempt\n"); put(TRIDENT_FILE,"driver=trident\nstatus=attempt\n");
    assert(!prepare(&trident_decl,&trident_pci,&retained) && retained);
    reset(); legacy("accel=attempt\n");
    assert(!prepare(&trident_decl,&trident_pci,&retained) && !retained);
    reset(); retry_mode=true; legacy("accel=attempt\n"); put(TRIDENT_FILE,"driver=trident\nstatus=attempt\n");
    put(TRIDENT_KEY,"accel=attempt\n"); put(DISPLAY_RETRY_PATH,savage_request);
    assert(!prepare(&trident_decl,&trident_pci,&retained) && retained); /* another key: consumed only */
    assert(!size_of(DISPLAY_RETRY_PATH) && size_of(TRIDENT_FILE) && size_of(TRIDENT_KEY) && retry_logs==1);
    put(DISPLAY_RETRY_PATH,trident_request);
    assert(!prepare(&trident_decl,&trident_pci,&retained) && !retained && retry_logs==2);
    assert(!size_of(TRIDENT_FILE) && !size_of(TRIDENT_KEY) && !size_of(DISPLAY_RETRY_PATH) && size_of(LEGACY));
    retry_mode=false;

    /* A third declared path is needed when two older 2D markers coexist
     * with a separately retained 3D probe. Retry clears all four records. */
    const struct display_driver three_paths={.id="unichrome",.attempt_files={LEGACY_LEAF,
        "via2d.cfg","accel-3d-unichrome-1106-%04x.cfg"}};
    const struct pci_func three_pci={.vendor=0x1106,.device=0x3122};
    const char *three_files[]={"C:/system/settings/accel-unichrome-1106-3122.cfg",LEGACY,
        "C:/system/settings/via2d.cfg","C:/system/settings/accel-3d-unichrome-1106-3122.cfg"};
    reset(); retry_mode=true;
    for (unsigned i=0;i<ARRAY_SIZE(three_files);i++) put(three_files[i],"attempt\n");
    assert(!prepare(&three_paths,&three_pci,&retained) && retained);
    put(DISPLAY_RETRY_PATH,"driver=unichrome\npci=1106:3122\n");
    assert(!prepare(&three_paths,&three_pci,&retained) && !retained);
    for (unsigned i=0;i<ARRAY_SIZE(three_files);i++) assert(!size_of(three_files[i]));
    assert(!size_of(DISPLAY_RETRY_PATH)); retry_mode=false;

    /* "%04x" is the PCI device id: one Voodoo's record never blocks another. */
    struct pci_func voodoo={.vendor=0x121a,.device=0x0005};
    reset(); put("C:/system/settings/tdfx0005.cfg","attempt\n");
    assert(!prepare(&tdfx_decl,&voodoo,&retained) && retained);
    voodoo.device=0x0009; assert(!prepare(&tdfx_decl,&voodoo,&retained) && !retained);

    /* Malformed, oversized, wrong-case and read-only requests never clear. */
    const char *bad[]={"driver=s3savage\npci=5333:8C2E\n","driver=s3savage\npci=5333:8c2e",
        "driver=s3savage\npci=5333:8c2e\nextra=xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\n"};
    for (unsigned i=0;i<ARRAY_SIZE(bad);i++) {
        reset(); put(KEY,"accel=attempt\n"); put(DISPLAY_RETRY_PATH,bad[i]);
        assert(!prepare(&savage_decl,&savage_pci,&retained) && retained && size_of(KEY) && !size_of(DISPLAY_RETRY_PATH));
    }
    reset(); put(KEY,"accel=attempt\n"); put(DISPLAY_RETRY_PATH,savage_request); volume.readonly=true;
    assert(prepare(&savage_decl,&savage_pci,&retained)==-FS_EROFS && !retained && size_of(KEY) && size_of(DISPLAY_RETRY_PATH));

    /* Cut every storage boundary of a retry and reboot: the request is
     * consumed only after every attempt file reached disk empty. */
    reset(); retry_mode=true; put(KEY,"accel=attempt\n"); legacy("accel=attempt\n"); put(DISPLAY_RETRY_PATH,savage_request);
    assert(!prepare(&savage_decl,&savage_pci,&retained) && !retained);
    unsigned retry_steps=step;
    for (unsigned cut=1;cut<=retry_steps;cut++) {
        reset(); retry_mode=true; put(KEY,"accel=attempt\n"); legacy("accel=attempt\n"); put(DISPLAY_RETRY_PATH,savage_request);
        fail_step=cut; assert(prepare(&savage_decl,&savage_pci,&retained)<0 && !retained);
        assert(size_of(DISPLAY_RETRY_PATH) || (!size_of(KEY) && !size_of(LEGACY)));
        reboot(); assert(!prepare(&savage_decl,&savage_pci,&retained) && !retained);
        assert(!size_of(KEY) && !size_of(LEGACY) && !size_of(DISPLAY_RETRY_PATH) && !table_open && !opened);
    }
    retry_mode=false;

    /* Declarations are leaves of the SETTINGS folder with at most one "%04x":
     * a drive, a path (either separator) or a second conversion is refused. */
    const struct display_driver invalid[]={{.id="x",.attempt_files={"D:/accel.cfg"}},
        {.id="x",.attempt_files={"%s.cfg"}},{.id="x",.attempt_files={"%04x%04x.cfg"}},
        {.id="x",.attempt_files={"C:/system/settings/accel.cfg"}},{.id="x",.attempt_files={"sub/accel.cfg"}},
        {.id="x",.attempt_files={"sub\\accel.cfg"}},{.id="x",.attempt_files={""}},
        {.id="Bad",.attempt_files={0}}, {.id="x",.attempt_3d_mask=1u<<DISPLAY_ATTEMPT_FILES},
        {.id="x",.attempt_3d_mask=1}};
    reset();
    for (unsigned i=0;i<ARRAY_SIZE(invalid);i++) assert(prepare(&invalid[i],&savage_pci,&retained)==-EINVAL && !retained);
    assert(prepare(&savage_decl,NULL,&retained)==-EINVAL && prepare(&savage_decl,&savage_pci,NULL)==-EINVAL);
    assert(!count && !step);
    storage.volumes[2]=NULL; assert(prepare(&savage_decl,&savage_pci,&retained)==-FS_ENOENT);
    /* A sparse declaration retains its original bit position. Exempt only
     * 3D, never a keyed 2D alias, even with a malformed mask. */
    const struct display_driver sparse={.id="s3savage",.attempt_files={0,0,TRIDENT_LEAF},.attempt_3d_mask=1u<<2};
    reset(); put(TRIDENT_FILE,"3d=lost\n");
    assert(!display_attempt_prepare(&storage,&sparse,&savage_pci,true,&retained) && !retained && size_of(TRIDENT_FILE));
    assert(!prepare(&sparse,&savage_pci,&retained) && !retained);
    const struct display_driver alias={.id="s3savage",.attempt_files={"accel-s3savage-5333-8c2e.cfg"},.attempt_3d_mask=1};
    reset(); put(KEY,"accel=attempt\n");
    assert(!display_attempt_prepare(&storage,&alias,&savage_pci,true,&retained) && retained && size_of(KEY));
    puts("registry attempt status: Savage keyed+legacy and Trident private+keyed retained/clean, device-keyed pattern, user retry clear-then-consume across every storage cut, other-key/malformed/read-only requests, invalid declarations PASS");
}
/* fx-t34-reboot: past the programs a shutdown refuses every new attempt
 * BEGIN (nothing new can be durable as "in progress" when storage stops);
 * CLEAR still ends an attempt in progress; open markers are counted. */
void display_attempt_shutdown(bool);
unsigned display_attempts_open(void);
static void shutdown_latch(void)
{
    bool previous=true;
    reset();
    assert(!begin(&previous) && !previous && display_attempts_open()==1);
    display_attempt_shutdown(true);
    /* A new attempt is refused before any write; the open one may clear. */
    unsigned w=writes;
    assert(display_attempt_marker(&storage,"3d-s3savage",0x5333,0x8c2e,NULL,false,&previous,NULL)==-ECANCELED &&
           !previous && writes==w && file("C:/system/settings/accel-3d-s3savage-5333-8c2e.cfg")<0);
    assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,LEGACY_LEAF,true,NULL,NULL));
    assert(!files[file(KEY)].size && display_attempts_open()==0);
    /* Diagnostic history cannot bypass shutdown's cancellation. */
    put(KEY,"accel=attempt\n");
    w=writes;
    assert(begin(&previous)==-ECANCELED && !previous && writes==w);
    /* A refused shutdown reopens BEGIN. */
    display_attempt_shutdown(false);
    assert(!display_attempt_marker(&storage,"3d-s3savage",0x5333,0x8c2e,NULL,false,&previous,NULL) && !previous &&
           display_attempts_open()==1);
    assert(!display_attempt_marker(&storage,"3d-s3savage",0x5333,0x8c2e,NULL,true,NULL,NULL) && display_attempts_open()==0);
    puts("shutdown latch: BEGIN refused (-ECANCELED, nothing written), CLEAR allowed, retained history cannot bypass, reopened on refusal, open count PASS");
}
/* fx-q3cpu round 6 (lead decision 2026-11-22 01:58 item 3): attempt.c names
 * its files through the SETTINGS folder ID, so on a native layout the keyed
 * marker, the declared files and the retry request are in
 * C:/CiukiOS/System/Settings (the physical folder the layout view gave the
 * old logical spelling). The standalone run supplies the layout fact
 * (fs/native_namespace.c); fixtures that include this file bring their own. */
#ifndef main
static bool attempt_native;
bool native_layout_active(void) { return attempt_native; }
static void native_folder(void)
{
    static const char native_key[]="C:/CiukiOS/System/Settings/accel-s3savage-5333-8c2e.cfg";
    static const char native_trident[]="C:/CiukiOS/System/Settings/trident.cfg";
    static const char native_retry[]="C:/CiukiOS/System/Settings/accel-retry.cfg";
    bool previous=true, retained=false;
    reset(); attempt_native=true;
    assert(!begin(&previous) && !previous && size_of(native_key)==14 && file(KEY)<0 && count==1);
    assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,LEGACY_LEAF,true,NULL,NULL) && !size_of(native_key));
    reset(); attempt_native=true; put(native_trident,"driver=trident\nstatus=attempt\n");
    assert(!prepare(&trident_decl,&trident_pci,&retained) && retained && retained_logs==1);
    reset(); attempt_native=true; put(TRIDENT_FILE,"driver=trident\nstatus=attempt\n");   /* the compatibility folder */
    assert(!prepare(&trident_decl,&trident_pci,&retained) && !retained);
    reset(); attempt_native=true; retry_mode=true;
    put(native_trident,"x\n"); put("C:/CiukiOS/System/Settings/accel-trident-1023-8820.cfg","accel=attempt\n");
    put(native_retry,trident_request);
    assert(!prepare(&trident_decl,&trident_pci,&retained) && !retained && retry_logs==1);
    assert(!size_of(native_trident) && !size_of(native_retry) && !size_of("C:/CiukiOS/System/Settings/accel-trident-1023-8820.cfg"));
    retry_mode=false; attempt_native=false;
    reset(); assert(!begin(&previous) && !previous && size_of(KEY)==14);   /* legacy layout: C:/System/Settings */
    assert(!strcmp(files[file(KEY)].path,"C:/System/Settings/accel-s3savage-5333-8c2e.cfg"));
    puts("attempt files through the SETTINGS folder ID: native layout C:/CiukiOS/System/Settings (keyed marker, declared file, retry request), C:/System/Settings otherwise PASS");
}
#endif
#ifdef PRODUCTION_DESCRIPTORS
/* fx-q3lease3 (trial log, Quake III after upd9): the Savage 3D owner's BEGIN
 * committed and then timed out (-205), so its marker stayed non-empty. The
 * production Savage descriptor declared that file without attempt_3d_mask:
 * the next mode set's 2D activation reported "attempt retained", 2D stayed
 * off and the 3D owner's mode_ready wait timed out on every Mesa open.
 * Rows come from the preprocessed production descriptors of every display
 * driver (test_display_driver_model.py). For each declared 3D owner marker
 * (key != driver id) the owner's own BEGIN is left behind exactly as on the
 * trial machine: 2D activation must not be retained. The keyed 2D marker
 * still is (DM8). */
struct production_row {
    const char *symbol, *id, *three;
    uint16_t vendor, device;
    const char *files[DISPLAY_ATTEMPT_FILES];
    uint32_t mask;
};
static const struct production_row production[]={
#include "display_attempt_production.inc"
};
static void production_declarations(void)
{
    unsigned checked=0, open_before=display_attempts_open();
    for (unsigned r=0;r<ARRAY_SIZE(production);r++) {
        const struct production_row *row=&production[r];
        struct display_driver d={.id=row->id,.attempt_3d_mask=row->mask};
        memcpy(d.attempt_files,row->files,sizeof(d.attempt_files));
        const struct pci_func pci={.vendor=row->vendor,.device=row->device};
        bool retained=true, previous=true;
        reset();
        assert(!prepare(&d,&pci,&retained) && !retained);
        if (row->three) {
            assert(!display_attempt_marker(&storage,row->three,row->vendor,row->device,NULL,false,&previous,NULL) && !previous);
            retained=true;
            int e=prepare(&d,&pci,&retained);
            if (e || retained) fprintf(stderr,"%s: 3D owner marker %s vetoes 2D (error=%d)\n",row->symbol,row->three,e);
            assert(!e && !retained);
            assert(!display_attempt_marker(&storage,row->three,row->vendor,row->device,NULL,true,NULL,NULL));
            checked++;
        }
        /* The keyed 2D marker always retains, whatever the mask. */
        reset();
        assert(!display_attempt_marker(&storage,row->id,row->vendor,row->device,NULL,false,&previous,NULL) && !previous);
        retained=false;
        assert(!prepare(&d,&pci,&retained) && retained);
        assert(!display_attempt_marker(&storage,row->id,row->vendor,row->device,NULL,true,NULL,NULL));
    }
    assert(checked && display_attempts_open()==open_before);
    printf("production descriptors: %u 3D owner markers never veto 2D activation, keyed 2D markers retain, %u drivers PASS\n",
        checked,(unsigned)ARRAY_SIZE(production));
}
#endif
int main(void)
{
#ifndef main
    native_folder();
#endif
    shutdown_latch();
    bool previous;
    registry_status();
    reset(); reenter=true;
    assert(!begin(&previous) && !previous && commits==1);
    int key=file(KEY); assert(key>=0 && files[key].size==14);
    reboot(); volume.readonly=true;
    assert(!begin(&previous) && previous && commits==1); /* interrupted fresh attempt */
    volume.readonly=false;
    assert(!display_attempt_marker(&storage,"other",0x5333,0x8c2e,NULL,false,&previous,NULL) && !previous);
    assert(!display_attempt_marker(&storage,"s3savage",0x1234,0x8c2e,NULL,false,&previous,NULL) && !previous);
    assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8a22,NULL,false,&previous,NULL) && !previous);
    assert(count==4 && files[key].size==14);
    assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8a22,NULL,true,NULL,NULL));
    assert(files[key].size==14); /* clearing another key cannot clear ours */
    const char status[]="accel=attempt\nstatus=deadbeef\n";
    assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,NULL,false,NULL,status));
    assert(files[key].size==sizeof(status)-1 && !memcmp(files[key].disk,status,sizeof(status)-1));
    reboot(); assert(!begin(&previous) && previous);
    assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,NULL,true,NULL,NULL));
    assert(!begin(&previous) && !previous);

    reset(); legacy(status);
    assert(!begin(&previous) && previous && migrations==1 && commits==2);
    key=file(KEY); assert(key>=0 && !files[0].size);
    assert(!memcmp(files[key].disk,status,sizeof(status)-1));
    assert(strstr(files[key].disk,"migrated=legacy\n"));
    unsigned migration_steps=step;
    reboot(); assert(!begin(&previous) && previous); /* migration never authorizes a retry */
    /* Fail every storage boundary, reboot, and check at least one durable
     * guard remains. In particular, key commit/close precede legacy truncate. */
    for (unsigned cut=1;cut<=migration_steps;cut++) {
        reset(); legacy(status); fail_step=cut;
        assert(begin(&previous)<0);
        key=file(KEY); assert(files[0].size || (key>=0 && files[key].size));
        reboot(); assert(!begin(&previous) && previous);
        assert(!table_open && !opened);
    }
    for (unsigned kind=0;kind<5;kind++) {
        reset(); legacy(status);
        if (kind==0) volume.readonly=true;
        if (kind==1) files[0].size=300; /* bounded migration refuses oversized data */
        if (kind==2) short_read=true;
        if (kind==3) short_write=true;
        if (kind==4) { /* malformed nonempty legacy content still blocks */
            legacy("unknown legacy bytes\n");
            assert(!begin(&previous) && previous && migrations==1); continue;
        }
        assert(begin(&previous)<0 && previous && files[0].size && !migrations && !truncates);
    }
    reset(); legacy(""); assert(!begin(&previous) && !previous && !migrations && files[0].size==0);
    for (unsigned size=240;size<=241;size++) {
        reset(); legacy("interrupted");
        memset(files[0].disk,'x',size); files[0].size=size;
        int err=begin(&previous);
        assert(previous && (size==240 ? !err && !files[0].size : err<0 && files[0].size==241));
    }
    reset(); legacy(status);
    /* Unrelated adapters do not claim the private legacy mapping. */
    assert(!display_attempt_marker(&storage,"other",1,2,NULL,false,&previous,NULL) && !previous && files[0].size);
    assert(!begin(&previous) && previous);
    reset(); volume.readonly=true; assert(begin(&previous)==-FS_EROFS && !previous && !commits);
    reset(); storage.volumes[2]=NULL; assert(begin(&previous)==-FS_ENOENT);
    reset(); volume.mounted=false; assert(begin(&previous)==-FS_ENOENT);
    reset();
    const char *invalid[]={"","S3savage","../x","a/b","0123456789abcdef","bad.id","a b"};
    for (unsigned i=0;i<ARRAY_SIZE(invalid);i++)
        assert(display_attempt_marker(&storage,invalid[i],1,2,NULL,false,&previous,NULL)==-EINVAL);
    assert(!count && !step);
    puts("keyed display markers: driver/vendor/device isolation, interrupted boot, annotation, legacy migration, all migration storage cuts, read-only/oversized/short I/O, re-entry and invalid IDs PASS");
#ifdef PRODUCTION_DESCRIPTORS
    production_declarations();
#endif
    return 0;
}
