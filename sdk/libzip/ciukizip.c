/* ciukizip.c -- CiukiOS glue over zlib 1.3.1 inflate and minizip unzip.c.
 * See ciukizip.h and UPSTREAM.md. Uses libc allocation, strings and errno;
 * no FILE. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "zlib.h"
#include "unzip.h"
#include "ciukizip.h"

#define READ_CHUNK        65536u

struct ciukizip {
    unzFile uf;
    ciukizip_source src;
    ciukizip_limits lim;
    uint64_t pos;               /* logical position (relative to base) */
    uint64_t base;              /* stub bytes hidden from minizip, see check_eocd */
    uint64_t comment_off;       /* absolute */
    uint64_t comment_len;
    uint64_t total;
    int io_err;
    int range_err;
    int have_cur;
};

/* ---- positional ioapi (zlib_filefunc64_def) -------------------------------- */

static uint64_t lsize(const ciukizip *z) { return z->src.size - z->base; }

static voidpf zopen(voidpf opaque, const void *name, int mode)
{
    ciukizip *z = (ciukizip *)opaque;
    (void)name;
    if ((mode & ZLIB_FILEFUNC_MODE_READWRITEFILTER) != ZLIB_FILEFUNC_MODE_READ)
        return NULL;
    z->pos = 0;
    return (voidpf)z;
}

static uLong zread(voidpf opaque, voidpf stream, void *buf, uLong size)
{
    ciukizip *z = (ciukizip *)opaque;
    uint64_t n;
    (void)stream;
    if (z->pos >= lsize(z)) {
        if (size) z->range_err = 1;
        return 0;
    }
    n = lsize(z) - z->pos;
    if (n > (uint64_t)size)
        n = size;
    else if (n < (uint64_t)size)
        z->range_err = 1;
    if (n == 0)
        return 0;
    if (z->src.read(z->src.ctx, z->base + z->pos, buf, (size_t)n) != 0) {
        z->io_err = 1;
        return 0;
    }
    z->pos += n;
    return (uLong)n;
}

static uLong zwrite(voidpf opaque, voidpf stream, const void *buf, uLong size)
{
    (void)opaque; (void)stream; (void)buf; (void)size;
    return 0;
}

static ZPOS64_T ztell(voidpf opaque, voidpf stream)
{
    (void)stream;
    return (ZPOS64_T)((ciukizip *)opaque)->pos;
}

static long zseek(voidpf opaque, voidpf stream, ZPOS64_T offset, int origin)
{
    ciukizip *z = (ciukizip *)opaque;
    int64_t base, delta = (int64_t)offset;
    (void)stream;
    switch (origin) {
    case ZLIB_FILEFUNC_SEEK_SET: base = 0; break;
    case ZLIB_FILEFUNC_SEEK_CUR: base = (int64_t)z->pos; break;
    case ZLIB_FILEFUNC_SEEK_END: base = (int64_t)lsize(z); break;
    default: return -1;
    }
    /* Validate before adding: ZIP64 offsets must not overflow signed seeks. */
    if (delta < -base || (delta >= 0 && (uint64_t)delta > lsize(z) - (uint64_t)base)) {
        z->range_err = 1;
        return -1;
    }
    z->pos = (uint64_t)(base + delta);
    return 0;
}

static int zclose(voidpf opaque, voidpf stream)
{
    (void)opaque; (void)stream;
    return 0;
}

static int zerror(voidpf opaque, voidpf stream)
{
    (void)stream;
    return ((ciukizip *)opaque)->io_err;
}

/* ---- open/close ----------------------------------------------------------- */

static int mem_read(void *ctx, uint64_t off, void *buf, size_t len)
{
    memcpy(buf, (const unsigned char *)ctx + off, len);
    return 0;
}

/* minizip reads a truncated end-of-central-directory record as zero fields
 * (unz64local_getShort/getLong turn a short read into UNZ_EOF, which equals UNZ_OK), so
 * an archive cut inside that record, or inside the archive comment, would open as a
 * bogus empty archive.  Check the record ourselves before handing over: the last
 * "PK\5\6" within the final 64 KiB + 22 bytes (the same one minizip selects) must be
 * complete and must have its whole comment.  Trailing bytes after the comment are
 * tolerated, as unzip and minizip do. */
