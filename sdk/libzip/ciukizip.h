/* ciukizip.h -- ZIP reader for CiukiOS installers.
 *
 * CiukiOS glue over the unmodified-but-for-one-hunk minizip unzip.c and zlib 1.3.1
 * inflate (see UPSTREAM.md).  No stdio FILE use: the archive is read through a
 * caller-supplied positional read callback or a memory buffer.
 * Installed as <ciukizip.h>; link native programs with ciuki-cc ... -lzip.
 *
 * Supported: stored (0) and deflate (8), zip64, data descriptors (bit 3), archives
 * with a prepended stub (self-extracting .exe), empty archives, archive comment,
 * traditional PKWARE (ZipCrypto) encryption when a password is given.
 * Refused with a distinct error: shrink/reduce/implode (1-6, CIUKIZIP_E_LEGACY_METHOD),
 * deflate64/bzip2/lzma/AES and every other method (CIUKIZIP_E_METHOD).
 */
#ifndef CIUKIZIP_H
#define CIUKIZIP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    CIUKIZIP_OK = 0,
    CIUKIZIP_E_PARAM = -1,         /* bad argument / wrong state */
    CIUKIZIP_E_IO = -2,            /* a read or write callback failed */
    CIUKIZIP_E_FORMAT = -3,        /* not a zip, damaged or inconsistent */
    CIUKIZIP_E_NOTFOUND = -4,      /* locate: no such entry */
    CIUKIZIP_E_END = -5,           /* enumeration finished */
    CIUKIZIP_E_NOMEM = -6,
    CIUKIZIP_E_LIMIT = -7,         /* entry count or name length over the limit */
    CIUKIZIP_E_TOOBIG = -8,        /* entry/total size over the limit, or buffer too small */
    CIUKIZIP_E_BOMB = -9,          /* expansion ratio over the limit */
    CIUKIZIP_E_CRC = -10,          /* CRC-32 mismatch */
    CIUKIZIP_E_ENCRYPTED = -11,    /* entry is encrypted and no password was given */
    CIUKIZIP_E_BADPASSWORD = -12,  /* wrong password (data fails to decode / CRC) */
    CIUKIZIP_E_LEGACY_METHOD = -13,/* methods 1..6 (shrink, reduce, implode) */
    CIUKIZIP_E_METHOD = -14,       /* any other unsupported method or encryption scheme */
    CIUKIZIP_E_UNSAFE_NAME = -15   /* name fails ciukizip_safe_name() */
};

#define CIUKIZIP_NAME_MAX 1024

typedef struct ciukizip_limits {
    uint32_t max_entries;       /* central directory entries; 0 = no caller budget */
    uint64_t max_entry_size;    /* uncompressed bytes of one entry; 0 = no caller budget */
    uint64_t max_total_size;    /* sum of bytes extracted through one handle; 0 = no caller budget */
    uint32_t max_ratio;         /* uncompressed/compressed bound, 0 = no caller budget */
    int allow_unsafe_names;     /* 0 (default): unsafe names are refused everywhere */
} ciukizip_limits;

typedef struct ciukizip_source {
    /* Read exactly len bytes at offset; return 0 on success, nonzero on failure.
       The library never asks for bytes at or beyond size. */
    int (*read)(void *ctx, uint64_t offset, void *buf, size_t len);
    void *ctx;
    uint64_t size;              /* total size of the archive (including any stub) */
} ciukizip_source;

typedef struct ciukizip_entry {
    char name[CIUKIZIP_NAME_MAX + 1];
    uint64_t compressed_size;
    uint64_t uncompressed_size;
    uint32_t crc32;
    uint16_t method;            /* 0 stored, 8 deflate, others are refused at extract */
    uint16_t flags;             /* general purpose bit flag (bit 0 encrypted, bit 3 descriptor) */
    uint32_t external_attr;
    uint32_t dos_date;          /* MS-DOS date<<16 | time as stored */
    int year;
    int mon; /* decoded; mon is 1..12 */
    int mday;
    int hour;
    int min;
    int sec;
    int is_dir;
    int encrypted;
    int name_safe;              /* result of ciukizip_safe_name(name) */
} ciukizip_entry;

