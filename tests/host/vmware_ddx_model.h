/* Register-level model of the VMware SVGA II device (PCI 15ad:0405) for the
 * xf86-video-vmware 13.4.0 DDX port host tests (fx-svga round 2).
 * SPDX-License-Identifier: MIT
 *
 * Written from the protocol documentation of the MIT-licensed VMware headers
 * the driver ships (third_party/xf86-video-vmware-13.4.0/upstream/src/
 * svga_reg.h, guest_os.h), not from the driver's code: the index/value port
 * pair, the register file and its read-only values, the FIFO and its
 * synchronization registers ("FIFO Synchronization Registers",
 * svga_reg.h:620-690: SYNC sets BUSY, every BUSY read processes some
 * commands, BUSY reads 0 once the FIFO is drained), SVGA_CMD_UPDATE copying
 * the guest framebuffer at FB_OFFSET to the host's screen (svga_reg.h:
 * 1046-1070), the AND/XOR and alpha cursor definitions (:1104-1157), the
 * cursor bypass registers (:50-58) and the legacy topology registers
 * (:158-165). Every protocol number names its header line; the host test
 * (tests/host/test_vmware_ddx.py) checks each citation.
 *
 * Profiles:
 *   SVGA_VBOX      VirtualBox VMSVGA's device capabilities (VirtualBox
 *                  b6bea72 src/VBox/Devices/Graphics/DevVGA-SVGA.cpp:8077-
 *                  8091, vmsvgaR3GetCaps) with the header semantics above;
 *   SVGA_QEMU_V11  stock QEMU v11.0.0 hw/display/vmware_vga.c: capabilities
 *                  :898-911 (HW_RECT_ACCEL, HW_FILL_ACCEL, HW_MOUSE_ACCEL),
 *                  64 KiB FIFO (:118), 2368x1770 maximum (:223-224), FIFO
 *                  validity rules (:562-596), SYNC runs the whole FIFO and
 *                  BUSY reads the "syncing" flag (:924-931, :1052-1055,
 *                  :617-797), FB_SIZE = VRAM size (:890-896), MEM_REGS,
 *                  PITCHLOCK and palette read 0 (:957-961), BITS_PER_PIXEL
 *                  writes other than 32 clear CONFIG_DONE (:1035-1042),
 *                  CURSOR_ON (:1080-1088), other registers "Bad register"
 *                  (:964-971, :1097-1104);
 *   SVGA_VARIANT   a protocol variant (not a claim about a product) that
 *                  reaches the driver's other paths: 8-bit emulation (guest
 *                  chosen bits per pixel), legacy multi-monitor topology,
 *                  pitch lock, alpha cursor;
 *   SVGA_VMWARE_WS fx-vmsvga: the capability word VMware Workstation 26.0.1
 *                  reported to the 1.0.0-beta.1 install (published profile
 *                  scripts/vm/ciukios-vmware.vmx.in, 32 MiB VRAM; serial
 *                  "vmwgfx preflight ... caps=01ffc3e2"), with the header
 *                  semantics above. Its FIFO size and register count are not
 *                  in the record (assumption: 256 KiB, 291 registers). The
 *                  asynchronous SYNC of current VMware products ("makes a
 *                  channel call which asynchronously wakes up the MKS
 *                  thread", svga_reg.h:620-690) is reached through
 *                  stale_syncs below.
 * stale_syncs (any profile): the next stale_syncs SYNC writes are answered
 *   BUSY 0 at their first BUSY read with nothing consumed, as a completion
 *   signalled for an earlier wake-up would be. Assumption reproducing the
 *   counters of the VMware record (windows=9 cursor_images=9
 *   window_failures=1 reason=ddx_fault: a definition sent, BUSY read 0, the
 *   FIFO not empty); not a claim about the product's internals.
 * Model choices not stated by a header are marked "assumption". It is a
 * test double, never evidence about a hypervisor. */
#ifndef VMWARE_DDX_MODEL_H
#define VMWARE_DDX_MODEL_H
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vmware_port.h"

