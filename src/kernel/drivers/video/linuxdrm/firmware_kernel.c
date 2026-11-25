/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 6 (lead decision N6): the kernel's firmware hook of the
 * shared Linux DRM layer; the contract is firmware_kernel.h.
 *
 * Linux reads request_firmware's name below each fw_path[] directory
 * (drivers/base/firmware_loader/main.c v6.1.100, fw_get_filesystem_firmware
 * 487-580: "%s/%s" of the path and the name, kernel_read_file_from_path_
 * initns, no checksum). CiukiOS has one such directory, the FIRMWARE folder,
 * and adds the image manifest's size and SHA-256 check before a module sees
 * the bytes (D8): what the image build installed is what the device gets.
 * The layer (firmware.c) has already refused names the module did not
 * declare and names that are not plain relative paths. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/kpages.h>
#include <ciuki/sha256.h>
#include "linuxdrm.h"
#include "firmware_kernel.h"

#if __STDC_HOSTED__
/* tests/host/linuxdrm_firmware_kernel_test.c: the FIRMWARE folder's files
 * and the CPU's interrupt flag are the fixture's. */
int ldk_fw_test_read(const char *leaf, void *out, size_t max, size_t *bytes);
int ldk_fw_test_size(const char *leaf, uint32_t *bytes);
int ldk_fw_test_interrupts_enabled(void);
#else
#include <ciuki/cpu.h>
#include <ciuki/folder_path.h>
#include "../../../fs/vfs.h"
#include "../../../fs/sysvc.h"
#endif

/* One page run holds a loaded file: the header, then the bytes. */
struct ldk_fw_blob {
    uint32_t magic, bytes;
    uint8_t data[];
};
#define LDK_FW_MAGIC 0x4c46574du   /* "MWFL" */

static struct linuxdrm_kernel_firmware_stats fw_stats;

void linuxdrm_kernel_firmware_stats(struct linuxdrm_kernel_firmware_stats *out) { *out = fw_stats; }

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;   /* the image build writes lower case (hashlib hexdigest) */
}

int linuxdrm_firmware_manifest_find(const char *text, size_t length, const char *name, uint32_t *bytes,
                                    uint8_t digest[32])
{
    size_t name_length = strlen(name);
    for (size_t at = 0; at < length;) {
        size_t end = at;
        while (end < length && text[end] != '\n') end++;
        const char *line = text + at;
        size_t n = end - at;
        at = end + 1;
        if (n && line[n - 1] == '\r') n--;
        if (!n || line[0] == '#') continue;
        /* <64 hex> ' ' <decimal> ' ' <name>: the name field is compared
         * first, so a malformed line of another file never refuses this one. */
        size_t sep1 = 64, sep2 = sep1 + 1;
        while (sep2 < n && line[sep2] != ' ') sep2++;
        if (n <= sep2 + 1 || line[sep1] != ' ') {
            if (n > name_length && !memcmp(line + n - name_length, name, name_length) &&
                line[n - name_length - 1] == ' ')
                return -EINVAL;     /* a line that ends with the name but has no valid fields */
            continue;
        }
        if (n - (sep2 + 1) != name_length || memcmp(line + sep2 + 1, name, name_length)) continue;
        for (size_t i = 0; i < 32; i++) {
            int hi = hex_digit(line[2 * i]), lo = hex_digit(line[2 * i + 1]);
            if (hi < 0 || lo < 0) return -EINVAL;
            digest[i] = (uint8_t)(hi << 4 | lo);
        }
        uint64_t value = 0;
        if (sep2 == sep1 + 1) return -EINVAL;
        for (size_t i = sep1 + 1; i < sep2; i++) {
            if (line[i] < '0' || line[i] > '9') return -EINVAL;
            value = value * 10u + (uint64_t)(line[i] - '0');
            if (value > LINUXDRM_FIRMWARE_MAX_BYTES) return -EINVAL;
        }
        if (!value) return -EINVAL;
        *bytes = (uint32_t)value;
        return 0;
    }
    return -ENOENT;
}

/* One directory level at most (radeon/R300_cp.bin): the manifest's and the
 * image's rule (N6). The layer already refused "", "/x", "x/", "." and "..". */
static bool one_level(const char *name)
{
    unsigned slashes = 0;
    for (const char *c = name; *c; c++) slashes += *c == '/';
    return slashes <= 1;
}

#if __STDC_HOSTED__
static int interrupts_enabled(void) { return ldk_fw_test_interrupts_enabled(); }
static int file_size(const char *leaf, uint32_t *bytes) { return ldk_fw_test_size(leaf, bytes); }
static int file_read(const char *leaf, void *out, size_t max, size_t *bytes)
{
    return ldk_fw_test_read(leaf, out, max, bytes);
}
#else
static int interrupts_enabled(void)
{
    uint32_t flags = irq_save();
    irq_restore(flags);
    return (flags & 0x200u) != 0;
}

/* The system volume's table (sysvc_table: C: once storage is ready), the
 * file's path below the FIRMWARE folder; *table NULL when it failed. The
 * table is about 20 KiB: a page run, never the stack (vfs_table_pages.h). */
static int open_table(struct vfs_table **table, char path[FS_PATH_BYTES], const char *leaf)
{
    unsigned drive = 2;
    struct vfs_table *t = kpages_alloc(sizeof(*t));
    *table = NULL;
    if (!t) return -ENOMEM;
    int e = sysvc_table(t, NULL, &drive);
    if (e) { kpages_free(t, sizeof(*t)); return e == -ENODEV ? -ENOENT : e; }
    e = sysvc_folder_path(path, drive, FOLDER_ID_FIRMWARE, leaf, NULL);
    if (e) { vfs_table_destroy(t); kpages_free(t, sizeof(*t)); return e; }
    *table = t;
    return 0;
}
static void close_table(struct vfs_table *t)
{
    vfs_table_destroy(t);
    kpages_free(t, sizeof(*t));
}

