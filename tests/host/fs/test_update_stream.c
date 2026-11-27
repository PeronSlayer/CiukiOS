/* fx-cupsize: production namespace/fd reader + update staging on fake media.
 * Crypto is stubbed as in test_update_apply; test_update_package uses BearSSL.
 * SPDX-License-Identifier: GPL-2.0-only */
#define STORAGE_NAMESPACE_LIBRARY
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "test_storage_namespace.c"
#pragma clang diagnostic pop
#include <ciuki/update.h>

bool supervisor_output(struct task *t, unsigned stream, const void *b, uint32_t n)
{ (void)t; (void)stream; (void)b; (void)n; return false; }
void proc_launch_volume_read(uint32_t requested, size_t done) { (void)requested; (void)done; }
void serial_write(const char *s, size_t n) { (void)s; (void)n; abort(); }
void console_write(const char *s, size_t n) { (void)s; (void)n; abort(); }
struct process *proc_current(void) { return 0; }

static bool accept_signature, verified;
static unsigned before_writes, baseline_pages, peak_pages, largest_read;
int update_verify_signature(const uint8_t *m, size_t n, const uint8_t *sig, size_t sl)
{
    (void)m; (void)n;
    CHECK(media[0].writes == before_writes);
    verified = accept_signature && sl == 2 && sig[0] == 'O' && sig[1] == 'K';
    return verified ? 0 : -FS_EILSEQ;
}
static int package_read(void *ctx, uint32_t at, void *buf, uint32_t n)
{
    struct ciuki_file *f = ctx;
    CHECK(at <= f->bytes && n <= f->bytes - at);
    if (!verified) CHECK(media[0].writes == before_writes);
    unsigned pages = fs_host_memory_live();
    if (pages > peak_pages) peak_pages = pages;
    if (n > largest_read) largest_read = n;
    /* This test needs cumulative write counts, not a power-cut trace. */
    media[0].events = 0;
    return f->read(f->cookie, at, buf, n);
}
static int failed_read(void *ctx, uint32_t at, void *buf, uint32_t n)
{ (void)ctx; (void)at; (void)buf; (void)n; return -FS_EIO; }

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    setvbuf(stdout, 0, _IOLBF, 0);
    /* Entire page-backed FS pool is smaller than the package, including
     * its fixed 8 MiB cache; kheap allocations retain the production cap. */
    fs_host_memory_configure(4096, 0);
    OK(fake_open(&media[0], argv[1]));
    struct px_namespace *space;
    struct storage *s = start();
    OK(files_attach(&s->vfs, &space));
    OK(storage_enable_write(s, 2));
    struct ciuki_file f = {0};
    unsigned descriptions = file_description_count();
    CHECK(file_stream_open_as(space->root, 0, "/large.cup", &f) == -EACCES);
    CHECK(file_stream_open_as(space->root, PX_KERNEL, "/System", &f) == -EACCES);
    CHECK(file_stream_open_as(space->root, PX_KERNEL, "/dev/null", &f) == -EACCES);
    CHECK(file_stream_open_as(space->root, PX_KERNEL, "/missing.cup", &f) == -ENOENT);
    CHECK(file_description_count() == descriptions);
    /* An existing writer blocks the reader too. */
    int writer = vfs_open(&table, "C:/large.cup", VFS_WRITE, VFS_DENY_NONE, 0);
    CHECK(writer >= 0);
    CHECK(file_stream_open_as(space->root, PX_KERNEL, "/large.cup", &f) == -EACCES);
    OK(vfs_close(&table, writer));
    baseline_pages = peak_pages = fs_host_memory_live();
    OK(file_stream_open_as(space->root, PX_KERNEL, "/large.cup", &f));
    CHECK(f.bytes > (32u << 20));
    CHECK(file_description_count() == descriptions + 1);
    CHECK(vfs_open(&table, "C:/large.cup", VFS_WRITE, VFS_DENY_NONE, 0) == -FS_EACCES);
    CHECK(vfs_delete(&table, "C:/large.cup") == -FS_EBUSY);
    CHECK(vfs_rename(&table, "C:/large.cup", "C:/moved.cup") == -FS_EBUSY);
    vfs_lock(&s->vfs, 0);
    CHECK(px_remove_as_locked(space, space->root, "/large.cup", false, PX_KERNEL) == -EACCES);
    CHECK(px_rename_as_locked(space, space->root, "/large.cup", "/moved.cup", PX_KERNEL) == -EACCES);
    vfs_unlock(&s->vfs);
    uint8_t bytes[32];
    CHECK(f.read(f.cookie, f.bytes - 1, bytes, 2) == -EINVAL);
    CHECK(f.read(f.cookie, UINT32_MAX, bytes, 2) == -EINVAL);
    OK(f.read(f.cookie, f.bytes, bytes, 0));
    OK(f.read(f.cookie, f.bytes - sizeof(bytes), bytes, sizeof(bytes)));
    for (unsigned i = 0; i < sizeof(bytes); i++) CHECK(bytes[i] == 'Z');
    uint8_t *many = malloc(3u * BLKDEV_READ_BYTES); CHECK(many);
    OK(f.read(f.cookie, 1u << 20, many, 3u * BLKDEV_READ_BYTES));
    for (unsigned i = 0; i < 3u * BLKDEV_READ_BYTES; i++) CHECK(many[i] == 'Z');
    free(many);
    struct update_source source = {&f, f.bytes, package_read};
    char reason[96];
    const char *identity = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    before_writes = media[0].writes;
    struct update_source broken = {0, f.bytes, failed_read};
    CHECK(update_stage(&table, 2, &broken, identity, false, reason) == -FS_EIO);
    CHECK(media[0].writes == before_writes);
    CHECK(update_stage(&table, 2, &source, identity, false, reason) == -FS_EILSEQ);
    CHECK(!verified && media[0].writes == before_writes);
    accept_signature = true;
    OK(update_stage(&table, 2, &source, identity, false, reason));
    CHECK(verified && media[0].writes > before_writes);
    CHECK(largest_read <= 4096); /* this fixture's manifest is smaller */
    CHECK(peak_pages <= baseline_pages + 256); /* sampled: <1 MiB beyond fixed cache */
    struct fat_entry staged;
    OK(vfs_stat(&table, "C:/System/Update/Stage/F0000000.BIN", &staged));
    CHECK(staged.size == (33u << 20));
    OK(vfs_stat(&table, "C:/System/Update/PENDING", &staged));
    /* A bad new signature/read must not cancel a previously valid stage. */
    accept_signature = verified = false;
    before_writes = media[0].writes;
    CHECK(update_stage(&table, 2, &source, identity, false, reason) == -FS_EILSEQ);
    CHECK(media[0].writes == before_writes);
    CHECK(update_stage(&table, 2, &broken, identity, false, reason) == -FS_EIO);
    CHECK(media[0].writes == before_writes);
    OK(vfs_stat(&table, "C:/System/Update/PENDING", &staged));
    OK(vfs_stat(&table, "C:/System/Update/Stage/F0000000.BIN", &staged));
    CHECK(staged.size == (33u << 20));
    f.close(f.cookie);
    CHECK(file_description_count() == descriptions);
    writer = vfs_open(&table, "C:/large.cup", VFS_WRITE, VFS_DENY_NONE, 0);
    CHECK(writer >= 0); OK(vfs_close(&table, writer));
    printf("PASS fx-cupsize: staged %u bytes; peak extra pages=%u; largest read=%u; signature-first, sharing, bounds, cleanup\n",
           source.bytes, peak_pages - baseline_pages, largest_read);
    media[0].events = 0;
    stop(s, false);
    bootlog_reset();
    fake_close(&media[0]);
    CHECK(fs_host_memory_live() == 0);
    return 0;
}