/* ---- protocol numbers (upstream/src/svga_reg.h, guest_os.h) ---- */
#define SVGA_REG_ENABLE_ENABLE 1u             /* svga_reg.h:45 SVGA_REG_ENABLE_ENABLE */
#define SVGA_CURSOR_ON_HIDE 0u                /* svga_reg.h:55 SVGA_CURSOR_ON_HIDE */
#define SVGA_CURSOR_ON_SHOW 1u                /* svga_reg.h:56 SVGA_CURSOR_ON_SHOW */
#define SVGA_CURSOR_ON_REMOVE_FROM_FB 2u      /* svga_reg.h:57 SVGA_CURSOR_ON_REMOVE_FROM_FB */
#define SVGA_CURSOR_ON_RESTORE_TO_FB 3u       /* svga_reg.h:58 SVGA_CURSOR_ON_RESTORE_TO_FB */
#define SVGA_MAGIC 0x900000u                  /* svga_reg.h:80 SVGA_MAGIC */
#define SVGA_ID_2 (SVGA_MAGIC << 8 | 2u)      /* svga_reg.h:85 SVGA_ID_2 */
#define SVGA_ID_1 (SVGA_MAGIC << 8 | 1u)      /* svga_reg.h:90 SVGA_ID_1 */
#define SVGA_ID_0 (SVGA_MAGIC << 8 | 0u)      /* svga_reg.h:94 SVGA_ID_0 */
#define SVGA_INDEX_PORT 0u                    /* svga_reg.h:100 SVGA_INDEX_PORT */
#define SVGA_VALUE_PORT 1u                    /* svga_reg.h:101 SVGA_VALUE_PORT */
#define SVGA_REG_ID 0u                        /* svga_reg.h:120 SVGA_REG_ID */
#define SVGA_REG_ENABLE 1u                    /* svga_reg.h:121 SVGA_REG_ENABLE */
#define SVGA_REG_WIDTH 2u                     /* svga_reg.h:122 SVGA_REG_WIDTH */
#define SVGA_REG_HEIGHT 3u                    /* svga_reg.h:123 SVGA_REG_HEIGHT */
#define SVGA_REG_MAX_WIDTH 4u                 /* svga_reg.h:124 SVGA_REG_MAX_WIDTH */
#define SVGA_REG_MAX_HEIGHT 5u                /* svga_reg.h:125 SVGA_REG_MAX_HEIGHT */
#define SVGA_REG_DEPTH 6u                     /* svga_reg.h:126 SVGA_REG_DEPTH */
#define SVGA_REG_BITS_PER_PIXEL 7u            /* svga_reg.h:127 SVGA_REG_BITS_PER_PIXEL */
#define SVGA_REG_PSEUDOCOLOR 8u               /* svga_reg.h:128 SVGA_REG_PSEUDOCOLOR */
#define SVGA_REG_RED_MASK 9u                  /* svga_reg.h:129 SVGA_REG_RED_MASK */
#define SVGA_REG_GREEN_MASK 10u               /* svga_reg.h:130 SVGA_REG_GREEN_MASK */
#define SVGA_REG_BLUE_MASK 11u                /* svga_reg.h:131 SVGA_REG_BLUE_MASK */
#define SVGA_REG_BYTES_PER_LINE 12u           /* svga_reg.h:132 SVGA_REG_BYTES_PER_LINE */
#define SVGA_REG_FB_START 13u                 /* svga_reg.h:133 SVGA_REG_FB_START */
#define SVGA_REG_FB_OFFSET 14u                /* svga_reg.h:134 SVGA_REG_FB_OFFSET */
#define SVGA_REG_VRAM_SIZE 15u                /* svga_reg.h:135 SVGA_REG_VRAM_SIZE */
#define SVGA_REG_FB_SIZE 16u                  /* svga_reg.h:136 SVGA_REG_FB_SIZE */
#define SVGA_REG_CAPABILITIES 17u             /* svga_reg.h:140 SVGA_REG_CAPABILITIES */
#define SVGA_REG_MEM_START 18u                /* svga_reg.h:141 SVGA_REG_MEM_START */
#define SVGA_REG_MEM_SIZE 19u                 /* svga_reg.h:142 SVGA_REG_MEM_SIZE */
#define SVGA_REG_CONFIG_DONE 20u              /* svga_reg.h:143 SVGA_REG_CONFIG_DONE */
#define SVGA_REG_SYNC 21u                     /* svga_reg.h:144 SVGA_REG_SYNC */
#define SVGA_REG_BUSY 22u                     /* svga_reg.h:145 SVGA_REG_BUSY */
#define SVGA_REG_GUEST_ID 23u                 /* svga_reg.h:146 SVGA_REG_GUEST_ID */
#define SVGA_REG_CURSOR_ID 24u                /* svga_reg.h:147 SVGA_REG_CURSOR_ID */
#define SVGA_REG_CURSOR_X 25u                 /* svga_reg.h:148 SVGA_REG_CURSOR_X */
#define SVGA_REG_CURSOR_Y 26u                 /* svga_reg.h:149 SVGA_REG_CURSOR_Y */
#define SVGA_REG_CURSOR_ON 27u                /* svga_reg.h:150 SVGA_REG_CURSOR_ON */
#define SVGA_REG_HOST_BITS_PER_PIXEL 28u      /* svga_reg.h:151 SVGA_REG_HOST_BITS_PER_PIXEL */
#define SVGA_REG_SCRATCH_SIZE 29u             /* svga_reg.h:152 SVGA_REG_SCRATCH_SIZE */
#define SVGA_REG_MEM_REGS 30u                 /* svga_reg.h:153 SVGA_REG_MEM_REGS */
#define SVGA_REG_NUM_DISPLAYS 31u             /* svga_reg.h:154 SVGA_REG_NUM_DISPLAYS */
#define SVGA_REG_PITCHLOCK 32u                /* svga_reg.h:155 SVGA_REG_PITCHLOCK */
#define SVGA_REG_IRQMASK 33u                  /* svga_reg.h:156 SVGA_REG_IRQMASK */
#define SVGA_REG_NUM_GUEST_DISPLAYS 34u       /* svga_reg.h:159 SVGA_REG_NUM_GUEST_DISPLAYS */
#define SVGA_REG_DISPLAY_ID 35u               /* svga_reg.h:160 SVGA_REG_DISPLAY_ID */
#define SVGA_REG_DISPLAY_IS_PRIMARY 36u       /* svga_reg.h:161 SVGA_REG_DISPLAY_IS_PRIMARY */
#define SVGA_REG_DISPLAY_POSITION_X 37u       /* svga_reg.h:162 SVGA_REG_DISPLAY_POSITION_X */
#define SVGA_REG_DISPLAY_POSITION_Y 38u       /* svga_reg.h:163 SVGA_REG_DISPLAY_POSITION_Y */
#define SVGA_REG_DISPLAY_WIDTH 39u            /* svga_reg.h:164 SVGA_REG_DISPLAY_WIDTH */
#define SVGA_REG_DISPLAY_HEIGHT 40u           /* svga_reg.h:165 SVGA_REG_DISPLAY_HEIGHT */
#define SVGA_REG_TRACES 45u                   /* svga_reg.h:173 SVGA_REG_TRACES */
#define SVGA_PALETTE_BASE 1024u               /* svga_reg.h:178 SVGA_PALETTE_BASE */
#define SVGA_CAP_RECT_COPY 0x00000002u        /* svga_reg.h:431 SVGA_CAP_RECT_COPY */
#define SVGA_CAP_CURSOR 0x00000020u           /* svga_reg.h:432 SVGA_CAP_CURSOR */
#define SVGA_CAP_CURSOR_BYPASS 0x00000040u    /* svga_reg.h:433 SVGA_CAP_CURSOR_BYPASS */
#define SVGA_CAP_CURSOR_BYPASS_2 0x00000080u  /* svga_reg.h:434 SVGA_CAP_CURSOR_BYPASS_2 */
#define SVGA_CAP_8BIT_EMULATION 0x00000100u   /* svga_reg.h:435 SVGA_CAP_8BIT_EMULATION */
#define SVGA_CAP_ALPHA_CURSOR 0x00000200u     /* svga_reg.h:436 SVGA_CAP_ALPHA_CURSOR */
#define SVGA_CAP_3D 0x00004000u               /* svga_reg.h:437 SVGA_CAP_3D */
#define SVGA_CAP_EXTENDED_FIFO 0x00008000u    /* svga_reg.h:438 SVGA_CAP_EXTENDED_FIFO */
#define SVGA_CAP_MULTIMON 0x00010000u         /* svga_reg.h:439 SVGA_CAP_MULTIMON */
#define SVGA_CAP_PITCHLOCK 0x00020000u        /* svga_reg.h:440 SVGA_CAP_PITCHLOCK */
#define SVGA_CAP_IRQMASK 0x00040000u          /* svga_reg.h:441 SVGA_CAP_IRQMASK */
#define SVGA_CAP_DISPLAY_TOPOLOGY 0x00080000u /* svga_reg.h:442 SVGA_CAP_DISPLAY_TOPOLOGY */
#define SVGA_CAP_GMR 0x00100000u              /* svga_reg.h:443 SVGA_CAP_GMR */
#define SVGA_CAP_TRACES 0x00200000u           /* svga_reg.h:444 SVGA_CAP_TRACES */
#define SVGA_CAP_GMR2 0x00400000u             /* svga_reg.h:445 SVGA_CAP_GMR2 */
#define SVGA_CAP_SCREEN_OBJECT_2 0x00800000u  /* svga_reg.h:446 SVGA_CAP_SCREEN_OBJECT_2 */
#define SVGA_FIFO_MIN 0u                      /* svga_reg.h:470 SVGA_FIFO_MIN */
#define SVGA_FIFO_MAX 1u                      /* svga_reg.h:471 SVGA_FIFO_MAX */
#define SVGA_FIFO_NEXT_CMD 2u                 /* svga_reg.h:472 SVGA_FIFO_NEXT_CMD */
#define SVGA_FIFO_STOP 3u                     /* svga_reg.h:473 SVGA_FIFO_STOP */
#define SVGA_FIFO_CAPABILITIES 4u             /* svga_reg.h:489 SVGA_FIFO_CAPABILITIES */
#define SVGA_FIFO_CAP_VIDEO 0x8u              /* svga_reg.h:820 SVGA_FIFO_CAP_VIDEO */
#define SVGA_FIFO_CAP_ESCAPE 0x20u            /* svga_reg.h:822 SVGA_FIFO_CAP_ESCAPE */
#define SVGA_CMD_UPDATE 1u                    /* svga_reg.h:1022 SVGA_CMD_UPDATE */
#define SVGA_CMD_RECT_COPY 3u                 /* svga_reg.h:1023 SVGA_CMD_RECT_COPY */
#define SVGA_CMD_DEFINE_CURSOR 19u            /* svga_reg.h:1024 SVGA_CMD_DEFINE_CURSOR */
#define SVGA_CMD_DEFINE_ALPHA_CURSOR 22u      /* svga_reg.h:1025 SVGA_CMD_DEFINE_ALPHA_CURSOR */
#define SVGA_CMD_ESCAPE 33u                   /* svga_reg.h:1029 SVGA_CMD_ESCAPE */
#define SVGA_INVALID_DISPLAY_ID 0xffffffffu   /* svga_reg.h:1193 SVGA_INVALID_DISPLAY_ID */
#define GUEST_OS_BASE 0x5000u                 /* guest_os.h:12 GUEST_OS_BASE */
#define GUEST_OS_LINUX (GUEST_OS_BASE + 8u)   /* guest_os.h:21 GUEST_OS_LINUX */
/* QEMU's own name for capability bit 0 (QEMU v11.0.0 vmware_vga.c:172,
 * SVGA_CAP_RECT_FILL; svga_reg.h of the driver no longer names it). */
