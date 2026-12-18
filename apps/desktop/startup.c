/* G21 startup snapshot and persistent selection. SPDX-License-Identifier: MIT */
#include "startup.h"
#include "../../sdk/libreg/extfold.h"   /* fx-f9update round 5: extensions by the registry's folding */
#include "win32_adapter.h"
#include "profile.h"
#include "welcome_policy.h"
#include <ciuki/registry.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
const char *desk_startup_source(unsigned source)
{
    static const char *const names[]={"HKLM RunServicesOnce", "HKLM RunServices", "HKLM RunOnce",
        "HKCU RunOnce", "HKLM Run", "HKCU Run", "StartUp folder"}; /* l10n-ignore */
    return source<7 ? names[source] : "Unknown";
}
/* Hash only selects a key: the complete identity is verified before use. */
static void policy_key(const struct desk_startup_entry *e, char key[64])
{
    uint64_t hash=14695981039346656037ull;
    for (const unsigned char *p=(const unsigned char *)e->name;*p;p++) { hash^=*p; hash*=1099511628211ull; }
    snprintf(key,64,"Desktop\\Startup\\%u-%016llx",e->source,(unsigned long long)hash);
}
static int selection(struct reg_root *root, struct desk_startup_entry *e)
{
    char key[64], name[1021]; policy_key(e,key); size_t n=sizeof(name);
    e->enabled=1;
    if (reg_get_string(root,key,"Identity",name,&n)) return errno==ENOENT ? 0 : -errno;
    if (strcmp(name,e->name)) return -EEXIST;
    return reg_get_bool(root,key,"Enabled",&e->enabled) ? -errno : 0;
}
int desk_startup_enable_at(const char *registry, const struct desk_startup_entry *e, int enabled)
{
    if (!e || e->source>6 || !memchr(e->name,0,sizeof(e->name))) return -EINVAL;
    struct reg_root *root=reg_open_root_at("Desktop",registry); if (!root) return -errno;
    char key[64], identity[1021]; policy_key(e,key); size_t size=sizeof(identity);
    int result=0;
    if (!reg_get_string(root,key,"Identity",identity,&size)) {
        if (strcmp(identity,e->name)) result=-EEXIST;
    } else if (errno!=ENOENT) result=-errno;
    if (!result && (reg_set_string(root,key,"Identity",e->name) || reg_set_bool(root,key,"Enabled",!!enabled))) result=-errno;
    reg_close_root(root); return result;
}
static int folder_entries(const char *folder, struct desk_startup_entry *out, unsigned used, unsigned cap)
{
    DIR *dir=opendir(folder); if (!dir) return errno==ENOENT ? (int)used : -errno;
    int result=0; struct dirent *de;
    for (;;) {
        errno=0; de=readdir(dir);
        if (!de) { if (errno) result=-errno; break; }
        if (de->d_name[0]=='.') continue;
        char path[260]; int n=snprintf(path,sizeof(path),"%s/%s",folder,de->d_name);
        if (n<0 || (unsigned)n>=sizeof(path)) { result=-ENAMETOOLONG; break; }
        struct stat st; if (stat(path,&st)) { result=-errno; break; }
        if (!S_ISREG(st.st_mode)) continue;
        int link=ciuki_reg_suffix(path,".lnk")!=NULL;
        if (!link && desk_w32_identify(path)<0) continue;
        if (used==cap) { result=-EOVERFLOW; break; }
        struct desk_startup_entry *e=&out[used]; memset(e,0,sizeof(*e));
        e->source=6; snprintf(e->name,sizeof(e->name),"%s",de->d_name);
        snprintf(e->command,sizeof(e->command),"%s",path);
        if (link) {
            uint8_t *bytes=malloc(DESK_LINK_BYTES+1); if (!bytes) { result=-ENOMEM; break; }
            FILE *f=fopen(path,"rb"); if (!f) { free(bytes); result=-errno; break; }
            size_t count=fread(bytes,1,DESK_LINK_BYTES+1,f);
            int bad=ferror(f); if (fclose(f)) bad=1;
            if (bad || !desk_link_decode(bytes,(unsigned)count,&e->launch)) e->error=-EINVAL;
            free(bytes);
        } else {
            snprintf(e->launch.label,sizeof(e->launch.label),"Startup");
            strcpy(e->launch.target,path); e->launch.show=1;
        }
        used++;
    }
    if (closedir(dir) && !result) result=-errno;
    return result ? result : (int)used;
}
/* sec-user-05 (Windows XP): the All Users StartUp folder (folder,
 * CSIDL_COMMON_STARTUP) and then the current user's (personal,
 * CSIDL_STARTUP); Microsoft documents no order between them. */
