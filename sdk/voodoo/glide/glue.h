/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2: C API of the CiukiOS glue of the Glide3x sst1/cvg
 * client builds (recipe.py). One glue per build: ciukigl-voodoo1.dll links
 * Glide sst1 with it, ciukigl-voodoo2.dll Glide cvg.
 *
 * The module binds the glue before grGlideInit with
 *   - the transport of the private CM_VOODOO_* requests
 *     (src/kernel/drivers/video/voodoo/voodoo_wire.h): `call(command,
 *     record, bytes)` with the record in and out, 0 or a negative errno.
 *     On CiukiOS it is the render3d call with action CIUKI_R3D_DRM, token
 *     CIUKI_DRM_VOODOO_TOKEN, kind CIUKI_DRM_CONTROL, resource = command
 *     (cm_voodoo_glide_exchange, transport.c); the host tests call the
 *     kernel owner directly;
 *   - the board window: CM_VOODOO_GLIDE_WINDOW_BYTES of address space whose
 *     bytes [CM_VOODOO_GLIDE_RAM_FIRST, CM_VOODOO_GLIDE_RAM_END) are
 *     read/write memory and the rest is reserved without access. Glide
 *     computes its register, LFB and texture pointers from the base as from
 *     the board's BAR0 (16 MiB: registers, cvg command FIFO window at
 *     2 MiB, LFB at 4 MiB, texture space at 8 MiB). Every register and
 *     texture access goes through the store seam (ciuki_glide_seam.h), so
 *     those pages are never touched; a stray access faults. The memory part
 *     holds the cvg command ring (2-4 MiB, the CPU window of the command
 *     FIFO) and the LFB window of grLfbLock (4-8 MiB: up to 1024 rows of
 *     2048 bytes for the 16-bit formats, of 4096 bytes for the 32-bit ones,
 *     fx-voodoo12 round 3; Glide's own LFB space is 4 MiB, sst1/cvg
 *     glfb.c strideInBytes fbStride * 4);
 *   - the session flags of the OPEN that grSstWinOpen sends
 *     (CM_VOODOO_OPEN_FULLSCREEN: the board takes the monitor through the
 *     pass-through relay; 0: windowed, the module copies the front buffer
 *     with cm_voodoo_glide_read). */
#ifndef CM_VOODOO_GLIDE_GLUE_H
#define CM_VOODOO_GLIDE_GLUE_H
#include <stdint.h>
#include "voodoo_wire.h"

#define CM_VOODOO_GLIDE_BOARD_BYTES 0x1000000u
/* Two reserved virtual board identities. Only the master's ring/LFB
 * subranges are committed; the peer is accessed through the checked seam. */
#define CM_VOODOO_GLIDE_WINDOW_BYTES (2u * CM_VOODOO_GLIDE_BOARD_BYTES)
#define CM_VOODOO_GLIDE_RAM_FIRST 0x200000u
#define CM_VOODOO_GLIDE_RAM_END 0x800000u

struct cm_voodoo_glide_io {
    int (*call)(unsigned command, void *record, uint32_t bytes);
    unsigned char *board;
    uint32_t open_flags;
    /* fx-voodoo12 round 3 (optional, NULL: environment only): the value of
     * `name` under HKEY_LOCAL_MACHINE\<path> as text, as Glide3x cvg's
     * GetRegistryKey reads it (init/parse.c:1028-1052: RegQueryValueEx, a
     * REG_SZ as it is, a REG_DWORD printed with "%lu", other types absent).
     * Returns the length written into value (NUL-terminated), 0 when the
     * key or value is absent or does not fit. The Glide game DLLs read
     * advapi32 (dll.c); a module may pass its own reader; the host tests
     * pass a table. */
    unsigned (*registry)(const char *path, const char *name, char *value, unsigned bytes);
};
/* Before grGlideInit; NULL unbinds (after grGlideShutdown). */
void cm_voodoo_glide_bind(const struct cm_voodoo_glide_io *);
/* Sends every complete record/packet Glide has produced: 0 or the first
 * error of the session (sticky; the session is then lost for the glue and
 * later stores are dropped, as the kernel ends a session it refuses).
 * fx-voodoo12 round 4: during a session it then refreshes the relay state
 * (cm_voodoo_glide_relay_state), so cm_voodoo_glide_info()->fullscreen and
 * ->lost after a flush are the kernel's current answer, also after the
 * desktop revoked the relay (voodoo_owner_revoke tells the session nothing
 * itself): the module's frame then goes to its window copy. */