#define QEMU_SVGA_CAP_RECT_FILL 0x00000001u
/* The value Linux 6.1.100 and Mesa 21.3.9 give SVGA_FIFO_NUM_REGS
 * (tests/host/vmwgfx_svga_model.h); a legacy driver only places SVGA_FIFO_MIN
 * there. Assumption for the VirtualBox and variant profiles. */
#define MODEL_FIFO_NUM_REGS 291u
/* SVGA_REG_CAPABILITIES of the VMware Workstation 26.0.1 record
 * (build/codex/vmware-cd-install-serial.txt, "caps=01ffc3e2"): every
 * capability the driver's header names (svga_reg.h:431-446, RECT_COPY to
 * SCREEN_OBJECT_2) plus bit 24, which that header does not name (Linux 6.1
 * device_include/svga_reg.h: SVGA_CAP_COMMAND_BUFFERS). */
#define MODEL_VMWARE_WS_CAPS 0x01ffc3e2u
#define MODEL_CAP_BIT24 0x01000000u

#define DEV_IO 0xD000u           /* PCI BAR0, 16 I/O ports */
#define DEV_FB 0xE0000000u       /* PCI BAR1, video memory */
#define DEV_FIFO 0xE8000000u     /* PCI BAR2, the FIFO */
#define DEV_GUARD 4096u
#define CURSOR_WORDS (64u * 64u) /* largest definition kept */

enum svga_profile { SVGA_VBOX, SVGA_QEMU_V11, SVGA_VARIANT, SVGA_VMWARE_WS };
enum { T_IDX = 1, T_VAL_W, T_VAL_R, T_VGA_W, T_VGA_R, T_CMD };
struct dev_event { uint8_t kind; uint32_t reg, value; };
struct svga {
    enum svga_profile profile;
    uint32_t caps, fifo_caps, host_bpp, host_depth, vram_bytes, fifo_bytes, max_w, max_h, mem_regs, scratch_size;
    /* registers */
    uint32_t index, id, enable, width, height, bpp, config_done, guest_id, pitchlock, irqmask, traces;
    uint32_t cursor_id, cursor_x, cursor_y, cursor_on;
    uint32_t num_guest_displays, display_id;
    struct { uint32_t primary, x, y, w, h; bool set; } display[8];
    uint32_t palette[768], scratch[64];
    /* FIFO processing */
    bool busy, wedged;
    unsigned burst;                    /* commands per BUSY read (header: "no guarantee") */
    unsigned stale_syncs, stale_answers; /* SYNCs answered BUSY 0 with nothing consumed (assumption) */
    bool stale;                        /* the current SYNC is one of them */
    /* memories */
    uint8_t *vram, *screen, vga[0x10000];
    uint32_t *fifo;
    /* the host's view: last SVGA_CMD_UPDATE copies */
    unsigned updates, syncs, busy_reads, commands, bad_commands, fifo_invalid, update_out_of_bounds, escapes;
    int last_update[4];
    /* cursor */
    struct {
        uint32_t id, hot_x, hot_y, w, h, and_depth, xor_depth;
        uint32_t and_mask[CURSOR_WORDS], xor_mask[CURSOR_WORDS * 32 / 32];
        uint32_t argb[CURSOR_WORDS];
        bool alpha;
    } cur;
    unsigned cursor_defs, alpha_defs, cursor_on_writes;
    /* VGA register file */
    uint8_t misc, enable_vga, feature, sr_index, sr[256], cr_index, cr[256], gr_index, gr[256], ar_index, ar[32];
    bool ar_data;
    uint8_t dac_mask, dac_read, dac_write, dac[768];
    unsigned dac_read_phase, dac_write_phase;
    /* platform bookkeeping */
    uint64_t now_us;
    unsigned maps[3], unmaps[3], live_allocs, logs, guest_errors;
    bool bad_access, bad_map, refuse_fifo_map, refuse_fb_map;
    char bad_what[120], last_log[240];
    struct dev_event *trace;
    unsigned events, capacity;
};

static void dev_trace(struct svga *d, unsigned kind, uint32_t reg, uint32_t value)
{
    if (d->events == d->capacity) {
        d->capacity = d->capacity ? d->capacity * 2 : 4096;
        d->trace = realloc(d->trace, d->capacity * sizeof(*d->trace));
        if (!d->trace) abort();
    }
    d->trace[d->events++] = (struct dev_event){(uint8_t)kind, reg, value};
}
/* FNV-1a over everything the device was told (register and VGA writes,
 * consumed FIFO words): the order the driver programs it in. */
