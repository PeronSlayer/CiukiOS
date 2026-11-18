/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors.
 * fx-inst-dxredist: install the helper DLLs of a DirectX redistributable.
 *
 * The core runtime of a DirectX package (ddraw, dsound, dinput, d3d8, d3d9,
 * ...) is CiukiOS's own and is never copied. What the 2003-2006 games need
 * and only DXSETUP installs are the versioned helper libraries: d3dx9_NN,
 * xinput1_N, x3daudio1_N and xactengine*. Microsoft's DXSETUP reads them out
 * of the package's cabinets (dxupdate.inf names each cabinet, every
 * cabinet's own INF copies its files to DestDir 11, the system directory,
 * without downgrading). The same is done here directly from the cabinet
 * directory, per file, with the file's own version resource.
 *
 * Cabinet format: [MS-CAB] / Microsoft Cabinet SDK specification. MSZIP is
 * RFC 1951 DEFLATE per CFDATA block with a 32 KiB window that persists
 * across the blocks of a folder (the decoder here uses the output buffer of
 * the whole folder as that window). The inflater follows the public domain
 * "puff" by Mark Adler (zlib contrib/puff). */
#include <w32/dxredist.h>

/* ---- names ------------------------------------------------------------ */
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int starts(const char *s, const char *prefix) {
    for (; *prefix; s++, prefix++)
        if (lower((uint8_t)*s) != *prefix)
            return 0;
    return 1;
}
static int digits_then_dll(const char *s) { /* "NN.dll", "N.dll" */
    unsigned n = 0;
    while (*s >= '0' && *s <= '9') { s++; n++; }
    return n && n <= 3 && starts(s, ".dll") && !s[4];
}
static const char *const families[] = {"d3dx9_", "d3dx10_", "d3dx11_", "d3dcompiler_", "xapofx1_",
                                       "xaudio2_", "xinput1_", "x3daudio1_"};
int w32_dxredist_wanted(const char *name) {
    const char *base = name;
    for (const char *p = name; *p; p++)
        if (*p == '\\' || *p == '/')
            base = p + 1;
    for (unsigned i = 0; i < sizeof(families) / sizeof(*families); i++)
        if (starts(base, families[i]))
            return digits_then_dll(base + w32_strlen(families[i]));
    uint32_t n = w32_strlen(base);
    if (starts(base, "xactengine"))
        return n > 14 && starts(base + n - 4, ".dll") && !base[n];
    return (starts(base, "xinput9_1_0.dll") && !base[15]) || (starts(base, "d3dx10.dll") && !base[10]);
}

