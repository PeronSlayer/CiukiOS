/* Privileged boot-only shared shell link reconciliation; no public ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_SHELL_LINKS_H
#define CIUKI_SHELL_LINKS_H
struct vfs_table;
int shell_links_install(struct vfs_table *);
void shell_links_boot_service(void);
#endif
