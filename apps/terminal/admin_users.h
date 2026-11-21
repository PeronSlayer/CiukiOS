/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2 (docs/design/ssh-admin.md section 4): the providers of
 * admin_users.c. Every one is the graphical tool's own store or service;
 * admin_users_native.c fills them on CiukiOS, host tests fake them. A NULL
 * provider makes its command answer that the service is not available.
 *
 *   accounts      User Accounts' client of the ACCOUNTS service:
 *                 cpa_execute (apps/control/accounts_client.c) over the
 *                 LOGON CSC1 link, as apps/desktop/account_picture_query.c
 *   share_*       the Sharing window's store (apps/netshare/ui.c: ns_load,
 *                 ns_config_valid, ns_lm_hash, ns_save of NS_CONFIG)
 *   provider      the Network applet's provider (apps/control/provider.c
 *                 cp_provider_run on the same file)
 *   programs_*    Add/Remove Programs' inventory and removal
 *                 (apps/control/programs.c with the Control Panel's stores)
 *   components    the Windows Setup tab (apps/control/components.c)
 *   startup_disk  the Startup Disk tab (apps/control/startup_disk.h)
 *   schedule_*    Scheduled Tasks' file (schedule_path.h) and the pure task
 *                 store of apps/systools/sched.c
 */
#ifndef CIUKI_TERMINAL_ADMIN_USERS_H
#define CIUKI_TERMINAL_ADMIN_USERS_H
#include <stddef.h>
#include <stdint.h>
#include "../control/accounts_client.h"
#include "../control/provider.h"
#include "../control/components.h"
#include "../netshare/share.h"
#include "../systools/systools.h"
#include "../desktop/shell_link.h"

#define TERM_PROGRAMS_MAX 128u

struct term_users_host {
    /* cpa_execute: 0 or -errno; the view is refreshed whenever LIST worked. */
    int (*accounts)(void *, struct cpa_request *, struct cpa_view *);
    /* User Accounts' own name rules before a request (cpa_name_trim,
     * cpa_name_check); NULL leaves the check to the service. */
    void (*name_trim)(char *);
    int (*name_check)(const struct cpa_view *, const char *, uint32_t uid);
    int (*share_load)(void *, struct ns_config *);
    int (*share_save)(void *, struct ns_config *);
    int (*share_valid)(const struct ns_config *);
    void (*share_defaults)(struct ns_config *);   /* no sharing file yet: ns_defaults */
    int (*lm_hash)(const char *password, uint8_t hash[16]);
    int (*provider)(void *, struct cp_provider_request *, struct cp_provider_view *);
    /* The inventory (count or -errno, *more when it was cut at cap), and
     * the removal of one entry (0 or -errno). */
    int (*programs_list)(void *, struct desk_uninstall_entry *, unsigned cap, int *more);
    int (*program_remove)(void *, const struct desk_uninstall_entry *);
    /* fx-sshchk: the last listing's Uninstall registry answer: 0, or the
     * -errno that left the Windows programs out (NULL: always 0). */
    int (*programs_state)(void *);
    /* action -1 lists only; CP_COMPONENT_ADD/REMOVE change id first. The
     * rows are always listed after; returns the count, *change the result
     * of the change (0 or -errno, CP_COMPONENT_NO_CD/WRONG_CD). */
    int (*components)(void *, int action, const char *id, struct cp_component *rows, unsigned cap, int *change);
    int (*startup_disk)(void *, unsigned drive);
    int (*schedule_load)(void *, char *text, size_t cap, size_t *length);
    int (*schedule_save)(void *, const char *text, size_t length);
    int64_t (*now_minutes)(void *);   /* local time, minutes since 1970-01-01 */
    /* fx-schtasks round 2 (optional): the task list of another user, for SCHTASKS /RU by an administrator. The account is named by
     * its uid; the provider finds its profile through the accounts service and the kernel checks the file access (0 or -errno,
     * -ENOENT for an absent file on load). NULL: /RU works on the caller's own list only. */
    int (*schedule_load_user)(void *, uint32_t uid, char *text, size_t cap, size_t *length);
    int (*schedule_save_user)(void *, uint32_t uid, const char *text, size_t length);
    /* The identity of this boot for a task created with ONSTART (st_boot_identity); NULL leaves it unknown. */
    int (*boot_identity)(char out[ST_BOOT]);
    /* apps/systools/sched.c */
    int (*st_load)(struct st_store *, const char *);
    int (*st_save)(const struct st_store *, char *, size_t);
    int (*st_add)(struct st_store *, const struct st_task *);
    int (*st_remove)(struct st_store *, const char *);
    int64_t (*st_next)(const struct st_task *, int64_t);
    int64_t (*st_minutes)(struct st_date, unsigned);
};
#endif
