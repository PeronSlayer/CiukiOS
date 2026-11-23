/* SPDX-License-Identifier: MIT
 * Settings-worker-only libreg instance. No registry grammar or transaction
 * implementation is duplicated: compile the SDK units with a bounded arena.
 * Workspace exhaustion returns ENOMEM through the existing unsaved result. */
#define _POSIX_C_SOURCE 200809L
#include <stddef.h>
#include <stdint.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include "master_registry.h"
#include "sound_storage.h"
#include "personal_dir.h"

#define MASTER_WORK_BYTES (4u * 1024u * 1024u)
union master_block { struct { size_t bytes; int available; } h; max_align_t alignment; };
static union { max_align_t alignment; unsigned char bytes[MASTER_WORK_BYTES]; } workspace;
static pthread_mutex_t workspace_lock=PTHREAD_MUTEX_INITIALIZER;
static union master_block *next_block(union master_block *b)
{
    unsigned char *next=(unsigned char *)(b+1)+b->h.bytes;
    return next<workspace.bytes+sizeof(workspace.bytes) ? (union master_block *)next : NULL;
}
static void *master_alloc(size_t n)
{
    size_t align=_Alignof(max_align_t);
    if (!n) n=1;
    if (n>MASTER_WORK_BYTES-align) { errno=ENOMEM; return NULL; }
    n=(n+align-1)/align*align;
    for (union master_block *b=(void *)workspace.bytes;b;b=next_block(b)) {
        if (!b->h.available || b->h.bytes<n) continue;
        if (b->h.bytes>=n+sizeof(*b)+align) {
            union master_block *tail=(void *)((unsigned char *)(b+1)+n);
            tail->h.bytes=b->h.bytes-n-sizeof(*b); tail->h.available=1; b->h.bytes=n;
        }
        b->h.available=0; return b+1;
    }
    errno=ENOMEM; return NULL;
}
static void master_free(void *p)
{
    if (!p) return;
    ((union master_block *)p-1)->h.available=1;
    for (union master_block *b=(void *)workspace.bytes;b;) {
        union master_block *next=next_block(b);
        if (next && b->h.available && next->h.available) b->h.bytes+=sizeof(*b)+next->h.bytes;
        else b=next;
    }
}
static void *master_calloc(size_t count,size_t size)
{
    if (size && count>SIZE_MAX/size) { errno=ENOMEM; return NULL; }
    void *p=master_alloc(count*size); if (p) memset(p,0,count*size); return p;
}
static void *master_realloc(void *p,size_t n)
{
    if (!p) return master_alloc(n);
    if (!n) { master_free(p); return NULL; }
    size_t old=((union master_block *)p-1)->h.bytes;
    if (old>=n) return p;
    void *next=master_alloc(n);
    if (next) { memcpy(next,p,old); master_free(p); }
    return next;
}
static char *master_strdup(const char *s)
{ size_t n=strlen(s)+1; char *p=master_alloc(n); if (p) memcpy(p,s,n); return p; }

#undef malloc
#undef calloc
#undef realloc
#undef strdup
#define malloc master_alloc
#define calloc master_calloc
#define realloc master_realloc
#define free master_free
#define strdup master_strdup
/* Newlib's feature header raises this with _DEFAULT_SOURCE. The included
 * SDK units each declare their original POSIX baseline before their headers. */
#undef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "../../sdk/libreg/registry.c"
#include "../../sdk/libreg/storage.c"
/* The private instance is only opened on the persistent System root. */
struct rt *reg_hardware(uint64_t previous)
{ (void)previous; errno=ENODEV; return NULL; }

/* sec-user-05 (user-security-contract.md K-Q8): mixer levels are a session
 * preference. A profile session saves them in its own personal Desktop root
 * (the directory of CIUKI_PROFILE_SETTINGS, <profile>/Settings/Desktop.reg,
 * owner-writable, under the committed profile; fx-endsave) and
 * the desktop applies them again when the session starts. The machine
 * default (System\Audio, read by the kernel at boot, and SYSTEM/AUDIO.CFG) is
 * never written by an ordinary session; only a profile-less bootstrap
 * desktop keeps the machine root, which the registry broker admits for
 * administrators alone. */
