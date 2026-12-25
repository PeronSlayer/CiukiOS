/* fx-f9update: the C runtime's path wrappers of sdk/libciuki/posix.c, taken
 * from the source by tests/host/test_native_windows_paths.py (posix_paths.inc)
 * and compiled on the host against a recording kernel (windows_path_test.c
 * shim_call). Only the system-call boundary is replaced. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <string.h>
#define CIUKI_PATH_MAX 1040
struct _reent { int _errno; };
struct stat;
typedef unsigned int shim_mode_t;
#define mode_t shim_mode_t
extern struct _reent shim_reent;
#define __getreent() (&shim_reent)
enum { CIUKI_SYS_OPEN = 1, CIUKI_SYS_STAT, CIUKI_SYS_MKDIR, CIUKI_SYS_RMDIR, CIUKI_SYS_RENAME, CIUKI_SYS_UNLINK,
       CIUKI_SYS_CHDIR, CIUKI_SYS_GETCWD };
uint32_t shim_call(uint32_t n, uintptr_t b, uintptr_t c, uintptr_t d);
#define CU_PTR(p) ((uintptr_t)(p))
#define CU_CALL(n, b, c, d, s, i, p) shim_call(CIUKI_SYS_##n, (uintptr_t)(b), (uintptr_t)(c), (uintptr_t)(d))
/* As sdk/sysroot-overlay/include/ciuki/runtime.h (CIUKI_SYSCALL_ERROR_MAX 4095). */
static inline int ciuki_error(uint32_t r) { return r >= (uint32_t)-4095 ? -(int32_t)r : 0; }
static int32_t result(struct _reent *r, uint32_t value) { int e = ciuki_error(value); if (e) { r->_errno = e; return -1; } return (int32_t)value; }
/* The wrappers keep their names behind a prefix: no clash with the host C library. */
#define _open_r native__open_r
#define _stat_r native__stat_r
#define mkdir native_mkdir
#define rmdir native_rmdir
#define _rename_r native__rename_r
#define _unlink_r native__unlink_r
#define _mkdir_r native__mkdir_r
#define chdir native_chdir
#include "windows_path.h"
#include "posix_paths.inc"
