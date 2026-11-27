/* SPDX-License-Identifier: GPL-2.0-only
 * fx-bc-st2: System Recovery from the Setup rescue console, the CiukiOS form
 * of Windows 98's Microsoft System Recovery (Resource Kit wrkc27_2: boot the
 * Setup media, then a wizard restores the system from a backup).
 *
 * The operator picks a recovery set (<drive>:\System\SysBckup\SYSTEM.CRS
 * on an identified installation, written by Backup through the SYSTEM
 * registry broker; fx-sfix-r7: only a set made on that same installation,
 * same SID, is restored) and an identified installation,
 * reads what will be replaced and confirms. The engine then runs the
 * offline recovery transaction (apps/sysrecovery/recovery_store.c): the
 * exclusive lease on the confirmed disk, verified staging, the durable
 * commit intent, then the participants:
 *   REGISTRY  joins the installation's ScanReg backups and is restored at
 *             its next start (rc_import), as SCANREG /RESTORE does;
 *   ACCOUNT, OWNER, FILES  are installed in \System\Recovery with the
 *             PENDING marker: the account service imports the accounts
 *             through the kernel OWNER and restores the profiles with the uid
 *             map at the first start, before any logon (recovery_boot.c).
 * An interrupted run is finished (or aborted, when no decision was written)
 * the next time the page opens; logon stays closed throughout. */
#include "setup.h"
#include "l10n.h"
#include "../accounts/adapter.h"
#include "../sysrecovery/recovery_set.h"
#include "../sysrecovery/recovery.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/* ---- the rescue page -------------------------------------------------- */
static int native(struct st_app *a, const char *dos, char *out, size_t cap)
{ return a->h.native_path ? a->h.native_path(a->h.ctx, dos, out, cap) : -ENOSYS; }
/* The destination identity: the installation's machine.sid names the volume
 * its OWNER and accounts are bound to (partition LBA << 32 | FAT serial) and
 * the installation's SID (apps/accounts/store.c sid_copy: "CIUKISID",
 * SID[3]@8, reserved@20, volume@24, SHA-256 of bytes 0..31 @32). */
static int installation_identity(struct st_app *a, char letter, uint64_t *volume, uint32_t sid[3])
{
    struct acct_io io; uint8_t b[65]; size_t n = 0;
    int e = a->h.repair_io ? a->h.repair_io(a->h.ctx, letter, &io) : -ENOSYS;
    if (!e) e = io.read(io.ctx, "machine.sid", b, sizeof(b), &n);
    uint8_t sum[32];
    if (!e) sha256(b, 32, sum);
    if (!e && (n != 64 || memcmp(b, "CIUKISID", 8) || b[20] | b[21] | b[22] | b[23] || memcmp(sum, b + 32, 32))) e = -EILSEQ;
    if (e) return e;
    uint64_t v = 0;
    for (unsigned i = 0; i < 8; i++) v |= (uint64_t)b[24 + i] << (8 * i);
    for (unsigned i = 0; i < 3; i++) sid[i] = (uint32_t)b[8 + 4 * i] | (uint32_t)b[9 + 4 * i] << 8 | (uint32_t)b[10 + 4 * i] << 16 | (uint32_t)b[11 + 4 * i] << 24;
    *volume = v;
    return v && (sid[0] | sid[1] | sid[2]) ? 0 : -EILSEQ;
}
static int installation_root(struct st_app *a, char letter, char *root, size_t cap)
{
    char dos[8]; snprintf(dos, sizeof(dos), "%c:\\", letter);
    int e = native(a, dos, root, cap);
    if (e) { if (cap) root[0] = 0; return e; }
    size_t n = strlen(root); if (n > 1 && root[n - 1] == '/') root[n - 1] = 0;
    return 0;
}
/* The page's sentence, in the current language (the page can be re-rendered
 * after a language change). */