/* ---- version resource of a PE file ------------------------------------ */
static int rva_to_offset(const uint8_t *f, uint32_t n, uint32_t sections, uint32_t first, uint32_t rva,
                         uint32_t *offset) {
    for (uint32_t i = 0; i < sections; i++) {
        uint32_t at = first + i * 40;
        if (at + 40 > n)
            return 0;
        uint32_t va = w32_u32(f + at + 12), raw = w32_u32(f + at + 20), size = w32_u32(f + at + 16),
                 virt = w32_u32(f + at + 8);
        if (virt > size)
            virt = size;
        if (rva >= va && rva - va < virt) {
            *offset = raw + (rva - va);
            return *offset < n;
        }
    }
    return 0;
}
static int resource_child(const uint8_t *f, uint32_t n, uint32_t sections, uint32_t first, uint32_t root,
                          uint32_t directory, int want_id, uint32_t *entry) {
    uint32_t base;
    if (!rva_to_offset(f, n, sections, first, root + directory, &base) || base + 16 > n)
        return 0;
    uint32_t named = w32_u16(f + base + 12), ids = w32_u16(f + base + 14);
    if (base + 16 + (named + ids) * 8 > n)
        return 0;
    for (uint32_t i = 0; i < ids; i++) {
        const uint8_t *e = f + base + 16 + (named + i) * 8;
        if (want_id < 0 || (int)w32_u32(e) == want_id) {
            *entry = w32_u32(e + 4);
            return 1;
        }
    }
    return 0;
}
uint64_t w32_dxredist_file_version(const uint8_t *f, uint32_t n) {
    if (n < 0x100 || f[0] != 'M' || f[1] != 'Z')
        return 0;
    uint32_t pe = w32_u32(f + 60);
    if (pe + 24 > n || f[pe] != 'P' || f[pe + 1] != 'E' || f[pe + 2] || f[pe + 3])
        return 0;
    uint32_t sections = w32_u16(f + pe + 6), optional = pe + 24, first = optional + w32_u16(f + pe + 20);
    uint32_t magic = optional + 2 <= n ? w32_u16(f + optional) : 0;
    uint32_t directories = magic == 0x10b ? 96 : 112; /* PE32 / PE32+ */
    if ((magic != 0x10b && magic != 0x20b) || optional + directories + 24 > n)
        return 0;
    uint32_t root = w32_u32(f + optional + directories + 16);
    if (!root)
        return 0;
    uint32_t entry, sub, leaf;
    if (!resource_child(f, n, sections, first, root, 0, 16, &entry) || !(entry & 0x80000000u))
        return 0;
    sub = entry & 0x7fffffffu;
    if (!resource_child(f, n, sections, first, root, sub, -1, &entry) || !(entry & 0x80000000u))
        return 0;
    sub = entry & 0x7fffffffu;
    if (!resource_child(f, n, sections, first, root, sub, -1, &leaf) || (leaf & 0x80000000u))
        return 0;
    uint32_t data_at, data_rva, data_off;
    if (!rva_to_offset(f, n, sections, first, root + leaf, &data_at) || data_at + 16 > n)
        return 0;
    data_rva = w32_u32(f + data_at);
    if (w32_u32(f + data_at + 4) < 92 || !rva_to_offset(f, n, sections, first, data_rva, &data_off) ||
        data_off + 92 > n)
        return 0;
    const uint8_t *v = f + data_off + 40; /* after VS_VERSION_INFO, 32-bit aligned */
    if (w32_u32(v) != 0xfeef04bdu)
        return 0;
    return ((uint64_t)w32_u32(v + 8) << 32) | w32_u32(v + 12);
}