#define PERSONAL_AUDIO_KEY "Desktop\\Audio"
#define PERSONAL_DIRECTORY_MAX 256u
/* fx-endsave: CIUKI_PROFILE_SETTINGS is the desktop.cfg file; the personal
 * root is the directory holding it (reg_settings_directory), never the file
 * name itself, which sec-user-05 turned into a directory. */
static const char *personal_settings(char out[PERSONAL_DIRECTORY_MAX])
{
    /* fx-settings-save: CIUKI_PROFILE_SETTINGS (session desktop), else the
     * CIUKI_SETTINGS a program started by the desktop receives
     * (personal_dir.h); never the machine settings file. */
    const char *s=desk_personal_settings();
    if (!s) return NULL;
    return reg_settings_directory(s,out,PERSONAL_DIRECTORY_MAX) ? NULL : out;
}
static struct reg_root *preference_root(const char *directory,const char **key,char personal_dir[PERSONAL_DIRECTORY_MAX])
{
    const char *personal=personal_settings(personal_dir);
    *key=personal ? PERSONAL_AUDIO_KEY : CIUKI_MASTER_KEY;
    return personal ? reg_open_root_at("Desktop",personal) : reg_open_root_at("System",directory);
}
static void workspace_reset(void)
{
    union master_block *first=(void *)workspace.bytes;
    first->h.bytes=sizeof(workspace.bytes)-sizeof(*first); first->h.available=1;
}
int master_preference_save(const char *directory,unsigned left,unsigned right,unsigned mute)
{
    if (left>100 || right>100 || mute>1) { errno=EINVAL; return -1; }
    int error=pthread_mutex_lock(&workspace_lock);
    if (error) { errno=error; return -1; }
    workspace_reset();
    const char *key; char personal[PERSONAL_DIRECTORY_MAX];
    struct reg_root *r=preference_root(directory,&key,personal);
    int result=r ? reg_set_int32(r,key,CIUKI_MASTER_VALUE,ciuki_master_pack(left,right,mute)) : -1;
    error=errno; reg_close_root(r);
    pthread_mutex_unlock(&workspace_lock); errno=error; return result;
}

/* Each source preference is one registry transaction, using the same bounded
 * private libreg instance as the master. No partially updated stereo pair. */
#include <ciuki/abi.h>
/* Private on-disk record: version, selected mixer line (0 keeps the current
 * mux), then packed Mic/Line/CD/Mix stereo levels. -1 means no saved level. */
