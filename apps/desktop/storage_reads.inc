/* SPDX-License-Identifier: MIT
 * Runtime shell metadata. Request flags belong to the UI; a job owns its
 * paths and results until completion. No UI lock encloses a filesystem call. */
#include "l10n.h"   /* fx-l10n: also when a test includes this file directly */
enum { SHELL_READ_PROGRAMS=1, SHELL_READ_POWER=2, SHELL_READ_PICTURES=4 };
static struct {
    struct cp_job job;
    unsigned pending, mask;
    int programs_error, pictures, logon;
    int own_hibernate, migrate, migrated; /* fx-sshfix round 3 */
    char documents[USERS_PATH];
    struct pp_machine machine;
    struct desk_program programs[DESK_MENU_MAX];
    unsigned count;
} shell_reads;
static void shell_reads_work(void *unused)
{
    (void)unused; desk_worker_role("shell-metadata");
    uint64_t begin=monotonic();
    if (shell_reads.mask&SHELL_READ_PROGRAMS)
        shell_reads.programs_error=scan_inventory(shell_reads.programs,&shell_reads.count);
    if (shell_reads.mask&SHELL_READ_POWER) {
        pp_machine_defaults(&shell_reads.machine);
        /* fx-sshfix round 3: first the one-time hibernation migration (an
         * administrator's session; nothing for anyone else), then the read. */
        shell_reads.migrated=shell_reads.migrate ? power_machine_migrate(shell_reads.own_hibernate) : 0;
        if (shell_reads.logon) {
            char text[PP_MACHINE_MAX+1]; size_t n=0;
            if (!cfg_read_at(PP_MACHINE_FILE,text,sizeof(text),&n) &&
                pp_machine_parse(&shell_reads.machine,text,n)) pp_machine_defaults(&shell_reads.machine);
        }
    }
    if (shell_reads.mask&SHELL_READ_PICTURES) {
        char path[USERS_PATH+16]; struct stat st;
        profile_pictures(path,sizeof(path),shell_reads.documents);
        shell_reads.pictures=!stat(path,&st) && S_ISDIR(st.st_mode);
    }
    fprintf(stderr,"[desktop] storage-result kind=shell mask=%u ms=%llu error=%d\n",
        shell_reads.mask,(unsigned long long)((monotonic()-begin)/1000000),
        shell_reads.mask&SHELL_READ_PROGRAMS ? shell_reads.programs_error : 0);
    if ((shell_reads.mask&SHELL_READ_POWER) && shell_reads.migrated && shell_reads.migrated!=-EPERM && shell_reads.migrated!=-ENOSYS)
        fprintf(stderr,"[desktop] power.cfg hibernation migrated from this administrator: power_hibernate=%d result=%d\n",
            shell_reads.own_hibernate,shell_reads.migrated>0 ? 0 : shell_reads.migrated);
}
static void shell_reads_request(unsigned mask) { shell_reads.pending|=mask; }
static void programs_reload(struct desktop *d)
{
    if (d->wake) shell_reads_request(SHELL_READ_PROGRAMS);
    else scan_programs(d); /* isolated model without an input wait set */
}
static void shell_reads_service(struct desktop *d)
{
    if (cp_job_ready(&shell_reads.job)) {
        /* Programs menu arguments and desktop interaction indexes belong to
         * the displayed inventory until the user finishes that interaction. */
        if (d->sh.levels || d->sh.band || d->sh.icon_drag>=0 || d->sh.dnd.active || d->sh.dnd.loading ||
            d->sh.icon_editing>=0 || d->sh.custom_drag>=0 || (d->sh.folder && d->sh.folder->editing>=0)) return;
        cp_job_finish(&shell_reads.job);
        if (shell_reads.mask&SHELL_READ_PROGRAMS) {
            if (shell_reads.programs_error) desk_shell_notify_error(d,_("Programs are unavailable"),shell_reads.programs_error);
            else {
                memcpy(d->programs,shell_reads.programs,sizeof(d->programs)); d->program_count=shell_reads.count;
                d->sh.custom_refresh=1;
            }
        }
        if (shell_reads.mask&SHELL_READ_POWER) {
            d->sh.power_machine=shell_reads.machine; d->sh.power_machine_set=shell_reads.logon;
            desk_shell_power_config(d);
        }
        if ((shell_reads.mask&SHELL_READ_PICTURES) && !strcmp(shell_reads.documents,d->sh.profile.documents)) {
            if (d->pictures_exists!=shell_reads.pictures) {
                d->pictures_exists=shell_reads.pictures; d->sh.icon_count=0; desk_shell_apply(d);
            }
        }
    }
    if (!shell_reads.job.started && shell_reads.pending && !d->power.state) {
        shell_reads.mask=shell_reads.pending; shell_reads.logon=d->logon_session;
        shell_reads.own_hibernate=d->sh.power_own_hibernate;   /* fx-sshfix round 3 */
        shell_reads.migrate=d->logon_session && !(d->sh.power_machine_set && d->sh.power_machine.hibernate_set);
        snprintf(shell_reads.documents,sizeof(shell_reads.documents),"%s",d->sh.profile.documents);
        int e=cp_job_start(&shell_reads.job,shell_reads_work,NULL,d->wake,d->wake_ctx);
        if (e) { shell_reads.pending=0; desk_shell_notify_error(d,_("The Start menu cannot be updated"),e); }
        else shell_reads.pending=0;
    }
}
