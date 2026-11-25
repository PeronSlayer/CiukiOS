/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 6 (lead decision N6): the kernel's firmware hook of the
 * shared Linux DRM layer (src/kernel/drivers/video/linuxdrm/firmware_kernel.c)
 * on a model of the FIRMWARE folder, with the kernel's own SHA-256
 * (src/kernel/lib/sha256.c). Cases: the manifest's line format (comments,
 * CRLF, exact names, lower-case digests, sizes); the hook's refusals (no
 * manifest, a name it does not list, a missing file, a size or digest that
 * differs, two directory levels, interrupts disabled) and a load: the bytes
 * handed over equal the file's, freed at release. */
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/abi.h>
#include "../../src/kernel/drivers/video/linuxdrm/firmware_kernel.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); abort(); } } while (0)

/* ---- the kernel services the hook names, for the hosted build ------------ */
static unsigned records;
static char last_record[256];
void klog(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_record, sizeof(last_record), fmt, ap);
    va_end(ap);
    records++;
}

/* ---- the FIRMWARE folder (model) ----------------------------------------- */
struct file { const char *leaf; const void *data; size_t bytes; bool dir; };
static struct file files[8];
static unsigned nfiles, reads, stats_calls;
static int interrupts = 1, read_error;
static struct file *find(const char *leaf)
{
    for (unsigned i = 0; i < nfiles; i++)
        if (!strcmp(files[i].leaf, leaf)) return &files[i];
    return NULL;
}
static void put(const char *leaf, const void *data, size_t bytes)
{
    struct file *f = find(leaf);
    if (!f) { assert(nfiles < 8); f = &files[nfiles++]; }
    *f = (struct file){ leaf, data, bytes, false };
}
static void drop(const char *leaf)
{
    struct file *f = find(leaf);
    if (f) *f = files[--nfiles];
}
int ldk_fw_test_interrupts_enabled(void) { return interrupts; }
int ldk_fw_test_size(const char *leaf, uint32_t *bytes)
{
    stats_calls++;
    struct file *f = find(leaf);
    if (!f) return -ENOENT;
    if (f->dir) return -EISDIR;
    *bytes = (uint32_t)f->bytes;
    return 0;
}
int ldk_fw_test_read(const char *leaf, void *out, size_t max, size_t *bytes)
{
    reads++;
    *bytes = 0;
    if (read_error) return read_error;
    struct file *f = find(leaf);
    if (!f) return -ENOENT;
    size_t n = f->bytes < max ? f->bytes : max;   /* a file never reads past the caller's size */
    memcpy(out, f->data, n);
    *bytes = n;
    return 0;
}

/* sha256("abc") (FIPS 180-2 appendix B.1) and of the 4-byte file "abcd". */
#define ABC "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
#define ABCD "88d4266fd4e6338d13b845fcf289579d209c897823b9217da3e161936f031589"

static void manifest_format(void)
{
    uint32_t size;
    uint8_t d[32];
    static const char text[] =
        "# CiukiOS firmware manifest 1\n"
        "\n"
        ABC " 3 radeon/R300_cp.bin.bak\n"
        ABC " 3 radeon/R300_cp.bin\r\n"
        ABCD " 4 r128_cce.bin\n"
        "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD 3 upper.bin\n"
        ABC " 0 empty.bin\n"
        ABC " 16777217 huge.bin\n"
        ABC " 3x bad-size.bin\n"
        "nothex broken.bin\n"
        ABC " 3";                             /* a last line without its newline or a name */
    CHECK(!linuxdrm_firmware_manifest_find(text, sizeof(text) - 1, "radeon/R300_cp.bin", &size, d));
    CHECK(size == 3 && d[0] == 0xba && d[31] == 0xad);
    CHECK(!linuxdrm_firmware_manifest_find(text, sizeof(text) - 1, "radeon/R300_cp.bin.bak", &size, d));
    CHECK(!linuxdrm_firmware_manifest_find(text, sizeof(text) - 1, "r128_cce.bin", &size, d) && size == 4);
    CHECK(linuxdrm_firmware_manifest_find(text, sizeof(text) - 1, "radeon/R300", &size, d) == -ENOENT);
    CHECK(linuxdrm_firmware_manifest_find(text, sizeof(text) - 1, "R300_cp.bin", &size, d) == -ENOENT);
    CHECK(linuxdrm_firmware_manifest_find(text, sizeof(text) - 1, "upper.bin", &size, d) == -EINVAL);
    CHECK(linuxdrm_firmware_manifest_find(text, sizeof(text) - 1, "empty.bin", &size, d) == -EINVAL);
    CHECK(linuxdrm_firmware_manifest_find(text, sizeof(text) - 1, "huge.bin", &size, d) == -EINVAL);
    CHECK(linuxdrm_firmware_manifest_find(text, sizeof(text) - 1, "bad-size.bin", &size, d) == -EINVAL);
    CHECK(linuxdrm_firmware_manifest_find(text, sizeof(text) - 1, "broken.bin", &size, d) == -EINVAL);
    CHECK(linuxdrm_firmware_manifest_find(text, sizeof(text) - 1, "absent.bin", &size, d) == -ENOENT);
    CHECK(linuxdrm_firmware_manifest_find("", 0, "r128_cce.bin", &size, d) == -ENOENT);
    printf("manifest lines: comments, CRLF, exact names (no prefix match), lower-case digests, sizes 1..16 MiB; "
           "a malformed line of the name -EINVAL, an absent name -ENOENT PASS\n");
}

