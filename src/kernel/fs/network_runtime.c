/* Kernel MPR: verified profile persistence and session control.
 * SPDX-License-Identifier: MIT */
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/security.h>
#include <ciuki/system_settings.h>
#include <ciuki/entropy.h>
#include "network_runtime.h"
#include "network_smb.h"
#include "pwl_crypt.h"
extern struct np_smb_transport network_tcp_transport;
/* WNetAddConnection2(RESOURCETYPE_PRINT): a device-less printer connection. */
_Static_assert(NP_PRINT==CIUKI_NETWORK_PRINT,"printer connection flag");
_Static_assert(NP_SAVE_PASSWORD==CIUKI_NETWORK_SAVE_PASSWORD && NP_CACHE_NETWORK==CIUKI_NETWORK_CACHE_SHARE &&
               NP_CACHE_ANY==CIUKI_NETWORK_CACHE_ANY,"password list ABI");
static struct vfs *system_vfs;
static int policy_load(struct vfs *);
static fs_lock sessions_lock;
struct restored_session { struct np_identity id; char profile[64]; };
/* fx-sshfix: console sessions and the REMOTE logon sessions of SSH (ACTIVE
 * and ending, security.c REMOTE_SLOTS) each restore their own identity. */
static struct restored_session restored[CIUKI_SECURITY_SESSION_MAX + 2u * CIUKI_SECURITY_REMOTE_SESSION_MAX];
#pragma weak security_session_query /* harnesses without security.c reap nothing */
#pragma weak proc_supervisor
#pragma weak network_print_security /* harnesses without the print runtime answer EOPNOTSUPP */
/* fx-pointprint c23: the password list is sealed with the session key (pwl_crypt.c, src/kernel/lib/sha256.c). Harnesses that do not link it keep the
 * list in memory only (-EOPNOTSUPP); build_kernel.py's check_weak_resolved makes the canonical kernel fail the build if they are missing. */
#pragma weak pwl_seal
#pragma weak pwl_open
#pragma weak entropy_get
/* fx-sshfix: releases the identity of every session that has ended. A
 * console session is released by PID 1's drain when it starts closing
 * (secure_console.c); a REMOTE session has no drain, so its identity (its
 * drive mappings and unlocked password list) is released here once the
 * kernel reports the session DEAD. Called with sessions_lock held. */
static unsigned reap_locked(void)
{
    unsigned released=0;
    if(!security_session_query || !proc_supervisor || !system_vfs) return 0;
    for(unsigned i=0;i<ARRAY_SIZE(restored);i++) {
        uint32_t state=0,id=restored[i].id.session;
        if(!id || (!security_session_query(proc_supervisor(),id,&state) && state!=CIUKI_SECURITY_SESSION_DEAD)) continue;
        np_logoff(system_vfs->network,restored[i].id); memset(&restored[i],0,sizeof(restored[i])); released++;
    }
    return released;
}
struct profile_file { uint32_t magic, version, count; struct np_mapping maps[NP_CONNECTIONS]; };
static void erase(void *p,size_t n) { volatile uint8_t *s=p; while(n--) *s++=0; }
static bool terminated(const char *p,size_t n) { while(n--) if(!*p++) return true; return false; }
int network_identity(const struct security_subject *s,struct np_identity *out)
{
    if(!s || !security_subject_live(s)) return -EACCES;
    const struct ciuki_credential *c=security_subject_credential(s);
    if(!c || !c->session_id) return -EACCES;
    *out=(struct np_identity){c->uid,c->session_id}; return 0;
}
static uint32_t occupied(void *ctx)
{
    struct vfs *v=ctx; uint32_t mask=0;
    vfs_lock(v,0);
    for(unsigned i=0;i<26;i++) if(vfs_letter_taken(v,i)) mask|=1u<<i;
    vfs_unlock(v); return mask;
}
static const char *profile_for(struct np_identity id)
{
    for(unsigned i=0;i<ARRAY_SIZE(restored);i++)
        if(restored[i].id.uid==id.uid && restored[i].id.session==id.session) return restored[i].profile;
    return 0;
}
static int profile_path(struct np_identity id,char *out,unsigned size,const char *leaf)
{
    /* Re-read the immutable verified session record. Save runs under the
     * router mutex; taking sessions_lock here would invert restore's order. */
    struct ciuki_security_profile profile; int e=security_session_profile(id.session,&profile);
    if(e) return e;
    if(profile.uid!=id.uid || !profile.path_bytes || profile.path_bytes>sizeof(profile.path) ||
       profile.path[profile.path_bytes-1] || profile.path[0]!='/' || profile.path[1]=='/') return -EACCES;
    int n=ksnprintf(out,size,"%s/%s",profile.path,leaf);
    return n<0 || (unsigned)n>=size ? -ENAMETOOLONG : 0;
}
/* Called with the provider mutex held. Only local profile paths are used;
 * these kernel tables cannot resolve session maps or reenter the provider. */
static int save(void *ctx,struct np_identity id,const struct np_mapping *m,unsigned count)
{
    struct vfs *v=ctx; if(count>NP_CONNECTIONS) return -EINVAL;
    struct profile_file *f=fs_contig_alloc(sizeof(*f));
    struct vfs_table *t=fs_contig_alloc(sizeof(*t));
    if(!f || !t) { fs_contig_free(f,sizeof(*f)); fs_contig_free(t,sizeof(*t)); return -ENOMEM; }
    memset(f,0,sizeof(*f)); f->magic=0x3152504e; f->version=1; f->count=count;
    memcpy(f->maps,m,count*sizeof(*m));
    char target[128],temp[128]; int e=profile_path(id,target,sizeof(target),"NETWORK.DAT");
    if(!e) e=profile_path(id,temp,sizeof(temp),"NETWORK.NEW");
    bool initialized=false;
    if(!e) { e=px_error(vfs_table_init(v,t,2)); initialized=!e; }
    int h=e ? e : vfs_open(t,temp,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_ALL,0);
    if(!e && h<0) e=px_error(h);
    if(h>=0) {
        size_t done=0,bytes=12+count*sizeof(*m);
        e=px_error(vfs_write(t,h,f,bytes,&done));
        if(!e && done!=bytes) e=-EIO;
        if(!e) e=px_error(vfs_commit(t,h));
        int close=px_error(vfs_close(t,h)); if(!e) e=close;
    }
    if(!e) {
        /* FAT rename-replace publishes one directory transaction. A failed
         * replacement keeps NETWORK.DAT authoritative; NEW is never loaded. */
        struct px_namespace *s=0;
        e=files_attach(v,&s);
        if(!e) { vfs_lock(v,0); e=px_rename_locked(s,s->root,temp,target); vfs_unlock(v); }
    }
    if(initialized) { if(e) (void)vfs_delete(t,temp); vfs_table_destroy(t); }
    erase(f,sizeof(*f)); fs_contig_free(f,sizeof(*f)); fs_contig_free(t,sizeof(*t)); return e;
}
/* fx-bc-nw3: the user's password list. Windows 98 keeps USERNAME.PWL in
 * the Windows folder, encrypted with the logon password. fx-pointprint c23
 * (owner decision 2026-11-28): the ACCOUNT service derives a key from the logon
 * password at logon and hands it to the per-session key store of the router
 * (CIUKI_NETWORK_LOGON_KEY); the list is sealed with it (pwl_crypt.h: HMAC-SHA-256
 * counter encryption, encrypt-then-MAC), so the file is unreadable without that
 * logon. Byte compatibility with real PWL files is not required. A session
 * without a key (remote or restored sessions, safe mode, no logon through
 * ACCOUNT) keeps its list in memory only: nothing is read from or written to the
 * file. The file lives under the SYSTEM-only /System/Security tree (policy SECRET: no user, administrator
 * or program reads it), one file per account, written atomically. The
 * folder is the SECURITY folder by its folder ID (fx-folderids). */
