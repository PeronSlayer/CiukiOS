/* SPDX-License-Identifier: MIT
 * fx-settings-save-2: the Scheduled Tasks file of the session.
 * Windows 98 keeps scheduled tasks in the Tasks folder and Windows XP runs
 * each task under the account that created it ("Run as"); CiukiOS's
 * scheduler is part of the session desktop and starts every task in the
 * logged-on user's session with that user's rights, so the task list is the
 * user's: <personal directory>/schedule.cfg (apps/desktop/personal_dir.h).
 * The machine file SS_PATH is the profile-less session's list and the
 * source of the first-read migration (personal_adopt.h); a standard user
 * may not write it, and no user's task runs in another user's session. */
#ifndef CIUKI_SCHEDULE_PATH_H
#define CIUKI_SCHEDULE_PATH_H
#include "../desktop/personal_dir.h"
#include "../desktop/personal_adopt.h"
#include <stdio.h>
#include "systools.h"
/* The file to read and write; a failed adoption still names the user's file
 * (an absent file is an empty list, the first save creates it), never the
 * machine one. */
static inline const char *ss_session_path(char *out,size_t cap)
{
    if (desk_personal_path(out,cap,"schedule.cfg")) { (void)desk_personal_adopt(out,SS_PATH); return out; }
    snprintf(out,cap,"%s",SS_PATH);
    return out;
}
#endif
