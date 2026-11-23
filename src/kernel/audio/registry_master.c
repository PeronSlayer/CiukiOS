/* Boot-only read of the production registry grammar. No registry writes.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/audio.h>
#include <ciuki/folder_path.h>
#include <ciuki/files.h>
#include "../fs/vfs_table_pages.h" /* fx-bootmap: tables outside the boot map */
#include <ciuki/cpu.h>
#include <ciuki/desktop.h>
#include "../../../sdk/sysroot-overlay/include/ciuki/audio_preference.h"
#include "../../../sdk/libreg/internal.h"

/* Adapt only the pure libreg parser; storage/recovery remains in user space.
 * Local errno and allocations are used only while boot settings are loaded. */
static int parser_errno;
struct parser_alloc { size_t size; bool page_backed; };
static void *parser_malloc(size_t n)
{
    if (n > SIZE_MAX - sizeof(struct parser_alloc)) { parser_errno = ENOMEM; return 0; }
    struct parser_alloc *p;
    bool page_backed = false;
    /* Use the same page-backed path on host and kernel for larger parser
     * buffers. Every allocation is released after the boot settings read. */
    if (n + sizeof(*p) > KHEAP_MAX_REQUEST) {
        if (n > 2u * REG_TEXT_MAX + 2u) { parser_errno = ENOMEM; return 0; }
        page_backed = true;
        p = desktop_buffer_alloc(n + sizeof(*p),MM_IO_REQUEST);
    } else p = kmalloc(sizeof(*p) + n);
    if (!p) { parser_errno = ENOMEM; return 0; }
    p->size = n; p->page_backed = page_backed; return p + 1;
}
static void parser_free(void *p)
{
    if (!p) return;
    struct parser_alloc *h = (struct parser_alloc *)p - 1;
    if (h->page_backed) desktop_buffer_free(h,h->size+sizeof(*h),MM_IO_REQUEST);
    else kfree(h);
}
static void *parser_calloc(size_t n, size_t size)
{
    if (size && n > SIZE_MAX / size) { parser_errno = ENOMEM; return 0; }
    void *p = parser_malloc(n * size); if (p) memset(p, 0, n * size); return p;
}
static void *parser_realloc(void *old, size_t n)
{
    void *p = parser_malloc(n); if (!p) return 0;
    if (old) { size_t size = ((struct parser_alloc *)old - 1)->size; memcpy(p, old, size < n ? size : n); parser_free(old); }
    return p;
}
static char *parser_strdup(const char *s)
{ size_t n = strlen(s) + 1; char *p = parser_malloc(n); if (p) memcpy(p, s, n); return p; }
static char *parser_strchr(const char *s, int c)
{ do { if (*s == c) return (char *)s; } while (*s++); return 0; }
static char *parser_strrchr(const char *s, int c)
{ char *last = 0; do { if (*s == c) last = (char *)s; } while (*s++); return last; }
static void *parser_memchr(const void *data, int c, size_t n)
{ const unsigned char *s = data; for (size_t i = 0; i < n; i++) if (s[i] == (unsigned char)c) return (void *)(s + i); return 0; }
static int parser_strcmp(const char *a, const char *b)
{ while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }
static unsigned long long parser_unsigned(const char *s, char **end, int base)
{
    (void)base; uint64_t v = 0;
    while (*s >= '0' && *s <= '9') {
        unsigned digit = (unsigned)(*s++ - '0');
        if (v > (UINT64_MAX - digit) / 10) { parser_errno = EINVAL; v = UINT64_MAX; }
        else v = v * 10 + digit;
    }
    *end = (char *)s; return v;
}
static long long parser_signed(const char *s, char **end, int base)
{
    bool negative = *s == '-'; if (*s == '-' || *s == '+') s++;
    uint64_t v = parser_unsigned(s, end, base);
    if (v > (negative ? 2147483648ull : 2147483647ull)) { parser_errno = EINVAL; return 0; }
    return negative ? -(int64_t)v : (int64_t)v;
}
#define CIUKI_REG_PARSE_ONLY
#ifdef errno
#undef errno
#endif
#define errno parser_errno
#define malloc parser_malloc
#define calloc parser_calloc
#define realloc parser_realloc
#define free parser_free
#define strdup parser_strdup
#define strchr parser_strchr
#define strrchr parser_strrchr
#define memchr parser_memchr
#define strcmp parser_strcmp
#define strtoull parser_unsigned
#define strtoll parser_signed
#define snprintf ksnprintf
#include "../../../sdk/libreg/registry.c"

bool kernel_registry_int(struct vfs *v, const char *key_name, const char *value_name, int32_t *out)
{
    struct vfs_table *table = 0; /* fx-bootmap: a NORMAL page run per call */
    /* fx-folderids: the system hive is in the REGISTRY folder (ID 52). */
    char root[64], transaction[64];
    if (!folder_path(root, sizeof(root), "C:", FOLDER_ID_REGISTRY, "System.reg") ||
        !folder_path(transaction, sizeof(transaction), "C:", FOLDER_ID_REGISTRY, "System.reg.txn")) return false;
    if (!v || !key_name || !value_name || !out || !v->volumes[2] || vfs_table_open(v, &table, 2)) return false;
    /* Do not read the canonical root in the middle of recovery. AUDIO.CFG
     * remains the durable fallback until libreg can recover the root. */
    int fd = vfs_open(table, transaction, VFS_READ, VFS_DENY_NONE, 0);
    if (fd >= 0) { vfs_close(table, fd); vfs_table_close(&table); return false; }
    if (fd != -FS_ENOENT) { vfs_table_close(&table); return false; }
    fd = vfs_open(table, root, VFS_READ, VFS_DENY_NONE, 0);
    struct fat_entry info;
    size_t capacity = 0;
    if (fd >= 0 && !vfs_stat(table, root, &info) && info.size <= REG_TEXT_MAX)
        capacity = (size_t)info.size + 1;
    char *text = capacity ? parser_malloc(capacity) : 0;
    size_t n = 0; struct rt *tree = 0; bool ok = false;
    if (text && !vfs_read(table, fd, text, capacity, &n) && n < capacity)
        tree = reg_parse("System", text, n);
    if (tree) {
        struct rk *key = reg_key(tree, key_name);
        struct rv *value = key ? value_find(key, value_name) : 0;
        if (value && value->type == REG_INT32) { *out = *(int32_t *)value->data; ok = true; }
    }
    reg_tree_free(tree); parser_free(text);
    if (fd >= 0) vfs_close(table, fd);
    vfs_table_close(&table); return ok;
}
bool audio_registry_load(struct vfs *v, struct ciuki_mixer_master *m)
{
    int32_t packed; unsigned l, r, mute;
    if (!kernel_registry_int(v, CIUKI_MASTER_KEY, CIUKI_MASTER_VALUE, &packed) ||
        !ciuki_master_unpack(packed, &l, &r, &mute)) return false;
    m->left = l; m->right = r; m->mute = mute;
    m->save_state = CIUKI_MIXER_SAVED; m->save_error = 0; return true;
}
