/* SPDX-License-Identifier: MIT
 * fx-notify section 8: the CiukiOS Update notification of a session, from
 * the CIUKI_RECOVERY_UPDATE status the desktop reads once at its start
 * (recovery.c; docs/design/ciukios-update.md, docs/design/notifications.md).
 * A staged package offers "Restart now" (the restart installs it, as Windows
 * Update's); an armed version that just started is reported once; a
 * rollback is critical, since the update did not start. */
#ifndef CIUKI_DESK_UPDATE_NOTICE_H
#define CIUKI_DESK_UPDATE_NOTICE_H
#include <ciuki/abi.h>
#include <stdio.h>
#include "notify_center.h"
#include "desk_tr.h"   /* fx-l10n */

struct desk_update_notice {
    int urgency;
    char title[NC_SUMMARY_MAX], text[NC_BODY_MAX];
    const char *key, *label;    /* the action, or NULL */
};
/* 1 with a notice to show, 0 when there is nothing to say. */
static inline int desk_update_notice(const struct ciuki_update_job *j, struct desk_update_notice *n)
{
    char version[64] = "";
    if (j->pending_version[0]) snprintf(version, sizeof(version), DESK_TR(N_(" (version %.40s)")), j->pending_version);
    n->key = n->label = NULL; n->urgency = NC_NORMAL;
    if (j->state == CIUKI_UPDATE_STATE_FALLBACK) {
        n->urgency = NC_CRITICAL;
        snprintf(n->title, sizeof(n->title), "%s", DESK_TR(N_("CiukiOS Update rolled back")));
        snprintf(n->text, sizeof(n->text), DESK_TR(N_("The updated version did not start correctly, so CiukiOS returned to the previous version.%s%.90s")),
                 j->reason[0] ? " " : "", j->reason);
        return 1;
    }
    if(j->flags & CIUKI_UPDATE_FLAG_BUSY)return 0;
    if(j->phase==CIUKI_UPDATE_PHASE_DONE && (j->flags & CIUKI_UPDATE_FLAG_LIVE)) {
        snprintf(n->title,sizeof(n->title),"%s",DESK_TR(N_("CiukiOS Update")));
        snprintf(n->text,sizeof(n->text),"%s",DESK_TR(N_("The update was installed. No restart is needed.")));
        return 1;
    }
    if (j->flags & CIUKI_UPDATE_FLAG_PENDING) {
        snprintf(n->title, sizeof(n->title), "%s", DESK_TR(N_("CiukiOS Update")));
        snprintf(n->text, sizeof(n->text), j->pending_files == 1 ?
                 DESK_TR(N_("A restart is required to finish this update%s (%u file). It is installed at the next restart; "
                 "the previous version stays available.")) :
                 DESK_TR(N_("A restart is required to finish this update%s (%u files). It is installed at the next restart; "
                 "the previous version stays available.")), version, j->pending_files);
        n->key = "restart"; n->label = DESK_TR(N_("Restart now"));
        return 1;
    }
    if (j->state == CIUKI_UPDATE_STATE_ARMED) {
        snprintf(n->title, sizeof(n->title), "%s", DESK_TR(N_("CiukiOS was updated")));
        if (j->flags & CIUKI_UPDATE_FLAG_HELD)
            snprintf(n->text, sizeof(n->text), "%s", DESK_TR(N_("The update is installed and waits for confirmation (ciuki-update confirm). "
                     "Restarting without it returns to the previous version.")));
        else snprintf(n->text, sizeof(n->text), "%s", DESK_TR(N_("The update was applied. The previous version stays available from the Startup menu.")));
        return 1;
    }
    return 0;
}
#endif
