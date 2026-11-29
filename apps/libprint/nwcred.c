/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 21, reworked in continuation 22: see nwcred.h. */
#include "nwcred.h"
#include "userqueue.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define WANT_MAGIC 0x54574e43u       /* "CNWT" */
#define PATH_MAX_CP 256
struct want_file { uint32_t magic, count; struct cp_nwwant entry[CP_NWWANT_MAX]; };

const char *cp_nwcred_dir(char *out, size_t cap)
{
    char spool[PATH_MAX_CP];
    if (!out || !cp_user_queue(getenv("USERPROFILE"), spool, sizeof(spool))) return NULL;
    size_t n = strlen(spool);
    if (n < 6 || strcmp(spool + n - 5, "Spool")) return NULL;
    spool[n - 5] = 0;
    return snprintf(out, cap, "%sSecurity", spool) < (int)cap ? out : NULL;
}
static void wipe(void *p, size_t n) { volatile uint8_t *v = p; while (n--) *v++ = 0; }
static int name_ok(const char *s)
{
    size_t n = s ? strnlen(s, CP_NWCRED_NAME) : 0;
    if (!n || n >= CP_NWCRED_NAME) return 0;
    for (size_t i = 0; i < n; i++) { unsigned c = (unsigned char)s[i]; if (c < 33 || c >= 127 || c == '\\' || c == '/' || c == '*' || c == '?') return 0; }
    return 1;
}
static void upper(char *dst, const char *src)
{ size_t i = 0; for (; src[i]; i++) dst[i] = src[i] >= 'a' && src[i] <= 'z' ? (char)(src[i] - 32) : src[i]; dst[i] = 0; }
static int path_of(const char *dir, const char *leaf, char *out, size_t cap)
{
    if (!dir || *dir != '/') return -EINVAL;
    int n = snprintf(out, cap, "%s/%s", dir, leaf);
    return n < 0 || (size_t)n >= cap ? -ENAMETOOLONG : 0;
}
static int read_file(const char *path, void *buf, size_t size)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return errno == ENOENT ? -ENOENT : -errno;
    size_t at = 0; int e = 0;
    while (at < size) { ssize_t k = read(fd, (uint8_t *)buf + at, size - at); if (k < 0 && errno == EINTR) continue; if (k <= 0) { e = k < 0 ? -errno : -EIO; break; } at += (size_t)k; }
    char extra; if (!e && read(fd, &extra, 1) != 0) e = -EIO;       /* trailing bytes: not our file */
    close(fd);
    return e;
}
static int write_file(const char *dir, const char *leaf, const void *buf, size_t size)
{
    char path[PATH_MAX_CP + 16], tmp[PATH_MAX_CP + 24];
    int e = path_of(dir, leaf, path, sizeof(path)); if (e) return e;
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) return -ENAMETOOLONG;
    if (mkdir(dir, 0700) && errno != EEXIST) return -errno;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -errno;
    size_t at = 0;
    while (at < size) { ssize_t k = write(fd, (const uint8_t *)buf + at, size - at); if (k < 0 && errno == EINTR) continue; if (k <= 0) { e = k < 0 ? -errno : -EIO; break; } at += (size_t)k; }
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    if (!e) { unlink(path); if (rename(tmp, path)) e = -errno; }        /* FAT rename does not replace */
    if (e) unlink(tmp);
    return e;
}
/* ---- the credentials: the user's session password list (fx-pointprint c22) ----
 * One entry per server in the kernel's per-logon password list, which is the Windows 98 MPR password cache (WNetCachePassword family): resource "NWNP32\\<SERVER>"
 * (NWNP32 is the Windows 98 NetWare provider service, Resource Kit appendix D), the private type byte CP_NWCRED_TYPE, the user name in the entry's user field and
 * the proof material in its password field: 8 hex digits of the object ID, '1' for a GUEST choice else '0', the 32 hex digits of the stored form, then the user name
 * again (the kernel's get returns the password field only). */
