/* Private Windows hive view, using REGISTRY's authenticated Win32 RPC.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_REGEDIT_WINDOWS_H
#define CIUKI_REGEDIT_WINDOWS_H
struct re_cmd;
struct du_ui;
struct re_windows;
int re_windows_run(const struct re_cmd *);
struct re_windows *re_windows_attach(struct du_ui *);
void re_windows_destroy(struct re_windows *);
#endif