struct pwl_file { uint32_t magic, version, count; struct np_cached entries[NP_CACHE]; };
/* The sealed file: PWL_SEALED_BYTES of a full list at most. */
#define PWL_SEALED_MAX PWL_SEALED_BYTES(sizeof(((struct pwl_file *)0)->entries))
/* drive: "C:" for the VFS table (vfs_open/vfs_delete), "" for the POSIX
 * namespace (px_rename_locked takes namespace paths: px_validate refuses a
 * DOS drive prefix with EINVAL, fx-folderids round 2). */
/* The three files of one account: the list itself, the temporary file every atomic write goes through, and (fx-pointprint c25) the re-key journal:
 * the list sealed under the NEW key of a password change that is not committed yet (see network_pwl_rekey_prepare). FILE/TEMP keep the old bool values. */
enum pwl_kind { PWL_KIND_FILE=0, PWL_KIND_TEMP=1, PWL_KIND_JOURNAL=2 };
static int pwl_path(uint32_t uid,char *out,unsigned size,enum pwl_kind kind,const char *drive)
{
    char leaf[24];
    int n=ksnprintf(leaf,sizeof(leaf),"PWL%u.%s",(unsigned)uid,kind==PWL_KIND_TEMP ? "NEW" : kind==PWL_KIND_JOURNAL ? "RKY" : "PWL");
    return n<0 || (unsigned)n>=sizeof(leaf) || !folder_path(out,size,drive,FOLDER_ID_SECURITY,leaf) ? -ENAMETOOLONG : 0;
}
/* A fresh nonce for every sealed file: the kernel pool; harnesses without it use a counter (never repeated within a run). */
static int pwl_nonce(uint8_t nonce[PWL_NONCE_BYTES])
{
    static uint32_t counter;
    if(entropy_get) return entropy_get(nonce,PWL_NONCE_BYTES);
    memset(nonce,0,PWL_NONCE_BYTES); nonce[0]=(uint8_t)++counter; nonce[1]=(uint8_t)(counter>>8); nonce[2]=(uint8_t)(counter>>16); nonce[3]=(uint8_t)(counter>>24);
    return 0;
}
/* Seal list under key and replace the file `kind` (the list or the re-key journal) atomically (temporary file, commit, rename). */
static int pwl_write_kind(struct vfs *v,struct np_identity id,enum pwl_kind kind,const uint8_t key[PWL_KEY_BYTES],const struct np_cached *list,unsigned count)
{
    uint8_t nonce[PWL_NONCE_BYTES];
    if(!pwl_seal) return -EOPNOTSUPP;
    struct np_cached *plain=fs_contig_alloc(NP_CACHE*sizeof(*plain)); uint8_t *sealed=fs_contig_alloc(PWL_SEALED_MAX);
    struct vfs_table *t=fs_contig_alloc(sizeof(*t));
    if(!plain || !sealed || !t) { fs_contig_free(plain,NP_CACHE*sizeof(*plain)); fs_contig_free(sealed,PWL_SEALED_MAX); fs_contig_free(t,sizeof(*t)); return -ENOMEM; }
    memcpy(plain,list,count*sizeof(*list));
    for(unsigned i=0;i<count;i++) plain[i].session=0;
    size_t bytes=0; int e=pwl_nonce(nonce);
    if(!e) e=pwl_seal(key,nonce,id.uid,count,sizeof(*plain),plain,sealed,PWL_SEALED_MAX,&bytes);
    erase(plain,NP_CACHE*sizeof(*plain)); fs_contig_free(plain,NP_CACHE*sizeof(*plain));
    char target[64],temp[64],px_target[64],px_temp[64];
    if(!e) e=pwl_path(id.uid,target,sizeof(target),kind,"C:");
    if(!e) e=pwl_path(id.uid,temp,sizeof(temp),PWL_KIND_TEMP,"C:");
    if(!e) e=pwl_path(id.uid,px_target,sizeof(px_target),kind,"");
    if(!e) e=pwl_path(id.uid,px_temp,sizeof(px_temp),PWL_KIND_TEMP,"");
    bool initialized=false;
    if(!e) { e=px_error(vfs_table_init(v,t,2)); initialized=!e; }
    int h=e ? e : vfs_open(t,temp,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_ALL,0);
    if(!e && h<0) e=px_error(h);
    if(h>=0) {
        size_t done=0;
        e=px_error(vfs_write(t,h,sealed,bytes,&done)); if(!e && done!=bytes) e=-EIO;
        if(!e) e=px_error(vfs_commit(t,h));
        int close=px_error(vfs_close(t,h)); if(!e) e=close;
    }
    if(!e) { struct px_namespace *s=0; e=files_attach(v,&s);
        if(!e) { vfs_lock(v,0); e=px_rename_locked(s,s->root,px_temp,px_target); vfs_unlock(v); } }
    if(initialized) { if(e) (void)vfs_delete(t,temp); vfs_table_destroy(t); }
    erase(sealed,PWL_SEALED_MAX); fs_contig_free(sealed,PWL_SEALED_MAX); fs_contig_free(t,sizeof(*t)); return e;
}
static int pwl_write(struct vfs *v,struct np_identity id,const uint8_t key[PWL_KEY_BYTES],const struct np_cached *list,unsigned count)
{ return pwl_write_kind(v,id,PWL_KIND_FILE,key,list,count); }
/* Called by the router with its lock held (cache_save): np_session_key_locked. */
static int save_cache(void *ctx,struct np_identity id,const struct np_cached *list,unsigned count)
{
    struct vfs *v=ctx; uint8_t key[PWL_KEY_BYTES];
    if(count>NP_CACHE) return -EINVAL;
    /* No key, no file: the list stays in memory for this session (see above). */
    if(np_session_key_locked(v->network,id,key)) return 0;
    int e=pwl_write(v,id,key,list,count);
    erase(key,sizeof(key)); return e;
}
/* The kernel's first password lists were plaintext (PWL1, version 1). Validate the entries every format carries. */
static bool pwl_entries_valid(const struct np_cached *list,unsigned count,uint32_t uid)
{
    for(unsigned i=0;i<count;i++) {
        const struct np_cached *c=&list[i];
        if(c->uid!=uid || !terminated(c->resource,sizeof(c->resource)) || !terminated(c->user,sizeof(c->user)) ||
           !terminated(c->domain,sizeof(c->domain)) || !terminated(c->password,sizeof(c->password)) || c->type>255) return false;
    }
    return true;
}
/* Read the user's stored list and open it under key. 0 with *count entries (*legacy set for a plaintext PWL1 list); -ENOENT without a file; any other error
 * for a file that is damaged, sealed under another key or invalid. */
