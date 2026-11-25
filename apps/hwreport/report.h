/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_HARDWARE_REPORT_H
#define CIUKI_HARDWARE_REPORT_H
#include <ciuki/abi.h>
#include <ciuki/firmware_abi.h>
#include <stddef.h>
#include <sys/types.h>
#define HR_TEXT_MAX (512u * 1024u)
#define HR_LOG_MAX (64u * 1024u)
#define HR_FULL_LOG_MAX (4u * 1024u * 1024u)
/* /System/BUILD.TXT is about 300 bytes (scripts/build_identity.py); more than
 * this is reported as oversized, never truncated and quoted. */
#define HR_BUILD_MAX 1024u
struct hr_source {
    void *ctx;
    const struct ciuki_devices_info *devices;
    const struct ciuki_hardware_info *hardware;
    const struct ciuki_display_info *display;
    const struct ciuki_accel_info *engine;
    const struct ciuki_net_state *network;
    /* fx-18: call-73 STATUS (ACPI or APM provider), NULL when unavailable. */
    const struct ciuki_power_status *power;
    int (*firmware)(void *, struct ciuki_firmware_page *);
    const char *boot_log, *latest_log;
    size_t boot_length, latest_length;
    int boot_error, latest_error;
    /* /System/BUILD.TXT bytes as read (not NUL terminated); build_error is 0,
     * or the negative errno of the read (-ENOENT missing, -EFBIG oversized). */
    const char *build_txt;
    size_t build_length;
    int build_error;
    /* fx-areafix2: the subsystem's name when both subsystem ids match an entry, else the device's. */
    int (*device_name)(void *, unsigned bus, unsigned vendor, unsigned device, unsigned sub_vendor, unsigned sub_device, char *, size_t);
    /* fx-hwevidence: the display's EDID/panel summary (syscall 74 operation 4),
     * NULL when unavailable. Only the manifest reads it; never the serial. */
    const struct ciuki_monitor_info *monitor;
};
/* fx-hwevidence: BUILD.TXT (path above) validated once (report.c), quoted by the
 * report and by the machine-readable manifest (hwmanifest.c). why/key say
 * what made it malformed; values are set only when status is HR_BUILD_OK. */
enum { HR_BUILD_OK, HR_BUILD_MISSING, HR_BUILD_OVERSIZED, HR_BUILD_UNREADABLE, HR_BUILD_UNAVAILABLE, HR_BUILD_MALFORMED };
enum { HR_BUILD_WHY_CHARACTER=1, HR_BUILD_WHY_LINE, HR_BUILD_WHY_DUPLICATE, HR_BUILD_WHY_LONG, HR_BUILD_WHY_MISSING,
       HR_BUILD_WHY_SCHEMA, HR_BUILD_WHY_COMMIT, HR_BUILD_WHY_DIRTY, HR_BUILD_WHY_KERNEL, HR_BUILD_WHY_MANIFEST, HR_BUILD_WHY_DATE };
struct hr_build {
    unsigned status, why, has_dirty;
    int error;            /* the read error for HR_BUILD_UNREADABLE */
    const char *key;      /* the key named by DUPLICATE, LONG and MISSING */
    char commit[96], dirty[96], kernel[96], manifest[96], date[96];
};
void hr_build_parse(const struct hr_source *, struct hr_build *);
extern const char hr_summary[];
extern const char hr_privacy[];
/* Exact preview and exported bytes are the same buffer. Negative errno on error. */
int hr_format(const struct hr_source *, char *, size_t, size_t *);
int hr_filter_log(const char *, size_t, char *, size_t, size_t *);
int hr_gzip(const char *, size_t, unsigned char **, size_t *);
/* Injectable actual file operations, also used by full/removed-medium tests. */
struct hr_io {
    void *ctx;
    int (*open)(void *, const char *);
    ssize_t (*write)(void *, int, const void *, size_t);
    int (*sync)(void *, int);
    int (*close)(void *, int);
    int (*rename)(void *, const char *, const char *);
    int (*remove)(void *, const char *);
    int (*present)(void *); /* validate selected drive/generation before publication */
};
int hr_save(const struct hr_io *, const char *root, const char *, size_t);
int hr_save_logs(const struct hr_io *, const char *root, const void *, size_t);
unsigned hr_default_drive(uint32_t writable, uint32_t usb, int rescue);
/* Headless text mode (--rescue --text-fd=N): the exact bytes of CIUKIREP.TXT
 * go to a sink in framed chunks (textframe.h); nothing is written to a file. */
struct hr_link_io {
    void *ctx;
    int (*send)(void *, const void *data, size_t bytes); /* one frame; 0 or negative errno */
};
/* BEGIN, DATA frames, END with the status and the checksum. */
int hr_link_send(const struct hr_link_io *, const char *text, size_t bytes, int status);
/* hr_format into buf (cap bytes) and hr_link_send. A collection error sends no
 * text and that error as the status; a report over HR_LINK_MAX is cut at a line
 * boundary and sent with status -EFBIG. *status is the status sent. Returns 0
 * once the transfer was sent, or the negative errno of the failed send. */
int hr_link_report(const struct hr_source *, char *buf, size_t cap, const struct hr_link_io *, int *status);
#endif