#define CRED_PREFIX "NWNP32\\"
#define CRED_LEN (8 + 1 + 32)
static cp_nwcred_control_fn control_fn;
void cp_nwcred_backend(cp_nwcred_control_fn fn) { control_fn = fn; }
#if defined(__i386__)
#include <ciuki/abi.h>
extern int ciuki_devctl(int, uint32_t, void *, uint32_t);
static int native_control(unsigned op, const char *resource, unsigned flags, char user[CP_NWCRED_KERNEL_FIELD], char password[CP_NWCRED_KERNEL_FIELD])
{
    struct ciuki_network_mapping *q = calloc(1, sizeof(*q)); if (!q) return -ENOMEM;
    q->version = CIUKI_NETWORK_VERSION; q->size = sizeof(*q);
    q->operation = op == CP_NWC_SET ? CIUKI_NETWORK_CACHE_SET : op == CP_NWC_GET ? CIUKI_NETWORK_CACHE_GET : CIUKI_NETWORK_CACHE_REMOVE;
    q->index = CP_NWCRED_TYPE;
    if (op == CP_NWC_SET && (flags & CP_NWCRED_SESSION)) q->flags = CIUKI_NETWORK_CACHE_SESSION;
    snprintf(q->target, sizeof(q->target), "%s", resource);
    if (op == CP_NWC_SET) { memcpy(q->user, user, CP_NWCRED_KERNEL_FIELD); memcpy(q->password, password, CP_NWCRED_KERNEL_FIELD); }
    int fd = open("/dev/net", O_RDONLY), e;
    if (fd < 0) e = -errno;
    else { e = ciuki_devctl(fd, NET_PROVIDER_CONTROL, q, sizeof(*q)) < 0 ? -errno : 0; int saved = errno; close(fd); errno = saved; }
    if (!e && op == CP_NWC_GET) memcpy(password, q->password, CP_NWCRED_KERNEL_FIELD);
    wipe(q, sizeof(*q)); free(q);
    return e;
}
#else
static int native_control(unsigned op, const char *resource, unsigned flags, char user[CP_NWCRED_KERNEL_FIELD], char password[CP_NWCRED_KERNEL_FIELD])
{ (void)op; (void)resource; (void)flags; (void)user; (void)password; return -ENOSYS; }      /* host fixtures install cp_nwcred_backend */
#endif
static int control_at(const char *prefix, unsigned op, const char *server, unsigned flags, char user[CP_NWCRED_KERNEL_FIELD], char password[CP_NWCRED_KERNEL_FIELD])
{
    char resource[sizeof(CP_NWCRED_NDSUSER_PREFIX) + CP_NWCRED_NAME], up[CP_NWCRED_NAME];
    upper(up, server);
    snprintf(resource, sizeof(resource), "%s%s", prefix, up);
    int e = (control_fn ? control_fn : native_control)(op, resource, flags, user, password);
    return e;
}
static int control(unsigned op, const char *server, unsigned flags, char user[CP_NWCRED_KERNEL_FIELD], char password[CP_NWCRED_KERNEL_FIELD])
{ return control_at(CRED_PREFIX, op, server, flags, user, password); }
static int hex_get(const char *s, size_t n, uint8_t *out, size_t bytes)
{
    if (n != bytes * 2) return -1;
    for (size_t i = 0; i < bytes; i++) {
        int v = 0;
        for (int k = 0; k < 2; k++) { char c = s[i * 2 + (size_t)k]; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (d < 0) return -1; v = v * 16 + d; }
        out[i] = (uint8_t)v;
    }
    return 0;
}
int cp_nwcred_find(const char *dir, const char *server, struct cp_nwcred *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!dir || *dir != '/' || !name_ok(server)) return -EINVAL;
    char user[CP_NWCRED_KERNEL_FIELD], pw[CP_NWCRED_KERNEL_FIELD];
    memset(user, 0, sizeof(user)); memset(pw, 0, sizeof(pw));
    int e = control(CP_NWC_GET, server, 0, user, pw);
    if (!e) {
        size_t n = strnlen(pw, sizeof(pw));
        uint8_t id[4];
        if (n <= CRED_LEN || n >= sizeof(pw) || (pw[8] != '0' && pw[8] != '1') || hex_get(pw, 8, id, 4) || hex_get(pw + 9, 32, out->stored, 16)) e = -EIO;
        else if (!name_ok(pw + CRED_LEN) || n - CRED_LEN >= CP_NWCRED_NAME) e = -EIO;
        else {
            out->object_id = (uint32_t)id[0] << 24 | (uint32_t)id[1] << 16 | (uint32_t)id[2] << 8 | id[3];
            out->flags = pw[8] == '1' ? CP_NWCRED_GUEST : 0;
            upper(out->server, server);
            memcpy(out->user, pw + CRED_LEN, n - CRED_LEN);
        }
    }
    if (e) memset(out, 0, sizeof(*out));
    wipe(pw, sizeof(pw)); wipe(user, sizeof(user));
    return e;
}
int cp_nwcred_save(const char *dir, const struct cp_nwcred *in)
{
    if (!dir || *dir != '/' || !in || !name_ok(in->server) || !name_ok(in->user) || (in->flags & ~(CP_NWCRED_GUEST | CP_NWCRED_SESSION))) return -EINVAL;
    char user[CP_NWCRED_KERNEL_FIELD], pw[CP_NWCRED_KERNEL_FIELD];
    memset(user, 0, sizeof(user)); memset(pw, 0, sizeof(pw));
    static const char digits[] = "0123456789abcdef";
    uint8_t id[4] = { (uint8_t)(in->object_id >> 24), (uint8_t)(in->object_id >> 16), (uint8_t)(in->object_id >> 8), (uint8_t)in->object_id };
    for (int i = 0; i < 4; i++) { pw[i * 2] = digits[id[i] >> 4]; pw[i * 2 + 1] = digits[id[i] & 15]; }
    pw[8] = in->flags & CP_NWCRED_GUEST ? '1' : '0';
    for (int i = 0; i < 16; i++) { pw[9 + i * 2] = digits[in->stored[i] >> 4]; pw[10 + i * 2] = digits[in->stored[i] & 15]; }
    snprintf(pw + CRED_LEN, sizeof(pw) - CRED_LEN, "%s", in->user);
    snprintf(user, sizeof(user), "%s", in->user);
    int e = control(CP_NWC_SET, in->server, in->flags, user, pw);
    wipe(pw, sizeof(pw)); wipe(user, sizeof(user));
    if (!e) { char legacy[PATH_MAX_CP + 16]; if (!path_of(dir, "netware.pwl", legacy, sizeof(legacy))) (void)unlink(legacy); }   /* the continuation 21 file, if one exists */
    return e;
}
int cp_nwcred_forget(const char *dir, const char *server)
{
    if (!dir || *dir != '/' || !name_ok(server)) return -EINVAL;
    char user[CP_NWCRED_KERNEL_FIELD] = "", pw[CP_NWCRED_KERNEL_FIELD] = "";
    return control(CP_NWC_REMOVE, server, 0, user, pw);
}
/* ---- the NDS credentials (round c25) ---- */
static int nds_text_ok(const char *s, size_t cap)
{
    size_t n = s ? strnlen(s, cap) : cap;
    if (n >= cap) return 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)s[i] < 32 || (unsigned char)s[i] == 127) return 0;
    return 1;
}
/* Round c26 (lead decision 5, the 126-character bound): one list entry holds one 127-character field. The user name and the password of a tree are two entries of the list, each in the password
 * field of its own (the kernel's get returns that field only): "NWNP32\\NDS\\<TREE>" holds the password and "NWNP32\\NDSUSER\\<TREE>" the user name; both carry the user name in their user field
 * too. The c25 form (user, a line feed and the password in one field, 126 characters between them) is still read when no user entry exists, and is replaced by the two entries at the next save.
 * Windows 98's own password list documents no such bound (the Password Cache Services of the Windows 95 DDK, and the Resource Kit, name none; the WNetCachePassword lengths are 16-bit),
 * so the only bound left is the 127 characters of each field of the kernel's entry, which is also the longest NetWare password (PP_NW_PASSWORD). */
