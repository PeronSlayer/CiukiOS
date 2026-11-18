/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors.
 * fx-inst-dxredist: LZX folders of Microsoft cabinets (the 2007-2010 DirectX
 * redistributables) through the tree's libmspack LZX decoder
 * (sdk/win32/lz32/mspack/lzxd.c, pinned in UPSTREAM.json, unmodified).
 * Memory-only mspack_system over the folder's concatenated CFDATA payloads,
 * allocation through the installer's own allocator. */
#include <mspack.h>
#include <lzx.h>
#include <w32/dxredist.h>

struct memory {
    const uint8_t *in;
    uint8_t *out;
    uint32_t in_len, in_pos, out_cap, out_pos;
};
struct session {
    struct mspack_system system;
    struct memory memory;
    const struct w32_dxr_io *io;
};
struct header {
    const struct w32_dxr_io *io;
    uint32_t size, pad[2]; /* 16 bytes: the payload keeps 16-byte alignment */
};

static struct mspack_file *open_none(struct mspack_system *s, const char *name, int mode) {
    (void)s, (void)name, (void)mode;
    return 0;
}
static void close_none(struct mspack_file *f) { (void)f; }
static int read_memory(struct mspack_file *f, void *out, int n) {
    struct memory *m = (struct memory *)f;
    if (n < 0)
        return -1;
    if ((uint32_t)n > m->in_len - m->in_pos)
        n = (int)(m->in_len - m->in_pos);
    w32_copy(out, m->in + m->in_pos, (uint32_t)n);
    m->in_pos += (uint32_t)n;
    return n;
}
static int write_memory(struct mspack_file *f, void *in, int n) {
    struct memory *m = (struct memory *)f;
    if (n < 0 || (uint32_t)n > m->out_cap - m->out_pos)
        return -1;
    w32_copy(m->out + m->out_pos, in, (uint32_t)n);
    m->out_pos += (uint32_t)n;
    return n;
}
static int seek_none(struct mspack_file *f, off_t o, int mode) { (void)f, (void)o, (void)mode; return -1; }
static off_t tell_memory(struct mspack_file *f) { return ((struct memory *)f)->in_pos; }
static void message_none(struct mspack_file *f, const char *text, ...) { (void)f, (void)text; }
static void *allocate(struct mspack_system *s, size_t n) {
    const struct w32_dxr_io *io = ((struct session *)s)->io;
    if (n > (64u << 20))
        return 0;
    struct header *h = io->alloc(io->ctx, (uint32_t)n + (uint32_t)sizeof(*h));
    if (!h)
        return 0;
    h->io = io;
    h->size = (uint32_t)n + (uint32_t)sizeof(*h);
    return h + 1;
}
static void release(void *p) {
    if (!p)
        return;
    struct header *h = (struct header *)p - 1;
    h->io->release(h->io->ctx, h, h->size);
}
static void copy_bytes(void *src, void *dest, size_t n) { w32_copy(dest, src, (uint32_t)n); }

int w32_cab_lzx(const struct w32_dxr_io *io, int window_bits, const uint8_t *in, uint32_t in_len,
                uint8_t *out, uint32_t out_len) {
    if (window_bits < 15 || window_bits > 21)
        return 1;
    struct session s;
    w32_fill(&s, 0, sizeof(s));
    s.system.open = open_none;
    s.system.close = close_none;
    s.system.read = read_memory;
    s.system.write = write_memory;
    s.system.seek = seek_none;
    s.system.tell = tell_memory;
    s.system.message = message_none;
    s.system.alloc = allocate;
    s.system.free = release;
    s.system.copy = copy_bytes;
    s.io = io;
    s.memory.in = in;
    s.memory.in_len = in_len;
    s.memory.out = out;
    s.memory.out_cap = out_len;
    struct mspack_file *handle = (struct mspack_file *)&s.memory;
    struct lzxd_stream *lzx = lzxd_init(&s.system, handle, handle, window_bits, 0, 4096, out_len, 0);
    if (!lzx)
        return 1;
    int result = lzxd_decompress(lzx, out_len);
    lzxd_free(lzx);
    return result != MSPACK_ERR_OK || s.memory.out_pos != out_len;
}
