/* fx-delta-update: the CDL1 byte delta of update packages (`file patch`
 * entries; docs/design/ciukios-update.md 3.4, docs/validation/fx-delta-update.md).
 * A CDL1 delta is the VCDIFF (RFC 3284) instruction model reduced to its two
 * data instructions: COPY from the base file at an explicit offset, ADD
 * literal bytes; no RUN, no address caches, no secondary compression, no
 * windows. The decoder streams: one caller buffer, the target written in
 * order, every bound checked before the bytes move, and the output hashed
 * here so the caller compares it with the signed target SHA-256. Pure and
 * freestanding: the kernel (fs/update.c) and tests/host/update/update_test.c
 * link the same file. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/update.h>
#include <ciuki/sha256.h>
#include "fs_port.h"

static int pull(const struct update_delta_io *io, uint32_t *at, void *buf, uint32_t n)
{
    if (*at > io->delta_bytes || n > io->delta_bytes - *at) return -FS_EINVAL;   /* truncated delta */
    int e = io->delta(io->ctx, *at, buf, n);
    if (!e) *at += n;
    return e;
}
int update_delta_header(const struct update_delta_io *io, uint32_t *source_bytes, uint32_t *target_bytes, uint32_t *ops)
{
    uint8_t head[UPDATE_DELTA_HEADER]; uint32_t at = 0;
    int e = pull(io, &at, head, sizeof(head));
    if (e) return e;
    if (__builtin_memcmp(head, UPDATE_DELTA_MAGIC, 4)) return -FS_EINVAL;
    *source_bytes = fs_rd32(head + 4); *target_bytes = fs_rd32(head + 8); *ops = fs_rd32(head + 12);
    if (*ops > UPDATE_DELTA_OPS_MAX) return -FS_EINVAL;
    return 0;
}
int update_delta_apply(const struct update_delta_io *io, uint32_t target_bytes, uint8_t *buf, uint32_t buf_bytes,
                       struct sha256_ctx *hash)
{
    if (!io || !io->delta || !io->source || !buf || buf_bytes < 16u) return -FS_EINVAL;
    uint32_t source_bytes, declared, ops;
    int e = update_delta_header(io, &source_bytes, &declared, &ops);
    if (e) return e;
    /* The delta names the base and target sizes it was built for; both must
     * be the ones the signed manifest and the file system say. */
    if (source_bytes != io->source_bytes || declared != target_bytes) return -FS_EINVAL;
    uint32_t at = UPDATE_DELTA_HEADER, written = 0;
    for (uint32_t op = 0; op < ops; op++) {
        uint8_t word[4];
        if ((e = pull(io, &at, word, 4))) return e;
        uint32_t tag = fs_rd32(word), length = tag & 0x7fffffffu, from = 0;
        bool copy = (tag & 0x80000000u) != 0;
        if (!length || length > target_bytes - written) return -FS_EINVAL;   /* never past the target */
        if (copy) {
            if ((e = pull(io, &at, word, 4))) return e;
            from = fs_rd32(word);
            if (from > source_bytes || length > source_bytes - from) return -FS_EINVAL;
        }
        for (uint32_t done = 0; done < length;) {
            uint32_t n = length - done < buf_bytes ? length - done : buf_bytes;
            e = copy ? io->source(io->ctx, from + done, buf, n) : pull(io, &at, buf, n);
            if (!e && io->sink) e = io->sink(io->ctx, buf, n);
            if (e) return e;
            if (hash) sha256_update(hash, buf, n);
            done += n;
        }
        written += length;
    }
    /* Exactly the declared target, and no bytes after the last op. */
    if (written != target_bytes || at != io->delta_bytes) return -FS_EINVAL;
    return 0;
}