__attribute__((unused)) static uint64_t dev_digest(const struct svga *d, unsigned from)
{
    uint64_t h = 1469598103934665603ull;
    for (unsigned i = from; i < d->events; i++) {
        const struct dev_event *e = &d->trace[i];
        if (e->kind == T_VAL_R || e->kind == T_VGA_R) continue;
        uint32_t words[3] = {e->kind, e->reg, e->value};
        for (unsigned b = 0; b < 12; b++) { h ^= ((const uint8_t *)words)[b]; h *= 1099511628211ull; }
    }
    return h;
}
static void dev_bad(struct svga *d, const char *what, uint32_t a, uint32_t b)
{
    if (!d->bad_access) snprintf(d->bad_what, sizeof(d->bad_what), "%s 0x%x 0x%x", what, a, b);
    d->bad_access = true;
}
static void dev_guest_error(struct svga *d, const char *what, uint32_t reg)
{
    /* QEMU logs "Bad register" (LOG_GUEST_ERROR) and carries on. */
    d->guest_errors++;
    if (d->profile != SVGA_QEMU_V11) dev_bad(d, what, reg, 0);
}
static unsigned dev_bytes_pp(const struct svga *d) { return (d->bpp + 7) / 8; }
static uint32_t dev_pitch(const struct svga *d)
{
    if (d->profile == SVGA_QEMU_V11) return d->bpp * d->width / 8;
    return d->pitchlock ? d->pitchlock : d->width * dev_bytes_pp(d);
}
static uint32_t dev_depth(const struct svga *d)
{
    if (d->profile == SVGA_QEMU_V11) return d->bpp == 32 ? 24 : d->bpp;
    if (!(d->caps & SVGA_CAP_8BIT_EMULATION)) return d->host_depth;
    return d->bpp == 32 ? 24 : d->bpp; /* assumption: depth follows the guest's bits per pixel */
}
static uint32_t dev_mask(const struct svga *d, unsigned which)
{
    static const uint32_t m16[3] = {0xf800, 0x07e0, 0x001f}, m32[3] = {0xff0000, 0x00ff00, 0x0000ff};
    if (d->bpp == 8) return 0;
    return d->bpp == 16 ? m16[which] : m32[which];
}

/* ---- FIFO ---- */
static unsigned fifo_pending(struct svga *d)
{
    uint32_t min = d->fifo[SVGA_FIFO_MIN], max = d->fifo[SVGA_FIFO_MAX];
    uint32_t next = d->fifo[SVGA_FIFO_NEXT_CMD], stop = d->fifo[SVGA_FIFO_STOP];
    int64_t n = (int64_t)next - (int64_t)stop;
    if (n < 0) n += (int64_t)max - (int64_t)min;
    return (unsigned)(n / 4);
}
/* svga_reg.h:470-473 and :471 "The distance from MIN to MAX must be at least
 * 10K" (QEMU checks the same, vmware_vga.c:562-596). */
static bool fifo_valid(struct svga *d)
{
    uint32_t min = d->fifo[SVGA_FIFO_MIN], max = d->fifo[SVGA_FIFO_MAX];
    uint32_t next = d->fifo[SVGA_FIFO_NEXT_CMD], stop = d->fifo[SVGA_FIFO_STOP];
    if ((min | max | next | stop) & 3) return false;
    if (min < 16 || max > d->fifo_bytes || min >= max || max < min + 10 * 1024) return false;
    if (next < min || next >= max || stop < min || stop >= max) return false;
    return true;
}
static uint32_t fifo_word(struct svga *d, uint32_t *stop)
{
    uint32_t v = d->fifo[*stop / 4];
    *stop += 4;
    if (*stop >= d->fifo[SVGA_FIFO_MAX]) *stop = d->fifo[SVGA_FIFO_MIN];
    return v;
}
static void dev_update(struct svga *d, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    d->updates++;
    d->last_update[0] = (int)x; d->last_update[1] = (int)y; d->last_update[2] = (int)w; d->last_update[3] = (int)h;
    if (x > d->width || y > d->height || w > d->width - x || h > d->height - y) { d->update_out_of_bounds++; return; }
    uint32_t pitch = dev_pitch(d), bytes = dev_bytes_pp(d);
    for (uint32_t row = y; row < y + h; row++) {
        uint64_t at = (uint64_t)row * pitch + (uint64_t)x * bytes;
        if (at + (uint64_t)w * bytes > d->vram_bytes) { d->update_out_of_bounds++; return; }
        memcpy(d->screen + at, d->vram + at, (size_t)w * bytes);
    }
}
/* One command, or false when it is incomplete (the host waits for the rest,
 * as QEMU's "rewind", vmware_vga.c:787-790) or the FIFO desynchronised. */
