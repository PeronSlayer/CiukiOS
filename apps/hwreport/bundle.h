/* SPDX-License-Identifier: MIT
 * fx-testerlogs: "Collect logs for CiukiOS", one ZIP a beta tester sends us.
 *
 * Three layers, all host-testable and shared by the desktop program
 * (hwreport --collect), Safe Mode (the same program) and the Setup CD
 * Rescue page (apps/setup/rescue.c, reading the installed disk):
 *  - hr_zip_*: a sequential PKWARE ZIP writer (APPNOTE 6.3.10 4.3.7 local
 *    header, 4.3.12 central directory, 4.3.16 end record; method 0 stored or
 *    8 deflated with the repository's stb DEFLATE, no data descriptors, no
 *    ZIP64). Each entry is compressed whole before its header is written, so
 *    the sink only appends: a file, a growing buffer, a USB-only host call.
 *  - hr_scrub_*: the privacy filter. Round 4: an allow-list by schema
 *    (log_schema.inc, generated from the record format strings by
 *    scripts/gen_log_schema.py): a record keeps its tag, the fixed message
 *    texts of its format strings and the values of its declared keys that
 *    fit their class; everything else is replaced.
 *  - hr_bundle_*: the plan (what exists, its size, which boots are kept)
 *    and the writer (manifest, summary, each entry filtered and compressed,
 *    progress, every unreadable part recorded and the rest still written).
 * docs/validation/fx-testerlogs.md has the sources and the decisions. */
#ifndef CIUKI_HWREPORT_BUNDLE_H
#define CIUKI_HWREPORT_BUNDLE_H
#include "report.h"
#include <stdint.h>
#include <stddef.h>

/* ---- ZIP writer (archive.c) ---- */
#define HR_ZIP_ENTRIES 96u
#define HR_ZIP_NAME 48u
#define HR_ZIP_ENTRY_MAX (16u * 1024u * 1024u) /* one entry, uncompressed */
struct hr_zip_sink {
    void *ctx;
    int (*write)(void *, const void *, size_t); /* 0 or negative errno; all bytes or an error */
};
struct hr_zip_entry {
    char name[HR_ZIP_NAME];
    uint32_t crc, compressed, size, offset;
    uint16_t method;
};
struct hr_zip {
    const struct hr_zip_sink *sink;
    uint16_t date, time; /* MS-DOS date/time of every entry */
    uint32_t offset;     /* bytes written so far */
    unsigned count;
    int error;           /* first sink/limit error; every later call returns it */
    struct hr_zip_entry entries[HR_ZIP_ENTRIES];
};
uint32_t hr_crc32_update(uint32_t crc, const void *data, size_t n); /* standard CRC-32, crc 0 to start */
void hr_dos_time(int64_t unix_seconds, uint16_t *date, uint16_t *time); /* UTC; before 1980 -> 1980-01-01 */
void hr_zip_begin(struct hr_zip *, const struct hr_zip_sink *, int64_t unix_seconds);
/* Names: ASCII, at most HR_ZIP_NAME-1 bytes, '/' separated, no '..', no
 * leading '/'. *stored_bytes (optional) receives the compressed size. */
int hr_zip_add(struct hr_zip *, const char *name, const void *data, size_t n, uint32_t *stored_bytes);
int hr_zip_end(struct hr_zip *);

/* ---- Privacy filter (scrub.c) ----
 * Round 4 (review-testerlogs-3, lead directive): the schema of every record
 * tag, tool word ("sectest", "CIUKI_TEST") and of the untagged lines of the
 * collected files declares its fixed message texts, its keys and each key's
 * value class (number, enum of literals, hardware string, path under the
 * program/system roots, program/module/shortcut or symbol without provenance
 * (round 5; personal identities and paths still removed), version, size or
 * duration, bus id, a CiukiOS code literal). A value outside its class is
 * replaced, an unknown key is "<key>=<value>", an unknown tag keeps only
 * "[tag] <N fields>", prose that is no fixed text is <text>, and what a
 * program printed is <program output, N bytes>. */
#define HR_ID_WORDS 64u
#define HR_ID_LEN 64u
#define HR_ID_HARDWARE 16u
/* Installed-program inventory retained from round 3. Round 5 keeps
 * diagnostic names regardless of this inventory. */