static int pwl_load_kind(struct vfs *v,struct np_identity id,enum pwl_kind kind,const uint8_t key[PWL_KEY_BYTES],struct np_cached *list,unsigned *count,bool *legacy)
{
    uint8_t *raw=fs_contig_alloc(PWL_SEALED_MAX+sizeof(struct pwl_file)); struct vfs_table *t=fs_contig_alloc(sizeof(*t));
    char path[64]; int e=!raw || !t ? -ENOMEM : pwl_path(id.uid,path,sizeof(path),kind,"C:");
    bool initialized=false; *count=0; *legacy=false;
    if(!e) { e=px_error(vfs_table_init(v,t,2)); initialized=!e; }
    int h=e ? e : vfs_open(t,path,VFS_READ,VFS_DENY_WRITE,0);
    if(!e && h<0) e=px_error(h);
    if(!e) {
        size_t cap=PWL_SEALED_MAX+sizeof(struct pwl_file),got=0; memset(raw,0,cap); e=px_error(vfs_read(t,h,raw,cap,&got));
        (void)vfs_close(t,h);
        uint32_t magic=got>=4 ? (uint32_t)raw[0]|(uint32_t)raw[1]<<8|(uint32_t)raw[2]<<16|(uint32_t)raw[3]<<24 : 0;
        if(!e && magic==PWL_MAGIC_V2) {
            uint32_t n=0; e=pwl_open ? pwl_open(key,id.uid,sizeof(*list),NP_CACHE,raw,got,list,NP_CACHE*sizeof(*list),&n) : -EOPNOTSUPP;
            if(!e) *count=n;
        } else if(!e && magic==PWL_MAGIC_V1) {
            const struct pwl_file *f=(const struct pwl_file *)raw;
            if(got<12 || f->version!=1 || f->count>NP_CACHE || got!=12+f->count*sizeof(struct np_cached)) e=-EINVAL;
            else { memcpy(list,f->entries,f->count*sizeof(*list)); *count=f->count; *legacy=true; }
        } else if(!e) e=-EINVAL;
        if(!e && !pwl_entries_valid(list,*count,id.uid)) e=-EINVAL;
    }
    if(initialized) vfs_table_destroy(t);
    if(raw) { erase(raw,PWL_SEALED_MAX+sizeof(struct pwl_file)); fs_contig_free(raw,PWL_SEALED_MAX+sizeof(struct pwl_file)); }
    fs_contig_free(t,sizeof(*t)); return e;
}
static int pwl_load(struct vfs *v,struct np_identity id,const uint8_t key[PWL_KEY_BYTES],struct np_cached *list,unsigned *count,bool *legacy)
{ return pwl_load_kind(v,id,PWL_KIND_FILE,key,list,count,legacy); }
/* Delete one file of the account's trio; a missing file is success. */
static int pwl_remove(struct vfs *v,uint32_t uid,enum pwl_kind kind)
{
    struct vfs_table *t=fs_contig_alloc(sizeof(*t)); char path[64];
    int e=!t ? -ENOMEM : pwl_path(uid,path,sizeof(path),kind,"C:"); bool initialized=false;
    if(!e) { e=px_error(vfs_table_init(v,t,2)); initialized=!e; }
    if(!e) { e=px_error(vfs_delete(t,path)); if(e==-ENOENT) e=0; }
    if(initialized) vfs_table_destroy(t);
    fs_contig_free(t,sizeof(*t)); return e;
}
/* Rename `from` over `to` (the journal over the list): FAT rename-replace is one directory transaction, so the list is either the old file or the new one. */
static int pwl_rename(struct vfs *v,uint32_t uid,enum pwl_kind from,enum pwl_kind to)
{
    char a[64],b[64]; int e=pwl_path(uid,a,sizeof(a),from,""); if(!e) e=pwl_path(uid,b,sizeof(b),to,"");
    struct px_namespace *s=0; if(!e) e=files_attach(v,&s);
    if(!e) { vfs_lock(v,0); e=px_rename_locked(s,s->root,a,b); vfs_unlock(v); }
    return e;
}
/* fx-pointprint c25: open the stored list under the current key, finishing a password change that stopped half way. The re-key journal (PWL<uid>.RKY) is
 * the list sealed under the key of a password change that had not committed yet (network_pwl_rekey_prepare). Whatever stopped the change, this logon's
 * key tells which side of the commit it was: the list opens under the key -> the commit did not happen (or the rewrite finished): the journal is stale and
 * removed; it does not open but the journal does -> the new password was committed and the rename that finishes the change was lost: the journal becomes
 * the list; neither opens -> both are unreadable and the journal is removed (the user types the network passwords again; the next save replaces the list). */
static int pwl_open_recovering(struct vfs *v,struct np_identity id,const uint8_t key[PWL_KEY_BYTES],struct np_cached *list,unsigned *count,bool *legacy)
{
    int e=pwl_load(v,id,key,list,count,legacy);
    fs_lock_take(&v->network->lock);                                    /* the rekey phases and the list's saves run under this lock */
    if(!e) (void)pwl_remove(v,id.uid,PWL_KIND_JOURNAL);
    else {
        bool jlegacy=false; unsigned jn=0;
        int j=pwl_load_kind(v,id,PWL_KIND_JOURNAL,key,list,&jn,&jlegacy);
        if(!j && !jlegacy) { (void)pwl_rename(v,id.uid,PWL_KIND_JOURNAL,PWL_KIND_FILE); *count=jn; *legacy=false; e=0; }   /* a failed rename keeps the journal for the next logon */
        else if(j!=-ENOENT) { (void)pwl_remove(v,id.uid,PWL_KIND_JOURNAL); *count=0; }
    }
    fs_lock_drop(&v->network->lock); return e;
}
/* Logon: unlock the list into the router for this session. A missing list
 * is empty; a damaged one, one sealed under another key (the password changed) or without a key for this session is ignored (the user types
 * passwords again; the next save replaces it). A plaintext PWL1 list from the first kernel is read once under a key and rewritten sealed. */