/* ---- inflate ------------------------------------------------------------ */
struct bits {
    const uint8_t *in;
    uint32_t len, pos;
    uint32_t buffer;
    int count;
};
static int need(struct bits *b, int n, uint32_t *v) {
    uint32_t val = b->buffer;
    while (b->count < n) {
        if (b->pos >= b->len)
            return -1;
        val |= (uint32_t)b->in[b->pos++] << b->count;
        b->count += 8;
    }
    b->buffer = val >> n;
    b->count -= n;
    *v = val & ((1u << n) - 1);
    return 0;
}
struct huff {
    uint16_t count[16], symbol[288];
};
static int construct(struct huff *h, const uint16_t *length, int n) {
    uint16_t offs[16];
    for (int i = 0; i < 16; i++)
        h->count[i] = 0;
    for (int i = 0; i < n; i++)
        h->count[length[i]]++;
    if (h->count[0] == n)
        return 0;
    int left = 1;
    for (int len = 1; len < 16; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0)
            return left;
    }
    offs[1] = 0;
    for (int len = 1; len < 15; len++)
        offs[len + 1] = (uint16_t)(offs[len] + h->count[len]);
    for (int i = 0; i < n; i++)
        if (length[i])
            h->symbol[offs[length[i]]++] = (uint16_t)i;
    return left;
}
static int decode(struct bits *b, const struct huff *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        uint32_t bit;
        if (need(b, 1, &bit))
            return -1;
        code |= (int)bit;
        int count = h->count[len];
        if (code - count < first)
            return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -2;
}
static const uint16_t lens[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                  35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const uint16_t lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                  3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint16_t dists[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
                                   257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
                                   8193, 12289, 16385, 24577};
static const uint16_t dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                                  7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
static int codes(struct bits *b, uint8_t *out, uint32_t *pos, uint32_t cap, const struct huff *lc,
                 const struct huff *dc) {
    for (;;) {
        int symbol = decode(b, lc);
        if (symbol < 0)
            return 1;
        if (symbol < 256) {
            if (*pos >= cap)
                return 1;
            out[(*pos)++] = (uint8_t)symbol;
        } else if (symbol == 256) {
            return 0;
        } else {
            symbol -= 257;
            if (symbol >= 29)
                return 1;
            uint32_t extra, length, distance;
            if (need(b, lext[symbol], &extra))
                return 1;
            length = lens[symbol] + extra;
            symbol = decode(b, dc);
            if (symbol < 0 || symbol >= 30)
                return 1;
            if (need(b, dext[symbol], &extra))
                return 1;
            distance = dists[symbol] + extra;
            if (distance > *pos || length > cap - *pos)
                return 1;
            for (uint32_t i = 0; i < length; i++, (*pos)++)
                out[*pos] = out[*pos - distance];
        }
    }
}
static int dynamic_block(struct bits *b, uint8_t *out, uint32_t *pos, uint32_t cap) {
    static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    uint16_t lengths[320];
    uint32_t nlen, ndist, ncode, v;
    struct huff lc, dc;
    if (need(b, 5, &nlen) || need(b, 5, &ndist) || need(b, 4, &ncode))
        return 1;
    nlen += 257;
    ndist += 1;
    ncode += 4;
    if (nlen > 286 || ndist > 30)
        return 1;
    uint32_t index = 0;
    for (; index < ncode; index++) {
        if (need(b, 3, &v))
            return 1;
        lengths[order[index]] = (uint16_t)v;
    }
    for (; index < 19; index++)
        lengths[order[index]] = 0;
    if (construct(&lc, lengths, 19) != 0)
        return 1;
    index = 0;
    while (index < nlen + ndist) {
        int symbol = decode(b, &lc);
        if (symbol < 0)
            return 1;
        if (symbol < 16) {
            lengths[index++] = (uint16_t)symbol;
        } else {
            uint16_t previous = 0;
            uint32_t repeat;
            if (symbol == 16) {
                if (!index)
                    return 1;
                previous = lengths[index - 1];
                if (need(b, 2, &repeat))
                    return 1;
                repeat += 3;
            } else if (symbol == 17) {
                if (need(b, 3, &repeat))
                    return 1;
                repeat += 3;
            } else {
                if (need(b, 7, &repeat))
                    return 1;
                repeat += 11;
            }
            if (index + repeat > nlen + ndist)
                return 1;
            while (repeat--)
                lengths[index++] = previous;
        }
    }
    if (lengths[256] == 0)
        return 1;
    int err = construct(&lc, lengths, (int)nlen);
    if (err && (err < 0 || nlen != (uint32_t)lc.count[0] + lc.count[1]))
        return 1;
    err = construct(&dc, lengths + nlen, (int)ndist);
    if (err && (err < 0 || ndist != (uint32_t)dc.count[0] + dc.count[1]))
        return 1;
    return codes(b, out, pos, cap, &lc, &dc);
}
int w32_dxredist_inflate(const uint8_t *in, uint32_t in_len, uint8_t *out, uint32_t *out_len,
                         uint32_t out_cap) {
    struct bits b = {in, in_len, 0, 0, 0};
    uint32_t last, type, pos = *out_len;
    do {
        if (need(&b, 1, &last) || need(&b, 2, &type))
            return 1;
        int err;
        if (type == 0) {
            b.buffer = 0;
            b.count = 0;
            if (b.pos + 4 > b.len)
                return 1;
            uint32_t len = w32_u16(in + b.pos), inverse = w32_u16(in + b.pos + 2);
            b.pos += 4;
            if (len != (~inverse & 0xffffu) || b.pos + len > b.len || len > out_cap - pos)
                return 1;
            for (uint32_t i = 0; i < len; i++)
                out[pos++] = in[b.pos++];
            err = 0;
        } else if (type == 1) {
            struct huff lc, dc;
            uint16_t lengths[288];
            int i = 0;
            for (; i < 144; i++) lengths[i] = 8;
            for (; i < 256; i++) lengths[i] = 9;
            for (; i < 280; i++) lengths[i] = 7;
            for (; i < 288; i++) lengths[i] = 8;
            construct(&lc, lengths, 288);
            for (i = 0; i < 30; i++) lengths[i] = 5;
            construct(&dc, lengths, 30);
            err = codes(&b, out, &pos, out_cap, &lc, &dc);
        } else if (type == 2) {
            err = dynamic_block(&b, out, &pos, out_cap);
        } else {
            err = 1;
        }
        if (err)
            return 1;
    } while (!last);
    *out_len = pos;
    return 0;
}

/* ---- cabinets ------------------------------------------------------------ */
/* CFDATA checksum ([MS-CAB] 2.3.5): XOR of the little-endian dwords, the
 * trailing 1-3 bytes packed as below, over the data and then the 4 bytes
 * (cbData, cbUncomp) of the block header. 0 means "not computed". */
static uint32_t cab_checksum(const uint8_t *data, uint32_t bytes, uint32_t seed) {
    uint32_t sum = seed;
    for (; bytes >= 4; bytes -= 4, data += 4)
        sum ^= w32_u32(data);
    /* the 1-3 trailing bytes are placed most significant first (cabinet SDK, libmspack cabd.c) */
    if (bytes == 3)
        sum ^= ((uint32_t)data[0] << 16) ^ ((uint32_t)data[1] << 8) ^ data[2];
    else if (bytes == 2)
        sum ^= ((uint32_t)data[0] << 8) ^ data[1];
    else if (bytes == 1)
        sum ^= data[0];
    return sum;
}
w32_cab_lzx_fn w32_dxredist_lzx;
#define MAX_WANTED 32
#define MAX_OUT (64u << 20)
#define MAX_PATH_BYTES 1100
struct wanted {
    char name[64];
    uint32_t folder, offset, bytes;
};
struct names {
    const struct w32_dxr_io *io;
    char (*list)[64];
    uint32_t count;
};
static int is_cab(const char *name) {
    uint32_t n = w32_strlen(name);
    if (n <= 4 || n >= 64 || !starts(name + n - 4, ".cab"))
        return 0;
    /* 64-bit and Itanium cabinets cannot apply to this 32-bit system. */
    for (const char *p = name; *p; p++)
        if (starts(p, "_x64") || starts(p, "_amd64") || starts(p, "_ia64") || starts(p, "_arm"))
            return 0;
    return 1;
}
static int collect(void *arg, const char *name) {
    struct names *n = arg;
    if (n->count >= 128 || !is_cab(name))
        return 0;
    w32_copy_string(n->list[n->count++], 64, name);
    return 0;
}
static int join(char *out, uint32_t cap, const char *dir, const char *name) {
    uint32_t n = w32_strlen(dir), m = w32_strlen(name);
    char separator = '\\';
    int has_slash = 0, has_back = 0;
    for (uint32_t i = 0; i < n; i++) {
        has_slash |= dir[i] == '/';
        has_back |= dir[i] == '\\';
    }
    if (has_slash && !has_back)
        separator = '/';
    if (n + m + 2 > cap)
        return 0;
    w32_copy(out, dir, n);
    if (n && dir[n - 1] != '\\' && dir[n - 1] != '/')
        out[n++] = separator;
    w32_copy(out + n, name, m + 1);
    return 1;
}
static void install_file(const struct w32_dxr_io *io, const char *system, const struct wanted *w,
                         const uint8_t *data, struct w32_dxr_result *result) {
    uint64_t version = w32_dxredist_file_version(data, w->bytes);
    char target[MAX_PATH_BYTES];
    /* Only 32-bit x86 images belong in a 32-bit system directory. */
    uint32_t pe = w->bytes > 64 ? w32_u32(data + 60) : 0;
    if (w->bytes < 0x100 || data[0] != 'M' || pe + 6 > w->bytes || w32_u16(data + pe + 4) != 0x14c) {
        io->note(io->ctx, w->name, "not-x86", version);
        result->kept++;
        return;
    }
    if (!join(target, sizeof(target), system, w->name)) {
        result->failed++;
        io->note(io->ctx, w->name, "write-failed", version);
        return;
    }
    if (io->is_protected && io->is_protected(io->ctx, w->name)) {
        result->protected_files++;
        io->note(io->ctx, w->name, "protected", version);
        return;
    }
    uint32_t have;
    if (!io->size(io->ctx, target, &have) && have) {
        uint64_t existing = 0;
        if (have <= MAX_OUT) {
            uint8_t *old = io->alloc(io->ctx, have);
            if (old) {
                if (!io->read(io->ctx, target, 0, old, have))
                    existing = w32_dxredist_file_version(old, have);
                io->release(io->ctx, old, have);
            }
        }
        if (existing > version || (existing == version && existing)) {
            result->kept++;
            io->note(io->ctx, w->name, existing == version ? "kept-same" : "kept-newer", existing);
            return;
        }
    }
    if (io->write(io->ctx, target, data, w->bytes)) {
        result->failed++;
        io->note(io->ctx, w->name, "write-failed", version);
        return;
    }
    result->installed++;
    io->note(io->ctx, w->name, "installed", version);
}
static void do_cabinet(const struct w32_dxr_io *io, const char *path, const char *system,
                       struct w32_dxr_result *result) {
    uint8_t head[64];
    if (io->read(io->ctx, path, 0, head, 36) || head[0] != 'M' || head[1] != 'S' || head[2] != 'C' || head[3] != 'F')
        return;
    result->cabinets++;
    uint32_t total = w32_u32(head + 8), files_at = w32_u32(head + 16), folders = w32_u16(head + 26),
             files = w32_u16(head + 28), flags = w32_u16(head + 30), at = 36, folder_reserve = 0,
             data_reserve = 0;
    if (head[25] != 1 || head[24] > 3 || !folders || !files || (flags & 3) || files_at >= total)
        return; /* spanned cabinets (flags 1/2) carry no complete folder */
    if (flags & 4) {
        uint8_t reserve[4];
        if (io->read(io->ctx, path, 36, reserve, 4))
            return;
        at += 4 + w32_u16(reserve);
        folder_reserve = reserve[2];
        data_reserve = reserve[3];
    }
    uint32_t folder_bytes = folders * (8 + folder_reserve);
    uint8_t *table = io->alloc(io->ctx, folder_bytes);
    if (!table)
        return;
    uint32_t table_alloc = folder_bytes;
    if (io->read(io->ctx, path, at, table, folder_bytes)) {
        io->release(io->ctx, table, table_alloc);
        return;
    }
    /* The CFFILE table ends at the first CFDATA block of the first folder. */
    uint32_t first_data = total, file_bytes;
    for (uint32_t i = 0; i < folders; i++) {
        uint32_t start = w32_u32(table + i * (8 + folder_reserve));
        if (start > files_at && start < first_data)
            first_data = start;
    }
    file_bytes = first_data > files_at ? first_data - files_at : 0;
    if (file_bytes > 1u << 20)
        file_bytes = 1u << 20;
    uint8_t *list = io->alloc(io->ctx, file_bytes + 1);
    struct wanted *wanted = io->alloc(io->ctx, sizeof(*wanted) * MAX_WANTED);
    uint32_t found = 0;
    if (list && wanted && !io->read(io->ctx, path, files_at, list, file_bytes)) {
        uint32_t p = 0;
        for (uint32_t i = 0; i < files && p + 17 <= file_bytes && found < MAX_WANTED; i++) {
            uint32_t size = w32_u32(list + p), offset = w32_u32(list + p + 4), folder = w32_u16(list + p + 8);
            uint32_t n = p + 16;
            while (n < file_bytes && list[n])
                n++;
            if (n >= file_bytes)
                break;
            const char *name = (const char *)list + p + 16;
            if (folder < folders && size && size <= MAX_OUT && w32_dxredist_wanted(name) && n - (p + 16) < 64) {
                w32_copy_string(wanted[found].name, 64, name);
                for (char *c = wanted[found].name; *c; c++)
                    if (*c == '\\' || *c == '/')
                        io->note(io->ctx, name, "bad-cabinet", 0);
                wanted[found].folder = folder;
                wanted[found].offset = offset;
                wanted[found].bytes = size;
                found++;
            }
            p = n + 1;
        }
    }
    if (list)
        io->release(io->ctx, list, file_bytes + 1);
    for (uint32_t f = 0; wanted && f < folders && found; f++) {
        uint32_t end = 0, use = 0;
        for (uint32_t i = 0; i < found; i++)
            if (wanted[i].folder == f) {
                use++;
                if (wanted[i].offset + wanted[i].bytes < wanted[i].offset)
                    end = MAX_OUT + 1;
                else if (wanted[i].offset + wanted[i].bytes > end)
                    end = wanted[i].offset + wanted[i].bytes;
            }
        if (!use)
            continue;
        const uint8_t *rec = table + f * (8 + folder_reserve);
        uint32_t cab_start = w32_u32(rec), blocks = w32_u16(rec + 4), type = w32_u16(rec + 6) & 0xf,
                 window_bits = (w32_u16(rec + 6) >> 8) & 0x1f;
        int lzx = type == 3 && w32_dxredist_lzx && window_bits >= 15 && window_bits <= 21;
        if ((type > 1 && !lzx) || end > MAX_OUT) {
            for (uint32_t i = 0; i < found; i++)
                if (wanted[i].folder == f) {
                    result->failed++;
                    io->note(io->ctx, wanted[i].name, type > 1 && !lzx ? "unsupported-compression" : "bad-cabinet", 0);
                }
            continue;
        }
        uint32_t cap = end + 32768u;
        uint8_t *out = io->alloc(io->ctx, cap), *block = io->alloc(io->ctx, 8 + 255 + 65536);
        uint32_t done = 0, ok = out && block, lzx_len = 0, lzx_cap = 0;
        uint8_t *lzx_in = 0;
        if (lzx && ok) { /* the folder's payloads, concatenated: LZX frames are byte aligned at each block end */
            lzx_cap = total > cab_start ? total - cab_start : 0;
            if (lzx_cap > MAX_OUT) lzx_cap = MAX_OUT;
            lzx_in = io->alloc(io->ctx, lzx_cap ? lzx_cap : 1);
            ok = lzx_in != 0;
        }
        for (uint32_t b = 0; ok && b < blocks && done < end; b++) {
            uint32_t header = 8 + data_reserve;
            if (io->read(io->ctx, path, cab_start, block, header)) { ok = 0; break; }
            uint32_t csize = w32_u16(block + 4), usize = w32_u16(block + 6);
            if (cab_start + header + csize > total || usize > 32768u || usize > cap - done) { ok = 0; break; }
            if (io->read(io->ctx, path, cab_start + header, block + header, csize)) { ok = 0; break; }
            uint32_t declared = w32_u32(block);
            if (declared && cab_checksum(block + 4, 4, cab_checksum(block + header, csize, 0)) != declared) {
                ok = 0;
                break;
            }
            cab_start += header + csize;
            if (type == 0) {
                if (csize != usize) { ok = 0; break; }
                w32_copy(out + done, block + header, usize);
                done += usize;
            } else if (lzx) {
                if (csize > lzx_cap - lzx_len) { ok = 0; break; }
                w32_copy(lzx_in + lzx_len, block + header, csize);
                lzx_len += csize;
                done += usize;
            } else {
                uint32_t produced = done;
                if (csize < 2 || block[header] != 'C' || block[header + 1] != 'K' ||
                    w32_dxredist_inflate(block + header + 2, csize - 2, out, &produced, cap) ||
                    produced - done != usize) { ok = 0; break; }
                done = produced;
            }
        }
        if (lzx && ok && w32_dxredist_lzx(io, (int)window_bits, lzx_in, lzx_len, out, done))
            ok = 0;
        if (lzx_in) io->release(io->ctx, lzx_in, lzx_cap ? lzx_cap : 1);
        for (uint32_t i = 0; i < found; i++) {
            if (wanted[i].folder != f)
                continue;
            if (ok && done >= wanted[i].offset + wanted[i].bytes) {
                install_file(io, system, &wanted[i], out + wanted[i].offset, result);
            } else {
                result->failed++;
                io->note(io->ctx, wanted[i].name, "bad-cabinet", 0);
            }
        }
        if (out) io->release(io->ctx, out, cap);
        if (block) io->release(io->ctx, block, 8 + 255 + 65536);
    }
    if (wanted)
        io->release(io->ctx, wanted, sizeof(*wanted) * MAX_WANTED);
    io->release(io->ctx, table, table_alloc);
}
int w32_dxredist_install(const struct w32_dxr_io *io, const char *source, const char *system,
                         struct w32_dxr_result *result) {
    struct w32_dxr_result local;
    if (!result)
        result = &local;
    w32_fill(result, 0, sizeof(*result));
    char (*names)[64] = io->alloc(io->ctx, 64 * 128);
    if (!names)
        return 0;
    struct names list = {io, names, 0};
    if (!io->list(io->ctx, source, collect, &list)) {
        /* insertion sort: deterministic records */
        for (uint32_t i = 1; i < list.count; i++)
            for (uint32_t j = i; j && w32_stricmp(names[j - 1], names[j]) > 0; j--) {
                char swap[64];
                w32_copy(swap, names[j], 64);
                w32_copy(names[j], names[j - 1], 64);
                w32_copy(names[j - 1], swap, 64);
            }
        for (uint32_t i = 0; i < list.count; i++) {
            char path[MAX_PATH_BYTES];
            if (join(path, sizeof(path), source, names[i]))
                do_cabinet(io, path, system, result);
        }
    }
    io->release(io->ctx, names, 64 * 128);
    return (int)result->installed;
}