static bool fifo_command(struct svga *d)
{
    uint32_t stop = d->fifo[SVGA_FIFO_STOP];
    unsigned have = fifo_pending(d);
    if (!have) return false;
    uint32_t cmd = fifo_word(d, &stop), words = 1;
    uint32_t a[7] = {0};
#define NEED(n) do { if (have < (n)) return false; } while (0)
    switch (cmd) {
    case SVGA_CMD_UPDATE: /* x, y, width, height (svga_reg.h:1072-1080) */
        NEED(5);
        for (unsigned i = 0; i < 4; i++) a[i] = fifo_word(d, &stop);
        words = 5;
        dev_trace(d, T_CMD, cmd, a[0] ^ a[1] << 8 ^ a[2] << 16 ^ a[3] << 24);
        dev_update(d, a[0], a[1], a[2], a[3]);
        break;
    case SVGA_CMD_DEFINE_CURSOR: { /* SVGAFifoCmdDefineCursor, then AND and XOR scanlines (:1104-1129) */
        NEED(8);
        for (unsigned i = 0; i < 7; i++) a[i] = fifo_word(d, &stop);
        uint32_t w = a[3], h = a[4];
        uint32_t and_words = ((w * a[5] + 31) / 32) * h, xor_words = ((w * a[6] + 31) / 32) * h;
        if (!(d->caps & SVGA_CAP_CURSOR) || w > 64 || h > 64 || (a[5] != 1 && a[5] != d->bpp) ||
            (a[6] != 1 && a[6] != d->bpp)) {
            dev_bad(d, "DEFINE_CURSOR", w, h);
            d->bad_commands++;
            return false;
        }
        NEED(8 + and_words + xor_words);
        /* id: the header says "Reserved, must be zero" (svga_reg.h:1118); the
         * driver sends its MOUSE_ID 1 (vmware.h:205). Recorded, accepted. */
        d->cur.id = a[0]; d->cur.hot_x = a[1]; d->cur.hot_y = a[2]; d->cur.w = w; d->cur.h = h;
        d->cur.and_depth = a[5]; d->cur.xor_depth = a[6]; d->cur.alpha = false;
        for (uint32_t i = 0; i < and_words; i++) d->cur.and_mask[i] = fifo_word(d, &stop);
        for (uint32_t i = 0; i < xor_words; i++) d->cur.xor_mask[i] = fifo_word(d, &stop);
        words = 8 + and_words + xor_words;
        dev_trace(d, T_CMD, cmd, w << 16 | h);
        d->cursor_defs++;
        break;
    }
    case SVGA_CMD_DEFINE_ALPHA_CURSOR: /* SVGAFifoCmdDefineAlphaCursor, then w*h BGRA words (:1133-1157) */
        NEED(6);
        for (unsigned i = 0; i < 5; i++) a[i] = fifo_word(d, &stop);
        if (!(d->caps & SVGA_CAP_ALPHA_CURSOR) || a[3] > 64 || a[4] > 64 || !a[3] || !a[4]) {
            dev_bad(d, "DEFINE_ALPHA_CURSOR", a[3], a[4]);
            d->bad_commands++;
            return false;
        }
        NEED(6 + a[3] * a[4]);
        d->cur.id = a[0]; d->cur.hot_x = a[1]; d->cur.hot_y = a[2]; d->cur.w = a[3]; d->cur.h = a[4];
        d->cur.alpha = true;
        for (uint32_t i = 0; i < a[3] * a[4]; i++) d->cur.argb[i] = fifo_word(d, &stop);
        words = 6 + a[3] * a[4];
        dev_trace(d, T_CMD, cmd, a[3] << 16 | a[4]);
        d->alpha_defs++;
        break;
    case SVGA_CMD_ESCAPE: /* SVGAFifoCmdEscape: nsid, size, then size bytes (:1228-1243) */
        NEED(3);
        a[0] = fifo_word(d, &stop); a[1] = fifo_word(d, &stop);
        if (!(d->fifo_caps & SVGA_FIFO_CAP_ESCAPE) || (a[1] & 3) || a[1] > 4096) {
            dev_bad(d, "ESCAPE", a[0], a[1]);
            d->bad_commands++;
            return false;
        }
        NEED(3 + a[1] / 4);
        for (uint32_t i = 0; i < a[1] / 4; i++) (void)fifo_word(d, &stop); /* video overlay commands: recorded only */
        dev_trace(d, T_CMD, cmd, a[0] ^ a[1] << 16);
        d->escapes++;
        break;
    default:
        /* Not advertised to this driver: the stream is desynchronised. */
        dev_bad(d, "FIFO command", cmd, stop);
        d->bad_commands++;
        return false;
    }
#undef NEED
    (void)words;
    d->fifo[SVGA_FIFO_STOP] = stop;
    d->commands++;
    return true;
}
/* Process up to `count` commands (0: all). */
static void fifo_run(struct svga *d, unsigned count)
{
    if (!d->config_done) return;
    if (d->profile == SVGA_QEMU_V11 && !d->enable) return; /* vmware_vga.c:566-568 */
    if (!fifo_valid(d)) { d->fifo_invalid++; return; }
    for (unsigned n = 0; (!count || n < count) && fifo_command(d); n++) {}
}