static void load_cache(struct vfs *v,struct np_identity id)
{
    uint8_t key[PWL_KEY_BYTES];
    if(np_session_key(v->network,id,key)) return;                      /* no key: no persisted list */
    struct np_cached *list=fs_contig_alloc(NP_CACHE*sizeof(*list)); unsigned count=0; bool legacy=false;
    if(list && !pwl_open_recovering(v,id,key,list,&count,&legacy)) {
        (void)np_cache_unlock(v->network,id,list,count);
        if(legacy) (void)pwl_write(v,id,key,list,count);               /* rewrite sealed */
    }
    erase(key,sizeof(key));
    if(list) { erase(list,NP_CACHE*sizeof(*list)); fs_contig_free(list,NP_CACHE*sizeof(*list)); }
}
/* fx-pointprint c25: the journalled re-key (CIUKI_NETWORK_LOGON_REKEY, flags PREPARE / COMMIT / ABANDON). The user changed their own account password
 * (Windows 98 "Change Windows Password": the old password opens the list, the new one locks it). ACCOUNT cannot make "password committed" and "list re-sealed" one
 * atomic step, so the list is re-sealed in two parts and the half-way state is always recoverable from the account record's own key:
 *  PREPARE (before the new verifier is written): under the router lock the list is opened with the old key and a copy sealed with the new key is written
 *    to the journal PWL<uid>.RKY (atomic: temporary file, commit, rename). The list and the live sessions are untouched, so an abandoned change loses nothing.
 *  COMMIT (after the verifier is committed): live sessions of the user take the new key, the list is rewritten under it from its current content (a save of
 *    the live session between the two phases is kept) and the journal is retired. If the list does not open under the old key any more (an earlier
 *    commit already rewrote it), a list that opens under the new key stays, and otherwise the journal becomes the list.
 *  ABANDON (the change failed): the journal is removed.
 * A crash anywhere between PREPARE and the end of COMMIT leaves the list (old key) and the journal (new key); pwl_open_recovering at the next logon picks
 * whichever the key of the current password opens. A missing list needs no journal (PREPARE removes a stale one). */
int network_pwl_rekey_prepare(struct vfs *v,uint32_t uid,const uint8_t old[PWL_KEY_BYTES],const uint8_t next[PWL_KEY_BYTES])
{
    if(!v || !v->network || !uid) return -EINVAL;
    struct np_cached *list=fs_contig_alloc(NP_CACHE*sizeof(*list)); if(!list) return -ENOMEM;
    struct np_identity id={uid,0}; unsigned count=0; bool legacy=false;
    fs_lock_take(&v->network->lock);
    int e=pwl_load(v,id,old,list,&count,&legacy);
    if(!e) e=pwl_write_kind(v,id,PWL_KIND_JOURNAL,next,list,count);
    else e=pwl_remove(v,uid,PWL_KIND_JOURNAL);                           /* nothing to protect: no list, or one that is not under the old key */
    fs_lock_drop(&v->network->lock);
    erase(list,NP_CACHE*sizeof(*list)); fs_contig_free(list,NP_CACHE*sizeof(*list)); return e;
}
int network_pwl_rekey(struct vfs *v,uint32_t uid,const uint8_t old[PWL_KEY_BYTES],const uint8_t next[PWL_KEY_BYTES])
{
    if(!v || !v->network || !uid) return -EINVAL;
    struct np_cached *list=fs_contig_alloc(NP_CACHE*sizeof(*list)); if(!list) return -ENOMEM;
    struct np_identity id={uid,0}; unsigned count=0; bool legacy=false;
    fs_lock_take(&v->network->lock);
    (void)np_logon_rekey_locked(v->network,uid,old,next);
    int e=pwl_load(v,id,old,list,&count,&legacy);
    if(!e) { e=pwl_write(v,id,next,list,count); if(!e) e=pwl_remove(v,uid,PWL_KIND_JOURNAL); }
    else if(!pwl_load(v,id,next,list,&count,&legacy)) e=pwl_remove(v,uid,PWL_KIND_JOURNAL);       /* an earlier commit finished the rewrite */
    else {
        unsigned jn=0; bool jlegacy=false;
        if(!pwl_load_kind(v,id,PWL_KIND_JOURNAL,next,list,&jn,&jlegacy) && !jlegacy) e=pwl_rename(v,uid,PWL_KIND_JOURNAL,PWL_KIND_FILE);
        else e=pwl_remove(v,uid,PWL_KIND_JOURNAL);
    }
    fs_lock_drop(&v->network->lock);
    erase(list,NP_CACHE*sizeof(*list)); fs_contig_free(list,NP_CACHE*sizeof(*list)); return e;
}
int network_pwl_rekey_abandon(struct vfs *v,uint32_t uid)
{
    if(!v || !v->network || !uid) return -EINVAL;
    fs_lock_take(&v->network->lock); int e=pwl_remove(v,uid,PWL_KIND_JOURNAL); fs_lock_drop(&v->network->lock); return e;
}
#ifndef FS_HOST
/* fx-gap61 w32r4: changes another machine makes to a watched share are found
 * by listing it (vfs_watch_poll_network: one due watch per second, each at most
 * every VFS_WATCH_NET_POLL_MS). The task lives as long as the router. */
