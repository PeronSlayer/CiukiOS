/* SPDX-License-Identifier: MIT
 * Bindings seen only by the Mesa tdfx units and the adapter: the loader
 * symbols are namespaced so every complete driver coexists in the shared
 * archive, and drmMap returns the RAM register model (tdfx.c), never MMIO. */
#ifndef CM_TDFX_PLATFORM_H
#define CM_TDFX_PLATFORM_H
#define driDriverAPI cm_tdfx_driDriverAPI
#define __driDriverExtensions cm_tdfx_driDriverExtensions
#define __driConfigOptions cm_tdfx_driConfigOptions
#define drmMap cm_tdfx_map
#define drmUnmap cm_tdfx_unmap
/* tdfx_screen.c defines prevLockFile/Line under #ifdef DEBUG_LOCKING (true, the
 * macro is 0); mach64_lock.c defines the same globals: keep them per family. */
#define prevLockFile cm_tdfx_prevLockFile
#define prevLockLine cm_tdfx_prevLockLine
#endif