#define HR_ID_PROGRAMS 2048u
#define HR_PROGRAM_LEN 32u
enum { HR_ID_USER, HR_ID_COMPUTER, HR_ID_NETWORK, HR_ID_KINDS };
struct hr_identity {
    unsigned count;
    struct { uint8_t kind, length; char text[HR_ID_LEN]; } words[HR_ID_WORDS];
    /* Hardware identity strings of this computer (SMBIOS vendor/product,
     * BIOS, CPU, display adapter): a "Label: value" line whose whole value
     * is one of them is kept even when a known name equals it. */
    unsigned hardware_count;
    struct { uint8_t length; char text[HR_ID_LEN]; } hardware[HR_ID_HARDWARE];
    /* Base names of the program and module files found under the program
     * and system roots or listed in the installed-programs ledger (see
     * hr_identity_program); program_overflow: some were not recorded. */
    unsigned program_count, program_overflow;
    char programs[HR_ID_PROGRAMS][HR_PROGRAM_LEN];
};
/* Adds a known personal string (a user or profile name, the computer name,
 * a workgroup, share or network name). Empty strings, generic names
 * (Default, Public, All Users, ...) and duplicates are ignored (0). Round 4
 * (review 3, P1-6): every name of length >= 1 is kept, a digit included. */
int hr_identity_add(struct hr_identity *, unsigned kind, const char *text);
/* Adds a hardware identity string (see above); empty or duplicate: 0. */
int hr_identity_protect(struct hr_identity *, const char *text);
/* Round 3 (P2-6): protects the hardware values of a Hardware Report
 * (CIUKIREP.TXT, report.c) generated on this computer: the "Vendor:" and
 * "Brand:" lines of its [CPU] section and the vendor, product and BIOS
 * lines of its [SMBIOS] section, in English or Italian. */
int hr_identity_protect_report(struct hr_identity *, const char *text, size_t n);
/* Round 3 (P1-2): a program or module file whose provenance is known (its
 * path lies under the program or system roots, or the installed-programs
 * ledger lists it). Takes a path or a base name; keeps the base name. Names
 * that are not program files (hr_program_file), empty, too long or already
 * known are ignored (0); a full table sets program_overflow (-ENOSPC). */
int hr_identity_program(struct hr_identity *, const char *path_or_name);
/* Round 4: an Uninstall entry's DisplayIcon or UninstallString value (a path
 * with an icon index or arguments, quoted or not): adds the executable's
 * base name as hr_identity_program does; 0 when it names no program file. */
int hr_identity_program_command(struct hr_identity *, const char *value);
/* Round 4: one of CiukiOS's own fixed file names (BOOT.LOG, BOOT.Lnn,
 * BOOTn.LOG, CIUKILOG.ZIP, CIUKILnn.ZIP, CIUKxxxx.TMP, CRASHn.TXT, ...):
 * kept wherever a file name is a value. */
int hr_own_file_name(const char *name, size_t n);
/* A file name a program or module can have: an executable or module
 * extension (exe com bat pif scr cmd dll drv sys vxd ocx cpl acm ax tlb 386
 * nls), or none (native CiukiOS programs). */
int hr_program_file(const char *name);
/* A folder the program walks never enter: a profile root or a per-user
 * folder (Desktop, Recent, Start Menu, Temp, ...; Windows 98 keeps them in
 * C:\WINDOWS when profiles are not personalized). Its files are the user's. */
int hr_program_folder_skip(const char *name);
/* The installed-programs ledger: one Add/Remove Programs ownership record
 * (apps/control/programs_owned.inc, "CIUKOWN1", <profile>/AppData/
 * Installations/<id>.own). Adds the base names of its owned and shared
 * program files; 0, or -EINVAL when the record is not one. */
int hr_identity_programs_own(struct hr_identity *, const void *record, size_t n);
enum {
    HR_SCRUB_IDENTITY, HR_SCRUB_PATH, HR_SCRUB_ADDRESS, HR_SCRUB_MAC, HR_SCRUB_EMAIL,
    HR_SCRUB_URL, HR_SCRUB_HOST, HR_SCRUB_HANDLE, HR_SCRUB_TEXT, HR_SCRUB_INPUT, HR_SCRUB_PROGRAM,
    HR_SCRUB_CONTROL, HR_SCRUB_KINDS
};
struct hr_scrub_counts { uint32_t kind[HR_SCRUB_KINDS]; uint32_t lines; };
/* One line without its terminator; the output never holds a newline, a NUL
 * or another control byte. -ENOSPC when it does not fit (nothing usable). */
int hr_scrub_line(const struct hr_identity *, const char *in, size_t n, char *out, size_t cap, size_t *written,
                  struct hr_scrub_counts *);
/* Round 4 (review 3, P1-7): a line the reader split for length. The first
 * piece (continuation 0) records its classification in *state (a record of
 * a tag, program output, an unknown tag); every later piece of the same
 * line (continuation 1) is filtered as that, never as a new line. */