static void notify_task(void *arg)
{
    struct vfs *v=arg;
    while(system_vfs==v) { (void)vfs_watch_poll_network(v,fs_now_ms()); task_sleep_ms(1000); }
    task_exit(0);
}
#endif
int network_runtime_init(struct vfs *v)
{
    if(system_vfs) return system_vfs==v ? 0 : -EBUSY;
    fs_lock_init(&sessions_lock);
    int e=vfs_network_smb_register(v,&network_tcp_transport,(struct np_host){v,occupied,save,save_cache});
    if(!e) {system_vfs=v;e=policy_load(v);if(e) {v->network->installed=0;v->network->bindings=0;}}
    else fs_lock_destroy(&sessions_lock);
#ifndef FS_HOST
    if(system_vfs==v) {
        struct task *t=task_create_kernel("share-notify",notify_task,v,P_NORMAL);
        if(t) task_start(t);
        klog("[network] notify stage=poller interval_ms=%u result=%d",(unsigned)VFS_WATCH_NET_POLL_MS,t ? 0 : -ENOMEM);
    }
#endif
    return e;
}
void network_runtime_detach(struct vfs *v)
{
    if(v!=system_vfs) return;
    system_vfs=0; memset(restored,0,sizeof(restored)); fs_lock_destroy(&sessions_lock);
}
static int restore_identity(struct vfs *v,struct np_identity id)
{
    if(!v || v!=system_vfs) return -ENODEV;
    int e=0;
    fs_lock_take(&sessions_lock);
    if(profile_for(id)) { fs_lock_drop(&sessions_lock); return 0; }
    struct ciuki_security_profile profile;
    e=security_session_profile(id.session,&profile);
    if(!e && (profile.uid!=id.uid || !profile.path_bytes || profile.path_bytes>sizeof(profile.path) ||
       profile.path[0]!='/' || profile.path[1]=='/' || profile.path[profile.path_bytes-1] ||
       strlen(profile.path)+1!=profile.path_bytes)) e=-EACCES;
    unsigned slot=0; while(slot<ARRAY_SIZE(restored) && restored[slot].id.session) slot++;
    if(!e && slot==ARRAY_SIZE(restored) && reap_locked()) { slot=0; while(slot<ARRAY_SIZE(restored) && restored[slot].id.session) slot++; }
    if(!e && slot==ARRAY_SIZE(restored)) e=-ENFILE;
    if(e) { fs_lock_drop(&sessions_lock); return e; }
    /* The profile comes from the verified session, never from a caller path. */
    restored[slot].id=id; memcpy(restored[slot].profile,profile.path,sizeof(profile.path));
    if(!np_logon_allows_restore(v->network,id)) {load_cache(v,id);fs_lock_drop(&sessions_lock);return 0;}
    struct profile_file *f=fs_contig_alloc(sizeof(*f)); struct vfs_table *t=fs_contig_alloc(sizeof(*t));
    bool initialized=false;
    if(!f || !t) e=-ENOMEM;
    char target[128];
    if(!e) e=profile_path(id,target,sizeof(target),"NETWORK.DAT");
    if(!e) { e=px_error(vfs_table_init(v,t,2)); initialized=!e; }
    int h=e ? e : vfs_open(t,target,VFS_READ,VFS_DENY_WRITE,0);
    if(!e && h<0) e=px_error(h);
    if(h>=0) {
        memset(f,0,sizeof(*f)); size_t got=0; e=px_error(vfs_read(t,h,f,sizeof(*f),&got));
        if(!e && (got<12 || f->magic!=0x3152504e || f->version!=1 || f->count>NP_CONNECTIONS ||
           got!=12+f->count*sizeof(struct np_mapping))) e=-EINVAL;
        struct fat_entry stat;
        if(!e && (vfs_handle_stat(t,h,&stat,0) || stat.size!=got)) e=-EINVAL;
        (void)vfs_close(t,h);
        uint32_t seen=0;
        for(unsigned i=0;!e && i<f->count;i++) {
            unsigned c=f->maps[i].letter;
            if(c<'A' || c>'Z' || (seen&(1u<<(c-'A'))) || f->maps[i].flags!=NP_REMEMBER) e=-EINVAL;
            else seen|=1u<<(c-'A');
        }
        for(unsigned i=0;!e && i<f->count;i++) {
            f->maps[i].flags|=NP_RESTORE;
            int r=np_map(v->network,id,&f->maps[i],"");
            /* A physical drive wins. Other remembered letters still restore. */
            if(r && r!=-EEXIST) e=r;
        }
    }
    if(initialized) vfs_table_destroy(t);
    fs_contig_free(f,sizeof(*f)); fs_contig_free(t,sizeof(*t));
    if(e==-ENOENT) e=0;
    if(!e) load_cache(v,id); /* fx-bc-nw3: the password list unlocks at logon */
    /* fx-bc-nw6: Client for Microsoft Networks "Logon and restore network
     * connections"; Quick logon (the default) connects on first use. */
    if(!e) { fs_lock_take(&v->network->lock); bool verify=(v->network->installed&CIUKI_NETWORK_CLIENT) && (v->network->logon_flags&CIUKI_NETWORK_LOGON_RESTORE); fs_lock_drop(&v->network->lock);
        if(verify) (void)np_verify(v->network,id); }
    if(e) np_restore_reset(v->network,id);
    fs_lock_drop(&sessions_lock); return e;
}
int network_session_restore(struct vfs *v,const struct security_subject *subject)
{
    struct np_identity id;int e=network_identity(subject,&id);
    return e ? e : restore_identity(v,id);
}
void network_session_end(uint32_t session)
{
    if(!system_vfs) return;
    fs_lock_take(&sessions_lock);
    for(unsigned i=0;i<ARRAY_SIZE(restored);i++) if(restored[i].id.session==session) {
        np_logoff(system_vfs->network,restored[i].id); memset(&restored[i],0,sizeof(restored[i]));
    }
    struct ciuki_credential c;
    if(!security_session_credential(session,&c))np_logoff(system_vfs->network,(struct np_identity){c.uid,session});
    fs_lock_drop(&sessions_lock);
}
/* PID 1 (secure_console_poll): the lock is taken only when an entry names a
 * session that has ended. */
