/* fx-kmod K1 (docs/design/kernel-modules.md KM13): the kernel-owned driver
 * control requests of system call 106 (CIUKI_SYS_DRIVER_CONTROL). Kernel
 * internal; the user ABI is struct ciuki_driver_control in abi.h.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_KMOD_REQUEST_H
#define CIUKI_KMOD_REQUEST_H
#include <ciuki/abi.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KMOD_REQUESTS_MAX 8u

/* System call 106: ebx = user struct ciuki_driver_control *, ecx = its size. */
int kmod_request_call(uint32_t address, uint32_t bytes);
/* The call's core on a kernel copy (host-testable): `privileged` is the
 * caller's administrator-or-SYSTEM test. Returns what the call returns;
 * *io carries the request state out. */
int kmod_request_submit(struct ciuki_driver_control *io, bool privileged);
/* Requests completed or cancelled this boot; the catalogue's `generation`
 * adds it to kmod_generation() so every completion advances it. */
uint32_t kmod_request_completions(void);

/* KM10.2 "persist first": the line editor of the machine's hardware profile
 * file (HWPROF.CFG; the grammar of system_hw_parse). Sets `disabled` (0/1; -1
 * keeps it) and `driver` (NULL keeps it, "-" for none) of the device's line in
 * `profile`, appending the line when the device has none. Other lines are
 * copied unchanged. Returns the new text's length, or 0 when it does not fit
 * in `size` bytes or `driver` is not a valid ID. */
size_t kmod_hwprof_edit(const char *current, size_t length, unsigned profile, uint32_t id,
                        int disabled, const char *driver, char *out, size_t size);
#endif