int cp_nwcred_find_nds(const char *dir, const char *tree, struct cp_ndscred *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!dir || *dir != '/' || !name_ok(tree)) return -EINVAL;
    char user[CP_NWCRED_KERNEL_FIELD], pw[CP_NWCRED_KERNEL_FIELD], who[CP_NWCRED_KERNEL_FIELD];
    memset(user, 0, sizeof(user)); memset(pw, 0, sizeof(pw)); memset(who, 0, sizeof(who));
    int e = control_at(CP_NWCRED_NDS_PREFIX, CP_NWC_GET, tree, 0, user, pw);
    if (!e) {
        size_t n = strnlen(pw, sizeof(pw));
        int u = control_at(CP_NWCRED_NDSUSER_PREFIX, CP_NWC_GET, tree, 0, user, who);
        if (n >= sizeof(pw)) e = -EIO;
        else if (!u) {
            size_t un = strnlen(who, sizeof(who));
            if (!un || un >= sizeof(who) || un >= sizeof(out->user) || !nds_text_ok(who, sizeof(out->user)) || !nds_text_ok(pw, sizeof(out->password))) e = -EIO;
            else { memcpy(out->user, who, un + 1); memcpy(out->password, pw, n + 1); upper(out->tree, tree); }
        } else if (u == -ENOENT) {
            /* the c25 form */
            char *nl = memchr(pw, '\n', n);
            if (!nl || nl == pw || (size_t)(nl - pw) >= sizeof(out->user)) e = -EIO;
            else {
                *nl = 0;
                if (!nds_text_ok(pw, sizeof(out->user)) || strlen(nl + 1) >= sizeof(out->password)) e = -EIO;
                else { snprintf(out->user, sizeof(out->user), "%s", pw); snprintf(out->password, sizeof(out->password), "%s", nl + 1); upper(out->tree, tree); }
            }
        } else e = u;
    }
    if (e) memset(out, 0, sizeof(*out));
    wipe(pw, sizeof(pw)); wipe(user, sizeof(user)); wipe(who, sizeof(who));
    return e;
}
int cp_nwcred_save_nds(const char *dir, const struct cp_ndscred *in)
{
    if (!dir || *dir != '/' || !in || !name_ok(in->tree) || (in->flags & ~CP_NWCRED_SESSION)) return -EINVAL;
    if (!nds_text_ok(in->user, sizeof(in->user)) || !*in->user || !nds_text_ok(in->password, sizeof(in->password))) return -EINVAL;
    char user[CP_NWCRED_KERNEL_FIELD], pw[CP_NWCRED_KERNEL_FIELD];
    memset(user, 0, sizeof(user)); memset(pw, 0, sizeof(pw));
    snprintf(user, sizeof(user), "%s", in->user);
    snprintf(pw, sizeof(pw), "%s", in->user);
    int e = control_at(CP_NWCRED_NDSUSER_PREFIX, CP_NWC_SET, in->tree, in->flags, user, pw);       /* the user first: an entry with a password but no user is a damaged one */
    if (!e) {
        memset(pw, 0, sizeof(pw)); snprintf(pw, sizeof(pw), "%s", in->password);
        e = control_at(CP_NWCRED_NDS_PREFIX, CP_NWC_SET, in->tree, in->flags, user, pw);
        if (e) { char u2[CP_NWCRED_KERNEL_FIELD] = "", p2[CP_NWCRED_KERNEL_FIELD] = ""; (void)control_at(CP_NWCRED_NDSUSER_PREFIX, CP_NWC_REMOVE, in->tree, 0, u2, p2); }   /* never a new user with the old password */
    }
    wipe(pw, sizeof(pw)); wipe(user, sizeof(user));
    return e;
}
int cp_nwcred_forget_nds(const char *dir, const char *tree)
{
    if (!dir || *dir != '/' || !name_ok(tree)) return -EINVAL;
    char user[CP_NWCRED_KERNEL_FIELD] = "", pw[CP_NWCRED_KERNEL_FIELD] = "";
    int e = control_at(CP_NWCRED_NDS_PREFIX, CP_NWC_REMOVE, tree, 0, user, pw);
    int u = control_at(CP_NWCRED_NDSUSER_PREFIX, CP_NWC_REMOVE, tree, 0, user, pw);
    return e == -ENOENT && !u ? 0 : e;                                                              /* a lone user entry of a damaged pair is removed too */
}
static int load_want(const char *dir, struct want_file *f)
{
    char path[PATH_MAX_CP + 16]; int e = path_of(dir, "netware.want", path, sizeof(path)); if (e) return e;
    memset(f, 0, sizeof(*f));
    e = read_file(path, f, sizeof(*f));
    if (e == -ENOENT) { memset(f, 0, sizeof(*f)); f->magic = WANT_MAGIC; return 0; }
    if (e) { memset(f, 0, sizeof(*f)); return e; }
    if (f->magic != WANT_MAGIC || f->count > CP_NWWANT_MAX) { memset(f, 0, sizeof(*f)); return -EIO; }
    return 0;
}
int cp_nwwant_add(const char *dir, const char *server, uint32_t printer)
{
    if (!name_ok(server)) return -EINVAL;
    struct want_file f; int e = load_want(dir, &f);
    if (e == -EIO) { memset(&f, 0, sizeof(f)); f.magic = WANT_MAGIC; e = 0; }    /* a damaged want list is only a hint: start it again */
    if (e) return e;
    char s[CP_NWCRED_NAME]; upper(s, server);
    for (unsigned i = 0; i < f.count; i++) if (!strcmp(f.entry[i].server, s)) { if (f.entry[i].printer == printer) return 0; f.entry[i].printer = printer; e = write_file(dir, "netware.want", &f, sizeof(f)); return e ? e : 1; }
    if (f.count == CP_NWWANT_MAX) return -ENOSPC;
    memcpy(f.entry[f.count].server, s, sizeof(s)); f.entry[f.count].printer = printer; f.count++;
    e = write_file(dir, "netware.want", &f, sizeof(f));
    return e ? e : 1;
}
int cp_nwwant_list(const char *dir, struct cp_nwwant out[CP_NWWANT_MAX])
{
    struct want_file f; int e = load_want(dir, &f);
    if (e) return e;
    memcpy(out, f.entry, f.count * sizeof(out[0]));
    return (int)f.count;
}
int cp_nwwant_remove(const char *dir, const char *server)
{
    if (!name_ok(server)) return -EINVAL;
    struct want_file f; int e = load_want(dir, &f);
    if (e) return e;
    char s[CP_NWCRED_NAME]; upper(s, server);
    for (unsigned i = 0; i < f.count; i++) if (!strcmp(f.entry[i].server, s)) {
        memmove(&f.entry[i], &f.entry[i + 1], (f.count - i - 1) * sizeof(f.entry[0]));
        memset(&f.entry[--f.count], 0, sizeof(f.entry[0]));
        return write_file(dir, "netware.want", &f, sizeof(f));
    }
    return -ENOENT;
}