static int check_eocd(ciukizip *z)
{
    uint64_t size = z->src.size, win = size < 22u + 0xFFFFu ? size : 22u + 0xFFFFu;
    unsigned char *b;
    size_t i;
    int rc = CIUKIZIP_E_FORMAT;

    if (size < 22)
        return CIUKIZIP_E_FORMAT;
    b = (unsigned char *)malloc((size_t)win);
    if (!b)
        return CIUKIZIP_E_NOMEM;
    if (z->src.read(z->src.ctx, size - win, b, (size_t)win) != 0) {
        free(b);
        return CIUKIZIP_E_IO;
    }
    for (i = (size_t)win - 22 + 1; i-- > 0;) {
        if (b[i] == 'P' && b[i + 1] == 'K' && b[i + 2] == 5 && b[i + 3] == 6) {
            size_t clen = (size_t)b[i + 20] | ((size_t)b[i + 21] << 8);
            uint64_t wbase = size - win;
            if (clen > (size_t)win - i - 22)
                break;
            rc = CIUKIZIP_OK;
            z->comment_off = wbase + i + 22;
            z->comment_len = clen;
            /* zip64 behind a prepended stub: minizip seeks to the zip64 end record at
             * the offset stored in its locator without applying the stub length (it
             * only does for the classic record).  When the locator offset is relative
             * to the zip data, hide the stub from minizip so every offset is right. */
            if (i >= 20 && b[i - 20] == 'P' && b[i - 19] == 'K' && b[i - 18] == 6 && b[i - 17] == 7) {
                uint64_t v = 0, loc = wbase + i - 20;
                size_t k;
                int j;
                for (j = 7; j >= 0; j--)
                    v = (v << 8) | b[i - 20 + 8 + j];
                for (k = (size_t)i - 20 - 56 + 1; i >= 20 + 56 && k-- > 0;) {
                    if (b[k] == 'P' && b[k + 1] == 'K' && b[k + 2] == 6 && b[k + 3] == 6) {
                        uint64_t rec = 0;
                        for (j = 7; j >= 0; j--)
                            rec = (rec << 8) | b[k + 4 + j];
                        if (wbase + k + 12 + rec == loc) {
                            if (wbase + k > v)
                                z->base = wbase + k - v;
                            break;
                        }
                    }
                }
            }
            break;
        }
    }
    free(b);
    return rc;
}

int ciukizip_open(ciukizip **out, const ciukizip_source *src, const ciukizip_limits *limits)
{
    ciukizip *z;
    zlib_filefunc64_def ff;
    unz_global_info64 gi;
    int rc;

    if (!out)
        return CIUKIZIP_E_PARAM;
    *out = NULL;
    if (!src || !src->read || src->size == 0 || src->size > (uint64_t)INT64_MAX)
        return src && src->read && src->size == 0 ? CIUKIZIP_E_FORMAT : CIUKIZIP_E_PARAM;
    z = (ciukizip *)calloc(1, sizeof(*z));
    if (!z)
        return CIUKIZIP_E_NOMEM;
    z->src = *src;
    if (limits)
        z->lim = *limits;

    rc = check_eocd(z);
    if (rc != CIUKIZIP_OK) {
        free(z);
        return rc;
    }

    memset(&ff, 0, sizeof(ff));
    ff.zopen64_file = zopen;
    ff.zread_file = zread;
    ff.zwrite_file = zwrite;
    ff.ztell64_file = ztell;
    ff.zseek64_file = zseek;
    ff.zclose_file = zclose;
    ff.zerror_file = zerror;
    ff.opaque = z;

    errno = 0;
    z->uf = unzOpen2_64("", &ff);
    if (!z->uf) {
        int e = z->io_err ? CIUKIZIP_E_IO : errno == ENOMEM ? CIUKIZIP_E_NOMEM : CIUKIZIP_E_FORMAT;
        free(z);
        return e;
    }
    if (unzGetGlobalInfo64(z->uf, &gi) != UNZ_OK) {
        ciukizip_close(z);
        return CIUKIZIP_E_FORMAT;
    }
    if (z->lim.max_entries && gi.number_entry > z->lim.max_entries) {
        ciukizip_close(z);
        return CIUKIZIP_E_LIMIT;
    }
    *out = z;
    return CIUKIZIP_OK;
}

