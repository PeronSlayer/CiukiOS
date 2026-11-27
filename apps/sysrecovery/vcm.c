/* SPDX-License-Identifier: MIT
 * fx-bc-acc1 SY-9: Version Conflict Manager (recovery.h). The index VCM.LST has one tab-separated line per kept
 * file: date, the installed path, the backup name in VCM_DIR, the backed-up version and the version that replaced
 * it. A restore swaps the two files and the two versions, so the same entry can be restored back. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "recovery.h"

static int vcm_full(char *out, size_t cap, const char *root, const char *path)
{
    int n = snprintf(out, cap, "%s%s", root ? root : "", path);
    return n < 0 || (size_t)n >= cap ? -ENAMETOOLONG : 0;
}
static int vcm_copy(const char *from, const char *to)
{
    int in = open(from, O_RDONLY);
    if (in < 0) return -errno;
    int out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) { int e = -errno; close(in); return e; }
    char *buf = malloc(32768); int e = buf ? 0 : -ENOMEM;
    ssize_t n;
    while (!e && (n = read(in, buf, 32768)) != 0) {
        if (n < 0) { e = -errno; break; }
        for (ssize_t done = 0; done < n && !e;) { ssize_t k = write(out, buf + done, (size_t)(n - done)); if (k <= 0) e = k < 0 ? -errno : -EIO; else done += k; }
    }
    if (!e && fsync(out)) e = -errno;
    if (close(out) && !e) e = -errno;
    close(in); free(buf);
    if (e) unlink(to);
    return e;
}
static int vcm_text_ok(const char *s) { for (; *s; s++) if (*s == '\t' || *s == '\n' || *s == '\r') return 0; return 1; }

int vcm_list(const char *root, struct vcm_entry **out, unsigned *count)
{
    *out = NULL; *count = 0;
    char p[512], line[512];
    int e = vcm_full(p, sizeof(p), root, VCM_INDEX); if (e) return e;
    FILE *f = fopen(p, "r");
    if (!f && errno == ENOENT) {
        /* A cut between vcm_write's unlink and rename (fx-sfix-r7). */
        char next[520]; snprintf(next, sizeof(next), "%s.new", p);
        f = fopen(next, "r");
        if (!f) return errno == ENOENT ? 0 : -errno;
    }
    if (!f) return -errno;
    while (fgets(line, sizeof(line), f)) {
        struct vcm_entry en; memset(&en, 0, sizeof(en)); long long date;
        if (sscanf(line, "%lld\t%199[^\t]\t%63[^\t]\t%31[^\t]\t%31[^\t\n]", &date, en.target, en.backup, en.backed_version, en.current_version) != 5) continue;
        en.date = date;
        struct vcm_entry *grown = realloc(*out, (*count + 1) * sizeof(*grown));
        if (!grown) { e = -ENOMEM; break; }
        *out = grown; (*out)[(*count)++] = en;
    }
    if (!e && ferror(f)) e = -EIO;
    fclose(f);
    if (e) { free(*out); *out = NULL; *count = 0; }
    return e;
}
static int vcm_write(const char *root, const struct vcm_entry *e, unsigned count)
{
    char p[512], tmp[520];
    int r = vcm_full(p, sizeof(p), root, VCM_INDEX); if (r) return r;
    snprintf(tmp, sizeof(tmp), "%s.new", p);
    FILE *f = fopen(tmp, "w");
    if (!f) return -errno;
    for (unsigned i = 0; i < count; i++)
        fprintf(f, "%lld\t%s\t%s\t%s\t%s\n", (long long)e[i].date, e[i].target, e[i].backup, e[i].backed_version, e[i].current_version);
    r = ferror(f) ? -EIO : 0;
    if (!r && fflush(f)) r = -errno;
    if (!r && fsync(fileno(f))) r = -errno;
    if (fclose(f) && !r) r = -errno;
    /* fx-sfix-r7: CiukiOS rename never replaces an existing file; VCM.LST
     * exists after the first record, so the list was never updated again.
     * The old list goes first (a cut leaves VCM.LST.new, the complete list,
     * which vcm_list reads when VCM.LST is missing). */
    if (!r && unlink(p) && errno != ENOENT) r = -errno;
    if (!r && rename(tmp, p)) r = -errno;
    if (r) unlink(tmp);
    return r;
}

