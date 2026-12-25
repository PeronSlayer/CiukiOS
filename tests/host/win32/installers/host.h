/* Linux adapter boundary; production shell code is compiled unchanged. */
#ifndef INSTALLER_HOST_H
#define INSTALLER_HOST_H
#include <w32/shell.h>
extern char host_root[1024];
extern BOOL host_administrator;
extern unsigned host_cancel,host_full,host_refusals,host_spawned,host_closed;
void host_init(const char *);
void host_finish(void);
void host_profile(const char *,const char *);
extern uint64_t host_capacity,host_secondary_capacity;
extern unsigned host_info_failure;
extern void (*host_scan_hook)(const char *);
extern uint32_t (*host_owner_hook)(uint32_t, uint64_t *);
extern uint64_t host_find_filetime;
extern char host_last_exe[260],host_last_command[32768];
void host_sparse(const char *,uint64_t);
void host_registry_expand(const char *,const char *);
void host_put(const char *,const char *);
void host_put_bytes(const char *,const void *,size_t);
extern int host_short_names;   /* fx-openwith round 2: 0 = a volume without FAT aliases */
void host_registry(const char *,const char *,const char *);
void host_manifest(const char *);
/* fx-q3vise: USER stand-ins for the shell's folder windows (execute.c). */
struct host_window { char klass[64],title[260]; DWORD style; int live; };
extern struct host_window host_windows[16];
extern unsigned host_window_count,host_folder_launches,host_folder_refuse;
extern char host_folder_launch[16][260];
#endif

extern int host_recycle_managed,host_recycle_error;
extern uint32_t host_recycle_uid;