void network_sessions_reap(void)
{
    if(system_vfs)np_logon_reap(system_vfs->network);
    if(!system_vfs || !security_session_query || !proc_supervisor) return;
    bool any=false;
    for(unsigned i=0;i<ARRAY_SIZE(restored) && !any;i++) {
        uint32_t state=0,id=restored[i].id.session;
        any=id && (security_session_query(proc_supervisor(),id,&state) || state==CIUKI_SECURITY_SESSION_DEAD);
    }
    if(!any) return;
    fs_lock_take(&sessions_lock);
    unsigned n=reap_locked();
    fs_lock_drop(&sessions_lock);
    if(n) klog("[network] ended session identities released=%u",n);
}
struct browse_result { struct ciuki_network_mapping *q;char server[256];unsigned skip;bool found; };
static int browse_emit(void *ctx,const char *name,const struct np_info *info)
{
    struct browse_result *r=ctx;if(r->skip--)return 0;
    int n=ksnprintf(r->q->target,sizeof(r->q->target),"\\\\%s\\%s",r->server,name);
    if(n<0||(unsigned)n>=sizeof(r->q->target))return -ENAMETOOLONG;
    r->q->flags=info->attributes&16?0:CIUKI_NETWORK_PRINT;r->found=true;return 1;
}
int network_mapping_control(struct vfs *v,const struct security_subject *s,struct ciuki_network_mapping *q)
{
    struct np_identity id; int e=network_identity(s,&id);
    if(!e && (q->version!=CIUKI_NETWORK_VERSION || q->size!=sizeof(*q) || q->connected ||
       (q->flags&~(NP_REMEMBER|NP_FORCE|CIUKI_NETWORK_PRINT|CIUKI_NETWORK_SAVE_PASSWORD|CIUKI_NETWORK_CACHE_SESSION)) ||
       ((q->flags&CIUKI_NETWORK_PRINT) && q->operation!=CIUKI_NETWORK_MAP) ||
       ((q->flags&CIUKI_NETWORK_CACHE_SESSION) && q->operation!=CIUKI_NETWORK_CACHE_SET))) e=-EINVAL;
    if(!e) e=network_session_restore(v,s);
    struct np_mapping *m=fs_contig_alloc(sizeof(*m)); if(!m && !e) e=-ENOMEM;
    if(!e) {
        memset(m,0,sizeof(*m));
        m->letter=q->letter; m->flags=q->flags; memcpy(m->target,q->target,sizeof(m->target));
        memcpy(m->user,q->user,sizeof(m->user)); memcpy(m->domain,q->domain,sizeof(m->domain));
        if(!terminated(q->password,sizeof(q->password))) e=-EINVAL;
        else switch(q->operation) {
        case CIUKI_NETWORK_MAP: e=np_map(v->network,id,m,q->password); break;
        case CIUKI_NETWORK_DISCONNECT:
            e=q->letter?np_disconnect(v->network,id,q->letter,q->flags):
                terminated(q->target,sizeof(q->target))?np_cancel_name(v->network,id,q->target,q->flags):-EINVAL;
            break;
        case CIUKI_NETWORK_RECONNECT: e=np_reconnect_ex(v->network,id,q->letter,q->password,q->flags&CIUKI_NETWORK_SAVE_PASSWORD); break;
        case CIUKI_NETWORK_DOMAIN_LOGON: {
            /* target: "\\\\controller", NUL, workstation name (1-15 characters). */
            unsigned n=0,w=0;
            if(q->target[0]!='\\' || q->target[1]!='\\' || q->letter || q->flags) { e=-EINVAL; break; }
            while(n<sizeof(q->target)-2 && q->target[2+n]) n++;
            const char *workstation=q->target+3+n;
            while(3+n+w<sizeof(q->target) && workstation[w]) w++;
            if(!n || n>255 || !w || w>15 || 3+n+w>=sizeof(q->target) || !terminated(q->user,sizeof(q->user)) || !terminated(q->domain,sizeof(q->domain))) { e=-EINVAL; break; }
            char *script=fs_contig_alloc(sizeof(q->target)); if(!script) { e=-ENOMEM; break; }
            char *names=fs_contig_alloc(2*256); if(!names) { fs_contig_free(script,sizeof(q->target)); e=-ENOMEM; break; }
            memcpy(names,q->target+2,n); names[n]=0; memcpy(names+256,workstation,w); names[256+w]=0;
            unsigned privilege=0;
            struct np_domain_logon d={.server=names,.user=q->user,.domain=q->domain,.password=q->password,.workstation=names+256,
                .script=script,.script_bytes=(unsigned)sizeof(q->target),.privilege=&privilege};
            e=np_domain_logon(v->network,id,&d);
            if(!e) { memset(q->target,0,sizeof(q->target)); memcpy(q->target,script,sizeof(q->target)); q->index=privilege; }
            fs_contig_free(names,2*256); fs_contig_free(script,sizeof(q->target)); break;
        }
        case CIUKI_NETWORK_CACHE_SET: case CIUKI_NETWORK_CACHE_GET: case CIUKI_NETWORK_CACHE_REMOVE: {
            if(!terminated(q->target,260) || q->index>(q->operation==CIUKI_NETWORK_CACHE_REMOVE ? 256u : 255u)) { e=-EINVAL; break; }
            if(q->operation==CIUKI_NETWORK_CACHE_SET) e=np_cache_set(v->network,id,q->target,q->index|((q->flags&CIUKI_NETWORK_CACHE_SESSION)?NP_CACHE_SESSION_ONLY:0u),m->user,m->domain,q->password);
            else if(q->operation==CIUKI_NETWORK_CACHE_REMOVE) e=np_cache_forget(v->network,id,q->target,q->index);
            else { char secret[128]; e=np_cache_get(v->network,id,q->target,q->index,secret);
                erase(q->password,sizeof(q->password)); if(!e) memcpy(q->password,secret,sizeof(secret)); erase(secret,sizeof(secret));
                q->size=sizeof(*q); goto out; }
            break;
        }
        case CIUKI_NETWORK_CACHE_ENUM: {
            struct np_cached *c=fs_contig_alloc(sizeof(*c)); if(!c) { e=-ENOMEM; break; }
            e=q->letter>256 ? -EINVAL : np_cache_query(v->network,id,q->index,q->letter,c);
            erase(q->password,sizeof(q->password));
            if(!e) { memset(q->target,0,sizeof(q->target)); memcpy(q->target,c->resource,sizeof(c->resource));
                memcpy(q->user,c->user,sizeof(q->user)); memcpy(q->domain,c->domain,sizeof(q->domain));
                memcpy(q->password,c->password,sizeof(q->password)); q->index=c->type; }
            erase(c,sizeof(*c)); fs_contig_free(c,sizeof(*c)); fs_contig_free(m,sizeof(*m)); return e;
        }
        case CIUKI_NETWORK_QUERY: case CIUKI_NETWORK_ENUM: {
            bool connected; e=q->operation==CIUKI_NETWORK_ENUM?np_query_resource(v->network,id,q->index,m,&connected):np_query(v->network,id,q->index,m,&connected);
            if(!e) { q->letter=m->letter; q->flags=m->flags; q->connected=connected;
                memcpy(q->target,m->target,sizeof(q->target)); memcpy(q->user,m->user,sizeof(q->user));
                memcpy(q->domain,m->domain,sizeof(q->domain)); }
            break;
        }
        case CIUKI_NETWORK_SECURITY: {
            /* target: exact \\server\share. Output: index 1 for a user-level server, 0 for share level. */
            unsigned user_level=0;
            if(q->letter || q->flags || q->index || !terminated(q->target,sizeof(q->target))) { e=-EINVAL; break; }
            e=network_print_security ? network_print_security(v,s,q->target,&user_level) : -EOPNOTSUPP;
            if(!e) q->index=user_level;
            break;
        }
        case CIUKI_NETWORK_BROWSE: {
            if(!terminated(q->target,sizeof(q->target))||q->target[0]!='\\'||q->target[1]!='\\') { e=-EINVAL;break; }
            struct browse_result *r=fs_contig_alloc(sizeof(*r));if(!r) { e=-ENOMEM;break; }
            memset(r,0,sizeof(*r));r->q=q;r->skip=q->index;
            unsigned n=0;while(q->target[2+n]&&q->target[2+n]!='\\'&&n<sizeof(r->server)-1) { r->server[n]=q->target[2+n];n++; }
            if(!n||q->target[2+n]||n>=sizeof(r->server)-1)e=-EINVAL;
            else {
                ksnprintf(m->target,sizeof(m->target),"\\\\%s\\IPC$",r->server);
                e=np_list(v->network,id,m->target,browse_emit,r);
                if(e==1&&r->found)e=0;else if(!e)e=-ENOENT;
            }fs_contig_free(r,sizeof(*r));break;
        }
        default: e=-EINVAL; break;
        }
    }
    erase(q->password,sizeof(q->password));
out:
    fs_contig_free(m,sizeof(*m)); return e;
}
#include "network_logon_runtime.inc"

int network_mapping_user(struct process *p,struct vfs *v,uint32_t address,uint32_t bytes)
{
    if(bytes!=sizeof(struct ciuki_network_mapping)) return -EINVAL;
    struct ciuki_network_mapping *q=kzalloc(sizeof(*q)); if(!q) return -ENOMEM;
    int e=copy_from_user(q,address,sizeof(*q));
    if(!e) e=network_mapping_control(v,p->subject,q);
    if(!e) e=copy_to_user(address,q,sizeof(*q));
    erase(q,sizeof(*q)); kfree(q); return e;
}

/* Machine provider policy shares the native local FAT transaction, while
 * remote password operations use the verified caller's router identity. */