int vcm_record(const char *root, const char *target, const char *backed_version, const char *current_version, int64_t now)
{
    if (!target || target[0] != '/' || !vcm_text_ok(target) || !vcm_text_ok(backed_version) || !vcm_text_ok(current_version) ||
        strlen(target) >= sizeof(((struct vcm_entry *)0)->target) || strlen(backed_version) >= 32 || strlen(current_version) >= 32) return -EINVAL;
    char dir[512], from[512], to[600];
    int e = vcm_full(dir, sizeof(dir), root, "/WINDOWS"); if (e) return e;
    (void)mkdir(dir, 0755);
    if ((e = vcm_full(dir, sizeof(dir), root, VCM_DIR))) return e;
    if (mkdir(dir, 0755) && errno != EEXIST) return -errno;
    if ((e = vcm_full(from, sizeof(from), root, target))) return e;
    struct vcm_entry *list; unsigned count;
    if ((e = vcm_list(root, &list, &count))) return e;
    const char *base = strrchr(target, '/') + 1;
    struct vcm_entry en; memset(&en, 0, sizeof(en));
    /* NAME.DLL, then NAME~2.DLL ... when an earlier conflict of another folder kept the same name */
    for (unsigned k = 1; k < 100; k++) {
        const char *dot = strrchr(base, '.');
        if (k == 1) snprintf(en.backup, sizeof(en.backup), "%.63s", base);
        else {
            size_t stem = dot ? (size_t)(dot - base) : strlen(base);
            if (stem > 40) stem = 40;
            snprintf(en.backup, sizeof(en.backup), "%.*s~%u%.16s", (int)stem, base, k, dot ? dot : "");
        }
        int used = 0;
        for (unsigned i = 0; i < count; i++) used |= !strcasecmp(list[i].backup, en.backup);
        snprintf(to, sizeof(to), "%s/%s", dir, en.backup);
        struct stat st;
        if (!used && stat(to, &st)) break;
        en.backup[0] = 0;
    }
    if (!en.backup[0]) { free(list); return -ENOSPC; }
    if ((e = vcm_copy(from, to))) { free(list); return e; }
    snprintf(en.target, sizeof(en.target), "%s", target);
    snprintf(en.backed_version, sizeof(en.backed_version), "%s", backed_version);
    snprintf(en.current_version, sizeof(en.current_version), "%s", current_version);
    en.date = now;
    struct vcm_entry *grown = realloc(list, (count + 1) * sizeof(*grown));
    if (!grown) { free(list); unlink(to); return -ENOMEM; }
    grown[count++] = en;
    e = vcm_write(root, grown, count);
    if (e) unlink(to);
    free(grown);
    return e;
}

int vcm_restore(const char *root, unsigned index)
{
    struct vcm_entry *list; unsigned count;
    int e = vcm_list(root, &list, &count);
    if (e) return e;
    if (index >= count) { free(list); return -ENOENT; }
    struct vcm_entry *en = &list[index];
    char installed[512], kept[600], swap[620], dir[512];
    if ((e = vcm_full(installed, sizeof(installed), root, en->target)) || (e = vcm_full(dir, sizeof(dir), root, VCM_DIR))) { free(list); return e; }
    snprintf(kept, sizeof(kept), "%s/%s", dir, en->backup);
    snprintf(swap, sizeof(swap), "%s.swp", kept);
    /* the installed file goes to the side first; a failure leaves both files where they were */
    if ((e = vcm_copy(installed, swap))) { free(list); return e; }
    if ((e = vcm_copy(kept, installed))) { unlink(swap); free(list); return e; }
    /* kept's bytes are in the installed file now; CiukiOS rename never
     * replaces, so the old backup goes before the swap takes its name. */
    if (unlink(kept) && errno != ENOENT) { e = -errno; unlink(swap); free(list); return e; }
    if (rename(swap, kept)) { e = -errno; unlink(swap); free(list); return e; }
    char version[32];
    memcpy(version, en->backed_version, sizeof(version));
    memcpy(en->backed_version, en->current_version, sizeof(version));
    memcpy(en->current_version, version, sizeof(version));
    e = vcm_write(root, list, count);
    free(list);
    return e;
}