/* ---- SVGA registers ---- */
static uint32_t dev_value_read(struct svga *d)
{
    uint32_t r = d->index;
    bool qemu = d->profile == SVGA_QEMU_V11;
    if (r >= SVGA_PALETTE_BASE && r < SVGA_PALETTE_BASE + 768) return qemu ? 0 : d->palette[r - SVGA_PALETTE_BASE];
    if (r >= SVGA_PALETTE_BASE + 768 && r < SVGA_PALETTE_BASE + 768 + d->scratch_size)
        return d->scratch[r - SVGA_PALETTE_BASE - 768];
    switch (r) {
    case SVGA_REG_ID: return d->id;
    case SVGA_REG_ENABLE: return d->enable;
    case SVGA_REG_WIDTH: return d->width;
    case SVGA_REG_HEIGHT: return d->height;
    case SVGA_REG_MAX_WIDTH: return d->max_w;
    case SVGA_REG_MAX_HEIGHT: return d->max_h;
    case SVGA_REG_DEPTH: return dev_depth(d);
    case SVGA_REG_BITS_PER_PIXEL: return d->bpp;
    case SVGA_REG_PSEUDOCOLOR: return d->bpp == 8;
    case SVGA_REG_RED_MASK: return dev_mask(d, 0);
    case SVGA_REG_GREEN_MASK: return dev_mask(d, 1);
    case SVGA_REG_BLUE_MASK: return dev_mask(d, 2);
    case SVGA_REG_BYTES_PER_LINE: return dev_pitch(d);
    case SVGA_REG_FB_START: return DEV_FB;
    case SVGA_REG_FB_OFFSET: return 0;
    case SVGA_REG_VRAM_SIZE: return d->vram_bytes;
    case SVGA_REG_FB_SIZE: return qemu ? d->vram_bytes : dev_pitch(d) * d->height;
    case SVGA_REG_CAPABILITIES: return d->caps;
    case SVGA_REG_MEM_START: return DEV_FIFO;
    case SVGA_REG_MEM_SIZE: return d->fifo_bytes;
    case SVGA_REG_CONFIG_DONE: return d->config_done;
    case SVGA_REG_SYNC: return d->busy;
    case SVGA_REG_BUSY:
        d->busy_reads++;
        if (d->wedged) return 1;
        if (d->stale && d->busy) { d->stale = false; d->busy = false; d->stale_answers++; return 0; }
        if (!qemu && d->busy) {
            fifo_run(d, d->burst);
            if (!fifo_pending(d) || !d->config_done) d->busy = false;
        }
        return d->busy;
    case SVGA_REG_GUEST_ID: return d->guest_id;
    case SVGA_REG_CURSOR_ID: return d->cursor_id;
    case SVGA_REG_CURSOR_X: return d->cursor_x;
    case SVGA_REG_CURSOR_Y: return d->cursor_y;
    case SVGA_REG_CURSOR_ON: return d->cursor_on;
    case SVGA_REG_HOST_BITS_PER_PIXEL: return d->host_bpp;
    case SVGA_REG_SCRATCH_SIZE: return d->scratch_size;
    case SVGA_REG_MEM_REGS: return qemu || !(d->caps & SVGA_CAP_EXTENDED_FIFO) ? 0 : d->mem_regs;
    case SVGA_REG_NUM_DISPLAYS: return qemu ? 0 : 1;
    case SVGA_REG_PITCHLOCK:
        if (qemu) return 0;
        if (!(d->caps & SVGA_CAP_PITCHLOCK)) break;
        return d->pitchlock;
    case SVGA_REG_IRQMASK: if (d->caps & SVGA_CAP_IRQMASK) return d->irqmask; break;
    case SVGA_REG_TRACES: if (d->caps & SVGA_CAP_TRACES) return d->traces; break;
    case SVGA_REG_NUM_GUEST_DISPLAYS: if (d->caps & SVGA_CAP_DISPLAY_TOPOLOGY) return d->num_guest_displays; break;
    case SVGA_REG_DISPLAY_ID: if (d->caps & SVGA_CAP_DISPLAY_TOPOLOGY) return d->display_id; break;
    default: break;
    }
    dev_guest_error(d, "read of unimplemented register", r);
    return 0;
}
static void dev_topology_reset(struct svga *d)
{
    /* vmware.c:957-962 relies on it: WIDTH/HEIGHT writes reset the topology. */
    d->num_guest_displays = 0;
    memset(d->display, 0, sizeof(d->display));
}
static void dev_value_write(struct svga *d, uint32_t v)
{
    uint32_t r = d->index;
    bool qemu = d->profile == SVGA_QEMU_V11;
    if (r >= SVGA_PALETTE_BASE && r < SVGA_PALETTE_BASE + 768) {
        if (!qemu) d->palette[r - SVGA_PALETTE_BASE] = v;
        return;
    }
    if (r >= SVGA_PALETTE_BASE + 768 && r < SVGA_PALETTE_BASE + 768 + d->scratch_size) {
        d->scratch[r - SVGA_PALETTE_BASE - 768] = v;
        return;
    }
    switch (r) {
    case SVGA_REG_ID:
        /* SVGA_ID_2 devices accept ID_0, ID_1 and ID_2 (the driver's
         * VMXGetVMwareSvgaId protocol; QEMU vmware_vga.c:998-1002). */
        if (v == SVGA_ID_0 || v == SVGA_ID_1 || v == SVGA_ID_2) d->id = v;
        return;
    case SVGA_REG_ENABLE: d->enable = v; return;
    case SVGA_REG_WIDTH:
        if (v <= d->max_w) { d->width = v; dev_topology_reset(d); }
        else d->guest_errors++;
        return;
    case SVGA_REG_HEIGHT:
        if (v <= d->max_h) { d->height = v; dev_topology_reset(d); }
        else d->guest_errors++;
        return;
    case SVGA_REG_BITS_PER_PIXEL:
        if (qemu) { if (v != 32) { d->guest_errors++; d->config_done = 0; } return; }
        if ((d->caps & SVGA_CAP_8BIT_EMULATION) && (v == 8 || v == 16 || v == 32)) d->bpp = v;
        else if (v != d->host_bpp) d->guest_errors++; /* assumption: ignored */
        return;
    case SVGA_REG_CONFIG_DONE:
        d->config_done = v != 0;
        if (d->config_done && !fifo_valid(d)) d->fifo_invalid++;
        return;
    case SVGA_REG_SYNC:
        d->syncs++;
        d->busy = true;
        d->stale = d->stale_syncs != 0;
        if (d->stale) d->stale_syncs--;
        if (qemu && !d->wedged) { fifo_run(d, 0); d->busy = false; } /* vmware_vga.c:1052-1055, :796 */
        return;
    case SVGA_REG_GUEST_ID: d->guest_id = v; return;
    case SVGA_REG_CURSOR_ID: d->cursor_id = v; return;
    case SVGA_REG_CURSOR_X: d->cursor_x = v; return;
    case SVGA_REG_CURSOR_Y: d->cursor_y = v; return;
    case SVGA_REG_CURSOR_ON:
        d->cursor_on_writes++;
        if (qemu) { /* vmware_vga.c:1080-1083 */
            d->cursor_on |= (v == SVGA_CURSOR_ON_SHOW);
            d->cursor_on &= (v != SVGA_CURSOR_ON_HIDE);
        } else if (v <= SVGA_CURSOR_ON_RESTORE_TO_FB) d->cursor_on = v;
        else dev_bad(d, "CURSOR_ON", v, 0);
        return;
    case SVGA_REG_PITCHLOCK:
        if (qemu) return; /* vmware_vga.c:1093 */
        if (d->caps & SVGA_CAP_PITCHLOCK) { d->pitchlock = v; return; }
        break;
    case SVGA_REG_IRQMASK: if (d->caps & SVGA_CAP_IRQMASK) { d->irqmask = v; return; } break;
    case SVGA_REG_TRACES: if (d->caps & SVGA_CAP_TRACES) { d->traces = v; return; } break;
    case SVGA_REG_NUM_GUEST_DISPLAYS:
        if (d->caps & SVGA_CAP_DISPLAY_TOPOLOGY) { d->num_guest_displays = v; return; }
        break;
    case SVGA_REG_DISPLAY_ID:
        if (d->caps & SVGA_CAP_DISPLAY_TOPOLOGY) { d->display_id = v; return; }
        break;
    case SVGA_REG_DISPLAY_IS_PRIMARY: case SVGA_REG_DISPLAY_POSITION_X: case SVGA_REG_DISPLAY_POSITION_Y:
    case SVGA_REG_DISPLAY_WIDTH: case SVGA_REG_DISPLAY_HEIGHT:
        if (!(d->caps & SVGA_CAP_DISPLAY_TOPOLOGY)) break;
        if (d->display_id >= 8) { dev_bad(d, "topology write without a display", r, d->display_id); return; }
        d->display[d->display_id].set = true;
        if (r == SVGA_REG_DISPLAY_IS_PRIMARY) d->display[d->display_id].primary = v;
        else if (r == SVGA_REG_DISPLAY_POSITION_X) d->display[d->display_id].x = v;
        else if (r == SVGA_REG_DISPLAY_POSITION_Y) d->display[d->display_id].y = v;
        else if (r == SVGA_REG_DISPLAY_WIDTH) d->display[d->display_id].w = v;
        else d->display[d->display_id].h = v;
        return;
    case SVGA_REG_DEPTH: case SVGA_REG_MEM_REGS: case SVGA_REG_NUM_DISPLAYS:
        if (qemu) return; /* vmware_vga.c:1090-1093 */
        break;
    default: break;
    }
    dev_guest_error(d, "write of unimplemented register", r);
}

