/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12: kernel owner of Voodoo Graphics (121a:0001) or Voodoo2
 * (121a:0002) add-in boards. Decisions of the owner (2026-11-25 20:00):
 *   1. clients submit verified streams (voodoo_verify.h);
 *   2. PCI configuration writes (initEnable, VCLK) only here, in the
 *      upstream sequences (voodoo_hw.c);
 *   3. second display owner: while a session holds the pass-through relay
 *      the monitor shows the board; the desktop presenter grants it
 *      (display ops) and gets it back on exit, crash and mode change;
 *   5. Originally one board. fx-tdfxfin Part 8 reserves a same-chip peer;
 *      only the original detection and setup may admit it as SLI.
 * Host-testable: hardware through struct voodoo_io, the desktop through
 * struct voodoo_display. driver.c supplies the PCI/BAR claims, DRM control
 * dispatch, process-exit and presenter hooks. */
#ifndef CIUKI_VOODOO_OWNER_H
#define CIUKI_VOODOO_OWNER_H
#include "voodoo_hw.h"
#include "voodoo_verify.h"
#include "voodoo_wire.h"

struct voodoo_display {
    void *ctx;
    /* The desktop yields the monitor to the board (fullscreen 3D): 0 or
     * -errno (mode change in progress, DOS full screen, another owner). */
    int (*acquire)(void *ctx);
    /* The relay is back on the primary adapter. Never fails. */
    void (*release)(void *ctx);
};
enum voodoo_owner_state { VOODOO_ABSENT, VOODOO_IDLE, VOODOO_SESSION, VOODOO_LOST };
struct voodoo_owner_stats {
    uint64_t opens, closes, refused_opens, relay_3d, relay_vga, revokes, submits, refused, replayed_words, waits;
    uint64_t detects;             /* round 3: detection runs (voodoo_owner_detect) */
    /* board bring-ups (sst1InitRegisters runs) and shutdowns
     * (sst1InitShutdown runs). Round 5 (point 1): one pair per program, as
     * Glide's grGlideInit/grSstWinOpen bring the board up and grSstWinClose/
     * grGlideShutdown shut it down: the detection of the first QUERY, every
     * OPEN, its CLOSE (or its process's exit) and a refused OPEN. */
    uint64_t bringups, shutdowns;
    /* fx-tdfxfin Part 11: exact LFB operands (copied seam accesses and
     * intercepted application instructions) and intercepted instructions. */
    uint64_t lfb_stores, lfb_loads, lfb_traps;
    /* Part 13 (review r1 finding 4): trapped operands retired without
     * reaching the board (refused, unsupported or lost session). */
    uint64_t lfb_retired;
    uint64_t lfb_copies;          /* Part 13: lock holds of kernel copies through the trapped window */
};
/* fx-voodoo12 round 3: what Glide's detection found (sst1DeviceInfoStruct
 * fields cm_voodoo_info reports), kept across sessions. */
struct voodoo_found { uint32_t dac, fbi_mb, tmus, tmu_mb[2]; };
struct voodoo_owner {
    struct voodoo_board board;
    struct voodoo_board peer_board;
    struct voodoo_io peer_io;
    uint32_t phys[2];
    uint8_t peer_revision;
    bool peer_bound, paired, pair_retained;
    uint32_t master_index;         /* physical endpoint serving logical board zero */
    uint32_t front_buffer;         /* last completed physical display selector */
    struct cg_ini *ini;             /* exclusive live session's parsed copy */
    struct cg_ini *peer_ini;        /* independent original DAC/stack state */
    struct cm_voodoo_video *video;  /* exclusively owned copy, never a user pointer */
    struct cg_ini_memory video_memory;
    struct voodoo_verifier verifier;
    struct voodoo_display display;
    struct voodoo_io io;
    uint16_t device;
    uint8_t revision;
    enum voodoo_owner_state state;
    uint32_t session;             /* client id (process), 0 none */
    bool fullscreen, display_held;
    uint32_t ring_at;             /* Voodoo2 ring write offset, bytes from fifo_start */
    uint32_t fifo_free;           /* Voodoo Graphics: PCI FIFO entries known free */
    const char *lost_reason;
    struct voodoo_owner_stats stats;
    /* round 3: detection result: detected (found valid), or detect_error
     * (-errno of the failed run, kept: QUERY does not retry; OPEN does). */
    bool detected;
    int detect_error;
    struct voodoo_found found;
    bool off;                     /* round 4: system shutdown done; nothing opens again */
    /* fx-tdfxfin Part 11: the session's trapped returned-pointer range
     * (CM_VOODOO_LFB_TRAP), cleared at every OPEN and session end. */
    uint32_t trap_base;
    bool trap_on;
    /* Part 13: the first retired trapped operand's error since the last
     * CM_VOODOO_LFB_CHECK; the binding's once-per-session log flags (review
     * r1 finding 18). All cleared at every OPEN and CLOSE. */
    int trap_retired;
    bool trap_logged, retire_logged;
};
/* Identity only (sstfb_id_tbl: 121a:0001, 121a:0002); no hardware access. */
int voodoo_owner_claim(struct voodoo_owner *, const struct voodoo_io *, uint16_t device, uint8_t revision,
                       const struct voodoo_display *);