struct hr_scrub_state { unsigned kind, tag; };
int hr_scrub_piece(const struct hr_identity *, struct hr_scrub_state *, int continuation, const char *in, size_t n,
                   char *out, size_t cap, size_t *written, struct hr_scrub_counts *);
/* Whole text, line by line. A text that does not fit is cut at a line
 * boundary with a marker line and -EFBIG is returned with *written set. */
int hr_scrub_text(const struct hr_identity *, const char *in, size_t n, char *out, size_t cap, size_t *written,
                  struct hr_scrub_counts *);
extern const char *const hr_scrub_names[HR_SCRUB_KINDS];

/* ---- Bundle (bundle.c) ---- */
/* Logical sources. "log:NAME" is a leaf of the machine LOGS folder (folder
 * ID 64: BOOT.LOG, BOOT1.L03, SELFTEST.LOG, CRASH0.TXT, held reports
 * Users/u<uid>/CRASH0.TXT, ...); "file:PATH" a path in the system's own
 * spelling; "ulog:NAME" the caller's own logs (desktop); "plog:N:NAME" the
 * logs of profile N of the installed disk (Rescue; the account's name is
 * never part of a source or an archive name). The adapter maps them: the
 * SYSTEM log service or the files on the desktop, the installed disk in
 * Rescue. list() returns leaves, with their scheme when not "log:". */
struct hr_bundle_io {
    void *ctx;
    int (*size)(void *, const char *source, uint64_t *bytes);           /* -ENOENT when absent */
    int (*read)(void *, const char *source, uint64_t offset, void *buf, size_t cap, size_t *got);
    int (*list)(void *, unsigned index, char leaf[64], uint64_t *bytes); /* LOGS folder; -ENOENT past the end */
};
/* Round 4 (review-testerlogs-3 finding 9): 82 sources (3 boot logs, 48
 * segments, 7 fixed files, 24 crash reports) and HR_BUNDLE_MARKERS slots
 * kept for failure and omission markers, so every source the plan could
 * not take is named in MANIFEST.TXT; HR_ZIP_ENTRIES also holds the 4
 * generated texts and up to 4 extras. */
#define HR_BUNDLE_ITEMS 88u
#define HR_BUNDLE_MARKERS 6u
#define HR_BUNDLE_SOURCE 96u
enum hr_item_kind { HR_ITEM_LOG, HR_ITEM_TEXT };
enum hr_item_state { HR_ITEM_PLANNED, HR_ITEM_DONE, HR_ITEM_PARTIAL, HR_ITEM_MISSING, HR_ITEM_FAILED, HR_ITEM_OMITTED };
enum hr_boot_end { HR_BOOT_UNKNOWN, HR_BOOT_RUNNING, HR_BOOT_CLEAN, HR_BOOT_FAILED, HR_BOOT_ABSENT };
struct hr_bundle_item {
    char zip_name[HR_ZIP_NAME];
    char source[HR_BUNDLE_SOURCE];
    uint8_t kind, state, boot; /* boot: 0..2 for boot logs and their segments, 255 otherwise */
    uint32_t sequence;        /* segment order inside one boot */
    uint64_t size;            /* source size from the plan */
    uint64_t head, tail;      /* window read: [0,head) and [size-tail,size); head==size: whole */
    uint64_t taken;           /* bytes actually read */
    uint32_t stored, written; /* compressed and filtered sizes */
    int error;
    char note[40];            /* why OMITTED, MISSING or PARTIAL (English, MANIFEST.TXT) */
};
/* Budgets. FULL keeps every segment of the selected boots up to
 * HR_BUNDLE_BOOT_MAX per boot (newest segments first); COMPACT keeps the head
 * (protected prefix with the black-box replay) and the tail of each file and
 * aims at a 1.44 MB floppy. */
enum hr_bundle_level { HR_BUNDLE_FULL, HR_BUNDLE_COMPACT };
#define HR_BUNDLE_BOOT_MAX (16u * 1024u * 1024u)
#define HR_BUNDLE_HEAD (128u * 1024u)
#define HR_BUNDLE_TAIL (192u * 1024u)
#define HR_BUNDLE_OTHER_MAX (1024u * 1024u)   /* any other file, head and tail kept */
#define HR_BUNDLE_COMPACT_OTHER (64u * 1024u)
enum hr_bundle_mode { HR_MODE_DESKTOP, HR_MODE_SAFE, HR_MODE_RESCUE };
struct hr_bundle_plan {
    unsigned count, level, mode;
    struct hr_bundle_item items[HR_BUNDLE_ITEMS];
    uint8_t boot_end[3];    /* hr_boot_end of BOOT.LOG, BOOT1.LOG, BOOT2.LOG */
    uint8_t boot_kept[3];
    uint8_t boot_segments[3];
    char boot_reason[3][96]; /* the record that decided boot_end (filtered) */
    uint64_t raw;            /* bytes that will be read */
    uint64_t estimate, upper;/* expected and worst ZIP size */
    unsigned missing;        /* planned sources that do not exist */
    unsigned unrecorded;     /* round 4: failure markers beyond the reserved slots (counted in MANIFEST.TXT) */
};
/* Texts the caller generated (already formatted; filtered again here). */
struct hr_bundle_extra { const char *zip_name, *text; size_t length; int error; };
/* step's item argument after the input files; item == items remains Rescue's
 * USB-copy progress. These are private callbacks, not SDK/ABI records. */
