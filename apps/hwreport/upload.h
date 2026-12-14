/* SPDX-License-Identifier: MIT
 * Private collector interface; no boot/background caller. */
#ifndef HR_UPLOAD_H
#define HR_UPLOAD_H
#include <stddef.h>
#include <stdint.h>
#define HR_UPLOAD_MAX (32u * 1024u * 1024u)
#define HR_UPLOAD_MS 120000u
enum hr_upload_status {
    HR_UPLOAD_OK, HR_UPLOAD_SKIPPED, HR_UPLOAD_OFFLINE, HR_UPLOAD_TIMEOUT,
    HR_UPLOAD_TLS, HR_UPLOAD_CONNECTION, HR_UPLOAD_CANCELED, HR_UPLOAD_FILE,
    HR_UPLOAD_TOO_BIG, HR_UPLOAD_NO_FILE, HR_UPLOAD_NOT_ZIP,
    HR_UPLOAD_NOT_CIUKILOG, HR_UPLOAD_BAD_EMAIL, HR_UPLOAD_RATE_LIMIT,
    HR_UPLOAD_SERVER, HR_UPLOAD_REFUSED, HR_UPLOAD_PROTOCOL, HR_UPLOAD_INPUT,
    HR_UPLOAD_UNAVAILABLE
};
struct hr_upload_result { enum hr_upload_status status; char code[9]; unsigned attempts; };
struct hr_upload_wait {
    uint64_t end_ms;
    volatile int *cancel;
    void (*tick)(void *);
    void *ctx;
};
struct hr_upload_source {
    void *ctx;
    size_t bytes;
    /* Exact offset read, negative on failure; short reads allowed. */
    long (*read)(void *, size_t, void *, size_t);
};
struct hr_upload_request {
    int window_open, checked;
    const char *version, *lang, *description;
    struct hr_upload_source source;
    struct hr_upload_wait wait;
};
/* Transport is authenticated HTTPS, not an arbitrary URL. Host fixtures may
 * inject a local HTTP double behind this boundary. Negative return values are
 * -HR_UPLOAD_*; send returning 0 means an early HTTP reply is available.
 * All callbacks obey wait.end_ms and cancellation. */
struct hr_upload_io {
    void *ctx;
    uint64_t (*now_ms)(void *);
    int (*online)(void *);
    int (*open)(void *, const struct hr_upload_wait *);
    long (*send)(void *, const void *, size_t, const struct hr_upload_wait *);
    long (*recv)(void *, void *, size_t, const struct hr_upload_wait *);
    void (*close)(void *);
};
void hr_upload(const struct hr_upload_request *, const struct hr_upload_io *, struct hr_upload_result *);
int hr_upload_check(const struct hr_upload_wait *, uint64_t now_ms);
const char *hr_upload_message(enum hr_upload_status);
/* Production adapters, called only by an open collector's explicit action. */
void hr_upload_file(const char *path, int checked, const char *description, volatile int *cancel, struct hr_upload_result *);
void hr_upload_memory(const void *, size_t, const char *description, volatile int *cancel,
                      void (*tick)(void *), void *ctx, struct hr_upload_result *);
#endif