int ciukizip_open_mem(ciukizip **out, const void *data, size_t len, const ciukizip_limits *limits)
{
    ciukizip_source s;
    if (out)
        *out = NULL;
    if (!data && len)
        return CIUKIZIP_E_PARAM;
    s.read = mem_read;
    s.ctx = (void *)data;
    s.size = len;
    return ciukizip_open(out, &s, limits);
}

void ciukizip_close(ciukizip *z)
{
    if (!z)
        return;
    if (z->uf)
        unzClose(z->uf);
    free(z);
}

int ciukizip_entry_count(ciukizip *z, uint64_t *count)
{
    unz_global_info64 gi;
    if (!z || !count)
        return CIUKIZIP_E_PARAM;
    if (unzGetGlobalInfo64(z->uf, &gi) != UNZ_OK)
        return CIUKIZIP_E_FORMAT;
    *count = gi.number_entry;
    return CIUKIZIP_OK;
}

int ciukizip_comment(ciukizip *z, char *buf, size_t cap, size_t *len)
{
    size_t n;
    if (!z)
        return CIUKIZIP_E_PARAM;
    /* read straight from the end record: minizip reports no comment for zip64 archives */
    if (len)
        *len = (size_t)z->comment_len;
    if (!buf || cap == 0)
        return CIUKIZIP_OK;
    n = (size_t)z->comment_len;
    if (n > cap - 1)
        n = cap - 1;
    if (n && z->src.read(z->src.ctx, z->comment_off, buf, n) != 0) {
        buf[0] = 0;
        return CIUKIZIP_E_IO;
    }
    buf[n] = 0;
    return CIUKIZIP_OK;
}

/* ---- names ---------------------------------------------------------------- */

static int is_sep(char c) { return c == '/' || c == '\\'; }

static char upc(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }

static int is_device_name(const char *s, size_t n)
{
    /* base name before the first '.', trailing spaces ignored */
    size_t b = 0;
    while (b < n && s[b] != '.')
        b++;
    while (b > 0 && s[b - 1] == ' ')
        b--;
    if (b == 3) {
        char a = upc(s[0]), c = upc(s[1]), d = upc(s[2]);
        if ((a == 'C' && c == 'O' && d == 'N') || (a == 'P' && c == 'R' && d == 'N') ||
            (a == 'A' && c == 'U' && d == 'X') || (a == 'N' && c == 'U' && d == 'L'))
            return 1;
    }
    if (b == 4 && s[3] >= '1' && s[3] <= '9') {
        char a = upc(s[0]), c = upc(s[1]), d = upc(s[2]);
        if ((a == 'C' && c == 'O' && d == 'M') || (a == 'L' && c == 'P' && d == 'T'))
            return 1;
    }
    return 0;
}

int ciukizip_safe_name(const char *name)
{
    size_t i = 0, start = 0, len;
    if (!name || !name[0])
        return 0;
    len = strlen(name);
    if (len > CIUKIZIP_NAME_MAX || is_sep(name[0]))
        return 0;
    for (;; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c == 0 || is_sep((char)c)) {
            size_t n = i - start, t = n, k;
            const char *s = name + start;
            while (t > 0 && s[t - 1] == ' ')
                t--;
            if (t >= 2) {
                for (k = 0; k < t && s[k] == '.'; k++) {}
                if (k == t)
                    return 0;       /* "..", "...", ".. " */
            }
            if (n && is_device_name(s, n))
                return 0;
            if (c == 0)
                break;
            start = i + 1;
            continue;
        }
        if (c < 0x20 || c == 0x7f || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|')
            return 0;
    }
    return 1;
}

/* ---- entries -------------------------------------------------------------- */

static int map_unz(ciukizip *z, int rc)
{
    if (rc == UNZ_OK)
        return CIUKIZIP_OK;
    if (z->io_err)
        return CIUKIZIP_E_IO;
    if (rc == Z_MEM_ERROR || (rc == UNZ_INTERNALERROR && !z->range_err))
        return CIUKIZIP_E_NOMEM;
    if (rc == UNZ_END_OF_LIST_OF_FILE)
        return CIUKIZIP_E_END;
    if (rc == UNZ_CRCERROR)
        return CIUKIZIP_E_CRC;
    return CIUKIZIP_E_FORMAT;
}