struct recording_preferences { uint32_t version, selected; int32_t levels[4]; };
static const unsigned recording_lines[]={CIUKI_MIXER_MIC,CIUKI_MIXER_LINE,CIUKI_MIXER_CD,CIUKI_MIXER_WAVE};
static void recording_preferences_load(struct reg_root *r,const char *key,struct recording_preferences *out)
{
    *out=(struct recording_preferences){.version=1,.levels={-1,-1,-1,-1}};
    struct recording_preferences saved; size_t n=sizeof(saved);
    if (!reg_get_binary(r,key,"RecordingLevels",&saved,&n) && n==sizeof(saved) && saved.version==1 &&
        (!saved.selected || saved.selected==CIUKI_MIXER_MIC || saved.selected==CIUKI_MIXER_LINE ||
         saved.selected==CIUKI_MIXER_CD || saved.selected==CIUKI_MIXER_WAVE)) {
        *out=saved; return;
    }
    /* Upgrade the former shared Recording value, without changing its mux. */
    int32_t packed; unsigned l,right,mute;
    if (reg_get_int32(r,key,"Recording",&packed) ||
        !ciuki_master_unpack(packed&0xffffff,&l,&right,&mute)) return;
    unsigned source=((uint32_t)packed>>24)&7u;
    for (unsigned i=0;i<4;i++) if (recording_lines[i]==source) {
        out->selected=source; out->levels[i]=packed&0xffffff;
    }
}
int line_preference_save(const char *directory,const struct ciuki_mixer_line *line)
{
    if (!line || line->line<1 || line->line>CIUKI_MIXER_TREBLE || line->recording>1 || (line->recording && (line->line==CIUKI_MIXER_MIDI || line->line>=CIUKI_MIXER_MIC_BOOST)) || line->left>100 || line->right>100 || line->mute>1 || line->selected>1) { errno=EINVAL; return -1; }
    if(line->line==CIUKI_MIXER_MIC_BOOST && (line->recording || line->mute || line->selected ||
        line->left!=line->right || (line->left!=0 && line->left!=100))){errno=EINVAL;return -1;}
    if (line->line>=CIUKI_MIXER_BASS && (line->mute || line->selected || line->left!=line->right)) { errno=EINVAL;return -1; }
    int error=pthread_mutex_lock(&workspace_lock);
    if (error) { errno=error; return -1; }
    workspace_reset();
    const char *key; char personal[PERSONAL_DIRECTORY_MAX];
    struct reg_root *r=preference_root(directory,&key,personal);
    int result=-1;
    if (r && line->recording) {
        struct recording_preferences saved; recording_preferences_load(r,key,&saved);
        for (unsigned i=0;i<4;i++) if (recording_lines[i]==line->line)
            saved.levels[i]=ciuki_master_pack(line->left,line->right,line->mute);
        if (line->selected) saved.selected=line->line;
        result=reg_set_binary(r,key,"RecordingLevels",&saved,sizeof(saved));
        /* audio_lines_load() restores the machine's recording source at boot
         * from the legacy packed value: keep it for the selected line. */
        for (unsigned i=0;!result && saved.selected && i<4;i++)
            if (recording_lines[i]==saved.selected && saved.levels[i]>=0)
                result=reg_set_int32(r,key,"Recording",saved.levels[i]|(int32_t)(saved.selected<<24));
    } else if (r) {
        char name[16]; snprintf(name,sizeof(name),"Source%u",line->line);
        result=reg_set_int32(r,key,name,ciuki_master_pack(line->left,line->right,line->mute));
    }
    error=errno; reg_close_root(r);
    pthread_mutex_unlock(&workspace_lock); errno=error; return result;
}
/* sec-user-05: the session's saved levels, applied through the desktop's
 * designated mixer descriptor (observer for recording, delegated control
 * for playback/master; session scope, never a machine save). Absent
 * values keep the current machine default. Returns the number of levels
 * applied, or -1 with errno when the personal root cannot be read. */
int mixer_preferences_restore(int fd,int (*apply)(int,unsigned,void *,size_t))
{
    char directory[PERSONAL_DIRECTORY_MAX];
    const char *personal=personal_settings(directory);
    if (!personal || fd<0 || !apply) return 0;
    int error=pthread_mutex_lock(&workspace_lock);
    if (error) { errno=error; return -1; }
    workspace_reset();
    struct reg_root *r=reg_open_root_at("Desktop",personal);
    int applied=0; error=r ? 0 : errno;
    /* fx-animfluid round 4: the master, every line and the recording levels
     * from the open's snapshot; unheld, each value refreshed the root (a
     * dozen whole-file reads at every session start). A failed hold only
     * leaves the reads unheld. */
    if (r) (void)reg_hold(r);
    int32_t packed; unsigned left, right, mute;
    if (r && !reg_get_int32(r,PERSONAL_AUDIO_KEY,CIUKI_MASTER_VALUE,&packed) && ciuki_master_unpack(packed,&left,&right,&mute)) {
        struct ciuki_mixer_master m={.version=1,.size=sizeof(m),.left=left,.right=right,.mute=mute};
        if (!apply(fd,0,&m,sizeof(m))) applied++;
    }
    for (unsigned i=1; r && i<=CIUKI_MIXER_TREBLE; i++) {
        char name[16]; snprintf(name,sizeof(name),"Source%u",i);
        if (reg_get_int32(r,PERSONAL_AUDIO_KEY,name,&packed) ||
            !ciuki_master_unpack(packed,&left,&right,&mute)) continue;
        struct ciuki_mixer_line line={.version=1,.size=sizeof(line),.line=i,
            .left=left,.right=right,.mute=mute};
        if (!apply(fd,1,&line,sizeof(line))) applied++;
    }
    if (r) {
        struct recording_preferences saved; recording_preferences_load(r,PERSONAL_AUDIO_KEY,&saved);
        for (unsigned i=0;i<4;i++) {
            if (!ciuki_master_unpack(saved.levels[i],&left,&right,&mute)) continue;
            struct ciuki_mixer_line line={.version=1,.size=sizeof(line),.line=recording_lines[i],.recording=1,
                .left=left,.right=right,.mute=mute,.selected=saved.selected==recording_lines[i]};
            if (!apply(fd,1,&line,sizeof(line))) applied++;
        }
    }
    reg_close_root(r);
    pthread_mutex_unlock(&workspace_lock);
    if (error) { errno=error; return -1; }
    return applied;
}