int cm_voodoo_glide_flush(void);
int cm_voodoo_glide_error(void);
/* The board as the kernel reported it at QUERY or OPEN (zeroes before). */
const struct cm_voodoo_info *cm_voodoo_glide_info(void);
/* grSstControl's relay without Glide (the module's mode change): 0/-errno.
 * Also records the session's wish (round 4): the OPEN's flags, then the
 * last request through here (Glide's sst1InitVgaPassCtrl/initControl, the
 * program's grSstControl or grEnable/grDisable(GR_PASSTHRU)). */
int cm_voodoo_glide_relay(int fullscreen);
/* fx-voodoo12 round 4: the relay as the kernel has it now (CM_VOODOO_QUERY
 * during a session answers voodoo_owner_info: fullscreen, lost); updates
 * cm_voodoo_glide_info(). 1 the board shows the session, 0 windowed (the
 * relay was refused or revoked, or the program released it), -EPIPE the
 * session is lost, another -errno when the kernel did not answer (the info
 * is then unchanged). Not sticky. */
int cm_voodoo_glide_relay_state(void);
/* fx-voodoo12 round 3: Glide3x cvg's sst1InitGetenv (init/parse.c:1100-
 * 1145, the GETENV of every cvg glide3/src and init unit through
 * sst1init.h:62): the environment, then HKLM "Software\3Dfx Interactive\
 * Voodoo2\Glide", then "Software\3Dfx Interactive\Voodoo2" (the Voodoo2
 * control panel's keys, through io.registry). The returned text lives in
 * one static buffer until the next call, as upstream's regKeyBuf. The
 * original non-Linux INI fallback follows (VOODOO2_FILE/PATH, voodoo2.ini
 * [VOODOO2]). SST-1 uses the process environment then VOODOO_FILE/PATH,
 * voodoo.ini [CFG], without Voodoo2 registry settings. */
const char *cm_voodoo_glide_getenv(const char *name);
/* fx-voodoo12 round 5 (point 4), Voodoo Graphics builds only (init_sst1.c):
 * the SET lines of %WINDIR%\GLIDEENV.BAT, the file of the board's Display
 * Properties page (3dfx's 3DFXPS.DLL format, glideenv.h), into this
 * process's environment for the names it does not have, so Glide sst1 and
 * fxMesa read them as Windows 9x programs read them from AUTOEXEC.BAT.
 * Once per process (path NULL: windir, else C:\WINDOWS); a path (host
 * tests) reads that file every time. Returns the names set. */
unsigned cm_voodoo_glide_glideenv(const char *path);
/* Rows of a colour buffer as RGB565 (buffer 0 front, 1 back), after
 * everything Glide produced: the windowed-3D copy of xm_glide.c FXgetImage
 * (grLfbReadRegion of the front buffer). out holds width*height pixels. */
int cm_voodoo_glide_read(uint32_t buffer, uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint16_t *out);

struct cm_voodoo_glide_stats {
    uint64_t record_submissions, record_words, packet_submissions, packet_words, wraps;
    uint64_t register_stores, register_loads, unknown_loads, texture_stores, lfb_seam_stores, ring_stores;
    uint64_t lfb_locks, lfb_refused, lfb_fills, lfb_fill_cached, lfb_flushes, lfb_records;
    uint64_t direct_cvg_registers, direct_cvg_swaps, float_lvalues, stray, probe_opens, reads;
    /* round 3: write locks with a baseline other than the image (formats
     * other than raw 565/ZA16), of them pixel-pipeline locks with sentinels
     * and those keyed by the chroma key, and baseline units without an
     * exact raw preimage (555/1555 green); probe_opens stays 0 (QUERY
     * detects, no probe OPEN) */
    uint64_t lfb_converted_locks, lfb_sentinel_locks, lfb_keyed_locks, lfb_near_baselines;
    uint32_t direct_cvg_last;      /* chip << 8 | register of the last direct cvg store (diagnostics) */
};
extern struct cm_voodoo_glide_stats cm_voodoo_glide_stats;

/* transport.c: the CiukiOS transport over a render3d exchange (the cm_*
 * boundary's cm_exchange of sdk/mesa/device.h): fills one
 * ciuki_w32_render3d_args {CIUKI_R3D_DRM, CIUKI_DRM_CONTROL,
 * CIUKI_DRM_VOODOO_TOKEN, resource = command, bytes} and calls
 * exchange(ctx, &args, record). Bind it with cm_voodoo_glide_set_exchange
 * and use cm_voodoo_glide_exchange_call as io.call. */
typedef int (*cm_voodoo_glide_exchange_fn)(void *ctx, void *render3d_args, void *payload);
void cm_voodoo_glide_set_exchange(cm_voodoo_glide_exchange_fn, void *ctx);
int cm_voodoo_glide_exchange_call(unsigned command, void *record, uint32_t bytes);
#endif