#define HR_PROGRESS_FINALISING UINT32_MAX
#define HR_PROGRESS_SYNCING (UINT32_MAX-1u)
#define HR_PROGRESS_PUBLISHING (UINT32_MAX-2u)
struct hr_bundle_progress {
    void *ctx;
    void (*step)(void *, unsigned item, unsigned items, uint64_t done, uint64_t total);
    volatile int *cancel; /* nonzero: stop after the current entry (-ECANCELED) */
};
struct hr_bundle_result {
    int error;               /* 0, or the error that stopped the archive (sink, memory, cancel) */
    unsigned written, partial, missing, failed, omitted;
    uint64_t bytes;          /* ZIP size */
    struct hr_scrub_counts counts;
};
/* Builds the plan: the fixed list of sources, their sizes and the boot
 * selection (current, previous and the last failed one). Never fails for an
 * absent or unreadable source: it is marked and named in the manifest.
 * Round 3 (P2-8, P2-9): every listed crash report is probed (an unreadable
 * one is failed, never an empty success); the segments of a boot whose main
 * log cannot be read are still collected; a listing error or a listing over
 * the plan's limits is a failed or omitted item. */
int hr_bundle_plan(const struct hr_bundle_io *, unsigned mode, unsigned level, struct hr_bundle_plan *);
/* Round 3 (P2-10): an adapter records a source it could not enumerate (a
 * folder listing that failed, a limit reached): a failed item (error < 0)
 * or an omitted one (error 0) named in MANIFEST.TXT with `note`. The source
 * names a folder without any account name ("dir:profiles", "dir:plog:3"). */
int hr_bundle_plan_failed(struct hr_bundle_plan *, const char *zip_name, const char *source, int error, const char *note);
/* Writes MANIFEST.TXT, README.TXT, the extras and every planned item. */
int hr_bundle_write(struct hr_bundle_plan *, const struct hr_bundle_io *, const struct hr_identity *,
                    const struct hr_bundle_extra *, unsigned extras, const struct hr_zip_sink *,
                    int64_t unix_seconds, const struct hr_bundle_progress *, struct hr_bundle_result *);
/* The short summary the tester reviews before saving (what is included,
 * what is removed). Same text as README.TXT's first part. */
int hr_bundle_summary(const struct hr_bundle_plan *, char *out, size_t cap);
/* Rescue (review finding 9): the installed system's raw records, which a
 * next boot would replay into its log but the failed system never could:
 * the boot status record CBS1 (partition sector 9, startup-recovery.md 2.1,
 * <ciuki/bootstat.h>) and the black-box ring CBR1 (descriptor CBB1 at
 * sector 8, records at 32-159, src/kernel/core/blackbox.c). read() takes
 * partition-relative sectors and never writes. The text holds the decoded
 * boot status and the black-box lines oldest first ("[blackbox] ..."), and
 * names every sector it could not read. 0, or a negative errno when the
 * partition's first sector cannot be read or is not a CiukiOS system
 * volume (-ENOENT). */
struct hr_raw_io { void *ctx; int (*read)(void *, uint64_t sector, uint32_t count, void *buf); };
int hr_raw_records(const struct hr_raw_io *, char *out, size_t cap, size_t *length);
#define HR_RAW_TEXT_MAX (80u * 1024u)
/* File name on the destination: CIUKILOG.ZIP (8.3 for floppies and DOS).
 * Round 2: a collection writes CIUKxxxx.TMP (a fresh name created with
 * O_EXCL, one per collection) and publishes it only when complete; where
 * the destination cannot replace atomically it uses the next free
 * CIUKILnn.ZIP instead of replacing (collect.c publish, rescue.c). Round 3
 * (P2-7): that next free name is taken by one rename of the completed
 * temporary; no empty reservation is ever visible. */
#define HR_BUNDLE_FILE "CIUKILOG.ZIP"
#endif
