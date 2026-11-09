/* Integration img34: the call-99 adapter (proc/syscalls_sysvc.c) gained the
 * fx-ota update operations. This suite tests the SYSTEM services, not the
 * update agent (tests/host/fs/test_update_apply.c, tests/host/update and
 * tests/host/bootstat_test.c cover it), so the update entry points answer
 * "not available" here. SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include <string.h>
#include <ciuki/bootstat.h>
#include <ciuki/update.h>

void bootstat_update_get(struct bootstat_record *out) { if (out) memset(out, 0, sizeof(*out)); }
int bootstat_update_settle(bool rollback_set) { (void)rollback_set; return -ENOSYS; }
int bootstat_update_request_fallback(void) { return -ENOSYS; }
void bootstat_hold_completion(bool hold) { (void)hold; }
int update_status(struct vfs_table *t, unsigned drive, struct update_status *out)
{ (void)t; (void)drive; if (out) memset(out, 0, sizeof(*out)); return -ENOSYS; }
int update_stage(struct vfs_table *t, unsigned drive, const struct update_source *pkg,
                 const char *current_identity, bool armed, char reason[96])
{ (void)t; (void)drive; (void)pkg; (void)current_identity; (void)armed; if (reason) reason[0] = 0; return -ENOSYS; }
int update_cancel(struct vfs_table *t, unsigned drive) { (void)t; (void)drive; return -ENOSYS; }
bool update_trial_parse(const char *text, size_t n, struct update_trial *out)
{ (void)text; (void)n; if (out) memset(out, 0, sizeof(*out)); return false; }