static void hook(void)
{
    static const char manifest[] =
        "# CiukiOS firmware manifest 1: sha256 bytes name\n"
        ABC " 3 radeon/R300_cp.bin\n"
        ABC " 3 radeon/R420_cp.bin\n"
        ABCD " 4 radeon/R100_cp.bin\n"
        ABC " 3 nouveau/nv40/ctxprog.bin\n";   /* never served: two directory levels */
    const void *data;
    size_t bytes;
    void *cookie;
    struct linuxdrm_kernel_firmware_stats st;

    /* No manifest in the folder: as a missing file. */
    put("radeon/R300_cp.bin", "abc", 3);
    CHECK(linuxdrm_kernel_firmware(NULL, "radeon/R300_cp.bin", &data, &bytes, &cookie) == -ENOENT);
    CHECK(!data && !bytes && !cookie && strstr(last_record, "no manifest"));
    put(LINUXDRM_FIRMWARE_MANIFEST, manifest, sizeof(manifest) - 1);

    /* The load: the file's bytes, the manifest's size and digest. */
    CHECK(!linuxdrm_kernel_firmware(NULL, "radeon/R300_cp.bin", &data, &bytes, &cookie));
    CHECK(data && bytes == 3 && !memcmp(data, "abc", 3) && cookie && strstr(last_record, "loaded bytes=3"));
    linuxdrm_kernel_firmware_stats(&st);
    CHECK(st.loaded == 1 && st.live == 1 && st.missing == 1 && !st.refused);
    linuxdrm_kernel_firmware_release(NULL, cookie);
    linuxdrm_kernel_firmware_release(NULL, NULL);
    linuxdrm_kernel_firmware_stats(&st);
    CHECK(st.released == 1 && !st.live);

    /* Refusals. */
    CHECK(linuxdrm_kernel_firmware(NULL, "radeon/R200_cp.bin", &data, &bytes, &cookie) == -ENOENT);
    CHECK(strstr(last_record, "not in the manifest"));
    CHECK(linuxdrm_kernel_firmware(NULL, "radeon/R420_cp.bin", &data, &bytes, &cookie) == -ENOENT);
    CHECK(strstr(last_record, "file missing"));                       /* listed, not installed */
    put("radeon/R420_cp.bin", "abcd", 4);
    unsigned before = reads;
    CHECK(linuxdrm_kernel_firmware(NULL, "radeon/R420_cp.bin", &data, &bytes, &cookie) == -EINVAL);
    CHECK(strstr(last_record, "size differs") && reads == before + 1); /* only the manifest was read */
    put("radeon/R100_cp.bin", "abce", 4);                              /* right size, other bytes */
    CHECK(linuxdrm_kernel_firmware(NULL, "radeon/R100_cp.bin", &data, &bytes, &cookie) == -EINVAL);
    CHECK(strstr(last_record, "sha256 differs") && !data && !cookie);
    put("radeon/R100_cp.bin", "abcd", 4);
    CHECK(!linuxdrm_kernel_firmware(NULL, "radeon/R100_cp.bin", &data, &bytes, &cookie) && bytes == 4);
    linuxdrm_kernel_firmware_release(NULL, cookie);
    put("nouveau/nv40/ctxprog.bin", "abc", 3);
    CHECK(linuxdrm_kernel_firmware(NULL, "nouveau/nv40/ctxprog.bin", &data, &bytes, &cookie) == -EINVAL);
    CHECK(strstr(last_record, "one directory level"));
    read_error = -EIO;
    CHECK(linuxdrm_kernel_firmware(NULL, "radeon/R300_cp.bin", &data, &bytes, &cookie) == -EIO);
    read_error = 0;
    interrupts = 0;                                                    /* not a thread context */
    unsigned calls = stats_calls;
    CHECK(linuxdrm_kernel_firmware(NULL, "radeon/R300_cp.bin", &data, &bytes, &cookie) == -EBUSY);
    CHECK(stats_calls == calls);
    interrupts = 1;
    /* A manifest that is too large or empty is refused before it is read. */
    static char big[LINUXDRM_FIRMWARE_MANIFEST_MAX + 1];
    put(LINUXDRM_FIRMWARE_MANIFEST, big, sizeof(big));
    CHECK(linuxdrm_kernel_firmware(NULL, "radeon/R300_cp.bin", &data, &bytes, &cookie) == -EINVAL);
    CHECK(strstr(last_record, "manifest size"));
    put(LINUXDRM_FIRMWARE_MANIFEST, manifest, 0);
    CHECK(linuxdrm_kernel_firmware(NULL, "radeon/R300_cp.bin", &data, &bytes, &cookie) == -EINVAL);
    drop(LINUXDRM_FIRMWARE_MANIFEST);
    /* A release of a cookie the hook never made is kept and recorded. */
    uint32_t foreign[4] = {0};
    linuxdrm_kernel_firmware_release(NULL, foreign);
    CHECK(strstr(last_record, "unknown cookie"));
    linuxdrm_kernel_firmware_stats(&st);
    CHECK(st.loaded == 2 && st.released == 2 && !st.live && st.missing == 3 && st.refused == 6);
    CHECK(records == 12);              /* every outcome recorded: 2 loads, 3 missing, 6 refusals, 1 foreign cookie */
    printf("firmware hook: the FIRMWARE folder's file of the Linux name (one subfolder level) after the "
           "manifest's size and SHA-256 check; no manifest / unlisted / missing -ENOENT, size or digest "
           "differs, two levels, bad manifest -EINVAL, read error passed on, -EBUSY outside thread context, "
           "release frees PASS\n");
}

int main(void)
{
    manifest_format();
    hook();
    printf("linuxdrm kernel firmware hook PASS\n");
    return 0;
}
