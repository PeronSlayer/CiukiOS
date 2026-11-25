/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: the i686 profiles' unit in place of Mesa 21.3.9
 * src/util/os_misc.c (sdk/gallium/profiles.py REPLACED_UNITS). The upstream
 * unit stops with "#error unexpected platform in os_sysinfo.c" (lines 72,
 * 272, 358) on any operating system it does not name, so it cannot be
 * compiled for CiukiOS without a change; this file implements the same five
 * functions of src/util/os_misc.h with the upstream behaviour:
 *  - os_log_message: stdout flushed, the message to stderr (upstream's
 *    GALLIUM_LOG_FILE is a DEBUG-build option; this is a release build);
 *  - os_get_option: getenv (upstream, not EMBEDDED_DEVICE);
 *  - os_get_total_physical_memory: the system's RAM (native: sysconf
 *    _SC_PHYS_PAGES x _SC_PAGESIZE, upstream's POSIX branch, when the
 *    C library has that name, else unknown; PE:
 *    GlobalMemoryStatus dwTotalPhys, the Windows 95 call of the Win32 API
 *    upstream's GlobalMemoryStatusEx extends);
 *  - os_get_available_system_memory: false (unknown), upstream's answer on
 *    every system but Linux, OpenBSD and FreeBSD;
 *  - os_get_page_size: 4 KiB pages (native sysconf, PE: the i386 page). */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "util/os_misc.h"

void os_log_message(const char *message) {
    fflush(stdout);
    fputs(message, stderr);
    fflush(stderr);
}

const char *os_get_option(const char *name) {
    return getenv(name);
}

#if defined(CIUKI_GALLIUM_PE)
struct cg_memory_status {
    uint32_t length, load, total_phys, avail_phys, total_page, avail_page, total_virtual, avail_virtual;
};
__declspec(dllimport) void __stdcall GlobalMemoryStatus(struct cg_memory_status *);

bool os_get_total_physical_memory(uint64_t *size) {
    struct cg_memory_status status = {sizeof(status), 0, 0, 0, 0, 0, 0, 0};
    GlobalMemoryStatus(&status);
    if (!status.total_phys)
        return false;
    *size = status.total_phys;
    return true;
}

bool os_get_page_size(uint64_t *size) {
    *size = 4096;
    return true;
}
#else
#include <unistd.h>

/* The CiukiOS sysconf names (ciuki/abi.h _SC_*) have no physical-page
 * count today; without it the size is unknown (false), which upstream's
 * callers handle (softpipe reports no PIPE_CAP_VIDEO_MEMORY). */
bool os_get_total_physical_memory(uint64_t *size) {
#ifdef _SC_PHYS_PAGES
    long pages = sysconf(_SC_PHYS_PAGES), page = sysconf(_SC_PAGESIZE);
    if (pages <= 0 || page <= 0)
        return false;
    *size = (uint64_t)pages * (uint64_t)page;
    return true;
#else
    (void)size;
    return false;
#endif
}

bool os_get_page_size(uint64_t *size) {
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0)
        return false;
    *size = (uint64_t)page;
    return true;
}
#endif

bool os_get_available_system_memory(uint64_t *size) {
    (void)size;
    return false;
}