/* ---- VGA (index/data pairs, attribute flip-flop, three-phase DAC) ---- */
static uint8_t dev_vga_read(struct svga *d, unsigned port)
{
    unsigned crtc = (d->misc & 1) ? 0x3D4 : 0x3B4;
    switch (port) {
    case 0x3C0: return d->ar_index;
    case 0x3C1: return d->ar[d->ar_index & 31];
    case 0x3C2: return 0x10;
    case 0x3C3: return d->enable_vga;
    case 0x3C4: return d->sr_index;
    case 0x3C5: return d->sr[d->sr_index];
    case 0x3C6: return d->dac_mask;
    case 0x3C7: return 0;
    case 0x3C8: return d->dac_write;
    case 0x3C9: {
        uint8_t v = d->dac[d->dac_read * 3 + d->dac_read_phase];
        if (++d->dac_read_phase == 3) { d->dac_read_phase = 0; d->dac_read++; }
        return v;
    }
    case 0x3CA: return d->feature;
    case 0x3CC: return d->misc;
    case 0x3CE: return d->gr_index;
    case 0x3CF: return d->gr[d->gr_index];
    default:
        if (port == crtc) return d->cr_index;
        if (port == crtc + 1) return d->cr[d->cr_index];
        if (port == crtc + 6) { d->ar_data = false; return (uint8_t)(d->now_us & 8 ? 0x09 : 0x00); }
        dev_bad(d, "VGA read", port, 0);
        return 0xff;
    }
}
static void dev_vga_write(struct svga *d, unsigned port, uint8_t v)
{
    unsigned crtc = (d->misc & 1) ? 0x3D4 : 0x3B4;
    switch (port) {
    case 0x3C0:
        if (!d->ar_data) d->ar_index = v; else d->ar[d->ar_index & 31] = v;
        d->ar_data = !d->ar_data;
        break;
    case 0x3C2: d->misc = v; break;
    case 0x3C3: d->enable_vga = v; break;
    case 0x3C4: d->sr_index = v; break;
    case 0x3C5: d->sr[d->sr_index] = v; break;
    case 0x3C6: d->dac_mask = v; break;
    case 0x3C7: d->dac_read = v; d->dac_read_phase = 0; break;
    case 0x3C8: d->dac_write = v; d->dac_write_phase = 0; break;
    case 0x3C9:
        d->dac[d->dac_write * 3 + d->dac_write_phase] = v;
        if (++d->dac_write_phase == 3) { d->dac_write_phase = 0; d->dac_write++; }
        break;
    case 0x3CE: d->gr_index = v; break;
    case 0x3CF: d->gr[d->gr_index] = v; break;
    default:
        if (port == crtc) d->cr_index = v;
        else if (port == crtc + 1) d->cr[d->cr_index] = v;
        else if (port == crtc + 6) d->feature = v;
        else dev_bad(d, "VGA write", port, v);
    }
}

/* ---- xddx_services ---- */
static uint8_t dev_port_in(void *ctx, uint16_t port)
{
    struct svga *d = ctx;
    d->now_us++;
    uint8_t v = dev_vga_read(d, port);
    dev_trace(d, T_VGA_R, port, v);
    return v;
}
static void dev_port_out(void *ctx, uint16_t port, uint8_t v)
{
    struct svga *d = ctx;
    d->now_us++;
    dev_trace(d, T_VGA_W, port, v);
    dev_vga_write(d, port, v);
}
static uint32_t dev_port_in32(void *ctx, uint16_t port)
{
    struct svga *d = ctx;
    d->now_us++;
    if (port == DEV_IO + SVGA_INDEX_PORT) return d->index;
    if (port != DEV_IO + SVGA_VALUE_PORT) { dev_bad(d, "inl", port, 0); return ~0u; }
    uint32_t v = dev_value_read(d);
    dev_trace(d, T_VAL_R, d->index, v);
    return v;
}
static void dev_port_out32(void *ctx, uint16_t port, uint32_t v)
{
    struct svga *d = ctx;
    d->now_us++;
    if (port == DEV_IO + SVGA_INDEX_PORT) { d->index = v; dev_trace(d, T_IDX, v, 0); return; }
    if (port != DEV_IO + SVGA_VALUE_PORT) { dev_bad(d, "outl", port, v); return; }
    dev_trace(d, T_VAL_W, d->index, v);
    dev_value_write(d, v);
}
static uint32_t dev_reg_read(void *ctx, uint32_t at, unsigned width)
{
    dev_bad(ctx, "reg_read (the driver dereferences its FIFO mapping)", at, width);
    return ~0u;
}
static void dev_reg_write(void *ctx, uint32_t at, unsigned width, uint32_t v)
{
    (void)v;
    dev_bad(ctx, "reg_write", at, width);
}
static int dev_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{
    struct svga *d = ctx;
    if (kind == XDDX_MAP_REGISTERS && physical == DEV_FIFO && bytes == d->fifo_bytes) {
        if (d->refuse_fifo_map) return -12;
        *out = d->fifo;
    } else if (kind == XDDX_MAP_FRAMEBUFFER && physical == DEV_FB && bytes == d->vram_bytes) {
        if (d->refuse_fb_map) return -12;
        *out = d->vram;
    } else if (kind == XDDX_MAP_VGA && physical == 0xA0000 && bytes == 0x10000) *out = d->vga;
    else {
        d->bad_map = true;
        snprintf(d->bad_what, sizeof(d->bad_what), "map %d 0x%llx %u", kind, (unsigned long long)physical, bytes);
        return -22;
    }
    d->maps[kind]++;
    return 0;
}
static void dev_unmap(void *ctx, enum xddx_map_kind kind, void *address, uint32_t bytes)
{
    struct svga *d = ctx;
    (void)bytes;
    void *expect = kind == XDDX_MAP_REGISTERS ? (void *)d->fifo : kind == XDDX_MAP_FRAMEBUFFER ? (void *)d->vram : (void *)d->vga;
    if (address != expect) d->bad_map = true;
    d->unmaps[kind]++;
}
static void dev_delay(void *ctx, unsigned us) { ((struct svga *)ctx)->now_us += us; }
static uint64_t dev_now(void *ctx) { return ((struct svga *)ctx)->now_us; }
static void *dev_alloc(void *ctx, size_t bytes)
{
    struct svga *d = ctx;
    void *p = malloc(bytes);
    if (p) d->live_allocs++;
    return p;
}
static void dev_free(void *ctx, void *p, size_t bytes)
{
    (void)bytes;
    struct svga *d = ctx;
    if (p) d->live_allocs--;
    free(p);
}
static void dev_log(void *ctx, const char *format, va_list args)
{
    struct svga *d = ctx;
    d->logs++;
    vsnprintf(d->last_log, sizeof(d->last_log), format, args);
}
static int dev_config(void *ctx, unsigned offset, uint32_t *value) { (void)ctx; (void)offset; *value = 0; return -5; }
static const struct xddx_services dev_services_template = {
    .map=dev_map, .unmap=dev_unmap, .reg_read=dev_reg_read, .reg_write=dev_reg_write,
    .port_in=dev_port_in, .port_out=dev_port_out, .port_in32=dev_port_in32, .port_out32=dev_port_out32,
    .delay_us=dev_delay, .now_us=dev_now, .alloc=dev_alloc, .free=dev_free, .log=dev_log, .config_read=dev_config
};