static int describe(ciukizip *z, ciukizip_entry *e)
{
    unz_file_info64 fi;
    int rc;
    size_t nl;

    memset(e, 0, sizeof(*e));
    rc = unzGetCurrentFileInfo64(z->uf, &fi, NULL, 0, NULL, 0, NULL, 0);
    if (rc != UNZ_OK)
        return map_unz(z, rc);
    e->compressed_size = fi.compressed_size;
    e->uncompressed_size = fi.uncompressed_size;
    e->crc32 = (uint32_t)fi.crc;
    e->method = (uint16_t)fi.compression_method;
    e->flags = (uint16_t)fi.flag;
    e->external_attr = (uint32_t)fi.external_fa;
    e->dos_date = (uint32_t)fi.dosDate;
    e->year = fi.tmu_date.tm_year;
    e->mon = fi.tmu_date.tm_mon + 1;
    e->mday = fi.tmu_date.tm_mday;
    e->hour = fi.tmu_date.tm_hour;
    e->min = fi.tmu_date.tm_min;
    e->sec = fi.tmu_date.tm_sec;
    e->encrypted = (fi.flag & 1) != 0;
    if (fi.size_filename > CIUKIZIP_NAME_MAX)
        return CIUKIZIP_E_LIMIT;
    rc = unzGetCurrentFileInfo64(z->uf, NULL, e->name, CIUKIZIP_NAME_MAX + 1, NULL, 0, NULL, 0);
    if (rc != UNZ_OK)
        return map_unz(z, rc);
    e->name[fi.size_filename] = 0;
    nl = strlen(e->name);
    e->name_safe = (nl == fi.size_filename) && ciukizip_safe_name(e->name);
    e->is_dir = nl > 0 && is_sep(e->name[nl - 1]);
    if (!e->name_safe && !z->lim.allow_unsafe_names)
        return CIUKIZIP_E_UNSAFE_NAME;
    return CIUKIZIP_OK;
}

/* ---- exact modification time from the extra fields ------------------------ */

/* APPNOTE.TXT 4.5.2 (header id, data size, data) and 4.5.5 (NTFS 0x000a);
 * Info-ZIP's proginfo/extrafld.txt (extended timestamp 0x5455: flags byte,
 * bit 0 = modification time follows as a 32-bit UTC count). A field whose
 * size runs past the block, or a known field too short for its content, makes
 * the whole block untrusted: the caller then keeps the DOS time. */