static bool scope_valid(const char scope[64])
{
    if(!terminated(scope,64))return false;unsigned label=0;
    for(unsigned i=0;scope[i];i++) {
        unsigned c=(uint8_t)scope[i];if(c=='.') {if(!label || !scope[i+1])return false;label=0;}
        else if(!((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='-') || ++label>63)return false;
    }
    return true;
}
struct network_policy_file {uint32_t magic,installed,bindings,generation,wins_mode,wins[2];char scope[64];};
/* fx-bc-nw6: magic NPC2 appends the Configuration page's version 2 fields;
 * an NPC1 file loads with the defaults (sharing on both adapters, Client for
 * Microsoft Networks primary, Quick logon, no domain logon). */
struct network_policy_file2 {struct network_policy_file v1;uint32_t sharing,primary_logon,logon_flags;char logon_domain[16];};
struct policy_context {struct vfs *v;const struct ciuki_network_admin2 *q;const struct security_subject *subject;};
/* Windows 98 computer/workgroup/domain naming: 1-15 characters, no blank. */
static bool domain_valid(const char d[16],bool required)
{
    if(!terminated(d,16))return false;if(!d[0])return !required;
    static const char refused[]="\\/:*?\"<>|,;=+[]";
    for(unsigned i=0;d[i];i++) {
        unsigned c=(uint8_t)d[i];if(c<=' ' || c>126)return false;
        for(unsigned j=0;refused[j];j++)if(c==(uint8_t)refused[j])return false;
    }
    return true;
}
/* fx-folderids: NETWORK.CFG and its temporary NETWORK.NEW, in the SETTINGS folder (ID 50). */
/* drive as for pwl_path: "C:" for the VFS table, "" for px_rename_locked. */
static int policy_path(char out[64],bool temporary,const char *drive)
{ return system_settings_path(out,64,drive,temporary ? "NETWORK.NEW" : "NETWORK.CFG") ? 0 : -ENAMETOOLONG; }
static int policy_store(void *ctx,uint32_t installed,uint32_t bindings,uint32_t generation)
{
    struct policy_context *c=ctx;struct vfs *v=c->v;struct vfs_table *t=fs_contig_alloc(sizeof(*t));if(!t)return -ENOMEM;
    char temp[64],target[64],px_temp[64],px_target[64];int pe=policy_path(temp,true,"C:");if(!pe)pe=policy_path(target,false,"C:");
    if(!pe)pe=policy_path(px_temp,true,"");if(!pe)pe=policy_path(px_target,false,"");
    int e=pe ? pe : security_subject_live(c->subject) ? px_error(vfs_table_init(v,t,2)) : -EACCES;bool initialized=!e;
    struct network_policy_file2 f={.v1={.magic=0x4e504332,.installed=installed,.bindings=bindings,.generation=generation,.wins_mode=c->q->head.wins_mode},
        .sharing=c->q->sharing_bindings,.primary_logon=c->q->primary_logon,.logon_flags=c->q->logon_flags};
    memcpy(f.v1.wins,c->q->head.wins,sizeof(f.v1.wins));memcpy(f.v1.scope,c->q->head.scope,sizeof(f.v1.scope));memcpy(f.logon_domain,c->q->logon_domain,16);
    int h=e ? -1 : vfs_open(t,temp,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_ALL,0);
    if(!e && h<0)e=px_error(h);
    if(h>=0) {size_t n=0;e=px_error(vfs_write(t,h,&f,sizeof(f),&n));if(!e && n!=sizeof(f))e=-EIO;
        if(!e)e=px_error(vfs_commit(t,h));int close=px_error(vfs_close(t,h));if(!e)e=close;}
    if(!e && !security_subject_live(c->subject))e=-EACCES;
    if(!e) {struct px_namespace *space=0;e=files_attach(v,&space);
        if(!e) {vfs_lock(v,0);e=security_subject_live(c->subject) ? px_rename_locked(space,space->root,px_temp,px_target) : -EACCES;vfs_unlock(v);}}
    if(initialized) {if(e)(void)vfs_delete(t,temp);vfs_table_destroy(t);}
    if(!e) {v->network->wins_mode=f.v1.wins_mode;memcpy(v->network->wins,f.v1.wins,sizeof(f.v1.wins));memcpy(v->network->scope,f.v1.scope,sizeof(f.v1.scope));
        v->network->sharing=f.sharing;v->network->primary_logon=f.primary_logon;v->network->logon_flags=f.logon_flags;memcpy(v->network->logon_domain,f.logon_domain,16);}
    fs_contig_free(t,sizeof(*t));return e;
}
static int policy_load(struct vfs *v)
{
    struct vfs_table *t=fs_contig_alloc(sizeof(*t));if(!t)return -ENOMEM;
    char target[64];int pe=policy_path(target,false,"C:");
    int e=pe ? pe : px_error(vfs_table_init(v,t,2));bool initialized=!e;
    int h=e ? -1 : vfs_open(t,target,VFS_READ,VFS_DENY_NONE,0);
    if(!e && h<0) {e=px_error(h);if(e==-ENOENT)e=0;}
    if(h>=0) {
        struct network_policy_file2 x={.sharing=3,.primary_logon=CIUKI_NETWORK_LOGON_CLIENT};struct network_policy_file *f=&x.v1;size_t n=0;
        e=px_error(vfs_read(t,h,&x,sizeof(x),&n));
        bool second=n==sizeof(x) && f->magic==0x4e504332;
        if(!e && (!(second || (n==sizeof(*f) && f->magic==0x4e504331)) || f->installed&~3u || f->bindings&~3u || !f->generation || f->wins_mode>2 || !scope_valid(f->scope)))e=-EINVAL;
        if(!e && second && (x.sharing&~3u || x.primary_logon>1 || x.logon_flags&~15u || !domain_valid(x.logon_domain,(x.logon_flags&CIUKI_NETWORK_LOGON_DOMAIN)!=0)))e=-EINVAL;
        if(!e && !second) x.primary_logon=f->installed&CIUKI_NETWORK_CLIENT ? CIUKI_NETWORK_LOGON_CLIENT : CIUKI_NETWORK_LOGON_WINDOWS;
        if(!e) {v->network->installed=f->installed;v->network->bindings=f->bindings;v->network->configuration_generation=f->generation;v->network->wins_mode=f->wins_mode;memcpy(v->network->wins,f->wins,sizeof(f->wins));memcpy(v->network->scope,f->scope,sizeof(f->scope));
            v->network->sharing=x.sharing;v->network->primary_logon=x.primary_logon;v->network->logon_flags=x.logon_flags;memcpy(v->network->logon_domain,x.logon_domain,16);}
        vfs_close(t,h);
    }
    if(initialized)vfs_table_destroy(t);fs_contig_free(t,sizeof(*t));return e;
}
/* q->size selects the record: version 1 is ciuki_network_admin, version 2
 * ciuki_network_admin2 (the caller's buffer holds q->size bytes). */
int network_admin_control(struct vfs *v,const struct security_subject *s,struct ciuki_network_admin *q)
{
    struct np_identity id={0};const struct ciuki_credential *credential=s ? security_subject_credential(s) : NULL;
    int e=!s || !credential || !security_subject_live(s) ? -EACCES : 0;
    bool second=q->version==CIUKI_NETWORK_ADMIN_VERSION2;
    struct ciuki_network_admin2 *x=second ? (struct ciuki_network_admin2 *)q : NULL;
    if(!e && q->operation==CIUKI_NETWORK_ADMIN_PASSWORD)e=network_identity(s,&id);
    if(!e && (!v || !v->network))e=-ENODEV;
    if(!e && (!(second ? q->size==sizeof(*x) : q->version==1 && q->size==sizeof(*q)) || q->operation>CIUKI_NETWORK_ADMIN_PASSWORD))e=-EINVAL;
    if(!e && q->operation==CIUKI_NETWORK_ADMIN_SET) {
        const struct ciuki_credential *c=security_subject_credential(s);
        bool admin=false;
        if(c) {admin=c->uid==CIUKI_UID_SYSTEM;for(unsigned i=0;i<c->group_count && i<8;i++)if(c->groups[i]==CIUKI_GID_ADMINISTRATORS)admin=true;}
        /* Version 1 keeps the current version 2 settings. */
        struct ciuki_network_admin2 merged={.head=*q};
        if(second)merged=*x;
        else {fs_lock_take(&v->network->lock);merged.sharing_bindings=v->network->sharing;merged.primary_logon=v->network->primary_logon;
            merged.logon_flags=v->network->logon_flags;memcpy(merged.logon_domain,v->network->logon_domain,16);fs_lock_drop(&v->network->lock);}
        if(!admin)e=-EPERM;
        else if(q->wins_mode>2 || !scope_valid(q->scope))e=-EINVAL;
        /* The Primary Network Logon names an installed client (Windows 98
         * falls back to Windows Logon when the client is removed). */
        else if(merged.sharing_bindings&~3u || merged.primary_logon>1 || merged.logon_flags&~15u ||
                (merged.primary_logon==CIUKI_NETWORK_LOGON_CLIENT && !(q->installed&CIUKI_NETWORK_CLIENT)) ||
                !domain_valid(merged.logon_domain,(merged.logon_flags&CIUKI_NETWORK_LOGON_DOMAIN)!=0))e=-EINVAL;
        else {
            for(unsigned i=0;q->scope[i];i++)if(!((q->scope[i]>='A' && q->scope[i]<='Z') || (q->scope[i]>='a' && q->scope[i]<='z') || (q->scope[i]>='0' && q->scope[i]<='9') || q->scope[i]=='-' || q->scope[i]=='.'))e=-EINVAL;
            if(!e) {struct policy_context context={v,&merged,s};e=np_configure(v->network,q->installed,q->bindings,q->generation,policy_store,&context);}
        }
        erase(&merged,sizeof(merged));
    } else if(!e && q->operation==CIUKI_NETWORK_ADMIN_PASSWORD) {
        if(!terminated(q->server,sizeof(q->server)) || !terminated(q->user,sizeof(q->user)) ||
           !terminated(q->old_password,sizeof(q->old_password)) || !terminated(q->password,sizeof(q->password)))e=-EINVAL;
        else e=np_password_change(v->network,id,q->server,q->user,q->old_password,q->password);
    }
    if(!e) {
        fs_lock_take(&v->network->lock);q->installed=v->network->installed;q->bindings=v->network->bindings;q->generation=v->network->configuration_generation;
        q->wins_mode=v->network->wins_mode;memcpy(q->wins,v->network->wins,sizeof(q->wins));memcpy(q->scope,v->network->scope,sizeof(q->scope));
        if(x) {x->sharing_bindings=v->network->sharing;x->primary_logon=v->network->primary_logon;x->logon_flags=v->network->logon_flags;memcpy(x->logon_domain,v->network->logon_domain,16);}
        fs_lock_drop(&v->network->lock);
        if(x) {uint32_t wins[12]={0};char scope[64];unsigned node=1;(void)network_name_policy_node(wins,scope,&node);x->node_type=node;}
    }
    erase(q->old_password,sizeof(q->old_password));erase(q->password,sizeof(q->password));return e;
}
int network_admin_user(struct process *p,struct vfs *v,uint32_t address,uint32_t bytes)
{
    if(bytes!=sizeof(struct ciuki_network_admin) && bytes!=sizeof(struct ciuki_network_admin2))return -EINVAL;
    struct ciuki_network_admin2 *x=kzalloc(sizeof(*x));if(!x)return -ENOMEM;struct ciuki_network_admin *q=&x->head;
    int e=copy_from_user(x,address,bytes);struct ua_pin pin;bool pinned=false;
    if(!e && q->size!=bytes)e=-EINVAL;
    if(!e) {e=ua_pin(p->memory,&pin,address,bytes,true);pinned=!e;}
    if(!e && !security_process_live(p))e=-EACCES;
    if(!e)e=network_admin_control(v,p->subject,q);
    if(!e)e=copy_to_user(address,x,bytes);
    if(pinned)ua_unpin(p->memory,&pin);erase(x,sizeof(*x));kfree(x);return e;
}
uint32_t network_binding_mask(void)
{
    /* fx-pointprint c24: a consistent snapshot of the router fields, taken under the router lock and released at once (c23 read them unlocked while a
     * connect runs outside the lock). Callable from a provider callback, which holds no router lock. */
    struct vfs *v=system_vfs;if(!v || !v->network)return 0;
    struct np_router *r=v->network;fs_lock_take(&r->lock);
    uint32_t mask=r->installed==3 ? r->bindings : 0;
    fs_lock_drop(&r->lock);return mask;
}

/* fx-bc-nw6: Windows 98 NetBIOS node type (Resource Kit, MSTCP NodeType
 * and "Changing TCP/IP Node Types"): 1 b-node (broadcast), 2 p-node (WINS),
 * 4 m-node (broadcast, then WINS), 8 h-node (WINS, then broadcast). WINS
 * disabled: b-node; WINS set manually: h-node; WINS from DHCP: the DHCP
 * node type (option 46), else m-node; DHCP without WINS: b-node. */
unsigned network_name_policy_node(uint32_t wins[12],char scope[64],unsigned *node)
{
    *node=1;struct vfs *v=system_vfs;if(!v || !v->network)return 0;
    /* c24: scope, WINS mode and the two manual servers are one snapshot under the router lock (a configuration edit cannot be read half applied);
     * the DHCP lookup below runs after the lock is released. */
    struct np_router *r=v->network;uint32_t mode,manual[2];
    fs_lock_take(&r->lock);memcpy(scope,r->scope,64);scope[63]=0;mode=r->wins_mode;manual[0]=r->wins[0];manual[1]=r->wins[1];fs_lock_drop(&r->lock);
    if(mode==2)return 0;
    if(mode==1) {unsigned n=0;for(unsigned i=0;i<2;i++)if(manual[i])wins[n++]=manual[i];*node=n ? 8 : 1;return n;}
    extern unsigned net_stack_netbios(uint32_t *,char *,unsigned *) __attribute__((weak));
    char acquired[64]={0};unsigned dhcp=0,count=net_stack_netbios ? net_stack_netbios(wins,acquired,&dhcp) : 0;
    if(!scope[0])memcpy(scope,acquired,64);
    *node=dhcp ? dhcp : count ? 4 : 1;return count;
}
unsigned network_name_policy(uint32_t wins[12],char scope[64])
{unsigned node;return network_name_policy_node(wins,scope,&node);}