/* fx-endsave: repair a profile written by the sec-user-05 layout defect.
 * Its personal Desktop root was created as <settings>/Desktop.reg, which made
 * the settings FILE name (<profile>/Settings/desktop.cfg) a directory; every
 * later replacement of desktop.cfg then failed with EISDIR (POSIX rename:
 * "newpath is an existing directory, but oldpath is not a directory"), so
 * the desktop said "Settings not saved: Is a directory (21)" at each log-off
 * and could not read its settings at the next session start.
 *
 * The stray root is first recovered by libreg (an interrupted commit is
 * completed or rolled back), then moved to its place beside desktop.cfg
 * unless a root already lives there (that one is newer: only fixed code
 * writes it). The emptied directory is removed; a directory still holding
 * anything else is renamed aside to "<settings>.old", never deleted, so the
 * settings file can be written again. Returns 1 repaired, 0 nothing to do,
 * -1 with errno. Called at session start before any reader or writer. */
int personal_root_repair(const char *settings)
{
    struct stat st;
    if (!settings || settings[0]!='/' || strlen(settings)>=200) { errno=EINVAL; return -1; }
    if (stat(settings,&st)) return errno==ENOENT ? 0 : -1;
    if (!S_ISDIR(st.st_mode)) return 0;
    char parent[PERSONAL_DIRECTORY_MAX], stray[PERSONAL_DIRECTORY_MAX+16], target[PERSONAL_DIRECTORY_MAX+16];
    if (reg_settings_directory(settings,parent,sizeof(parent))) return -1;
    snprintf(stray,sizeof(stray),"%s/Desktop.reg",settings);
    snprintf(target,sizeof(target),"%s/Desktop.reg",parent);
    int error=pthread_mutex_lock(&workspace_lock);
    if (error) { errno=error; return -1; }
    workspace_reset();
    struct reg_root *r=reg_open_root_at("Desktop",settings);   /* reg_load runs reg_recover */
    int recovered=r!=NULL;
    reg_close_root(r);
    pthread_mutex_unlock(&workspace_lock);
    if (recovered && !stat(stray,&st) && S_ISREG(st.st_mode)) {
        if (stat(target,&st)) {
            if (errno!=ENOENT) return -1;
            if (rename(stray,target)) return -1;
            (void)sync_installed(target);
        }
    }
    if (!rmdir(settings)) { (void)sync_directory(settings); return 1; }
    if (errno!=ENOTEMPTY && errno!=EEXIST) return -1;
    char aside[PERSONAL_DIRECTORY_MAX+8];
    /* A previous repair may have kept unrelated content. Never replace its
     * backup (even an empty directory); use the next free bounded name. The
     * profile startup owns this migration before its writers are started. */
    unsigned slot;
    for (slot=0;slot<100;slot++) {
        if (slot) snprintf(aside,sizeof(aside),"%s.old.%u",settings,slot);
        else snprintf(aside,sizeof(aside),"%s.old",settings);
        if (stat(aside,&st)) {
            if (errno!=ENOENT) return -1;
            break;
        }
    }
    if (slot==100) { errno=EEXIST; return -1; }
    if (rename(settings,aside)) return -1;
    (void)sync_directory(settings);
    return 1;
}
