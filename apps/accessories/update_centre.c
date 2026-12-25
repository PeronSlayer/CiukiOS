/* SPDX-License-Identifier: MIT
 * CiukiOS Update centre model: .cup header and manifest reading
 * (docs/design/ciukios-update.md 3.1-3.2, the same limits as
 * src/kernel/include/ciuki/update.h), classification against the installed
 * identity, folder scans and the status wording. */
#include "update_centre.h"
#include "l10n.h"
#include "../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"   /* fx-winunits: the shared StrFormatByteSize */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static int hex64(const char *s, size_t n)
{
    if (n != 64) return 0;
    for (size_t i = 0; i < n; i++) if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) return 0;
    return 1;
}
static void copy(char *out, size_t cap, const char *s, size_t n)
{
    if (n >= cap) n = cap - 1;
    size_t k = 0;
    for (size_t i = 0; i < n; i++) out[k++] = s[i] >= 32 && s[i] < 127 ? s[i] : '?';
    out[k] = 0;
}
int upd_parse(const uint8_t *bytes, size_t length, struct upd_package *out)
{
    char path[sizeof(out->path)]; memcpy(path, out->path, sizeof(path));
    memset(out, 0, sizeof(*out)); memcpy(out->path, path, sizeof(path));
    out->state = UPD_INVALID;
    if (!bytes || length < 16 || memcmp(bytes, "CUP1", 4)) return -EINVAL;
    uint32_t m = le32(bytes + 4), s = le32(bytes + 8);
    if (!m || m > UPD_MANIFEST_MAX || !s || s > UPD_SIGNATURE_MAX) return -EINVAL;
    if (length < 16u + m) return -EOVERFLOW;
    out->payload = le32(bytes + 12);
    const char *p = (const char *)bytes + 16, *end = p + m;
    int base = 0, target = 0, version = 0, files = 0;
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p)), *e = nl ? nl : end;
        size_t n = (size_t)(e - p);
        if (n && memchr(p, 0, n)) return -EINVAL;
        if (n > 5 && !memcmp(p, "file ", 5)) {
            files = 1;
            if (++out->files > 4096) return -EINVAL;
            if (n > 11 && !memcmp(p + 5, "patch ", 6)) out->patches++;
            else if (n > 12 && !memcmp(p + 5, "remove ", 7)) out->removes++;
            else if (!(n > 13 && !memcmp(p + 5, "replace ", 8)) && !(n > 9 && !memcmp(p + 5, "add ", 4))) return -EINVAL;
        } else if (n) {
            if (files) return -EINVAL;   /* header lines come first */
            const char *eq = memchr(p, '=', n);
            if (!eq) return -EINVAL;
            size_t k = (size_t)(eq - p), v = n - k - 1; const char *val = eq + 1;
            if (k == 3 && !memcmp(p, "cup", 3)) { out->cup = (unsigned)strtoul(val, NULL, 10); if (!out->cup) return -EINVAL; }
            else if (k == 7 && !memcmp(p, "version", 7)) { copy(out->version, sizeof(out->version), val, v); version = v > 0; }
            else if (k == 7 && !memcmp(p, "created", 7)) copy(out->created, sizeof(out->created), val, v);
            else if (k == 13 && !memcmp(p, "base_identity", 13)) { if (!hex64(val, v)) return -EINVAL; copy(out->base_identity, 65, val, v); base = 1; }
            else if (k == 15 && !memcmp(p, "target_identity", 15)) { if (!hex64(val, v)) return -EINVAL; copy(out->target_identity, 65, val, v); target = 1; }
            /* unknown keys are a newer tool's: tolerated (3.2) */
        }
        p = nl ? nl + 1 : end;
    }
    if (!out->cup || !base || !target || !version || !out->files) return -EINVAL;
    out->state = UPD_READY;
    return 0;
}
int upd_read(const char *path, struct upd_package *out)
{
    memset(out, 0, sizeof(*out));
    if (strlen(path) >= sizeof(out->path)) return -ENAMETOOLONG;
    snprintf(out->path, sizeof(out->path), "%s", path);
    out->state = UPD_INVALID;
    FILE *f = fopen(path, "rb"); if (!f) return -errno;
    uint8_t head[16]; int r = 0; uint8_t *bytes = NULL;
    if (fread(head, 1, 16, f) != 16) r = -EINVAL;
    uint32_t m = r ? 0 : le32(head + 4);
    if (!r && (memcmp(head, "CUP1", 4) || !m || m > UPD_MANIFEST_MAX)) r = -EINVAL;
    if (!r && !(bytes = malloc(16u + m))) r = -ENOMEM;
    if (!r) { memcpy(bytes, head, 16); if (fread(bytes + 16, 1, m, f) != m) r = -EINVAL; }
    fclose(f);
    if (!r) r = upd_parse(bytes, 16u + m, out);
    free(bytes);
    return r;
}
void upd_classify(struct upd_package *p, const struct ciuki_update_job *s)
{
    if (p->state == UPD_INVALID) return;
    if (p->cup > 2) p->state = UPD_NEWER_AGENT;   /* "cup=1,2 patch=cdl1" (update.h) */
    else if ((s->flags & CIUKI_UPDATE_FLAG_PENDING) && !strncmp(s->target, p->target_identity, 64)) p->state = UPD_STAGED;
    else if (!strncmp(s->identity, p->target_identity, 64)) p->state = UPD_INSTALLED;
    else if (!strncmp(s->identity, p->base_identity, 64)) p->state = UPD_READY;
    else p->state = UPD_OTHER_BASE;
}
static int by_version(const void *x, const void *y)
{
    const struct upd_package *a = x, *b = y;
    int c = strcmp(a->version, b->version);
    return c ? c : strcmp(a->path, b->path);
}
unsigned upd_scan(const char *folder, struct upd_package *list, unsigned count, unsigned cap)
{
    DIR *dir = opendir(folder);
    if (!dir) return count;
    unsigned first = count;
    for (struct dirent *de; (de = readdir(dir)) && count < cap;) {
        size_t n = strlen(de->d_name);
        if (n < 5 || strcasecmp(de->d_name + n - 4, ".cup")) continue;
        char path[256];
        if ((size_t)snprintf(path, sizeof(path), "%s%s%s", folder, folder[strlen(folder) - 1] == '/' ? "" : "/", de->d_name) >= sizeof(path)) continue;
        int dup = 0;
        for (unsigned i = 0; i < count && !dup; i++) dup = !strcmp(list[i].path, path);
        if (dup) continue;
        (void)upd_read(path, &list[count]);
        count++;
    }
    closedir(dir);
    qsort(list + first, count - first, sizeof(*list), by_version);
    return count;
}
const char *upd_state_text(enum upd_state s)
{
    switch (s) {
    case UPD_READY: return _("Ready to install");
    case UPD_STAGED: return _("Installs at the next restart");
    case UPD_INSTALLED: return _("Installed");
    case UPD_OTHER_BASE: return _("For another CiukiOS version");
    case UPD_NEWER_AGENT: return _("Needs a newer CiukiOS Update");
    default: return _("Not a valid update package");
    }
}
int upd_listed(enum upd_state s) { return s == UPD_READY || s == UPD_STAGED; }
const char *upd_unlisted_text(enum upd_state s, const char *path, char *out, size_t cap)
{
    switch (s) {
    case UPD_INSTALLED: snprintf(out, cap, "%s", _("This update is already installed on this computer.")); break;
    case UPD_OTHER_BASE: snprintf(out, cap, "%s", _("This update was built for another version of CiukiOS and cannot be installed here.")); break;
    case UPD_NEWER_AGENT: snprintf(out, cap, "%s", _("This update needs a newer CiukiOS Update program than this one.")); break;
    default: snprintf(out, cap, _("%.200s is not a valid CiukiOS update package."), path); break;
    }
    return out;
}
void upd_activity_text(uint32_t phase, const char *phase_name, const char *title, const char *version, char *out, size_t cap)
{
    (void)phase;
    char shown[48]; size_t n = 0;
    for (; version[n] && version[n] != '+' && n + 1 < sizeof(shown); n++) shown[n] = version[n];
    shown[n] = 0;
    size_t length = strlen(phase_name);
    int sentence = length && (phase_name[length - 1] == '.' || phase_name[length - 1] == '!' || phase_name[length - 1] == '?');
    snprintf(out, cap, "%s%s%.63s%s%s", phase_name, sentence ? "\n" : ": ", title, shown[0] ? " " : "", shown);
}
void upd_status_text(const struct ciuki_update_job *j, char *out, size_t cap)
{
    char id[17]; copy(id, sizeof(id), j->identity, strnlen(j->identity, 16));
    int n = snprintf(out, cap, _("This computer runs CiukiOS identity %s; updates applied: %u."), id[0] ? id : "-", j->generation);
    if (n < 0 || (size_t)n >= cap) return;
    const char *more = NULL;
    char line[200];
    if (j->state == CIUKI_UPDATE_STATE_FALLBACK) {
        snprintf(line, sizeof(line), _(" The last update did not start correctly and was rolled back.%s%.80s"), j->reason[0] ? " " : "", j->reason);
        more = line;
    } else if (j->flags & CIUKI_UPDATE_FLAG_PENDING) {
        snprintf(line, sizeof(line), _(" Version %.40s is ready and installs when CiukiOS restarts."), j->pending_version[0] ? j->pending_version : "?");
        more = line;
    } else if (j->state == CIUKI_UPDATE_STATE_ARMED && (j->flags & CIUKI_UPDATE_FLAG_HELD))
        more = _(" The new version waits for your confirmation; restarting without it returns to the previous version.");
    else if (j->state == CIUKI_UPDATE_STATE_ARMED) more = _(" The last update is running for the first time.");
    else if (j->flags & CIUKI_UPDATE_FLAG_ROLLBACK_SET) more = _(" The previous version can be restored.");
    if (more) snprintf(out + n, cap - (size_t)n, "%s", more);
}
const char *upd_error_text(int error)
{
    switch (error) {
    case -EPERM: return _("Only an administrator can install or remove CiukiOS updates. Log on as an administrator and try again.");
    case -EILSEQ: return _("The package is not signed by CiukiOS or one of its files is damaged. It was not installed.");
    case -ESTALE: return _("The package was built for another installed version of CiukiOS.");
    case -EBUSY: return _("The last update is still waiting for confirmation. Confirm it or restore the previous version first.");
    case -ENOSPC: return _("There is not enough free space on drive C: to install the update.");
    case -ENOENT: return _("The package or the previous version could not be found.");
    case -ENOSYS: return _("CiukiOS Update is not available in this session.");
    default: return _("The update could not be installed.");
    }
}

