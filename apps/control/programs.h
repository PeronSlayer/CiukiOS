/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_CONTROL_PROGRAMS_H
#define CIUKI_CONTROL_PROGRAMS_H
#include "../desktop/shell_link.h"
struct cp_program_store {
    const char *root; /* empty on CiukiOS, fixture root on the host */
    void *ctx;
    unsigned overflow; /* another page exists */
    int (*registry_list)(void *,struct desk_uninstall_entry *,unsigned);
    int (*registry_page)(void *,struct desk_uninstall_entry *,unsigned,const struct desk_uninstall_entry *);
    const struct desk_uninstall_entry *after; /* private during cp_program_page */
    unsigned paged;
    int (*registry_check)(void *,const char *); /* exact key presence; avoids bounded-list ambiguity */
    int (*registry_run)(void *,const char *);
    int (*registry_manageable)(void *,const char *); /* current command/protection guard */
    int (*registry_forget)(void *,const char *); /* exact metadata-only key, rechecked and flushed */
    int (*game)(void *,unsigned,int,uint32_t *); /* query: 0 absent, 1 present, 2 pending cleanup, or -errno */
    void (*log)(void *,const char *);
    int (*persist)(void *); /* durable icon/settings cleanup before deleting records */
    void (*forget_icon)(void *,const char *);
    int (*check_remove)(void *,const char *); /* optional host bridge, 0/-errno */
    /* sec-user-04: the session's committed profile root (USERPROFILE, e.g.
     * /Windows/Profiles/u000003e8), NULL without a profile session. Its
     * Start Menu/Programs and Documents/Desktop (contract 8.2) are searched
     * and cleaned beside the machine folders. A location, never authority. */
    const char *profile;
    /* fx-accuninst: the bundled title's machine registration
     * (Programs\BundledGames\<package>, written by Setup and the first-boot
     * games step) is deleted with the title; 0 also when it is absent. */
    int (*unregister_game)(void *,unsigned);
    /* fx-accuninst: an uninstaller that hands over to a temporary copy of
     * itself (NSIS Au_.exe) exits before its work ends. epoch is the process
     * clock before the UninstallString starts; newer counts the live processes
     * started since then (or -errno); pause waits one settle interval. While
     * the key is still present and such a process lives, removal waits. */
    uint64_t (*epoch)(void *);
    int (*newer)(void *,uint64_t);
    void (*pause)(void *);
    /* fx-accuninst G1: the MS-DOS programs of the user's DOS Box
     * (CIUKI_DOSVM_TITLE_LIST: "ID\tKIB\tROOT\n" lines, returns the count or
     * -errno; -EBUSY while a DOS window holds its C:) and their removal
     * (CIUKI_DOSVM_TITLE_REMOVE, one journal transaction). */
    /* fx-acc12: optional diagnostic sink of the worker (the removal's
     * transient registry answers); never the result record. */
    void (*trace)(void *,const char *);
    int (*dos_titles)(void *,char *,unsigned);
    int (*dos_page)(void *,char *,unsigned,const char *after,unsigned *more);
    int (*dos_remove)(void *,const char *,uint32_t *);
    int dos_state; /* last listing: count, or -errno (summary record) */
    /* fx-sshchk: the last listing's Uninstall registry answer: 0, or the
     * -errno that left its Windows programs out (-EPIPE: no service). */
    int registry_state;
    /* cpaudit: a scan reads the Uninstall registry once. Each listing used to
     * enumerate the whole registry again for every /Games and /Programs entry
     * without an uninstall key (registry_contains, 13 registry round trips per
     * key) and walk the Start menu again for every Win32 entry (program_icon):
     * minutes on the trial machine, while the panel's close joined the scan.
     * cancel (optional) is polled between entries; a set flag ends the scan
     * with -ECANCELED. The fields below are private to programs.c. */
    const volatile int *cancel;
    unsigned registry_reads; /* registry_list/registry_page calls (diagnostic) */
    char (*registry_known)[260]; int registry_known_count; /* -1: incomplete */
    struct cp_program_shortcut_index *shortcut_index;
    struct desk_uninstall_entry *inventory; int inventory_count; /* cp_program_inventory_load */
    /* fx-sshchk decision 5, optional: the size cache of a registered
     * program (Windows' ARPCache, HKLM\Software\Microsoft\Windows\
     * CurrentVersion\App Management\ARPCache\<key>). get: 0 and *bytes
     * when the cache holds `key` for this folder stamp, else -errno; put
     * records a fresh walk (failures ignored: a user who may not write HKLM
     * walks every time, as on Windows). */
    int (*size_cache_get)(void *,const char *key,int64_t stamp,uint64_t *bytes);
    void (*size_cache_put)(void *,const char *key,int64_t stamp,uint64_t bytes);
    unsigned size_walks; /* folder walks this store made (diagnostic, host tests) */
};
/* fx-sshchk decision 5: the stamp of an install folder: its own and its
 * entries' modification times, sizes and count (top level only). An
 * installer, update or uninstaller changes it; 0 or -errno. */
