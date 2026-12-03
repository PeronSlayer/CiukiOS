/* Desktop-owned Win32 adapters. SPDX-License-Identifier: MIT */
#ifndef DESK_WIN32_ADAPTER_H
#define DESK_WIN32_ADAPTER_H
#include "shell_link.h"
#include <stddef.h>
#include <w32/server.h>
/* Transport returns Win32 error; complete copied response only, no retries of
 * mutations after ambiguous disconnect. Handles never survive one operation. */
uint32_t desk_w32_exchange(const void *, uint32_t, void *, uint32_t, uint32_t *);
struct desk_dos_startup {
    char executable[260], arguments[128], directory[68], profile[97];
    /* Physical aliases before the DFV2 drive translation. Empty on volumes
     * whose real-mode drive assignment is not known. */
    char physical_executable[260], physical_directory[68];
};
int desk_w32_dos_prepare(const struct desk_launch_record *,struct desk_dos_startup *);
/* fx-doslongpath round 2: the longest MS-DOS working folder (the 67-byte
 * CDS, KB Q154059); the folder's MS-DOS path and its length when a launch
 * was refused for exceeding it, else 0 (win32_launch.c). */
#define DESK_DOS_FOLDER_MAX 66u
int desk_w32_dos_folder_over(const struct desk_launch_record *,char *,size_t);
int desk_w32_dos_folder_length(const struct desk_launch_record *,char *,size_t);
/* FAT aliases and the actual DFV2 drive mapping, shared by launch and drops. */
int desk_w32_dos_path(const char *,char *,size_t,int directory);
int desk_w32_dos_command(const struct desk_launch_record *,char *,size_t);
/* fx-dosfromwin (win32_launch.c): a .PIF target's program, arguments and
 * directory (native paths); DOS_RUN's window state for a wShowWindow. */
int desk_dos_pif_target(const char *pif_native,const char *arguments,const char *directory,
                        char *program,size_t program_cap,char *args_out,size_t args_cap,char *dir_out,size_t dir_cap);
unsigned desk_dos_run_show(uint32_t show);
struct desktop;
int desk_dos_run_launch(struct desktop *,uint32_t flags,int pipe,const char *program,const char *arguments,const char *directory);
int ciuki_win32_uninstall_list(struct desk_uninstall_entry *, unsigned);
/* cpaudit: the same enumeration, ended between keys once *cancel is set (-ECANCELED). */
int ciuki_win32_uninstall_list_cancel(struct desk_uninstall_entry *, unsigned, const volatile int *cancel);
int ciuki_win32_uninstall_page(struct desk_uninstall_entry *, unsigned,const struct desk_uninstall_entry *after);
int ciuki_win32_uninstall_registered(const char *); /* exact key: 1 present, 0 absent, -errno */
int ciuki_win32_uninstall_run(const char *);
int ciuki_win32_uninstall_forget(const char *);
int ciuki_win32_uninstall_manageable(const char *);
/* fx-sshchk decision 5: Add/Remove Programs' size cache (ARPCache) of an
 * Uninstall key: get 0 and *bytes when cached for this folder stamp, else
 * -errno; put records it (an administrator's process; others get -EACCES). */
int ciuki_win32_arp_cache_get(const char *key, int64_t stamp, uint64_t *bytes);
int ciuki_win32_arp_cache_put(const char *key, int64_t stamp, uint64_t bytes);
int ciuki_win32_shell_launch(const struct desk_launch_record *);
int ciuki_win32_shell_launch_origin(const struct desk_launch_record *, unsigned origin);
int ciuki_win32_shell_launch_wait(const struct desk_launch_record *);
int desk_w32_flush(void);
int desk_w32_ready(void); /* successful read-only registry round trip */
/* Native binding: PE/DOS prepare off the input thread; ELF hands off to
 * the existing desktop launcher and preserves its launch-owned authority.
 * DESK_W32_PE is the Win32 personality: PE images and 16-bit Windows NE
 * programs (fx-autorun, exe_kind.h); DESK_W32_DOS every other MZ/COM/BAT. */
enum desk_w32_kind { DESK_W32_PE, DESK_W32_ELF, DESK_W32_DOS };
int desk_w32_launch(enum desk_w32_kind, const struct desk_launch_record *);
int desk_w32_launch_origin(enum desk_w32_kind, const struct desk_launch_record *, unsigned origin);
int desk_w32_launch_wait(enum desk_w32_kind, const struct desk_launch_record *);
int desk_w32_identify(const char *native_path); /* kind or negative errno */
int desk_w32_native_path(const char *, char *, size_t);
int desk_w32_windows_path(const char *, char *, size_t); /* "/mnt/d/X" -> "D:\X", "/X" -> "C:\X" */
int desk_w32_arguments(char *, char **, unsigned);
/* Supervision is advanced by the desktop service loop, never by clients. */
struct desk_w32_supervisor {
    uint32_t pid, starts;
    uint64_t retry_ns, death_ns;
    int stopping;
    uint64_t start_ns;      /* when the live server was spawned */
    unsigned rapid_exits;   /* consecutive deaths within DESK_W32_RAPID_NS of a start */
};
struct desk_w32_supervisor_ops {
    /* Exact /System/Win32/w32srv; -EINPROGRESS while the worker is pending,
     * -ECHILD if its child exited before the PID could be published. */
    int (*spawn)(void *);
    void (*record)(void *, const char *, int, uint64_t);
    void *ctx;
};
void desk_w32_supervise(struct desk_w32_supervisor *, const struct desk_w32_supervisor_ops *, uint64_t);
struct ciuki_proc_system; struct ciuki_proc_record;
/* 1 on a cold boot (the directory's process identities are from an old boot,
 * whose PIDs this boot reuses), 0 when this desktop replaces one that died
 * in this boot (surviving Win32 programs keep their atoms and HWNDs). */
int desk_w32_fresh_clients(const struct ciuki_proc_system *, const struct ciuki_proc_record *, uint32_t self_pid);
int desk_w32_service_exited(struct desk_w32_supervisor *, const struct desk_w32_supervisor_ops *, uint32_t, int, uint64_t);
struct desktop;
int desk_w32_native_shortcut(struct desktop *, const struct desk_launch_record *);
/* Zero once the desktop endpoint registered; negative errno otherwise. */
int desk_w32_start(struct desktop *);
void desk_w32_presenter_poll(struct desktop *);
void desk_w32_poll(struct desktop *);
/* fx-turncost: desk_w32_poll's work that cannot wait for its period on a
 * turn woken by client traffic alone (desktop.c, turn_due.h). O(1). */
int desk_w32_poll_owed(const struct desktop *);
uint64_t desk_w32_storage_deadline(void);
void desk_w32_child_exited(struct desktop *, uint32_t, int);
int desk_w32_shutdown(void); /* flush barrier: 1 ready, 0 pending, negative errno */
#endif
