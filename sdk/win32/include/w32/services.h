/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#ifndef CIUKI_W32_SERVICES_H
#define CIUKI_W32_SERVICES_H
#include "base.h"
struct w32_context;
struct w32_exception;
struct w32_shim_identity;
struct ciuki_w32_compat;
struct w32_file {
    const uint8_t *bytes;
    uint32_t size;
    void *cookie;
    /* fx-dllcache: nonzero for open_image's header-only snapshot: the
     * image's length (bytes holds its SizeOfHeaders bytes only, which hold
     * every header w32_pe_parse reads of an image the kernel validated). */
    uint32_t file_size;
};
enum { W32_PROT_READ = 1, W32_PROT_WRITE = 2, W32_PROT_EXEC = 4 };
/* Private core boundary. The CiukiOS implementation transports versioned
 * CIUKI_SYS_W32 records; the Linux adapter remains a separate host oracle.
 * map() returns zeroed private pages. image() returns a populated section
 * view without copying over a live image. Binding requests write access only
 * to pages containing relocation, IAT or TLS-index targets.
 * alloc/free manage metadata, not application HeapAlloc blocks.
 * wait/wake permit spurious wakes. open owns an immutable raw snapshot. */
struct w32_services {
    void *opaque;
    void *(*alloc)(void *, uint32_t);
    void (*free)(void *, void *, uint32_t);
    void *(*map)(void *, uint32_t, uint32_t, int);
    int (*protect)(void *, void *, uint32_t, uint32_t);
    void (*unmap)(void *, void *, uint32_t);
    int (*open)(void *, const char *, struct w32_file *);
    void (*close)(void *, struct w32_file *);
    uint32_t (*thread_id)(void *);
    void (*wait_word)(void *, volatile uint32_t *, uint32_t);
    void (*wake_word)(void *, volatile uint32_t *);
    void (*diagnostic)(void *, const char *, const char *, const char *);
    void (*continue_context)(void *, struct w32_context *);
    void (*terminate)(void *, uint32_t);
    /* NULL executes actual i386 stdcall callbacks. Tests may install an
     * observer for structural-only synthetic fixture entry points. */
    int (*invoke)(void *, void *, void *, uint32_t, int);
    /* fx-commitwait round 2: on failure (NULL), *status is the kernel's
     * NTSTATUS for the image mapping: STATUS_NO_MEMORY (a commitment the
     * pagefile could not cover) becomes ERROR_NOT_ENOUGH_MEMORY (8), as on
     * Windows; any other status stays ERROR_BAD_EXE_FORMAT (193).
     * On success *relocated indicates fixups for the returned address. */
    void *(*image)(void *, const struct w32_file *, uint32_t, int, int, uint32_t *status, int *relocated);
    int (*raise)(void *, struct w32_exception *, struct w32_context *);
    int (*fingerprint)(void *, struct w32_shim_identity *);
    int (*compat_database)(void *, void *, uint32_t, uint32_t *);
    int (*configure)(void *, const struct ciuki_w32_compat *, const struct w32_shim_identity *);
    void (*report)(void *, uint32_t, uint32_t, struct w32_context *, const char *, uint32_t);
    /* fx-exitproc: nonzero on the thread that runs ExitProcess's
     * DLL_PROCESS_DETACH, after the kernel terminated every other thread of
     * the process. NULL (host fixtures) means never. */
    int (*process_exit)(void *);
    /* fx-dllcache: open an image to load (a DLL; the EXE keeps open) through
     * the kernel image cache: its headers only, then image() maps the cached
     * sections. NULL, or a kernel that cannot cache the file: open. */
    int (*open_image)(void *, const char *, struct w32_file *);
};
extern const struct w32_services w32_ciuki_services;
extern const struct w32_services w32_ciuki_services_stub; /* part A compatibility */
int32_t w32_ciuki_call(void *, uint32_t);

void w32_set_services(const struct w32_services *);
const struct w32_services *w32_get_services(void);
void w32_diag(const char *, const char *, const char *);
W32_NORETURN void w32_terminate(uint32_t);
/* ntdll internals (critical.c): the ExitProcess thread, set once the peers
 * are terminated; w32_process_exit_current() compares it with the caller. */
void w32_process_exit_begin(uint32_t tid);
int w32_process_exit_current(void);
/* fx-exitproc: true when the caller is the ExitProcess thread and every
 * other thread of the process is terminated (Microsoft, ExitProcess remarks,
 * steps 1-3). A lock held by any other thread is then orphaned: its owner
 * can never release it. Windows XP lets the detaching thread into such a
 * critical section ("open season", Raymond Chen, "During process
 * termination, the gates are now electrified"); CiukiOS DLL locks do the
 * same so DLL_PROCESS_DETACH never waits for a dead thread. */
#ifdef W32_HOST_MODEL
/* Host fixtures link USER, advapi32 or kernel32 units without ntdll's
 * services or critical.c; there the takeover is simply never active. */
const struct w32_services *w32_get_services(void) __attribute__((weak));
#endif
static inline int w32_exit_takeover(void) {
#ifdef W32_HOST_MODEL
    if (!w32_get_services)
        return 0;
#endif
    const struct w32_services *s = w32_get_services();
    return s && s->process_exit && s->process_exit(s->opaque);
}

#endif
