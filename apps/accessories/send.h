/* SPDX-License-Identifier: MIT
 * File > Send of Paint and WordPad (Windows 98: MAPISendDocuments on the default MAPI client). The program asks the desktop
 * for "mail --attach=<file>" (one absolute path, client.c). The desktop answers it as Files' Send To does: when a client is
 * registered under Software\Clients\Mail (HKCU before HKLM) it receives an unsent draft with the file attached (or the Simple
 * MAPI selection manifest), through the client's own command (fm_mail_send, apps/files/sendto.inc); with none registered
 * CiukiOS Mail opens a new message with the file attached and its name as the subject. */
#ifndef CIUKI_ACC_SEND_H
#define CIUKI_ACC_SEND_H
#include "../libdeskui/deskui.h"
/* One LAUNCH argument holds at most 160 bytes: "--attach=" and the path fit up to this many path bytes. */
#define ACC_SEND_PATH_MAX 150
/* Asks the desktop to open a message with `file` (an absolute path) attached. 0 or -errno (-ENAMETOOLONG, -EINVAL). */
int acc_send_mail(struct du_window *, const char *file);
/* Removes the copies in `folder` that are older than a week (Mail reads an attachment when the message is sent). */
void acc_send_prune(const char *folder);
/* The path of a --attach=<file> argument, NULL when `arg` is not one or the path is not acceptable. */
const char *acc_send_argument(const char *arg);
#endif