/* ---- fx-updatedist: the online client's words ---- */
const char *upd_ota_text(enum ota_status s)
{
    switch (s) {
    case OTA_OK: return _("The update was downloaded and checked.");
    case OTA_UP_TO_DATE: return _("CiukiOS is up to date.");
    case OTA_FOUND: return _("An update is available for this computer.");
    case OTA_OTHER_VERSION: return _("The updates on ciukios.com are for other versions of CiukiOS.");
    case OTA_OFFLINE: return _("No network connection. Connect this computer to the Internet, then click Check Now again.");
    case OTA_CONNECTION: return _("CiukiOS could not connect to ciukios.com. Check the network connection and try again later.");
    case OTA_TLS: return _("The secure connection to ciukios.com could not be verified. Check the date and time of this computer, then try again.");
    case OTA_TIMEOUT: return _("ciukios.com did not answer in time. Try again later.");
    case OTA_HTTP: return _("The update server reported an error. Try again later.");
    case OTA_PROTOCOL: return _("The update server sent an answer that CiukiOS could not read. Try again later.");
    case OTA_BAD_FEED: return _("The list of updates on ciukios.com could not be read. Try again later.");
    case OTA_BAD_SIGNATURE: return _("The list of updates is not signed by CiukiOS. It was ignored.");
    case OTA_OLD_FEED: return _("The update server sent an older list of updates than the one this computer already has. It was ignored.");
    case OTA_EXPIRED: return _("The list of updates on the server has expired. Check the date and time of this computer, or try again later.");
    case OTA_INTERRUPTED: return _("The download was interrupted. Click Download and Install to resume it.");
    case OTA_DAMAGED: return _("The downloaded update was damaged or not signed by CiukiOS, and it was deleted. Click Download and Install to download it again.");
    case OTA_NO_SPACE: return _("There is not enough free space on drive C: to download the update.");
    /* Round 6 (finding 4): an installation or download holds the update flag, or another program holds one of the
     * update files open (a sharing conflict, EBUSY): both pass, so the words say "later", never "this account". */
    case OTA_BUSY: return _("CiukiOS Update is busy: an update is being installed or downloaded, or another program is using its files. Try again later.");
    case OTA_DENIED: return _("This account cannot download updates. Log on with your own user account.");
    case OTA_CANCELLED: return _("The operation was canceled.");
    case OTA_CLOCK: return _("The date and time of this computer are not correct, so CiukiOS cannot check the updates on ciukios.com. Set them in Control Panel > Date and Time, then click Check Now again.");
    /* Round 5: one text true for every state that maps here (BEGIN or STAGE ESTALE/ENOENT: the accepted feed no longer offers
     * the package, has expired, or no feed is accepted after a damaged or repaired record): the next check decides. */
    case OTA_NOT_OFFERED: return _("CiukiOS Update must check for updates again before it can install this update. Click Check Now.");
    /* fx-updatedist round 3: the server's certificate outside its validity while this computer's date is plausible
     * (ota_tls.h ota_tls_date; retried at the normal interval), and the damaged record of accepted feeds. */
    case OTA_CERTIFICATE: return _("The security certificate of the update server has expired or is not valid yet, so CiukiOS did not connect. CiukiOS will try again later. If the date and time of this computer are wrong, correct them in Control Panel > Date and Time.");
    /* Round 4: EIO only (fs/update_cache.c): the channel's record cannot give its last sequence (REPAIR needed), or the
     * disk failed; a damaged record whose sequence is still readable is OTA_OLD_FEED or OTA_NOT_OFFERED instead. */
    case OTA_RECORD: return _("CiukiOS Update could not use the record of the updates this computer has accepted: the record is damaged, or drive C: could not read or write it. Check drive C: with ScanDisk, then click Check Now again. If this message appears again, an administrator can repair the record with the command ciuki-update repair.");
    default: return _("CiukiOS Update could not complete the operation.");
    }
}
void upd_space_text(uint64_t needed, int install, char *out, size_t cap)
{
    unsigned long long mb = (unsigned long long)((needed + 1048575u) / 1048576u);
    if (install) snprintf(out, cap, _("CiukiOS needs %llu MB of free space on drive C: to install this update. Delete files you no longer need, then try again."), mb);
    else snprintf(out, cap, _("CiukiOS needs %llu MB of free space on drive C: to download and install this update. Delete files you no longer need, then try again."), mb);
}
void upd_size_text(uint64_t bytes, char *out, size_t cap) { ciuki_format_size_as(out, cap, bytes, _("%llu bytes")); }
/* A release label without its build metadata (everything from '+'). */
static void label_text(const char *version, char *out, size_t cap)
{
    size_t n = 0;
    for (; version[n] && version[n] != '+' && n + 1 < cap; n++) out[n] = version[n] >= 32 && version[n] < 127 ? version[n] : '?';
    out[n] = 0;
}
void upd_check_text(const struct ota_check *c, const struct ota_local *local, int ready, char *out, size_t cap)
{
    char version[48], size[32], mine[48];
    label_text(c->record.version, version, sizeof(version));
    label_text(local ? local->version : "", mine, sizeof(mine));
    switch (c->status) {
    case OTA_UP_TO_DATE:
        if (mine[0]) snprintf(out, cap, _("CiukiOS is up to date. This computer has CiukiOS %s, the latest version for it."), mine);
        else snprintf(out, cap, "%s", upd_ota_text(OTA_UP_TO_DATE));
        break;
    case OTA_FOUND:
        upd_size_text(c->record.size, size, sizeof(size));
        if (ready == 1) snprintf(out, cap, _("CiukiOS %s has been downloaded and is ready to install (%s). Click Download and Install to install it."), version, size);
        else {
            char line[200];
            snprintf(line, sizeof(line), _("CiukiOS %s is available for this computer (%s to download)."), version, size);
            if (ready == UPD_FOUND_BRIEF) snprintf(out, cap, "%s", line);
            else snprintf(out, cap, "%s %s", line, c->record.restart ? _("Installing it needs a restart.") : _("It installs without a restart."));
        }
        break;
    case OTA_OTHER_VERSION: {
        char first[220], second[160], third[200], latest[48];
        label_text(c->latest, latest, sizeof(latest));
        if (c->needs[0]) snprintf(first, sizeof(first), _("The updates on ciukios.com are for CiukiOS %.160s."), c->needs);
        else snprintf(first, sizeof(first), "%s", upd_ota_text(OTA_OTHER_VERSION));
        if (mine[0]) snprintf(second, sizeof(second), _("This computer has CiukiOS %s."), mine);
        else snprintf(second, sizeof(second), "%s", _("This computer has an unrecognised version of CiukiOS."));
        if (latest[0]) snprintf(third, sizeof(third), _("ciukios.com has the complete installation of CiukiOS %s."), latest);
        else snprintf(third, sizeof(third), "%s", _("ciukios.com has the complete installation of the latest version."));
        snprintf(out, cap, "%s %s %s", first, second, third);
        break;
    }
    default: snprintf(out, cap, "%s", upd_ota_text(c->status)); break;
    }
}
int upd_history_parse(const char *text, size_t length, struct upd_history *h)
{
    memset(h, 0, sizeof(*h));
    if (!text) return -EINVAL;
    int identity = 0;
    for (size_t at = 0; at < length;) {
        const char *line = text + at, *nl = memchr(line, '\n', length - at);
        size_t n = nl ? (size_t)(nl - line) : length - at;
        at += n + (nl != NULL);
        if (n && line[n - 1] == '\r') n--;
        if (n == 13 && !memcmp(line, "rolled_back=1", 13)) h->rolled_back = 1;
        else if (n > 9 && !memcmp(line, "identity=", 9) && hex64(line + 9, n - 9)) { memcpy(h->identity, line + 9, 64); h->identity[64] = 0; identity = 1; }
        else if (n > 8 && !memcmp(line, "version=", 8)) copy(h->version, sizeof(h->version), line + 8, n - 8);
    }
    h->known = identity && !h->rolled_back;
    return h->known || h->rolled_back ? 0 : -ENOENT;
}
void upd_history_text(const struct upd_history *h, unsigned generation, int restore, char *out, size_t cap)
{
    char version[48]; label_text(h->version, version, sizeof(version));
    int n;
    if (h->rolled_back) n = snprintf(out, cap, "%s", _("The last update was removed and the previous version of CiukiOS was restored."));
    else if (h->known && version[0]) n = snprintf(out, cap, _("Last update installed: CiukiOS %s (identity %.16s)."), version, h->identity);
    else if (h->known) n = snprintf(out, cap, _("Last update installed: identity %.16s."), h->identity);
    else n = snprintf(out, cap, "%s", _("No update has been installed on this computer yet."));
    if (n < 0 || (size_t)n >= cap) return;
    if (generation) {
        char line[96]; snprintf(line, sizeof(line), _("Updates installed on this computer: %u."), generation);
        int more = snprintf(out + n, cap - (size_t)n, "\n%s", line);
        if (more < 0 || (size_t)more >= cap - (size_t)n) return;
        n += more;
    }
    if (restore) snprintf(out + n, cap - (size_t)n, "\n%s", _("The version that was installed before the last update can be restored."));
}
/* Windows Me Automatic Updates (KB 268331): its three settings, its words; each option button has its
 * mnemonic (Alt+A, Alt+N, Alt+T; libdeskui wraps a mnemonic label with its letter underlined). */
const char *upd_auto_text(unsigned automatic)
{
    switch (automatic) {
    case UPDATE_AUTO_NOTIFY: return _("&Notify me before downloading any updates and notify me again when they are ready to be installed.");
    case UPDATE_AUTO_OFF: return _("&Turn off Automatic updating. I will update my computer manually.");
    default: return _("&Automatically download updates and notify me when they are ready to be installed.");
    }
}