typedef struct ciukizip ciukizip;

/* limits may be NULL (no caller budgets; name safety remains enabled).  The archive buffer/callback must outlive the handle. */
int ciukizip_open_mem(ciukizip **out, const void *data, size_t len, const ciukizip_limits *limits);
int ciukizip_open(ciukizip **out, const ciukizip_source *src, const ciukizip_limits *limits);
void ciukizip_close(ciukizip *z);

int ciukizip_entry_count(ciukizip *z, uint64_t *count);
/* Archive comment, truncated to cap-1 and always NUL terminated; *len gets the full size. */
int ciukizip_comment(ciukizip *z, char *buf, size_t cap, size_t *len);

/* Enumeration: make an entry current and describe it.  CIUKIZIP_E_END after the last.
   An entry that is refused (name too long, unsafe name) returns the error but the
   position still advances, so callers may skip it and call ciukizip_next again. */
int ciukizip_first(ciukizip *z, ciukizip_entry *e);
int ciukizip_next(ciukizip *z, ciukizip_entry *e);
/* fx-extractprogress: the modification time of the current entry from its extra fields,
   with exactly the precedence of Info-ZIP UnZip 6.0 (process.c ef_scan_for_izux, used by
   win32/win32.c): the extended timestamp 0x5455, else the Unix blocks 0x5855/0x000d when
   no 0x5455/0x7855/0x7875 precedes them.  Read from the entry's LOCAL header (extra field and DOS
   time), as UnZip's close_outfile does, never from the central record.  The NTFS field 0x000a is not read (UnZip 6.0 does not).
   *found is 1 and *seconds the Unix UTC time (0 is a valid "found" value), or *found is 0:
   the caller uses the DOS date and time.  *local_dos (may be NULL) is the LOCAL header's DOS
   date/time (date<<16 | time, 0 when the local header is unreadable), the one UnZip converts
   (dos_to_unix_time(G.lrec.last_mod_dos_datetime)) when no extra field gives a time. */
int ciukizip_entry_mtime(ciukizip *z, int64_t *seconds, int *found, uint32_t *local_dos);
/* Locate by name (full length, any length <= CIUKIZIP_NAME_MAX); becomes current. */
int ciukizip_locate(ciukizip *z, const char *name, int case_sensitive, ciukizip_entry *e);

/* Extract the current entry into buf (cap bytes); *out_len gets the size.  Checks the
   method, optional caller budgets, stream/size consistency and CRC-32.
   password may be NULL. */
int ciukizip_extract(ciukizip *z, const char *password, void *buf, size_t cap, size_t *out_len);

/* Stream the current entry in bounded chunks, without allocating its expanded size.
   write returns 0 after consuming the whole chunk, nonzero to abort with E_IO.
   A callback may receive bytes before a later CRC/decode failure; the caller must
   discard partial output on any error. *out_len is set only on success.
   No callbacks for an empty entry. Same password/method/safety checks as extract. */
int ciukizip_extract_stream(ciukizip *z, const char *password,
                           int (*write)(void *, const void *, size_t), void *ctx, uint64_t *out_len);

/* 1 when the name is safe to map under an extraction root, 0 otherwise: rejects empty,
   absolute (leading / or \), drive letters or any ':', "..", components made only of
   dots (Windows 9x treats "..." as a parent), control characters, * ? " < > |, DOS
   device names (CON, PRN, AUX, NUL, COM1-9, LPT1-9, with or without extension),
   and names over CIUKIZIP_NAME_MAX. Both / and \ separate components. */
int ciukizip_safe_name(const char *name);

const char *ciukizip_strerror(int code);

#ifdef __cplusplus
}
#endif
#endif
