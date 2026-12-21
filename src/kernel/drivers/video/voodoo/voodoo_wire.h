/* SPDX-License-Identifier: MIT. Private copied protocol of the Voodoo
 * Graphics / Voodoo2 GL provider (fx-voodoo12), never installed.
 *
 * The client is the second GL module (Mesa 6.2.1 core (round 3) + drivers/glide over
 * Glide3x sst1 or cvg with the CiukiOS store seam). The Glide init library
 * is not compiled in the client: its entry points that touch PCI
 * configuration, clocks, the DAC, video timing or the pass-through relay
 * become these requests to the kernel owner (voodoo_owner.c), which performs
 * the upstream sequences (voodoo_hw.c). Register, LFB and texture stores
 * become RECORDS (Glide sst1, and Glide cvg inside grLfbLock) or PACKETS
 * (Glide cvg command FIFO ring), verified before they reach the board. */
#ifndef CIUKI_VOODOO_WIRE_H
#define CIUKI_VOODOO_WIRE_H
#include <stdint.h>
#include "../../../../../third_party/glide3x/ciuki/gen/video_settings.h"
/* Family number in ciuki_drm_info.driver: fx-gpuhist round 25, 22, the next
 * free id after 21 (15 is the classic i915's CM_I915_DRIVER_ID, older). */
#define CM_VOODOO_FAMILY 22u
enum {
    CM_VOODOO_QUERY = 0x50,    /* out: cm_voodoo_info (sst1InitGetDeviceInfo) */
    CM_VOODOO_OPEN,            /* in: cm_voodoo_open; out: cm_voodoo_info (MapBoard+Registers+VideoBuffers [+CmdFifo]) */
    CM_VOODOO_RECORDS,         /* in: cm_voodoo_submit, (address, value) pairs */
    CM_VOODOO_PACKETS,         /* in: cm_voodoo_submit, command FIFO packets (Voodoo2) */
    CM_VOODOO_RELAY,           /* in: cm_voodoo_relay (grSstControl / sst1InitVgaPassCtrl) */
    CM_VOODOO_READ,            /* in: cm_voodoo_read; out: RGB565 rows (grLfbReadRegion of the front buffer) */
    CM_VOODOO_GAMMA,           /* in: cm_voodoo_gamma (sst1InitGammaTable) */
    CM_VOODOO_IDLE,            /* sst1InitIdle */
    CM_VOODOO_CLOSE,           /* sst1InitShutdown */
    /* fx-voodoo12 round 2 (Glide client glue, sdk/voodoo/glide): */
    CM_VOODOO_READ_BUFFER,     /* in: cm_voodoo_read_buffer; out: 16-bit rows of the named buffer (grLfbLock READ_ONLY,
                                  grLfbReadRegion: front, back or aux, lfbMode read select) */
    CM_VOODOO_QUERY_INI,       /* copied cm_voodoo_ini: original custom DAC detection */
    CM_VOODOO_OPEN_INI,        /* copied cm_voodoo_ini: detection + video, owned until CLOSE */
    CM_VOODOO_IDENTITY,        /* out: cm_voodoo_info; bound PCI identity only, no hardware access */
    CM_VOODOO_GAMMA_VALUE,     /* copied cm_voodoo_gamma_value; original Gamma/GammaRGB */
    CM_VOODOO_OPEN_VIDEO,      /* copied original resolution/refresh/timing/settings */
    CM_VOODOO_ALLOC_BUFFERS,   /* original CVG buffer selector within OPEN's storage */
    CM_VOODOO_PAIR_VIDEO,      /* same copied video input: result of the peer in OPEN's paired transaction */
    CM_VOODOO_PAIR_READY,      /* completed original SLI setup, all-die idle proof */
    CM_VOODOO_QUERY_VIDEO,     /* copied initialization settings during original discovery */
    CM_VOODOO_LFB_ACCESS,      /* one copied, ordered CPU LFB transaction */
    CM_VOODOO_LFB_TRAP,        /* copied cm_voodoo_lfb_trap: the session's returned-pointer aperture */
    CM_VOODOO_LFB_CHECK,       /* fx-tdfxfin Part 13: no record; the first retired trapped operand's error, cleared */
};
/* Private bus-access boundary. offset is relative to the 4 MiB LFB
 * aperture, never a physical or process pointer. Reads preserve the
 * current hardware selector/origin/swizzle and return value only on
 * success. fx-tdfxfin Part 11: bytes 1, 2 or 4 at any byte offset, one
 * exact operand (voodoo_owner_lfb_operand); a store is admitted when the
 * RECORDS covering its dwords would be. */
#define CM_VOODOO_LFB_LOAD 0u
#define CM_VOODOO_LFB_STORE 1u
struct cm_voodoo_lfb_access {
    uint32_t offset;
    uint32_t bytes;
    uint32_t operation;
    uint32_t value;
};
/* fx-tdfxfin Part 11: the process's own 4 MiB range that Glide's lfb_ptr
 * addresses (the board window's LFB part), reserved without access. enable 1
 * registers it for the open session (page aligned, exactly
 * CM_VOODOO_LFB_TRAP_BYTES, inside user space); 0 removes it. A page fault
 * there executes the instruction in the kernel with each operand inside the
 * range one exact LFB operand (ciuki/user_trap.h), in program order; no
 * device page is mapped into the process. CLOSE and the session's end
 * remove it.
 * Part 13: the kernel's own copies of the process's buffers (read(2),
 * write(2), ReadFile/WriteFile and every other syscall buffer) reach the
 * range the same way, one aligned dword operand at a time (byte and word
 * operands at the edges), as the processor's own accesses would.
 * As on Windows 98, where this pointer is plain board memory, a trapped
 * operand the owner refuses by policy (an LFB store the verifier refuses,
 * -EINVAL), cannot carry out (-EOPNOTSUPP) or whose session was lost
 * (-EPIPE) does not stop the program: the store is dropped, the load reads
 * 0, and the first such error of the session is kept until
 * CM_VOODOO_LFB_CHECK returns it (Glide's grLfbUnlock: the glue latches it
 * as the session's failure). Only no session (-ENODEV) or another process's
 * session (-EACCES) delivers the fault. */
