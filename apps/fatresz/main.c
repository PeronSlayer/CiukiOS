/* FAT filesystem utility, GNU parted 3.6. SPDX-License-Identifier: GPL-3.0-or-later
 * No kernel code is linked here. The OS grants a journaled block device for
 * this invocation; filesystem structures stay in this process. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef FATRESZ_HOST
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#endif
#include <ciuki/abi.h>
#include "parted/bridge.h"

struct fr_io { struct ciuki_block_job job; };
static struct fr_io disk;
static size_t live_bytes, peak_bytes;
static int transport_error;

#ifdef FATRESZ_HOST
static int transfer(int fd, void *p, size_t n, int writing)
{
    uint8_t *b = p;
    while (n) {
        ssize_t r = writing ? write(fd, b, n) : read(fd, b, n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { fprintf(stderr, "fatresz transfer fd=%d n=%zu writing=%d r=%ld errno=%d\n", fd, n, writing, (long)r, errno); return -5; }
        b += r; n -= (size_t)r;
    }
    return 0;
}
#endif
static int call(struct ciuki_block_job *j, void *buffer)
{
    j->version = CIUKI_BLOCK_JOB_VERSION; j->size = sizeof(*j);
#ifdef FATRESZ_HOST
    if (transfer(1, j, sizeof(*j), 1)) return -5;
    if (j->operation == CIUKI_BLOCK_JOB_WRITE && transfer(1, buffer, j->count * 512u, 1)) return -5;
    int32_t result;
    if (transfer(0, &result, sizeof(result), 0) || transfer(0, j, sizeof(*j), 0)) return -5;
    if (!result && j->operation == CIUKI_BLOCK_JOB_READ && transfer(0, buffer, j->count * 512u, 0)) return -5;
    return result;
#else
    j->buffer = (uint32_t)(uintptr_t)buffer;
    int32_t result;
    __asm__ volatile("int $0x80" : "=a"(result) : "a"(CIUKI_SYS_BLOCK_JOB), "b"(j), "c"(sizeof(*j)) : "memory", "cc");
    return result;
#endif
}
static int io(struct fr_io *d, uint64_t lba, uint32_t count, void *buffer, int writing)
{
    uint8_t *b = buffer;
    while (count) {
        struct ciuki_block_job j = d->job;
        j.operation = writing ? CIUKI_BLOCK_JOB_WRITE : CIUKI_BLOCK_JOB_READ;
        j.sector = lba; j.count = count < CIUKI_BLOCK_JOB_SECTORS ? count : CIUKI_BLOCK_JOB_SECTORS;
        int e = call(&j, b);
        if (e) { transport_error = e; return e; }
        count -= j.count; lba += j.count; b += (size_t)j.count * 512;
    }
    return 0;
}
int fr_io_read(struct fr_io *d, uint64_t lba, uint32_t count, void *b) { return io(d, lba, count, b, 0); }
int fr_io_write(struct fr_io *d, uint64_t lba, uint32_t count, const void *b) { return io(d, lba, count, (void *)b, 1); }
int fr_io_sync(struct fr_io *d)
{
    struct ciuki_block_job j = d->job; j.operation = CIUKI_BLOCK_JOB_SYNC;
    int e = call(&j, 0); if (e) transport_error = e; return e;
}
uint64_t fr_io_disk_sectors(const struct fr_io *d) { return d->job.disk_sectors; }
void fr_io_progress(struct fr_io *d, unsigned done, unsigned total, const char *phase)
{
    if (!total) return;
    struct ciuki_block_job j = d->job; j.operation = CIUKI_BLOCK_JOB_PROGRESS;
    j.percent = (uint32_t)((uint64_t)done * 100 / total);
    size_t n = strlen(phase); if (n >= sizeof(j.phase)) n = sizeof(j.phase) - 1;
    memcpy(j.phase, phase, n); j.phase[n] = 0;
    d->job.percent = j.percent;
    memcpy(d->job.phase, j.phase, sizeof(j.phase));
    int e = call(&j, 0); if (e) transport_error = e;
}
void fr_io_exception(struct fr_io *d, int type, const char *text)
{
    (void)type;
    if (d->job.reason[0]) return;
    size_t n = strlen(text); if (n >= sizeof(d->job.reason)) n = sizeof(d->job.reason) - 1;
    memcpy(d->job.reason, text, n); d->job.reason[n] = 0;
}
void *fr_mem_alloc(size_t bytes)
{
    void *p = malloc(bytes);
    if (p) {
        live_bytes += bytes; if (live_bytes > peak_bytes) peak_bytes = live_bytes;
        if (bytes >= 4096) {
            /* Let the OS sample physical free memory while this allocation
             * is alive, without moving the progress bar backwards. */
            struct ciuki_block_job j = disk.job;
            j.operation = CIUKI_BLOCK_JOB_PROGRESS;
            int e = call(&j, 0); if (e) transport_error = e;
        }
    }
    return p;
}
void fr_mem_free(void *p, size_t bytes) { if (p) { live_bytes -= bytes; free(p); } }

int main(void)
{
    disk.job.operation = CIUKI_BLOCK_JOB_START;
    int start_error = call(&disk.job, 0);
#ifdef FATRESZ_HOST
    if (start_error) fprintf(stderr, "fatresz start error=%d errno=%d\n", start_error, errno);
#endif
    if (start_error) return 1;
    uint8_t sector[512];
    int e = fr_io_read(&disk, disk.job.old_start, 1, sector);
    if (!e) {
        unsigned reserved = sector[14] | (unsigned)sector[15] << 8;
        ciuki_fat32_reserved_sectors = !(sector[17] | sector[18]) && reserved > 32 ? reserved : 32;
    }
    struct fr_layout old, newer;
    if (!e) e = frp_open(&disk, disk.job.old_start, disk.job.old_count, &old);
    if (!e) {
        disk.job.min_sectors = old.min_sectors;
        disk.job.used_sectors = (old.used_clusters + old.dir_clusters) * old.cluster_sectors;
        if (disk.job.mode == CIUKI_BLOCK_JOB_APPLY)
            e = frp_resize(disk.job.new_start, disk.job.new_count, &newer);
    }
    frp_close();
    disk.job.result = transport_error ? transport_error : e;
    disk.job.peak_kib = (uint32_t)((peak_bytes + 1023) / 1024);
    disk.job.operation = CIUKI_BLOCK_JOB_DONE;
    int finish_error = call(&disk.job, 0);
#ifdef FATRESZ_HOST
    if (finish_error) fprintf(stderr, "fatresz finish error=%d errno=%d\n", finish_error, errno);
#endif
    if (finish_error) return 1;
    return live_bytes ? 1 : 0;
}