/* fx-instacc: *step names the part of the snapshot that failed, for the
 * worker's failure record (acc-installer-restart 1eeb69bb logged only
 * "startup: snapshot failed: 84" at the second boot, with HKLM RunOnce
 * holding one entry; EILSEQ comes from none of these sources, only from
 * a kernel path or FAT name check). l10n-ignore: diagnostic tokens. */
static int list_folders(const char *folder, const char *personal, const char *registry,
                        struct desk_startup_entry *out, unsigned cap, const char **step)
{
    if (!out || !cap || cap>DESK_STARTUP_MAX) return -EINVAL;
    *step="registry"; /* l10n-ignore */
    int n=ciuki_win32_startup_list(out,cap); if (n<0) return n;
    if ((unsigned)n>cap) return -EOVERFLOW;
    *step="folder"; /* l10n-ignore */
    n=folder_entries(folder,out,(unsigned)n,cap); if (n<0) return n;
    *step="personal-folder"; /* l10n-ignore */
    if (personal && *personal && strcmp(personal,folder)) { n=folder_entries(personal,out,(unsigned)n,cap); if (n<0) return n; }
    *step="desktop-root"; /* l10n-ignore */
    struct reg_root *root=reg_open_root_at("Desktop",registry); if (!root) return -errno;
    int error=0;
    (void)reg_hold(root);   /* fx-animfluid round 4: two values an entry from one snapshot, not two refreshes each */
    *step="selection"; /* l10n-ignore */
    for (int i=0;i<n && !error;i++) error=selection(root,&out[i]);
    reg_close_root(root); return error ? error : n;
}
int desk_startup_list_folders_at(const char *folder, const char *personal, const char *registry,
                                 struct desk_startup_entry *out, unsigned cap)
{
    const char *step=NULL;
    return list_folders(folder,personal,registry,out,cap,&step);
}
static int list_at(const char *folder, const char *registry, struct desk_startup_entry *out, unsigned cap,
                   const char **step)
{
    char personal[192];
    return list_folders(folder,profile_folder(personal,sizeof(personal),"Start Menu/Programs/StartUp") ? personal : NULL, /* l10n-ignore */
                        registry,out,cap,step);
}
int desk_startup_list_at(const char *folder, const char *registry, struct desk_startup_entry *out, unsigned cap)
{
    const char *step=NULL;
    return list_at(folder,registry,out,cap,&step);
}
int desk_startup_execute(struct desk_startup_entry *entries, unsigned count, int skip,
                         int (*consume)(const struct desk_startup_entry *),
                         int (*launch)(const struct desk_launch_record *))
{
    if (skip) return 0;
    if (!entries || count>DESK_STARTUP_MAX || !consume || !launch) return -EINVAL;
    int first=0;
    for (unsigned i=0;i<count;i++) {
        struct desk_startup_entry *e=&entries[i]; if (!e->enabled) continue;
        int error=e->error;
        if (!error && (e->source==0 || e->source==2 || e->source==3)) error=consume(e);
        if (!error) { int pid=launch(&e->launch); if (pid<0) error=pid; }
        if (error) { if (!first) first=error; fprintf(stderr,"startup: %s: %s: error %d\n",desk_startup_source(e->source),e->name,-error); }
    }
    return first;
}
unsigned desk_startup_leave_machine_once(struct desk_startup_entry *entries, unsigned count)
{
    unsigned kept=0;
    for (unsigned i=0;i<count;i++) {
        if (desk_startup_journalled(entries[i].source)) {
            fprintf(stderr,"startup: %s: %s: left to the restart journals\n",desk_startup_source(entries[i].source),entries[i].name); /* l10n-ignore */
            continue;
        }
        if (kept!=i) entries[kept]=entries[i];
        kept++;
    }
    return kept;
}
static int startup_launch(const struct desk_launch_record *record)
{
    int result=-EBUSY;
    for (unsigned retry=0;retry<100;retry++) {
        result=ciuki_win32_shell_launch(record);
        if (result!=-EBUSY && result!=-EAGAIN) return result;
        struct timespec pause={.tv_sec=0,.tv_nsec=100000000}; nanosleep(&pause,NULL);
    }
    return result;
}
/* The snapshot's locations; constant strings that outlive the worker. */
struct startup_paths { const char *folder, *registry; int logon; };
static struct startup_paths startup_paths={DESK_STARTUP_FOLDER,REG_DIRECTORY,0};
static unsigned startup_completed, startup_welcome;
int desk_welcome_wanted_at(const char *registry)
{
    struct reg_root *root=reg_open_root_at("Desktop",registry); if (!root) return 0;
    int show=1;
    if (reg_get_bool(root,WELCOME_KEY,WELCOME_SHOW_VALUE,&show) && errno!=ENOENT) show=0;
    reg_close_root(root); return !!show;
}
int desk_startup_welcome_take(void) { return (int)__atomic_exchange_n(&startup_welcome,0u,__ATOMIC_ACQ_REL); }
unsigned desk_startup_completed(void) { return __atomic_load_n(&startup_completed,__ATOMIC_ACQUIRE); }
/* fx-instacc round 5 (D12): workers begun; started > completed = a pass is running. */
static unsigned startup_started;
unsigned desk_startup_started(void) { return __atomic_load_n(&startup_started,__ATOMIC_ACQUIRE); }
static void *startup_thread(void *arg)
{
    const struct startup_paths *paths=arg;
    struct desk_startup_entry *entries=calloc(DESK_STARTUP_MAX,sizeof(*entries));
    if (!entries) { fprintf(stderr,"startup: out of memory\n"); __atomic_add_fetch(&startup_completed,1,__ATOMIC_RELEASE); return NULL; }
    int n=-EPIPE; const char *step="ready"; /* l10n-ignore: the w32srv readiness wait */
    for (unsigned retry=0;retry<50;retry++) {
        if (!desk_w32_ready()) { n=list_at(paths->folder,paths->registry,entries,DESK_STARTUP_MAX,&step); break; }
        struct timespec pause={.tv_sec=0,.tv_nsec=200000000}; nanosleep(&pause,NULL);
    }
    if (n>=0) {
        fprintf(stderr,"startup: snapshot ready entries=%d\n",n);
        if (paths->logon) n=(int)desk_startup_leave_machine_once(entries,(unsigned)n);   /* fx-instacc round 3 */
        (void)desk_startup_execute(entries,(unsigned)n,0,ciuki_win32_startup_consume,startup_launch);
    }
    else fprintf(stderr,"startup: snapshot failed: %d step=%s\n",-n,step); /* fx-instacc: the failing step */
    /* fx-bc-ux1; fx-sfix-r7 (review P2): its own statement. Inserted
     * between the snapshot's if and else, it took the else over: a hidden
     * Welcome logged "snapshot failed" after every good snapshot and a
     * shown one hid every real failure. */
    if (desk_welcome_wanted_at(paths->registry)) __atomic_store_n(&startup_welcome,1u,__ATOMIC_RELEASE);
    free(entries); __atomic_add_fetch(&startup_completed,1,__ATOMIC_RELEASE); return NULL;
}
/* fx-desk-threads: -EAGAIN when no thread is available; the caller's gate
 * retries (desk_startup_refused) instead of reporting it. */
int desk_startup_begin_at(int skip, int logon, const char *folder, const char *registry)
{
    if (skip) return 0;
    if (!folder || !registry) return -EINVAL;
    static struct startup_paths custom[2];   /* [logon] */
    const struct startup_paths *paths=&startup_paths;
    if (logon || strcmp(folder,startup_paths.folder) || strcmp(registry,startup_paths.registry)) {
        struct startup_paths *c=&custom[logon?1:0];
        c->folder=folder; c->registry=registry; c->logon=logon?1:0; paths=c;
    }
    pthread_attr_t attr; int error=pthread_attr_init(&attr); if (error) return -error;
    error=pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED);
    /* counted before the thread exists: a finished worker never appears to run longer */
    if (!error) __atomic_add_fetch(&startup_started,1,__ATOMIC_ACQ_REL);
    pthread_t thread; if (!error) error=pthread_create(&thread,&attr,startup_thread,(void *)paths);
    if (error) __atomic_sub_fetch(&startup_started,1,__ATOMIC_ACQ_REL);
    pthread_attr_destroy(&attr); return -error;
}
int desk_startup_begin(int skip, int logon) { return desk_startup_begin_at(skip,logon,desk_startup_folder(),REG_DIRECTORY); }