#define CM_VOODOO_LFB_TRAP_BYTES 0x400000u
struct cm_voodoo_lfb_trap {
    uint32_t address;
    uint32_t bytes;
    uint32_t enable;
};
struct cm_voodoo_info {
    uint32_t device, revision, dac, fbi_mb, tmus, tmu_mb[2];
    uint32_t width, height, refresh, ncol, naux, mem_offset;
    uint32_t fifo_start, fifo_bytes;   /* Voodoo2: the address Glide's local jump targets */
    uint32_t fullscreen, lost;
    uint32_t boards, sli, tiles_x;
    uint32_t peer_revision, peer_dac, peer_fbi_mb, peer_tmus, peer_tmu_mb[2];
    int32_t monitor, peer_monitor;  /* original detector; -1 before video/sense */
    uint32_t master_index;         /* normalized logical zero's physical endpoint */
    uint32_t front_buffer;         /* actual selector after completed swaps, never guessed */
};
struct cm_voodoo_open { uint32_t width, height, refresh, ncol, naux, flags; };
struct cm_voodoo_buffers { uint32_t ncol, naux; };
#define CM_VOODOO_OPEN_FULLSCREEN 1u
struct cm_voodoo_submit { uint32_t words, flags; uint32_t data[]; };
struct cm_voodoo_relay { uint32_t fullscreen; };
struct cm_voodoo_read { uint32_t x, y, width, height; };
/* buffer: the lfbMode read select (cvg/incsrc/cvgdefs.h SST_LFB_READFRONTBUFFER 0, BACK 1, AUX 2); the
 * 16-bit pixels follow the record, width * height of them, row after row. */
struct cm_voodoo_read_buffer { uint32_t x, y, width, height, buffer; };
#define CM_VOODOO_READ_FRONT 0u
#define CM_VOODOO_READ_BACK 1u
#define CM_VOODOO_READ_AUX 2u
struct cm_voodoo_gamma { uint8_t red[32], green[32], blue[32]; };
/* Fixed-width binary64 encodings avoid native/target double alignment.
 * Settings, in R/G/B/global order, are the resolved process/registry/file
 * strings. A zero length means absent; other lengths include one final NUL.
 * The complete payload is validated before I/O, never retained by pointer.
 * On success table contains the actual loaded control points. */
#define CM_VOODOO_GAMMA_SCALAR 0u
#define CM_VOODOO_GAMMA_RGB 1u
struct cm_voodoo_gamma_value {
    uint32_t kind;
    uint32_t value_bits[3][2];
    uint32_t setting_bytes[4];
    struct cm_voodoo_gamma table;
    char settings[];
};
/* These private requests do not change the existing QUERY/OPEN records.
 * Text is copied and parsed before hardware access; it contains DAC/CFG
 * records, never process pointers or arbitrary MMIO/config addresses. */
#define CM_VOODOO_INI_MAX_TEXT (1024u * 1024u)
struct cm_voodoo_ini {
    struct cm_voodoo_info info;       /* output */
    struct cm_voodoo_open open;       /* input for OPEN_INI only */
    uint32_t text_bytes;
    char text[];
};
/* Every field of the original per-chip timing, without native float or
 * pointer alignment. SST-1 lacks tilesInX/refreshRate/miscCtrl;
 * CVG lacks tilesInX_Over2 and the three memory-FIFO entry fields. */
struct cm_voodoo_timing {
    uint32_t mem_offset;
    uint32_t tiles_x;
    uint32_t tiles_x_over2;
    uint32_t hsync_on;
    uint32_t hsync_off;
    uint32_t vsync_on;
    uint32_t vsync_off;
    uint32_t hback;
    uint32_t vback;
    uint32_t width;
    uint32_t height;
    uint32_t refresh;
    uint32_t misc;
    uint32_t vfifo;
    uint32_t memfifo[3];
    uint32_t ok16;
    uint32_t ok24;
    uint32_t clock16_bits;
    uint32_t clock24_bits;
};
/* info is first for the existing OPEN output/logging convention. data holds
 * each resolved setting (length includes its sole final NUL; zero absent),
 * then original INI text. The validated owned copy lives through CLOSE. */
struct cm_voodoo_video {
    struct cm_voodoo_info info;
    struct cm_voodoo_gamma table; /* output: actual original default gamma */
    uint32_t resolution;
    uint32_t refresh;
    uint32_t ncol;
    uint32_t naux;
    uint32_t flags;
    uint32_t timing_present;
    struct cm_voodoo_timing timing;
    uint32_t setting_bytes[CM_VOODOO_VIDEO_SETTINGS];
    uint32_t text_bytes;
    char data[];
};
#endif