static int file_size(const char *leaf, uint32_t *bytes)
{
    static char path[FS_PATH_BYTES];   /* one request at a time: the layer is single-threaded */
    struct vfs_table *t;
    int e = open_table(&t, path, leaf);
    if (e) return e;
    struct fat_entry info;
    memset(&info, 0, sizeof(info));
    e = vfs_stat(t, path, &info);
    close_table(t);
    if (e) return e == -FS_ENOENT ? -ENOENT : sysvc_error(e);
    if (info.attr & 0x10u) return -EISDIR;
    *bytes = info.size;
    return 0;
}

static int file_read(const char *leaf, void *out, size_t max, size_t *bytes)
{
    static char path[FS_PATH_BYTES];
    struct vfs_table *t;
    *bytes = 0;
    int e = open_table(&t, path, leaf);
    if (e) return e;
    int fd = vfs_open(t, path, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) { close_table(t); return fd == -FS_ENOENT ? -ENOENT : sysvc_error(fd); }
    while (!e && *bytes < max) {
        size_t n = 0;
        e = vfs_read(t, fd, (uint8_t *)out + *bytes, max - *bytes, &n);
        if (!e && !n) break;
        *bytes += n;
    }
    int closed = vfs_close(t, fd);
    close_table(t);
    if (!e) e = closed;
    return e ? sysvc_error(e) : 0;
}
#endif

static void refuse(const char *name, const char *why, int e)
{
    fw_stats.refused++;
    klog("[linuxdrm] firmware %.64s refused: %s (%d)", name, why, e);
}

static void blob_free(struct ldk_fw_blob *b)
{
    kpages_free(b, sizeof(*b) + b->bytes);
}

int linuxdrm_kernel_firmware(void *ctx, const char *name, const void **data, size_t *bytes, void **cookie)
{
    (void)ctx;
    *data = NULL;
    *bytes = 0;
    *cookie = NULL;
    if (!interrupts_enabled()) return -EBUSY;
    if (!name || !*name || !one_level(name)) { refuse(name ? name : "", "not one directory level", -EINVAL); return -EINVAL; }
    /* The manifest: its size bounds the read, then the line of the name. */
    uint32_t manifest_bytes = 0;
    int e = file_size(LINUXDRM_FIRMWARE_MANIFEST, &manifest_bytes);
    if (e == -ENOENT) { fw_stats.missing++; klog("[linuxdrm] firmware %.64s: no manifest", name); return -ENOENT; }
    if (e) { refuse(name, "manifest unreadable", e); return e; }
    if (!manifest_bytes || manifest_bytes > LINUXDRM_FIRMWARE_MANIFEST_MAX) {
        refuse(name, "manifest size", -EINVAL);
        return -EINVAL;
    }
    char *manifest = kpages_alloc(manifest_bytes);
    if (!manifest) return -ENOMEM;
    size_t got = 0;
    e = file_read(LINUXDRM_FIRMWARE_MANIFEST, manifest, manifest_bytes, &got);
    uint32_t expect_bytes = 0;
    uint8_t expect[32];
    if (!e && got != manifest_bytes) e = -EIO;
    if (!e) e = linuxdrm_firmware_manifest_find(manifest, got, name, &expect_bytes, expect);
    kpages_free(manifest, manifest_bytes);
    if (e == -ENOENT) { fw_stats.missing++; klog("[linuxdrm] firmware %.64s: not in the manifest", name); return e; }
    if (e) { refuse(name, "manifest line", e); return e; }
    /* The file: its size first (a file that grew is never read past the
     * manifest's size), then its bytes and digest. */
    uint32_t size = 0;
    e = file_size(name, &size);
    if (e == -ENOENT) { fw_stats.missing++; klog("[linuxdrm] firmware %.64s: file missing", name); return e; }
    if (e) { refuse(name, "file unreadable", e); return e; }
    if (size != expect_bytes) { refuse(name, "size differs from the manifest", -EINVAL); return -EINVAL; }
    struct ldk_fw_blob *b = kpages_alloc(sizeof(*b) + size);
    if (!b) return -ENOMEM;
    b->magic = LDK_FW_MAGIC;
    b->bytes = size;
    got = 0;
    e = file_read(name, b->data, size, &got);
    if (!e && got != size) e = -EIO;
    if (e) { blob_free(b); refuse(name, "read", e); return e; }
    uint8_t digest[32];
    sha256(b->data, size, digest);
    if (memcmp(digest, expect, sizeof(digest))) {
        blob_free(b);
        refuse(name, "sha256 differs from the manifest", -EINVAL);
        return -EINVAL;
    }
    fw_stats.loaded++;
    fw_stats.live++;
    klog("[linuxdrm] firmware %.64s loaded bytes=%u (manifest sha256 match)", name, (unsigned)size);
    *data = b->data;
    *bytes = size;
    *cookie = b;
    return 0;
}

void linuxdrm_kernel_firmware_release(void *ctx, void *cookie)
{
    (void)ctx;
    struct ldk_fw_blob *b = cookie;
    if (!b) return;
    if (b->magic != LDK_FW_MAGIC) { klog("[linuxdrm] firmware release of an unknown cookie kept"); return; }
    b->magic = 0;
    fw_stats.released++;
    fw_stats.live--;
    blob_free(b);
}