void st_recovery_status(const struct st_app *a, char *out, size_t cap)
{
    const struct st_recovery *r = &a->recovery; int e = r->error;
    const char *text = "";
    if (r->state == 1) text = _("System Recovery is complete. Restart the computer: CiukiOS finishes restoring the accounts and the profiles before the logon screen appears.");
    else if (r->state == 4) text = _("The unfinished System Recovery import was cancelled. The installation keeps its current accounts and the logon screen appears at the next start.");
    else if (r->state == 3 && e == -EXDEV) text = _("This System Recovery set was made on another CiukiOS installation. Setup restores a set only onto the installation it was made from. Nothing was changed.");
    else if (r->state == 2) text = _("The interrupted System Recovery had not been decided: Setup removed the partial copy. The installation is unchanged; start the recovery again.");
    else if (r->state == 3 && (e == -EILSEQ || e == -EAGAIN)) text = _("The recovery set is damaged or was changed while it was read. Nothing was changed on the installation.");
    else if (r->state == 3 && e == -ENODEV) text = _("The installation disk changed since you chose it. Close this page and start again.");
    else if (r->state == 3) { snprintf(out, cap, _("System Recovery could not complete (error %d). If the restore was already decided, Setup finishes it when you open this page again."), -e); return; }
    else if (r->pending == 3) text = _("The recovery records on this installation are damaged. Setup does not change it.");
    else if (r->pending == 4) text = _("System Recovery is waiting for CiukiOS to finish restoring the accounts and the profiles at its next start. If CiukiOS cannot get past that point, choose Cancel import: the installation keeps its current accounts.");
    else if (r->pending == 5) text = _("The record of an unfinished System Recovery import on this installation is damaged. Choose Cancel import to remove it: the installation keeps its current accounts.");
    else if (r->pending) text = _("An interrupted System Recovery was found on this installation. Choose Continue to finish or undo it.");
    snprintf(out, cap, "%s", text);
}
void st_recovery_open(struct st_app *a)
{
    struct st_recovery *r = &a->recovery;
    if (a->page != ST_PAGE_RECOVERY) {
        memset(r->sets, 0, sizeof(r->sets)); r->set_count = r->target_count = 0; r->set_choice = r->target_choice = 0;
        for (int i = 0; i < a->volume_count && r->target_count < 4; i++) {
            const struct st_volume *v = &a->volumes[i];
            uint64_t volume = 0; uint32_t sid[3];
            if (v->letter == 'C' || v->letter == 'D' || v->usb) continue;     /* Setup media and USB sticks */
            if (installation_identity(a, v->letter, &volume, sid)) continue;
            r->targets[r->target_count] = v->letter; r->volumes[r->target_count] = volume;
            memcpy(r->sids[r->target_count++], sid, sizeof(sid));
        }
        /* fx-sfix-r7 (review P1): a set is read only from an installation's
         * own SYSTEM-only folder (SR_SET_PATH), where no user can write one:
         * \CIUKIREC on a removable or other volume could be replaced by any
         * user with a set that grants him an administrator account. */
        for (unsigned t = 0; t < r->target_count && r->set_count < 4; t++) {
            char dos[48], path[SR_PATH]; struct sr_set_file f; struct sr_source src;
            snprintf(dos, sizeof(dos), "%c:%s", r->targets[t], SR_SET_DOS);
            if (native(a, dos, path, sizeof(path)) || sr_set_open(&f, path, &src)) continue;
            struct st_recovery_set *s = &r->sets[r->set_count++];
            s->letter = r->targets[t]; snprintf(s->path, sizeof(s->path), "%s", path);
            s->manifest = f.manifest; s->bytes = f.size;
            struct stat st; s->modified = stat(path, &st) ? 0 : (int64_t)st.st_mtime;
            sr_set_close(&f);
        }
        r->state = 0;
    }
    r->error = 0;
    /* An interrupted recovery on the chosen installation is finished first;
     * fx-sfix-r7: a first-start import that never finished can be given up. */
    r->pending = 0;
    if (r->target_count) {
        char root[SR_PATH]; uint64_t txn; struct sr_manifest m;
        if (!installation_root(a, r->targets[r->target_choice], root, sizeof(root))) {
            int p = sr_setup_pending(root, &txn, &m);
            r->pending = p < 0 ? 3 : p;
            if (!r->pending) {
                int q = sr_boot_pending_read(root, &m);
                r->pending = q > 0 ? 4 : q < 0 ? 5 : 0;
            }
        }
    }
    st_record(a, "[rescue] action=system_recovery_open sets=%u installations=%u pending=%d", r->set_count, r->target_count, r->pending);
    st_goto(a, ST_PAGE_RECOVERY);
}
void st_recovery_confirm(struct st_app *a)
{
    struct st_recovery *r = &a->recovery;
    if (a->page != ST_PAGE_RECOVERY || !r->target_count || r->state == 1 || (!r->set_count && !r->pending)) return;
    char text[600];
    char target = r->targets[r->target_choice];
    if (r->pending == 3) {
        st_message(a, _("System Recovery"), _("The recovery records on this installation are damaged. Setup does not change it: back up your data and reinstall CiukiOS."), DU_DLG_ICON_ERROR);
        return;
    }
    if (r->pending >= 4) snprintf(text, sizeof(text), _("Cancel the unfinished System Recovery import on drive %c:?\n\nCiukiOS will not restore the accounts and the profiles from the set: the installation keeps its current accounts and the logon screen appears again. The restored registry is kept."), target);
    else if (r->pending) snprintf(text, sizeof(text), _("An interrupted System Recovery was found on drive %c:.\n\nSetup finishes it if the restore had already been decided, otherwise it removes the partial copy and leaves the installation unchanged."), target);
    else {
        const struct st_recovery_set *s = &r->sets[r->set_choice];
        /* fx-sfix-r7 (review P1): accounts are matched by uid, which names an
         * account only inside one installation. */
        if (memcmp(s->manifest.identity.sid, r->sids[r->target_choice], sizeof(r->sids[0]))) {
            st_record(a, "[rescue] action=system_recovery_refused reason=foreign_installation letter=%c set=%c", target, s->letter);
            st_message(a, _("System Recovery"), _("This System Recovery set was made on another CiukiOS installation. Setup restores a set only onto the installation it was made from. Nothing was changed."), DU_DLG_ICON_ERROR);
            return;
        }
        snprintf(text, sizeof(text), _("Restore the CiukiOS installation on drive %c: from the System Recovery set on drive %c:?\n\n"
                 "The registry, the accounts and the user profiles are replaced by those in the backup. Accounts created after the backup are removed; their files are kept. "
                 "Passwords changed after the backup stay as they are. CiukiOS finishes the restore at its next start."),
                 target, s->letter);
    }
    const char *const buttons[] = {r->pending >= 4 ? _("Cancel import") : r->pending ? _("Continue") : _("Restore"), _("Cancel")};
    du_message(a->ui, ST_DLG_RECOVERY, _("System Recovery"), text, DU_DLG_ICON_WARNING, buttons, 2, 1, 1);
}
void st_recovery_run(struct st_app *a)
{
    struct st_recovery *r = &a->recovery;
    struct sr_offline_job *j = &r->job;
    memset(j, 0, sizeof(*j));
    char target = r->targets[r->target_choice];
    int e = installation_root(a, target, j->root, sizeof(j->root));
    if (r->pending >= 4) {
        /* fx-sfix-r7 (review P0): the first start cannot finish this import
         * (or its marker is damaged): give it up, PENDING first. */
        if (!e) e = sr_boot_abandon(j->root);
        r->state = e ? 3 : 4; r->error = e;
        if (!e) r->pending = 0;
        st_record(a, "[rescue] action=system_recovery_cancel_import letter=%c result=%d", target, e);
        st_page_build(a);
        return;
    }
    j->volume = r->volumes[r->target_choice];
    memcpy(j->sid, r->sids[r->target_choice], sizeof(j->sid));
    if (!e && !r->pending) {
        const struct st_recovery_set *s = &r->sets[r->set_choice];
        snprintf(j->set_path, sizeof(j->set_path), "%s", s->path);
        e = sr_manifest_digest(&s->manifest, j->confirmed);
    }
    j->ctx = r->fault_ctx; j->fault = r->fault;
    if (!e) e = sr_offline_restore(j);
    r->state = e == 1 ? 1 : e == 2 ? 2 : 3;
    r->error = e;
    if (e == 1 || e == 2) r->pending = 0;      /* the journal is closed */
    st_record(a, "[rescue] action=system_recovery letter=%c result=%d transaction=%016llx resumed=%d", target, e,
              (unsigned long long)j->transaction, j->resumed);
    st_page_build(a);
}
