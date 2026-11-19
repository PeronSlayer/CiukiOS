/* SPDX-License-Identifier: MIT
 * CiukiOS Update centre model: .cup header and manifest reading
 * (docs/design/ciukios-update.md 3.1-3.2, the same limits as
 * src/kernel/include/ciuki/update.h), classification against the installed
 * identity, folder scans and the status wording. */
#include "update_centre.h"
#include "l10n.h"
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