static uint32_t ef16(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t ef32(const unsigned char *p) { return ef16(p) | ef16(p + 2) << 16; }
/* Info-ZIP UnZip 6.0 ef_scan_for_izux() (process.c), as WIN32 close_outfile()/getNTfiletime()
 * (win32/win32.c) use it: only the Unix-time blocks give the time, scanned block by block.
 * 0x5455 (UT) wins; 0x5855 (UX) and 0x000d (PKWARE Unix, same layout) count only when no
 * UT/Ux/ux block came before them; a later UT block discards an earlier UX time (even when
 * it carries no mtime); the last block of a kind wins; a block running past the field ends
 * the scan but keeps what was found; a time with bit 31 set is trusted only when the DOS
 * time is 2038-01-18 or later (DOSTIME_2038_01_18, 64-bit time_t: read as unsigned) and
 * otherwise the block is ignored.  The NTFS field 0x000a (EF_PKW32) is never read by UnZip
 * 6.0 (extract.c/zipinfo.c/win32.c only name it), so the DOS time applies to it. */
#define EF_DOSTIME_2038_01_18 UINT32_C(0x74320000)
/* Where UnZip reads it: extract.c (extract_or_test_entrylist) frees the central extra field it
 * kept for the listing and reads the LOCAL header's extra field again (do_string EXTRA_FIELD,
 * fileio.c) before extraction; win32.c getNTfiletime()/close_outfile() scan that local field
 * with G.lrec.extra_field_length and the LOCAL header's DOS date/time (G.lrec.last_mod_dos_datetime).
 * UnZip never falls back to the central field; when the local header cannot be read it does not
 * extract the entry at all.  Same here: the local header is read through minizip's own opened
 * entry (unzOpenCurrentFile checks its signature, method, CRC and sizes against the central
 * record); if that fails nothing is found and the caller uses the DOS time. */
int ciukizip_entry_mtime(ciukizip *z, int64_t *seconds, int *found, uint32_t *local_dos)
{
    unsigned char *extra = NULL, hdr[4];
    size_t n, at = 0;
    int have = 0, have_new = 0, rc, opened = 0, err = CIUKIZIP_OK;
    int64_t mtime = 0;
    uint32_t dos;
    unz_file_info64 fi;
    uint64_t data_pos, hdr_pos;
    int sz;

    if (!z || !seconds || !found)
        return CIUKIZIP_E_PARAM;
    *found = 0;
    *seconds = 0;
    if (local_dos)
        *local_dos = 0;
    if (!z->have_cur)
        return CIUKIZIP_E_END;
    rc = unzGetCurrentFileInfo64(z->uf, &fi, NULL, 0, NULL, 0, NULL, 0);
    if (rc != UNZ_OK)
        return map_unz(z, rc);
    if (unzOpenCurrentFile(z->uf) != UNZ_OK)
        return CIUKIZIP_OK;                              /* local header unreadable: DOS time */
    opened = 1;
    sz = unzGetLocalExtrafield(z->uf, NULL, 0);
    data_pos = (uint64_t)unzGetCurrentFileZStreamPos64(z->uf);
    if (sz < 0 || data_pos < 30u + fi.size_filename + (uint64_t)sz)
        goto done;
    n = (size_t)sz;
    hdr_pos = data_pos - 30u - fi.size_filename - n;     /* start of the local header (logical) */
    if (z->src.read(z->src.ctx, z->base + hdr_pos + 10, hdr, 4) != 0)
        { z->io_err = 1; goto done; }
    dos = ef32(hdr);
    if (local_dos)
        *local_dos = dos;
    if (n < 4)
        goto done;
    extra = (unsigned char *)malloc(n);
    if (!extra) { err = CIUKIZIP_E_NOMEM; goto done; }
    if (unzGetLocalExtrafield(z->uf, extra, (unsigned)n) != (int)n)
        goto done;
    while (n - at >= 4) {
        uint32_t id = ef16(extra + at), size = ef16(extra + at + 2), t;
        const unsigned char *d = extra + at + 4;
        if (size > n - at - 4)
            break;                                       /* inconsistent block: keep what was found */
        switch (id) {
        case 0x5455:                                     /* EF_TIME, local form: flags, mtime, atime, ctime */
            have = 0; have_new = 1;
            if (size >= 1 && (d[0] & 1)) {
                if (size >= 5) {
                    t = ef32(d + 1);
                    if (!((t & UINT32_C(0x80000000)) && dos < EF_DOSTIME_2038_01_18)) { mtime = (int64_t)t; have = 1; }
                }                                        /* else truncated: no mtime */
            }
            break;
        case 0x5855: case 0x000d:                        /* EF_IZUNIX, EF_PKUNIX: atime, mtime, ... */
            if (size >= 8 && have_new <= 0) {
                t = ef32(d + 4);
                have = !((t & UINT32_C(0x80000000)) && dos < EF_DOSTIME_2038_01_18);
                if (have) mtime = (int64_t)t;
            }
            break;
        case 0x7855:                                     /* EF_IZUNIX2 */
            if (have_new == 0) have_new = 1;
            break;
        case 0x7875:                                     /* EF_IZUNIX3 */
            have_new = 2;
            break;
        default:
            break;
        }
        at += 4 + size;
    }
    if (have) { *seconds = mtime; *found = 1; }
done:
    free(extra);
    if (opened) unzCloseCurrentFile(z->uf);
    return err;
}

int ciukizip_first(ciukizip *z, ciukizip_entry *e)
{
    unz_global_info64 gi;
    int rc;
    if (!z || !e)
        return CIUKIZIP_E_PARAM;
    z->have_cur = 0;
    memset(e, 0, sizeof(*e));
    if (unzGetGlobalInfo64(z->uf, &gi) != UNZ_OK)
        return CIUKIZIP_E_FORMAT;
    if (gi.number_entry == 0)
        return CIUKIZIP_E_END;      /* empty archive: no central header to read */
    rc = unzGoToFirstFile(z->uf);
    if (rc != UNZ_OK)
        return map_unz(z, rc);
    z->have_cur = 1;
    return describe(z, e);
}

int ciukizip_next(ciukizip *z, ciukizip_entry *e)
{
    int rc;
    if (!z || !e)
        return CIUKIZIP_E_PARAM;
    if (!z->have_cur)
        return CIUKIZIP_E_END;
    rc = unzGoToNextFile(z->uf);
    if (rc != UNZ_OK) {
        memset(e, 0, sizeof(*e));
        if (rc == UNZ_END_OF_LIST_OF_FILE)
            z->have_cur = 0;
        return map_unz(z, rc);
    }
    return describe(z, e);
}

static int names_equal(const char *a, const char *b, int cs)
{
    for (;; a++, b++) {
        char x = *a, y = *b;
        if (!cs) { x = upc(x); y = upc(y); }
        if (x != y)
            return 0;
        if (!x)
            return 1;
    }
}

int ciukizip_locate(ciukizip *z, const char *name, int case_sensitive, ciukizip_entry *e)
{
    ciukizip_entry tmp;
    unz_global_info64 gi;
    unz64_file_pos saved;
    int had = z ? z->have_cur : 0, rc, found = 0;

    if (!z || !name || !e)
        return CIUKIZIP_E_PARAM;
    if (strlen(name) > CIUKIZIP_NAME_MAX)
        return CIUKIZIP_E_NOTFOUND;
    if (had && unzGetFilePos64(z->uf, &saved) != UNZ_OK)
        had = 0;
    memset(&tmp, 0, sizeof(tmp));
    if (unzGetGlobalInfo64(z->uf, &gi) != UNZ_OK)
        return CIUKIZIP_E_FORMAT;
    rc = gi.number_entry ? unzGoToFirstFile(z->uf) : UNZ_END_OF_LIST_OF_FILE;
    while (rc == UNZ_OK) {
        int d = describe(z, &tmp);
        if ((d == CIUKIZIP_OK || d == CIUKIZIP_E_UNSAFE_NAME) &&
            names_equal(tmp.name, name, case_sensitive)) {
            found = 1;
            break;
        }
        if (d == CIUKIZIP_E_IO)
            return d;
        rc = unzGoToNextFile(z->uf);
    }
    if (!found) {
        if (had)
            (void)unzGoToFilePos64(z->uf, &saved);
        else
            z->have_cur = 0;
        memset(e, 0, sizeof(*e));
        return z->io_err ? CIUKIZIP_E_IO :
               (rc == UNZ_END_OF_LIST_OF_FILE ? CIUKIZIP_E_NOTFOUND : CIUKIZIP_E_FORMAT);
    }
    z->have_cur = 1;
    *e = tmp;
    return (!tmp.name_safe && !z->lim.allow_unsafe_names) ? CIUKIZIP_E_UNSAFE_NAME : CIUKIZIP_OK;
}

/* ---- extraction ----------------------------------------------------------- */

static int extract(ciukizip *z, const char *password, void *buf, size_t cap,
                   int (*write)(void *, const void *, size_t), void *ctx, uint64_t *out_len)
{
    ciukizip_entry e;
    unsigned char *dst = (unsigned char *)buf;
    uint64_t us, cs, off = 0;
    int rc, method = 0, err = CIUKIZIP_OK, enc;
    uLong crc = crc32(0L, Z_NULL, 0);

    if (out_len)
        *out_len = 0;
    if (!z || !z->have_cur || (!write && !buf && cap))
        return CIUKIZIP_E_PARAM;

    rc = describe(z, &e);
    if (rc != CIUKIZIP_OK)
        return rc;

    if (e.method != 0 && e.method != 8)
        return (e.method >= 1 && e.method <= 6) ? CIUKIZIP_E_LEGACY_METHOD : CIUKIZIP_E_METHOD;
    if (e.flags & (0x0040 | 0x2000))        /* strong encryption, masked headers */
        return CIUKIZIP_E_METHOD;
    enc = e.encrypted;
    if (enc && !password)
        return CIUKIZIP_E_ENCRYPTED;

    us = e.uncompressed_size;
    cs = e.compressed_size;
    if (cs > z->src.size)
        return CIUKIZIP_E_FORMAT;
    if ((z->lim.max_entry_size && us > z->lim.max_entry_size) || (!write && us > (uint64_t)cap))
        return CIUKIZIP_E_TOOBIG;
    if (z->lim.max_total_size && us > z->lim.max_total_size - z->total)
        return CIUKIZIP_E_TOOBIG;
    if (z->lim.max_ratio && e.method == 8 && us > 0 && (us - 1) / z->lim.max_ratio >= cs)
        return CIUKIZIP_E_BOMB;

    if (write) {
        dst = malloc(READ_CHUNK);
        if (!dst) return CIUKIZIP_E_NOMEM;
    }
    z->range_err = 0;
    rc = unzOpenCurrentFile3(z->uf, &method, NULL, 0, enc ? password : NULL);
    if (rc != UNZ_OK) {
        if (write) free(dst);
        return map_unz(z, rc);
    }

    while (off < us) {
        uint64_t chunk = us - off;
        int n;
        if (chunk > READ_CHUNK)
            chunk = READ_CHUNK;
        unsigned char *bytes = write ? dst : dst + (size_t)off;
        n = unzReadCurrentFile(z->uf, bytes, (unsigned)chunk);
        if (n < 0) {
            err = z->io_err ? CIUKIZIP_E_IO : n == Z_MEM_ERROR ? CIUKIZIP_E_NOMEM :
                  (enc ? CIUKIZIP_E_BADPASSWORD : CIUKIZIP_E_FORMAT);
            break;
        }
        if (n == 0) {
            err = enc ? CIUKIZIP_E_BADPASSWORD : CIUKIZIP_E_FORMAT;  /* short stream */
            break;
        }
        crc = crc32_z(crc, bytes, (z_size_t)n);
        if (write && write(ctx, bytes, (size_t)n)) {
            err = CIUKIZIP_E_IO;
            break;
        }
        off += (uint64_t)n;
    }
    rc = unzCloseCurrentFile(z->uf);
    if (write) free(dst);
    if (err != CIUKIZIP_OK)
        return err;
    if ((uint32_t)crc != e.crc32 || rc == UNZ_CRCERROR)
        return enc ? CIUKIZIP_E_BADPASSWORD : CIUKIZIP_E_CRC;
    if (z->lim.max_total_size) z->total += us;
    if (out_len)
        *out_len = us;
    return CIUKIZIP_OK;
}

int ciukizip_extract(ciukizip *z, const char *password, void *buf, size_t cap, size_t *out_len)
{
    uint64_t size = 0;
    int rc = extract(z, password, buf, cap, NULL, NULL, &size);
    if (out_len) *out_len = (size_t)size;
    return rc;
}

int ciukizip_extract_stream(ciukizip *z, const char *password,
                           int (*write)(void *, const void *, size_t), void *ctx, uint64_t *out_len)
{
    if (out_len) *out_len = 0;
    if (!write) return CIUKIZIP_E_PARAM;
    return extract(z, password, NULL, 0, write, ctx, out_len);
}

const char *ciukizip_strerror(int code)
{
    switch (code) {
    case CIUKIZIP_OK: return "ok";
    case CIUKIZIP_E_PARAM: return "bad argument or state";
    case CIUKIZIP_E_IO: return "read or write error";
    case CIUKIZIP_E_FORMAT: return "not a valid zip archive";
    case CIUKIZIP_E_NOTFOUND: return "entry not found";
    case CIUKIZIP_E_END: return "end of entries";
    case CIUKIZIP_E_NOMEM: return "out of memory";
    case CIUKIZIP_E_LIMIT: return "entry count or name length over the limit";
    case CIUKIZIP_E_TOOBIG: return "size over the limit or buffer too small";
    case CIUKIZIP_E_BOMB: return "expansion ratio over the limit";
    case CIUKIZIP_E_CRC: return "CRC-32 mismatch";
    case CIUKIZIP_E_ENCRYPTED: return "entry is encrypted, password required";
    case CIUKIZIP_E_BADPASSWORD: return "wrong password";
    case CIUKIZIP_E_LEGACY_METHOD: return "legacy method (shrink/reduce/implode) not supported";
    case CIUKIZIP_E_METHOD: return "unsupported compression method or encryption";
    case CIUKIZIP_E_UNSAFE_NAME: return "unsafe entry name";
    default: return "unknown error";
    }
}