/* Binding-only authority, after both full PCI/BAR domains are reserved.
 * Does not touch hardware or infer a ribbon from the inventory. */
int voodoo_owner_claim_peer(struct voodoo_owner *, const struct voodoo_io *, uint8_t revision,
                            const uint32_t phys[2]);
/* fx-voodoo12 round 3: board memory from Glide's own detection path, as
 * grGlideInit runs it before any window (cvg glide3/src/gpci.c:432-476
 * _grSstDetectResources: sst1InitMapBoard, sst1InitRegisters, which calls
 * sst1InitFillDeviceInfo, and sst1InitGetDeviceInfo; sst1 init/init.c:
 * 161-163 and initMapBoard :257-273 the same three): no video timing,
 * relay switch or command FIFO
 * (those are grSstWinOpen's sst1InitVideoBuffers / sst1InitCmdFifo).
 * Round 5 (point 1): then shut down at once, as grGlideShutdown shuts down
 * a board a detection-only program initialised ("only necessary to
 * properly shutdown the hw and vxd if the application never called
 * grSstWinOpen because they are doing some sort of hw/dll detection",
 * gglide.c:2009-2027, run by DllMain's DLL_PROCESS_DETACH, cvg gpci.c:
 * 337-347, sst1 gpci.c:162-167): the QUERY holds no state between calls.
 * Runs once on an idle board; CM_VOODOO_QUERY calls it, later QUERYs read
 * the kept result without touching the board. 0 or -errno. */
int voodoo_owner_detect(struct voodoo_owner *);
int voodoo_owner_open(struct voodoo_owner *, uint32_t session, const struct cm_voodoo_open *, struct cm_voodoo_info *);
int voodoo_owner_relay(struct voodoo_owner *, uint32_t session, bool fullscreen);
int voodoo_owner_submit(struct voodoo_owner *, uint32_t session, bool packets, const uint32_t *, uint32_t words);
/* fx-tdfxfin Part 11: one exact CPU operand on the LFB aperture (offset
 * relative to it; 1, 2 or 4 bytes at any byte offset), in program order.
 * Stores are admitted as the covering RECORDS; loads fence the engine and
 * keep the client's read controls. 0, -EINVAL (refused: the verifier's
 * policy or the read layout), -EOPNOTSUPP (no CPU path to the LFB of the
 * die that owns the operand), -EACCES (another session), -ENODEV (no
 * session) or -EPIPE (session lost). *value is the store's data or the
 * load's result. */
int voodoo_owner_lfb_operand(struct voodoo_owner *, uint32_t session, uint32_t offset, uint32_t bytes, bool store,
                             uint32_t *value);