int cp_program_folder_stamp(const char *full_path,int64_t *stamp);
/* cpaudit: the complete inventory of one scan, read once (one registry
 * enumeration, one Start menu index) and kept sorted in the store, so every
 * cp_program_page of the scan is a slice of it. Returns the count, 0 when it
 * exceeds CP_PROGRAM_INVENTORY_MAX (pages then use the bounded paged path),
 * or -errno. Release frees it. */
#define CP_PROGRAM_INVENTORY_MAX 512u
int cp_program_inventory_load(struct cp_program_store *);
void cp_program_inventory_release(struct cp_program_store *);
#define CP_PROGRAM_SETTLE_POLLS 1200u /* 300 s at the native 250 ms interval */
#define CP_PROGRAM_CHECK_RETRIES 40u /* 10 s of unanswered key checks after the delegate ended */
int cp_program_transient(int);
int cp_program_list(struct cp_program_store *,struct desk_uninstall_entry *,unsigned);
int cp_program_page(struct cp_program_store *,struct desk_uninstall_entry *,unsigned,const struct desk_uninstall_entry *after);
/* Installer registration: exact regular files, including exact shortcuts.
 * Shared/pre-existing files must be marked shared and are never deleted.
 * The caller serializes installation and removal. Metadata lives exclusively
 * in store.profile; no profile means no registration authority. */
struct cp_program_file { const char *path; unsigned shared; };
#define CP_PROGRAM_FILES_MAX 1024u
int cp_program_register(struct cp_program_store *,const char *id,const struct desk_uninstall_entry *,const struct cp_program_file *,unsigned);
int cp_program_import(struct cp_program_store *,const char *manifest);
int cp_program_remove(struct cp_program_store *,const struct desk_uninstall_entry *);
/* Synchronous adapter: remove = finish(begin). begin runs the uninstaller, the
 * kernel removal or the deletion and may take minutes: it touches neither
 * icons nor settings and runs on a worker. finish removes the shortcuts
 * (icon identities persisted first), the pending marker, and writes the
 * record. Interactive exact ownership uses load/icons/commit below: finish
 * is a synchronous adapter for noninteractive callers and legacy cleanup. */
int cp_program_remove_begin(struct cp_program_store *,const struct desk_uninstall_entry *);
int cp_program_remove_finish(struct cp_program_store *,const struct desk_uninstall_entry *,int);
/* Exact ownership: worker loads/scans, UI changes icons only, worker commits
 * after the caller has asynchronously persisted the UI's settings snapshot. */
struct cp_program_cleanup;
int cp_program_remove_load(struct cp_program_store *,const struct desk_uninstall_entry *,struct cp_program_cleanup **);
void cp_program_remove_icons(struct cp_program_store *,const struct cp_program_cleanup *);
int cp_program_remove_commit(struct cp_program_store *,const struct desk_uninstall_entry *,struct cp_program_cleanup *,int);
int cp_program_shortcuts(struct cp_program_store *,const char *);
int cp_program_restore_shortcut(struct cp_program_store *,const char *);
void cp_program_record(struct cp_program_store *,const struct desk_uninstall_entry *,int);
/* fx-accuninst: one "[control] programs" summary per adopted inventory and,
 * only when its digest changed since *digest, one "[control] program" record
 * per entry (bounded by the inventory size). */
void cp_program_report(struct cp_program_store *,const struct desk_uninstall_entry *,int,uint32_t *digest);
const char *cp_program_kind(unsigned);
const char *cp_program_package(unsigned game);
int cp_program_installer(const char *);
int cp_program_contains(const char *,const char *);
#endif