/* Power-on, then the firmware's mode: SVGA enabled at fw_w x fw_h (0: VGA
 * text mode, SVGA disabled). Every register the driver saves holds a
 * recognisable value so a missed restore shows. */
static void dev_init(struct svga *d, enum svga_profile p, unsigned fw_w, unsigned fw_h)
{
    memset(d, 0, sizeof(*d));
    d->profile = p;
    d->id = SVGA_ID_0; /* power-on (the driver's comment at vmware.c:263-275) */
    d->host_bpp = 32; d->host_depth = 24; d->bpp = 32;
    d->vram_bytes = 16u << 20; d->fifo_bytes = 256u << 10;
    d->max_w = 2560; d->max_h = 1600; d->scratch_size = 64; d->burst = 3;
    switch (p) {
    case SVGA_VBOX: /* DevVGA-SVGA.cpp:8077-8091 */
        d->caps = SVGA_CAP_GMR | SVGA_CAP_GMR2 | SVGA_CAP_CURSOR | SVGA_CAP_CURSOR_BYPASS | SVGA_CAP_CURSOR_BYPASS_2 |
                  SVGA_CAP_EXTENDED_FIFO | SVGA_CAP_IRQMASK | SVGA_CAP_PITCHLOCK | SVGA_CAP_RECT_COPY |
                  SVGA_CAP_TRACES | SVGA_CAP_SCREEN_OBJECT_2 | SVGA_CAP_ALPHA_CURSOR;
        d->mem_regs = MODEL_FIFO_NUM_REGS;
        break;
    case SVGA_QEMU_V11:
        d->caps = SVGA_CAP_RECT_COPY | QEMU_SVGA_CAP_RECT_FILL | SVGA_CAP_CURSOR | SVGA_CAP_CURSOR_BYPASS_2 |
                  SVGA_CAP_CURSOR_BYPASS;
        d->fifo_bytes = 0x10000; d->max_w = 2368; d->max_h = 1770; d->id = SVGA_ID_2; d->scratch_size = 64;
        break;
    case SVGA_VARIANT:
        d->caps = SVGA_CAP_CURSOR | SVGA_CAP_CURSOR_BYPASS | SVGA_CAP_CURSOR_BYPASS_2 | SVGA_CAP_ALPHA_CURSOR |
                  SVGA_CAP_8BIT_EMULATION | SVGA_CAP_EXTENDED_FIFO | SVGA_CAP_MULTIMON | SVGA_CAP_PITCHLOCK |
                  SVGA_CAP_DISPLAY_TOPOLOGY | SVGA_CAP_TRACES;
        d->fifo_caps = SVGA_FIFO_CAP_VIDEO | SVGA_FIFO_CAP_ESCAPE;
        d->mem_regs = MODEL_FIFO_NUM_REGS;
        break;
    case SVGA_VMWARE_WS:
        d->caps = SVGA_CAP_RECT_COPY | SVGA_CAP_CURSOR | SVGA_CAP_CURSOR_BYPASS | SVGA_CAP_CURSOR_BYPASS_2 |
                  SVGA_CAP_8BIT_EMULATION | SVGA_CAP_ALPHA_CURSOR | SVGA_CAP_3D | SVGA_CAP_EXTENDED_FIFO |
                  SVGA_CAP_MULTIMON | SVGA_CAP_PITCHLOCK | SVGA_CAP_IRQMASK | SVGA_CAP_DISPLAY_TOPOLOGY | SVGA_CAP_GMR |
                  SVGA_CAP_TRACES | SVGA_CAP_GMR2 | SVGA_CAP_SCREEN_OBJECT_2 | MODEL_CAP_BIT24;
        if (d->caps != MODEL_VMWARE_WS_CAPS) abort();
        d->vram_bytes = 32u << 20; /* svga.vramSize = "33554432" */
        d->mem_regs = MODEL_FIFO_NUM_REGS;
        break;
    }
    d->vram = calloc(1, d->vram_bytes + DEV_GUARD);
    d->screen = calloc(1, d->vram_bytes);
    d->fifo = calloc(d->fifo_bytes / 4, 4);
    if (!d->vram || !d->screen || !d->fifo) abort();
    memset(d->vram + d->vram_bytes, 0xA5, DEV_GUARD);
    for (unsigned i = 0; i < d->fifo_bytes / 4; i++) d->fifo[i] = 0xDEAD0000u | i;
    /* The register area of an extended FIFO is the host's: capabilities in
     * SVGA_FIFO_CAPABILITIES, the other registers clear (assumption). */
    if (d->caps & SVGA_CAP_EXTENDED_FIFO) {
        memset(d->fifo, 0, d->mem_regs * 4);
        d->fifo[SVGA_FIFO_CAPABILITIES] = d->fifo_caps;
    }
    d->width = fw_w ? fw_w : 640; d->height = fw_h ? fw_h : 480;
    d->enable = fw_w ? SVGA_REG_ENABLE_ENABLE : 0;
    d->cursor_id = 7; d->cursor_x = 11; d->cursor_y = 13; d->cursor_on = 0;
    d->traces = 1; d->guest_id = 0x5001; d->display_id = SVGA_INVALID_DISPLAY_ID;
    for (unsigned i = 0; i < 768; i++) d->palette[i] = (i * 7) & 0xff;
    /* VGA: a colour text mode (fw_w == 0) or the graphics state a VBE/SVGA
     * mode leaves behind. */
    d->misc = 0x67; d->enable_vga = 1; d->dac_mask = 0xff;
    for (unsigned i = 0; i < 256; i++) { d->sr[i] = (uint8_t)(0x40 + i * 3); d->cr[i] = (uint8_t)(0x11 + i * 5); d->gr[i] = (uint8_t)(i * 7 + 1); }
    for (unsigned i = 0; i < 32; i++) d->ar[i] = (uint8_t)(i | 0x40);
    for (unsigned i = 0; i < 768; i++) d->dac[i] = (uint8_t)(i * 13 & 63);
    d->sr[0] = 0x03; d->sr[1] = fw_w ? 0x01 : 0x00; d->sr[2] = 0x03; d->sr[4] = 0x02;
    d->cr[0x11] = 0x0e; d->ar[0x10] = fw_w ? 0x41 : 0x0c; d->ar_index = 0x20;
    d->gr[4] = 0; d->gr[5] = 0x10; d->gr[6] = 0x0e;
    for (unsigned i = 0; i < sizeof(d->vga); i++) d->vga[i] = (uint8_t)(i * 31 + 7);
}
static void dev_free_all(struct svga *d)
{
    free(d->vram); free(d->screen); free(d->fifo); free(d->trace);
    d->vram = d->screen = NULL; d->fifo = NULL; d->trace = NULL;
}
#endif