/* fx-tdfxfin Part 13 (review r1 finding 4): the operand of an access to the
 * session's trapped range (an intercepted instruction or a kernel copy of a
 * syscall buffer, ciuki/user_trap.h). The Windows 98 model: that pointer
 * is plain board memory and the program keeps running, so -EINVAL,
 * -EOPNOTSUPP and -EPIPE retire the operand (a store is dropped, a load
 * reads 0; stats.lfb_retired, trap_retired keeps the first error for
 * CM_VOODOO_LFB_CHECK) and return 0. -ENODEV and -EACCES are returned: the
 * fault is delivered. */
int voodoo_owner_trap_operand(struct voodoo_owner *, uint32_t session, uint32_t offset, uint32_t bytes, bool store,
                              uint32_t *value);
/* The session's trapped range covering `address`, as a user_trap_window
 * operand target: true with *base when `session` owns a live session (or
 * its own lost one, whose operands retire) with a registered range
 * containing it. */
bool voodoo_owner_trap_window(const struct voodoo_owner *, uint32_t session, uint32_t address, uint32_t *base);
int voodoo_owner_read(struct voodoo_owner *, uint32_t session, const struct cm_voodoo_read *, uint16_t *out,
                      uint32_t out_pixels);
/* fx-voodoo12 round 2: buffer CM_VOODOO_READ_FRONT/BACK/AUX (voodoo_wire.h). */
int voodoo_owner_read_buffer(struct voodoo_owner *, uint32_t session, const struct cm_voodoo_read *, uint32_t buffer,
                             uint16_t *out, uint32_t out_pixels);
int voodoo_owner_idle(struct voodoo_owner *, uint32_t session);
/* Round 5 (point 1): Glide's grSstWinClose (cvg gsst.c:1640-1730: idle,
 * command transport off, sst1InitShutdown, hwInitP cleared) after the relay
 * went back to the VGA: the board is shut down and in pass-through; the
 * next program's OPEN brings it up again. A faulted board is only made
 * safe (voodoo_exit). The process-exit hook calls it as Glide's DllMain
 * DLL_PROCESS_DETACH calls grGlideShutdown. */
int voodoo_owner_close(struct voodoo_owner *, uint32_t session);
/* fx-voodoo12 round 4, round 5 (point 1): the system's terminal power
 * sequence, for a session whose process has not exited (forced off): its
 * grGlideShutdown as DllMain's DLL_PROCESS_DETACH would run it
 * (gglide.c:1995-2027). A live session is ended as a crash ends it: the
 * monitor goes back first and the session is LOST until its process closes
 * it; nothing opens afterwards. Standby does not call it: the 3dfx Windows
 * 9x driver takes no action on APM suspend/resume (round 5 point 1,
 * docs/design/f7-family-3dfx-voodoo.md). Never waits without a deadline. */
int voodoo_owner_power_down(struct voodoo_owner *);
/* The relay goes back to the primary adapter at once, without waiting on
 * the engine. kill: the session is over (process exit or crash, board
 * fault); otherwise (desktop mode change) the session continues windowed
 * and may ask for the relay again. Never fails. */
void voodoo_owner_revoke(struct voodoo_owner *, const char *reason, bool kill);
void voodoo_owner_info(const struct voodoo_owner *, struct cm_voodoo_info *);
/* Wire dispatch (voodoo_wire.h): data is the kernel's copy of the request. */
int voodoo_owner_control(struct voodoo_owner *, uint32_t session, unsigned command, void *data, uint32_t bytes);
int voodoo_owner_control_ini(struct voodoo_owner *, uint32_t session, unsigned command, void *data, uint32_t bytes,
                             const struct cg_ini_memory *);
int voodoo_owner_control_video(struct voodoo_owner *, uint32_t session, void *, uint32_t bytes,
                               const struct cg_ini_memory *);
int voodoo_owner_pair_video(struct voodoo_owner *, uint32_t session, void *, uint32_t bytes);
int voodoo_owner_query_video(struct voodoo_owner *, uint32_t session, void *, uint32_t bytes,
                             const struct cg_ini_memory *);

/* Decision 5: of the 3D-only boards found, the first in bus order is used;
 * the others are reported and left alone. Returns the index or -1. */
struct voodoo_pci_id { uint16_t vendor, device; };
int voodoo_pick_board(const struct voodoo_pci_id *, unsigned count, unsigned *others);
#endif
