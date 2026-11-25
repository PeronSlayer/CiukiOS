/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 1: an independent host model of the VMware SVGA II device
 * for the vmwgfx port tests (tests/host/vmwgfx_port_test.c). It is written
 * from the protocol documentation of the MIT VMware headers, not from any
 * emulator: register semantics, the FIFO and its synchronization registers
 * (SVGA_REG_SYNC/BUSY, SVGA_FIFO_BUSY), SVGA_CMD_FENCE with
 * SVGA_FIFO_FENCE_GOAL, interrupts (SVGA_IRQSTATUS_PORT, SVGA_REG_IRQMASK),
 * command buffers (SVGA_REG_COMMAND_LOW/HIGH, SVGACBHeader status codes) and
 * the device context commands. Every protocol number below names its line
 * in the vendored headers ("mesa:" = third_party/mesa-21.3.9-svga/src/gallium/
 * drivers/svga/include, "linux:" = third_party/linux-vmwgfx-6.1.100/drivers/
 * gpu/drm/vmwgfx/device_include); test_vmwgfx_port.py checks each citation.
 *
 * Host profiles name their source: stock QEMU v11.0.0 hw/display/
 * vmware_vga.c, VirtualBox b6bea72 DevVGA-SVGA.cpp (vmsvgaR3GetCaps); the
 * other profiles are protocol variants (legacy FIFO hosts with and without
 * RESERVE/IRQMASK) used to reach every upstream path, not claims about a
 * product. Two behaviours are model assumptions drawn from the Linux driver
 * rather than a header statement and are marked "assumption". */
#ifndef CIUKI_VMWGFX_SVGA_MODEL_H
#define CIUKI_VMWGFX_SVGA_MODEL_H
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <pthread.h>
#include <time.h>

/* ---- protocol numbers ----------------------------------------------------- */
#define SVGA_ID_2 0x90000002u                       /* mesa:svga_reg.h:89 SVGA_ID_2 */
#define SVGA_INDEX_PORT 0x0u                        /* mesa:svga_reg.h:104 SVGA_INDEX_PORT */
#define SVGA_VALUE_PORT 0x1u                        /* mesa:svga_reg.h:105 SVGA_VALUE_PORT */
#define SVGA_IRQSTATUS_PORT 0x8u                    /* mesa:svga_reg.h:107 SVGA_IRQSTATUS_PORT */
#define SVGA_IRQFLAG_ANY_FENCE 0x1u                 /* mesa:svga_reg.h:115 SVGA_IRQFLAG_ANY_FENCE */
#define SVGA_IRQFLAG_FIFO_PROGRESS 0x2u             /* mesa:svga_reg.h:116 SVGA_IRQFLAG_FIFO_PROGRESS */
#define SVGA_IRQFLAG_FENCE_GOAL 0x4u                /* mesa:svga_reg.h:117 SVGA_IRQFLAG_FENCE_GOAL */
#define SVGA_IRQFLAG_COMMAND_BUFFER 0x8u            /* mesa:svga_reg.h:118 SVGA_IRQFLAG_COMMAND_BUFFER */
#define SVGA_IRQFLAG_ERROR 0x10u                    /* mesa:svga_reg.h:119 SVGA_IRQFLAG_ERROR */
#define SVGA_REG_ENABLE_ENABLE 1u                   /* mesa:svga_reg.h:42 SVGA_REG_ENABLE_ENABLE */
#define SVGA_REG_ENABLE_HIDE 2u                     /* mesa:svga_reg.h:43 SVGA_REG_ENABLE_HIDE */
#define SVGA_REG_ID 0u                              /* mesa:svga_reg.h:126 SVGA_REG_ID */
#define SVGA_REG_ENABLE 1u                          /* mesa:svga_reg.h:127 SVGA_REG_ENABLE */
#define SVGA_REG_WIDTH 2u                           /* mesa:svga_reg.h:128 SVGA_REG_WIDTH */
#define SVGA_REG_HEIGHT 3u                          /* mesa:svga_reg.h:129 SVGA_REG_HEIGHT */
#define SVGA_REG_MAX_WIDTH 4u                       /* mesa:svga_reg.h:130 SVGA_REG_MAX_WIDTH */
#define SVGA_REG_MAX_HEIGHT 5u                      /* mesa:svga_reg.h:131 SVGA_REG_MAX_HEIGHT */
#define SVGA_REG_VRAM_SIZE 15u                      /* mesa:svga_reg.h:141 SVGA_REG_VRAM_SIZE */
#define SVGA_REG_FB_SIZE 16u                        /* mesa:svga_reg.h:142 SVGA_REG_FB_SIZE */
#define SVGA_REG_CAPABILITIES 17u                   /* mesa:svga_reg.h:147 SVGA_REG_CAPABILITIES */
#define SVGA_REG_MEM_SIZE 19u                       /* mesa:svga_reg.h:149 SVGA_REG_MEM_SIZE */
#define SVGA_REG_CONFIG_DONE 20u                    /* mesa:svga_reg.h:150 SVGA_REG_CONFIG_DONE */
#define SVGA_REG_SYNC 21u                           /* mesa:svga_reg.h:151 SVGA_REG_SYNC */
#define SVGA_REG_BUSY 22u                           /* mesa:svga_reg.h:152 SVGA_REG_BUSY */
#define SVGA_REG_MEM_REGS 30u                       /* mesa:svga_reg.h:160 SVGA_REG_MEM_REGS */
#define SVGA_REG_PITCHLOCK 32u                      /* mesa:svga_reg.h:162 SVGA_REG_PITCHLOCK */
#define SVGA_REG_IRQMASK 33u                        /* mesa:svga_reg.h:163 SVGA_REG_IRQMASK */
#define SVGA_REG_GMR_MAX_IDS 43u                    /* mesa:svga_reg.h:177 SVGA_REG_GMR_MAX_IDS */
#define SVGA_REG_TRACES 45u                         /* mesa:svga_reg.h:180 SVGA_REG_TRACES */
#define SVGA_REG_GMRS_MAX_PAGES 46u                 /* mesa:svga_reg.h:181 SVGA_REG_GMRS_MAX_PAGES */
#define SVGA_REG_MEMORY_SIZE 47u                    /* mesa:svga_reg.h:182 SVGA_REG_MEMORY_SIZE */
#define SVGA_REG_COMMAND_LOW 48u                    /* mesa:svga_reg.h:183 SVGA_REG_COMMAND_LOW */
#define SVGA_REG_COMMAND_HIGH 49u                   /* mesa:svga_reg.h:184 SVGA_REG_COMMAND_HIGH */
#define SVGA_REG_MAX_PRIMARY_MEM 50u                /* linux:svga_reg.h:161 SVGA_REG_MAX_PRIMARY_MEM */
#define SVGA_REG_SUGGESTED_GBOBJECT_MEM_SIZE_KB 51u /* mesa:svga_reg.h:186 SVGA_REG_SUGGESTED_GBOBJECT_MEM_SIZE_KB */
#define SVGA_REG_DEV_CAP 52u                        /* mesa:svga_reg.h:187 SVGA_REG_DEV_CAP */
#define SVGA_REG_SCREENTARGET_MAX_WIDTH 55u         /* mesa:svga_reg.h:190 SVGA_REG_SCREENTARGET_MAX_WIDTH */
#define SVGA_REG_SCREENTARGET_MAX_HEIGHT 56u        /* mesa:svga_reg.h:191 SVGA_REG_SCREENTARGET_MAX_HEIGHT */
#define SVGA_REG_MOB_MAX_SIZE 57u                   /* mesa:svga_reg.h:192 SVGA_REG_MOB_MAX_SIZE */
#define SVGA_REG_CAP2 59u                           /* mesa:svga_reg.h:194 SVGA_REG_CAP2 */
#define SVGA_REG_GUEST_DRIVER_ID 61u                /* linux:svga_reg.h:175 SVGA_REG_GUEST_DRIVER_ID */
#define SVGA_REG_GUEST_DRIVER_VERSION1 62u          /* linux:svga_reg.h:176 SVGA_REG_GUEST_DRIVER_VERSION1 */
#define SVGA_REG_GUEST_DRIVER_VERSION3 64u          /* linux:svga_reg.h:178 SVGA_REG_GUEST_DRIVER_VERSION3 */
#define SVGA_REG_GBOBJECT_MEM_SIZE_KB 76u           /* linux:svga_reg.h:195 SVGA_REG_GBOBJECT_MEM_SIZE_KB */
#define SVGA_REG_TOP 85u                            /* linux:svga_reg.h:209 SVGA_REG_TOP */
#define SVGA_CAP_RECT_COPY 0x00000002u              /* mesa:svga_reg.h:629 SVGA_CAP_RECT_COPY */
#define SVGA_CAP_CURSOR 0x00000020u                 /* mesa:svga_reg.h:630 SVGA_CAP_CURSOR */
#define SVGA_CAP_CURSOR_BYPASS 0x00000040u          /* mesa:svga_reg.h:631 SVGA_CAP_CURSOR_BYPASS */
#define SVGA_CAP_CURSOR_BYPASS_2 0x00000080u        /* mesa:svga_reg.h:632 SVGA_CAP_CURSOR_BYPASS_2 */
#define SVGA_CAP_ALPHA_CURSOR 0x00000200u           /* mesa:svga_reg.h:634 SVGA_CAP_ALPHA_CURSOR */
#define SVGA_CAP_3D 0x00004000u                     /* mesa:svga_reg.h:635 SVGA_CAP_3D */
#define SVGA_CAP_EXTENDED_FIFO 0x00008000u          /* mesa:svga_reg.h:636 SVGA_CAP_EXTENDED_FIFO */
#define SVGA_CAP_PITCHLOCK 0x00020000u              /* mesa:svga_reg.h:638 SVGA_CAP_PITCHLOCK */
#define SVGA_CAP_IRQMASK 0x00040000u                /* mesa:svga_reg.h:639 SVGA_CAP_IRQMASK */
#define SVGA_CAP_GMR 0x00100000u                    /* mesa:svga_reg.h:641 SVGA_CAP_GMR */
#define SVGA_CAP_TRACES 0x00200000u                 /* mesa:svga_reg.h:642 SVGA_CAP_TRACES */
#define SVGA_CAP_GMR2 0x00400000u                   /* mesa:svga_reg.h:643 SVGA_CAP_GMR2 */
#define SVGA_CAP_SCREEN_OBJECT_2 0x00800000u        /* mesa:svga_reg.h:644 SVGA_CAP_SCREEN_OBJECT_2 */
#define SVGA_CAP_COMMAND_BUFFERS 0x01000000u        /* mesa:svga_reg.h:645 SVGA_CAP_COMMAND_BUFFERS */
#define SVGA_CAP_CMD_BUFFERS_2 0x04000000u          /* mesa:svga_reg.h:647 SVGA_CAP_CMD_BUFFERS_2 */
#define SVGA_CAP_GBOBJECTS 0x08000000u              /* mesa:svga_reg.h:648 SVGA_CAP_GBOBJECTS */
#define SVGA_CAP_DX 0x10000000u                     /* linux:svga_reg.h:423 SVGA_CAP_DX */
#define SVGA_CAP_HP_CMD_QUEUE 0x20000000u           /* linux:svga_reg.h:424 SVGA_CAP_HP_CMD_QUEUE */
#define SVGA_CAP_CAP2_REGISTER 0x80000000u          /* mesa:svga_reg.h:651 SVGA_CAP_CAP2_REGISTER */
#define SVGA_CAP2_GROW_OTABLE 0x00000001u           /* linux:svga_reg.h:429 SVGA_CAP2_GROW_OTABLE */
#define SVGA_CAP2_INTRA_SURFACE_COPY 0x00000002u    /* linux:svga_reg.h:430 SVGA_CAP2_INTRA_SURFACE_COPY */
#define SVGA_CAP2_DX2 0x00000004u                   /* linux:svga_reg.h:431 SVGA_CAP2_DX2 */
#define SVGA_CAP2_GB_MEMSIZE_2 0x00000008u          /* linux:svga_reg.h:432 SVGA_CAP2_GB_MEMSIZE_2 */
#define SVGA_CAP2_OTABLE_PTDEPTH_2 0x00000020u      /* linux:svga_reg.h:434 SVGA_CAP2_OTABLE_PTDEPTH_2 */
#define SVGA_CAP2_CURSOR_MOB 0x00000080u            /* linux:svga_reg.h:436 SVGA_CAP2_CURSOR_MOB */
#define SVGA_CAP2_DX3 0x00000400u                   /* linux:svga_reg.h:439 SVGA_CAP2_DX3 */
/* QEMU's own name for capability bit 0 (QEMU v11.0.0 vmware_vga.c:172). */
#define QEMU_SVGA_CAP_RECT_FILL 0x00000001u
#define SVGA_FIFO_MIN 0u                            /* mesa:svga_reg.h:716 SVGA_FIFO_MIN */
#define SVGA_FIFO_MAX 1u                            /* mesa:svga_reg.h:717 SVGA_FIFO_MAX */
#define SVGA_FIFO_NEXT_CMD 2u                       /* mesa:svga_reg.h:718 SVGA_FIFO_NEXT_CMD */
#define SVGA_FIFO_STOP 3u                           /* mesa:svga_reg.h:719 SVGA_FIFO_STOP */
#define SVGA_FIFO_CAPABILITIES 4u                   /* mesa:svga_reg.h:735 SVGA_FIFO_CAPABILITIES */
#define SVGA_FIFO_FENCE 6u                          /* mesa:svga_reg.h:738 SVGA_FIFO_FENCE */
#define SVGA_FIFO_3D_HWVERSION 7u                   /* mesa:svga_reg.h:751 SVGA_FIFO_3D_HWVERSION */
#define SVGA_FIFO_RESERVED 14u                      /* mesa:svga_reg.h:763 SVGA_FIFO_RESERVED */
#define SVGA_FIFO_3D_HWVERSION_REVISED 17u          /* mesa:svga_reg.h:788 SVGA_FIFO_3D_HWVERSION_REVISED */
#define SVGA_FIFO_3D_CAPS 32u                       /* mesa:svga_reg.h:811 SVGA_FIFO_3D_CAPS */
#define SVGA_FIFO_3D_CAPS_LAST 287u                 /* mesa:svga_reg.h:812 SVGA_FIFO_3D_CAPS_LAST */
#define SVGA_FIFO_FENCE_GOAL 289u                   /* mesa:svga_reg.h:830 SVGA_FIFO_FENCE_GOAL */
#define SVGA_FIFO_BUSY 290u                         /* mesa:svga_reg.h:831 SVGA_FIFO_BUSY */
#define SVGA_FIFO_NUM_REGS 291u
#define SVGA_FIFO_CAP_FENCE 0x1u                    /* mesa:svga_reg.h:1063 SVGA_FIFO_CAP_FENCE */
#define SVGA_FIFO_CAP_PITCHLOCK 0x4u                /* mesa:svga_reg.h:1065 SVGA_FIFO_CAP_PITCHLOCK */
#define SVGA_FIFO_CAP_CURSOR_BYPASS_3 0x10u         /* mesa:svga_reg.h:1067 SVGA_FIFO_CAP_CURSOR_BYPASS_3 */
#define SVGA_FIFO_CAP_RESERVE 0x40u                 /* mesa:svga_reg.h:1069 SVGA_FIFO_CAP_RESERVE */
#define SVGA_FIFO_CAP_GMR2 0x100u                   /* mesa:svga_reg.h:1071 SVGA_FIFO_CAP_GMR2 */
#define SVGA_FIFO_CAP_3D_HWVERSION_REVISED 0x100u   /* mesa:svga_reg.h:1072 SVGA_FIFO_CAP_3D_HWVERSION_REVISED */
#define SVGA_FIFO_CAP_SCREEN_OBJECT_2 0x200u        /* mesa:svga_reg.h:1073 SVGA_FIFO_CAP_SCREEN_OBJECT_2 */
#define SVGA_CMD_UPDATE 1u                          /* mesa:svga_reg.h:1294 SVGA_CMD_UPDATE */
#define SVGA_CMD_RECT_COPY 3u                       /* mesa:svga_reg.h:1295 SVGA_CMD_RECT_COPY */
#define SVGA_CMD_FENCE 30u                          /* mesa:svga_reg.h:1301 SVGA_CMD_FENCE */
#define SVGA_CB_MAX_QUEUED_PER_CONTEXT 32u          /* mesa:svga_reg.h:362 SVGA_CB_MAX_QUEUED_PER_CONTEXT */
#define SVGA_CB_CONTEXT_MASK 0x3fu                  /* mesa:svga_reg.h:365 SVGA_CB_CONTEXT_MASK */
#define SVGA_CB_CONTEXT_DEVICE 0x3fu                /* mesa:svga_reg.h:367 SVGA_CB_CONTEXT_DEVICE */
#define SVGA_CB_CONTEXT_0 0x0u                      /* mesa:svga_reg.h:368 SVGA_CB_CONTEXT_0 */
#define SVGA_CB_CONTEXT_1 0x1u                      /* linux:svga_reg.h:264 SVGA_CB_CONTEXT_1 */
#define SVGA_CB_STATUS_NONE 0u                      /* mesa:svga_reg.h:379 SVGA_CB_STATUS_NONE */
#define SVGA_CB_STATUS_COMPLETED 1u                 /* mesa:svga_reg.h:386 SVGA_CB_STATUS_COMPLETED */
#define SVGA_CB_STATUS_QUEUE_FULL 2u                /* mesa:svga_reg.h:393 SVGA_CB_STATUS_QUEUE_FULL */
#define SVGA_CB_STATUS_COMMAND_ERROR 3u             /* mesa:svga_reg.h:403 SVGA_CB_STATUS_COMMAND_ERROR */
#define SVGA_CB_STATUS_CB_HEADER_ERROR 4u           /* mesa:svga_reg.h:411 SVGA_CB_STATUS_CB_HEADER_ERROR */
#define SVGA_CB_STATUS_PREEMPTED 5u                 /* mesa:svga_reg.h:418 SVGA_CB_STATUS_PREEMPTED */
#define SVGA_CB_STATUS_SUBMISSION_ERROR 6u          /* linux:svga_reg.h:282 SVGA_CB_STATUS_SUBMISSION_ERROR */
#define SVGA_CB_FLAG_NO_IRQ 1u                      /* mesa:svga_reg.h:423 SVGA_CB_FLAG_NO_IRQ */
#define SVGA_DC_CMD_START_STOP_CONTEXT 1u           /* mesa:svga_reg.h:441 SVGA_DC_CMD_START_STOP_CONTEXT */
#define SVGA_DC_CMD_PREEMPT 2u                      /* mesa:svga_reg.h:442 SVGA_DC_CMD_PREEMPT */
#define SVGA3D_HWVERSION_WS8_B1 0x00020001u         /* mesa:svga3d_devcaps.h:63 SVGA3D_HWVERSION_WS8_B1 */
#define SVGA3D_DEVCAP_3D 0u                         /* mesa:svga3d_devcaps.h:73 SVGA3D_DEVCAP_3D */
#define SVGA3D_DEVCAP_MAX_TEXTURE_WIDTH 19u         /* mesa:svga3d_devcaps.h:100 SVGA3D_DEVCAP_MAX_TEXTURE_WIDTH */
#define SVGA3D_DEVCAP_MAX_TEXTURE_HEIGHT 20u        /* mesa:svga3d_devcaps.h:101 SVGA3D_DEVCAP_MAX_TEXTURE_HEIGHT */
#define SVGA3D_DEVCAP_DXCONTEXT 95u                 /* mesa:svga3d_devcaps.h:229 SVGA3D_DEVCAP_DXCONTEXT */
#define SVGA3D_DEVCAP_MAX 262u                      /* linux:svga3d_devcaps.h:354 SVGA3D_DEVCAP_MAX */
#define SVGA3D_FIFO_CAPS_RECORD_DEVCAPS 0x100u      /* linux:svga_reg.h:502 SVGA3D_FIFO_CAPS_RECORD_DEVCAPS */
#define SVGA_3D_CMD_BASE 1040u                      /* mesa:svga3d_cmd.h:59 SVGA_3D_CMD_BASE */
#define SVGA_3D_CMD_CONTEXT_DEFINE 1045u            /* mesa:svga3d_cmd.h:66 SVGA_3D_CMD_CONTEXT_DEFINE */
#define SVGA_3D_CMD_MAX 1276u                       /* mesa:svga3d_cmd.h:331 SVGA_3D_CMD_MAX */

/* SVGACBHeader with the SVGA_CAP_CMD_BUFFERS_2 offset field (linux:
 * svga_reg.h:296-311; Mesa 21.3.9's older header has mustBeZero[8] there). */
#pragma pack(push, 1)
struct model_cb_header {
    volatile uint32_t status;
    volatile uint32_t errorOffset;
    uint64_t id;
    uint32_t flags;
    uint32_t length;
    uint64_t pa;
    uint32_t offset;
    uint32_t dxContext;
    uint32_t mustBeZero[6];
};
#pragma pack(pop)
_Static_assert(sizeof(struct model_cb_header) == 64, "SVGACBHeader is 64 bytes");

/* A 3D command whose first payload word is this value fails to parse
 * (test convention: a syntactically valid header the host rejects). */
#define MODEL_POISON 0xdeadbeefu
#define MODEL_LOG 16384
#define MODEL_DMA 2048

enum model_profile {
    PROFILE_QEMU_V11,      /* stock QEMU v11.0.0 -vga vmware */
    PROFILE_VBOX_LEGACY,   /* VirtualBox VMSVGA, 3D on, VMSVGA10=0 */
    PROFILE_VBOX_VGPU10,   /* VirtualBox VMSVGA, 3D on, VMSVGA10=1 */
    PROFILE_FIFO_RESERVE,  /* legacy 3D FIFO host, RESERVE + IRQMASK, no command buffers */
    PROFILE_FIFO_PLAIN,    /* legacy 3D FIFO host, no RESERVE */
    PROFILE_FIFO_NOIRQ,    /* legacy 3D FIFO host, no IRQMASK */
    PROFILE_NO3D,          /* extended FIFO and pitchlock, no SVGA_CAP_3D */
    PROFILE_OLD3D,         /* SVGA_CAP_3D with a hardware version below WS8_B1 */
};

struct model_dma { uint64_t bus; uint8_t *virt; size_t bytes; bool live; };

struct svga_model {
    enum model_profile profile;
    uint32_t io_base, caps, caps2, fifo_caps, mem_regs, hwversion, fifo_bytes, vram_bytes;
    uint32_t devcaps[SVGA3D_DEVCAP_MAX];
    uint32_t regs[SVGA_REG_TOP];
    uint32_t index, irq_status;
    uint32_t *fifo;
    bool busy;
    /* command buffers */
    uint64_t queue[2][SVGA_CB_MAX_QUEUED_PER_CONTEXT];
    unsigned queued[2];
    bool running[2];
    unsigned contexts;
    /* behaviour */
    bool cb_sync;          /* complete command buffers inside the COMMAND_LOW write */
    unsigned words_per_step;   /* FIFO words consumed per step (0: all) */
    bool wedged;           /* stops processing anything */
    bool reg_busy_processes;   /* every SVGA_REG_BUSY read processes (mesa:svga_reg.h:943) */
    /* DMA memory the guest handed out (the test's dma_alloc registers it) */
    struct model_dma dma[MODEL_DMA];
    unsigned ndma;
    /* observation */
    uint64_t clock_ns;
    uint32_t value_writes, value_reads, index_writes, status_reads, status_writes;
    uint32_t writes_by_reg[SVGA_REG_TOP], reads_by_reg[SVGA_REG_TOP];
    uint32_t enable_log[8]; unsigned enable_writes;
    uint32_t log[MODEL_LOG]; unsigned nlog;    /* executed commands: id, then first arg */
    uint32_t fences_seen, fifo_cmds, cb_cmds, cbs_completed, cbs_failed, cbs_preempted, dc_cmds;
    uint32_t dc_log[32]; unsigned ndc;
    uint32_t bad_access, fifo_errors, fifo_wraps, irqs_raised;
    uint32_t ignored_irq;  /* IRQ register/port accesses on a host without SVGA_CAP_IRQMASK */
    uint32_t fifo_initial[SVGA_FIFO_NUM_REGS];
    bool line;             /* INTx asserted: irq_status & IRQMASK */
    /* Optional concurrent host thread: a real SVGA host consumes the FIFO on
     * its own CPU while the guest spins (vmw_local_fifo_reserve's wrapped
     * case waits for SVGA_FIFO_STOP without a wait step). Every model entry
     * takes the lock; the guest's raw FIFO memory accesses do not, as on the
     * real device. */
    pthread_mutex_t lock;
    pthread_t thread;
    volatile bool thread_run, threaded;
};

static void model_fail(struct svga_model *m, const char *what)
{
    m->bad_access++;
    fprintf(stderr, "model: %s\n", what);
}

static void model_raise(struct svga_model *m, uint32_t flag)
{
    /* Status bits latch for enabled interrupts only; the handler masks
     * them again (vmw_irq_handler). */
    if (!(m->regs[SVGA_REG_IRQMASK] & flag)) return;
    m->irq_status |= flag;
    m->irqs_raised++;
    m->line = (m->irq_status & m->regs[SVGA_REG_IRQMASK]) != 0;
}

static uint8_t *model_dma_ptr(struct svga_model *m, uint64_t bus, size_t bytes)
{
    for (unsigned i = 0; i < m->ndma; i++) {
        struct model_dma *d = &m->dma[i];
        if (d->live && bus >= d->bus && bytes <= d->bytes && bus - d->bus <= d->bytes - bytes)
            return d->virt + (bus - d->bus);
    }
    return NULL;
}

static void model_log(struct svga_model *m, uint32_t id, uint32_t arg)
{
    if (m->nlog + 2 <= MODEL_LOG) { m->log[m->nlog++] = id; m->log[m->nlog++] = arg; }
}

/* One command at words[0..avail); returns its length in words, 0 for a
 * command the host rejects, -1 when it is incomplete. */
static int model_command(struct svga_model *m, const uint32_t *w, unsigned avail)
{
    if (!avail) return -1;
    uint32_t id = w[0];
    switch (id) {
    case SVGA_CMD_UPDATE: if (avail < 5) return -1; model_log(m, id, w[1]); return 5;
    case SVGA_CMD_RECT_COPY: if (avail < 7) return -1; model_log(m, id, w[1]); return 7;
    case SVGA_CMD_FENCE:
        if (avail < 2) return -1;
        /* mesa:svga_reg.h:1508-1520: copy the fence into SVGA_FIFO_FENCE,
         * raise FENCE_GOAL when it matches SVGA_FIFO_FENCE_GOAL. */
        m->fifo[SVGA_FIFO_FENCE] = w[1];
        m->fences_seen++;
        model_log(m, id, w[1]);
        model_raise(m, SVGA_IRQFLAG_ANY_FENCE);
        if (w[1] == m->fifo[SVGA_FIFO_FENCE_GOAL]) model_raise(m, SVGA_IRQFLAG_FENCE_GOAL);
        return 2;
    default:
        if (id >= SVGA_3D_CMD_BASE && id < SVGA_3D_CMD_MAX) {
            if (avail < 2) return -1;
            uint32_t bytes = w[1];
            if (bytes & 3) return 0;
            if (avail < 2 + bytes / 4) return -1;
            if (bytes >= 4 && w[2] == MODEL_POISON) return 0;
            model_log(m, id, bytes >= 4 ? w[2] : 0);
            return (int)(2 + bytes / 4);
        }
        return 0;
    }
}

/* ---- FIFO ------------------------------------------------------------------ */
static void model_fifo_process(struct svga_model *m, unsigned budget)
{
    if (m->wedged || !m->regs[SVGA_REG_CONFIG_DONE] || !(m->regs[SVGA_REG_ENABLE] & SVGA_REG_ENABLE_ENABLE)) return;
    uint32_t min = m->fifo[SVGA_FIFO_MIN], max = m->fifo[SVGA_FIFO_MAX];
    if (min < 16 || max > m->fifo_bytes || min >= max || (min | max) & 3) { model_fail(m, "fifo bounds"); m->wedged = true; return; }
    unsigned done = 0;
    bool progress = false;
    for (;;) {
        uint32_t stop = m->fifo[SVGA_FIFO_STOP], next = m->fifo[SVGA_FIFO_NEXT_CMD];
        if (stop == next) break;
        if (stop < min || stop >= max || next < min || next >= max || (stop | next) & 3) { model_fail(m, "fifo pointers"); m->wedged = true; return; }
        /* Gather the committed words (they may wrap at MAX). */
        uint32_t avail = next > stop ? (next - stop) / 4 : (max - stop + next - min) / 4;
        uint32_t tmp[1100];
        unsigned n = avail < 1100 ? avail : 1100;
        for (unsigned i = 0, at = stop; i < n; i++) {
            tmp[i] = m->fifo[at / 4];
            at += 4; if (at == max) at = min;
        }
        int len = model_command(m, tmp, n);
        if (len < 0) break;              /* command not complete yet */
        if (len == 0) { m->fifo_errors++; m->wedged = true; return; }
        uint32_t at = stop + (uint32_t)len * 4;
        if (at >= max) { at = at - max + min; m->fifo_wraps++; }
        m->fifo[SVGA_FIFO_STOP] = at;
        m->fifo_cmds++;
        progress = true;
        done += (unsigned)len;
        if (budget && done >= budget) break;
    }
    if (progress) model_raise(m, SVGA_IRQFLAG_FIFO_PROGRESS);
    if (m->fifo[SVGA_FIFO_STOP] == m->fifo[SVGA_FIFO_NEXT_CMD]) {
        m->busy = false;
        m->fifo[SVGA_FIFO_BUSY] = 0;     /* mesa:svga_reg.h:941-955: the host goes back to sleep */
    }
}

/* ---- command buffers ------------------------------------------------------ */
static void model_cb_finish(struct svga_model *m, struct model_cb_header *h, uint32_t status, uint32_t error_offset)
{
    h->errorOffset = error_offset;
    h->status = status;
    if (status == SVGA_CB_STATUS_COMPLETED) {
        m->cbs_completed++;
        if (!(h->flags & SVGA_CB_FLAG_NO_IRQ)) model_raise(m, SVGA_IRQFLAG_COMMAND_BUFFER);
    } else if (status == SVGA_CB_STATUS_COMMAND_ERROR || status == SVGA_CB_STATUS_CB_HEADER_ERROR) {
        /* mesa:svga_reg.h:396-411: both IRQ flags. */
        m->cbs_failed++;
        model_raise(m, SVGA_IRQFLAG_ERROR);
        model_raise(m, SVGA_IRQFLAG_COMMAND_BUFFER);
    }
}

static struct model_cb_header *model_cb_header(struct svga_model *m, uint64_t pa)
{
    if (pa & 63) return NULL;
    return (struct model_cb_header *)model_dma_ptr(m, pa, sizeof(struct model_cb_header));
}

static void model_device_command(struct svga_model *m, struct model_cb_header *h)
{
    uint32_t start = (m->caps & SVGA_CAP_CMD_BUFFERS_2) ? h->offset : 0;
    const uint32_t *w = (const uint32_t *)model_dma_ptr(m, h->pa, h->length);
    if (!w || h->length < 4 || start) { model_cb_finish(m, h, SVGA_CB_STATUS_CB_HEADER_ERROR, 0); return; }
    m->dc_cmds++;
    if (m->ndc < 32) m->dc_log[m->ndc++] = w[0];
    switch (w[0]) {
    case SVGA_DC_CMD_START_STOP_CONTEXT:
        if (h->length < 12 || w[2] >= m->contexts) { model_cb_finish(m, h, SVGA_CB_STATUS_COMMAND_ERROR, 0); return; }
        m->running[w[2]] = w[1] != 0;
        if (m->ndc < 32) m->dc_log[m->ndc++] = w[1] << 8 | w[2];
        break;
    case SVGA_DC_CMD_PREEMPT:
        if (h->length < 12 || w[1] >= m->contexts) { model_cb_finish(m, h, SVGA_CB_STATUS_COMMAND_ERROR, 0); return; }
        /* mesa:svga_reg.h:413-418: queued buffers come back PREEMPTED, no IRQ. */
        for (unsigned i = 0; i < m->queued[w[1]]; i++) {
            struct model_cb_header *q = model_cb_header(m, m->queue[w[1]][i]);
            if (q) { q->status = SVGA_CB_STATUS_PREEMPTED; m->cbs_preempted++; }
        }
        m->queued[w[1]] = 0;
        break;
    default:
        model_cb_finish(m, h, SVGA_CB_STATUS_COMMAND_ERROR, 0);
        return;
    }
    model_cb_finish(m, h, SVGA_CB_STATUS_COMPLETED, 0);
}

/* Run one queued buffer of a running context. Assumption (from the Linux
 * recovery sequence in vmw_cmdbuf_work_func, not a header statement): a
 * COMMAND_ERROR stops the context until START_STOP restarts it. */
static void model_cb_run(struct svga_model *m, unsigned c)
{
    struct model_cb_header *h = model_cb_header(m, m->queue[c][0]);
    memmove(m->queue[c], m->queue[c] + 1, (m->queued[c] - 1) * sizeof(m->queue[c][0]));
    m->queued[c]--;
    if (!h) { model_fail(m, "queued header vanished"); return; }
    uint32_t start = (m->caps & SVGA_CAP_CMD_BUFFERS_2) ? h->offset : 0;
    const uint32_t *w = (const uint32_t *)model_dma_ptr(m, h->pa, h->length);
    if ((h->length & 3) || (start & 3) || start > h->length || (h->length && !w)) {
        model_cb_finish(m, h, SVGA_CB_STATUS_CB_HEADER_ERROR, 0);
        return;
    }
    unsigned at = start / 4, words = h->length / 4;
    while (at < words) {
        int len = model_command(m, w + at, words - at);
        if (len <= 0) {
            model_cb_finish(m, h, SVGA_CB_STATUS_COMMAND_ERROR, at * 4);
            m->running[c] = false;
            return;
        }
        m->cb_cmds++;
        at += (unsigned)len;
    }
    model_cb_finish(m, h, SVGA_CB_STATUS_COMPLETED, 0);
}

static void model_cb_process(struct svga_model *m)
{
    if (m->wedged) return;
    for (unsigned c = 0; c < m->contexts; c++)
        while (m->running[c] && m->queued[c]) model_cb_run(m, c);
}

static void model_cb_submit(struct svga_model *m, uint32_t low)
{
    uint64_t pa = (uint64_t)m->regs[SVGA_REG_COMMAND_HIGH] << 32 | (low & ~SVGA_CB_CONTEXT_MASK);
    uint32_t c = low & SVGA_CB_CONTEXT_MASK;
    struct model_cb_header *h = model_cb_header(m, pa);
    if (!(m->caps & SVGA_CAP_COMMAND_BUFFERS) || !m->regs[SVGA_REG_CONFIG_DONE]) { model_fail(m, "command buffers off"); return; }
    if (!h) { model_fail(m, "command buffer header outside guest DMA memory"); return; }
    if (c == SVGA_CB_CONTEXT_DEVICE) { if (!m->wedged) model_device_command(m, h); return; }
    if (c >= m->contexts) { h->status = SVGA_CB_STATUS_SUBMISSION_ERROR; return; }
    if (m->queued[c] >= SVGA_CB_MAX_QUEUED_PER_CONTEXT) { h->status = SVGA_CB_STATUS_QUEUE_FULL; return; }
    m->queue[c][m->queued[c]++] = pa;
    if (m->cb_sync) model_cb_process(m);
}

/* ---- registers and ports ---------------------------------------------------- */
static bool model_reg_valid(const struct svga_model *m, uint32_t r)
{
    switch (r) {
    case SVGA_REG_ID: case SVGA_REG_ENABLE: case SVGA_REG_WIDTH: case SVGA_REG_HEIGHT:
    case SVGA_REG_MAX_WIDTH: case SVGA_REG_MAX_HEIGHT: case SVGA_REG_VRAM_SIZE: case SVGA_REG_FB_SIZE:
    case SVGA_REG_CAPABILITIES: case SVGA_REG_MEM_SIZE: case SVGA_REG_CONFIG_DONE: case SVGA_REG_SYNC:
    case SVGA_REG_BUSY: case SVGA_REG_MEM_REGS: case SVGA_REG_PITCHLOCK:
        return true;
    case SVGA_REG_IRQMASK: return true;   /* without SVGA_CAP_IRQMASK: ignored (model_value_write) */
    case SVGA_REG_TRACES: return m->caps & SVGA_CAP_TRACES || m->profile != PROFILE_QEMU_V11;
    case SVGA_REG_GMR_MAX_IDS: case SVGA_REG_GMRS_MAX_PAGES: case SVGA_REG_MEMORY_SIZE: return m->caps & SVGA_CAP_GMR2;
    case SVGA_REG_COMMAND_LOW: case SVGA_REG_COMMAND_HIGH: return m->caps & SVGA_CAP_COMMAND_BUFFERS;
    case SVGA_REG_MAX_PRIMARY_MEM: case SVGA_REG_SUGGESTED_GBOBJECT_MEM_SIZE_KB: case SVGA_REG_DEV_CAP:
    case SVGA_REG_SCREENTARGET_MAX_WIDTH: case SVGA_REG_SCREENTARGET_MAX_HEIGHT: case SVGA_REG_MOB_MAX_SIZE:
        return m->caps & SVGA_CAP_GBOBJECTS;
    case SVGA_REG_CAP2: return m->caps & SVGA_CAP_CAP2_REGISTER;
    case SVGA_REG_GBOBJECT_MEM_SIZE_KB: return m->caps2 & SVGA_CAP2_GB_MEMSIZE_2;
    default:
        return r >= SVGA_REG_GUEST_DRIVER_ID && r <= SVGA_REG_GUEST_DRIVER_VERSION3 && (m->caps2 & SVGA_CAP2_DX2);
    }
}

static uint32_t model_value_read(struct svga_model *m)
{
    uint32_t r = m->index;
    m->value_reads++;
    if (r >= SVGA_REG_TOP || !model_reg_valid(m, r)) { model_fail(m, "read of an unimplemented register"); return 0; }
    m->reads_by_reg[r]++;
    switch (r) {
    case SVGA_REG_BUSY:
        if (m->reg_busy_processes) { model_fifo_process(m, 0); model_cb_process(m); }
        return m->busy;
    case SVGA_REG_DEV_CAP: {
        uint32_t i = m->regs[SVGA_REG_DEV_CAP];
        return i < SVGA3D_DEVCAP_MAX ? m->devcaps[i] : 0;
    }
    default: return m->regs[r];
    }
}

static void model_value_write(struct svga_model *m, uint32_t v)
{
    uint32_t r = m->index;
    m->value_writes++;
    if (r >= SVGA_REG_TOP || !model_reg_valid(m, r)) { model_fail(m, "write of an unimplemented register"); return; }
    m->writes_by_reg[r]++;
    switch (r) {
    case SVGA_REG_ID:
        if (v != SVGA_ID_2) model_fail(m, "unsupported SVGA ID");   /* the model speaks ID 2 only */
        return;
    case SVGA_REG_ENABLE:
        if (m->enable_writes < 8) m->enable_log[m->enable_writes] = v;
        m->enable_writes++;
        m->regs[r] = v;
        return;
    case SVGA_REG_SYNC:
        /* mesa:svga_reg.h:896-913: BUSY becomes TRUE, the host is woken. */
        m->busy = true;
        return;
    case SVGA_REG_BUSY: case SVGA_REG_CAPABILITIES: case SVGA_REG_MEM_SIZE: case SVGA_REG_VRAM_SIZE:
    case SVGA_REG_MEM_REGS: case SVGA_REG_CAP2:
        model_fail(m, "write of a read-only register");
        return;
    case SVGA_REG_IRQMASK:
        /* Upstream vmw_generic_waiter_add writes it on every host (also
         * from vmw_fence_wait without SVGA_CAP_IRQMASK); a host without the
         * capability has no interrupt and ignores the write. */
        if (!(m->caps & SVGA_CAP_IRQMASK)) { m->ignored_irq++; return; }
        m->regs[r] = v;
        m->line = (m->irq_status & v) != 0;
        return;
    case SVGA_REG_COMMAND_LOW:
        m->regs[r] = v;
        model_cb_submit(m, v);
        return;
    default:
        m->regs[r] = v;
        return;
    }
}

static uint32_t model_port_read(struct svga_model *m, uint32_t port)
{
    if (port < m->io_base || port - m->io_base >= 16) { model_fail(m, "port outside BAR0"); return ~0u; }
    switch (port - m->io_base) {
    case SVGA_VALUE_PORT: return model_value_read(m);
    case SVGA_IRQSTATUS_PORT:
        if (!(m->caps & SVGA_CAP_IRQMASK)) { m->ignored_irq++; return 0; }
        m->status_reads++;
        return m->irq_status;
    case SVGA_INDEX_PORT: return m->index;
    default: model_fail(m, "read of an unused port"); return ~0u;
    }
}

static void model_port_write(struct svga_model *m, uint32_t port, uint32_t v)
{
    if (port < m->io_base || port - m->io_base >= 16) { model_fail(m, "port outside BAR0"); return; }
    switch (port - m->io_base) {
    case SVGA_INDEX_PORT: m->index = v; m->index_writes++; return;
    case SVGA_VALUE_PORT: model_value_write(m, v); return;
    case SVGA_IRQSTATUS_PORT:
        if (!(m->caps & SVGA_CAP_IRQMASK)) { m->ignored_irq++; return; }
        m->status_writes++;
        m->irq_status &= ~v;
        m->line = (m->irq_status & m->regs[SVGA_REG_IRQMASK]) != 0;
        return;
    default: model_fail(m, "write of an unused port"); return;
    }
}


static void model_lock(struct svga_model *m) { pthread_mutex_lock(&m->lock); }
static void model_unlock(struct svga_model *m) { pthread_mutex_unlock(&m->lock); }

static uint32_t model_port_read_locked(struct svga_model *m, uint32_t port)
{
    model_lock(m);
    uint32_t v = model_port_read(m, port);
    model_unlock(m);
    return v;
}

static void model_port_write_locked(struct svga_model *m, uint32_t port, uint32_t v)
{
    model_lock(m);
    model_port_write(m, port, v);
    model_unlock(m);
}

/* One guest wait step: 100 us of device time pass and the host processes
 * its slice for them, so waits measured in device time see deterministic
 * progress; the optional host thread adds progress only where upstream spins
 * without a wait step. */
static void model_step_locked(struct svga_model *m)
{
    model_lock(m);
    m->clock_ns += 100000;
    if (!m->wedged) { model_fifo_process(m, m->words_per_step); model_cb_process(m); }
    model_unlock(m);
}

static void *model_thread(void *arg)
{
    struct svga_model *m = arg;
    struct timespec pause = {0, 20000};
    while (m->thread_run) {
        model_lock(m);
        if (!m->wedged) { model_fifo_process(m, m->words_per_step); model_cb_process(m); }
        model_unlock(m);
        nanosleep(&pause, NULL);
    }
    return NULL;
}

static void model_start_thread(struct svga_model *m)
{
    m->threaded = true;
    m->thread_run = true;
    if (pthread_create(&m->thread, NULL, model_thread, m)) { fprintf(stderr, "model thread\n"); exit(1); }
}

static void model_stop_thread(struct svga_model *m)
{
    if (!m->threaded) return;
    m->thread_run = false;
    pthread_join(m->thread, NULL);
    m->threaded = false;
}

/* ---- profiles ----------------------------------------------------------------- */
static void model_init(struct svga_model *m, enum model_profile p)
{
    memset(m, 0, sizeof(*m));
    pthread_mutex_init(&m->lock, NULL);
    m->profile = p;
    m->io_base = 0xd000;
    m->vram_bytes = 16u << 20;
    m->fifo_bytes = 256u << 10;
    m->reg_busy_processes = true;
    m->contexts = 1;
    switch (p) {
    case PROFILE_QEMU_V11:
        /* QEMU v11.0.0 vmware_vga.c:898-911 (HW_RECT_ACCEL, HW_FILL_ACCEL,
         * HW_MOUSE_ACCEL defined at :39-41); MEM_REGS and PITCHLOCK read 0
         * (:957-961); 64 KiB FIFO. */
        m->caps = SVGA_CAP_RECT_COPY | QEMU_SVGA_CAP_RECT_FILL | SVGA_CAP_CURSOR |
                  SVGA_CAP_CURSOR_BYPASS_2 | SVGA_CAP_CURSOR_BYPASS;
        m->fifo_bytes = 64u << 10;
        break;
    case PROFILE_VBOX_LEGACY:
    case PROFILE_VBOX_VGPU10:
        /* VirtualBox b6bea72 DevVGA-SVGA.cpp:8076-8091 (device caps), :8133
         * (SVGA_CAP_3D with a 3D backend), :8137-8143 (FIFO caps),
         * :8482-8483 (hardware version WS8_B1); VMSVGA10 adds :8102-8122. */
        m->caps = SVGA_CAP_GMR | SVGA_CAP_GMR2 | SVGA_CAP_CURSOR | SVGA_CAP_CURSOR_BYPASS |
                  SVGA_CAP_CURSOR_BYPASS_2 | SVGA_CAP_EXTENDED_FIFO | SVGA_CAP_IRQMASK |
                  SVGA_CAP_PITCHLOCK | SVGA_CAP_RECT_COPY | SVGA_CAP_TRACES | SVGA_CAP_SCREEN_OBJECT_2 |
                  SVGA_CAP_ALPHA_CURSOR | SVGA_CAP_COMMAND_BUFFERS | SVGA_CAP_CMD_BUFFERS_2 | SVGA_CAP_3D;
        m->fifo_caps = SVGA_FIFO_CAP_FENCE | SVGA_FIFO_CAP_PITCHLOCK | SVGA_FIFO_CAP_CURSOR_BYPASS_3 |
                       SVGA_FIFO_CAP_RESERVE | SVGA_FIFO_CAP_GMR2 | SVGA_FIFO_CAP_3D_HWVERSION_REVISED |
                       SVGA_FIFO_CAP_SCREEN_OBJECT_2;
        if (p == PROFILE_VBOX_VGPU10) {
            m->caps |= SVGA_CAP_GBOBJECTS | SVGA_CAP_CAP2_REGISTER | SVGA_CAP_DX;
            m->caps2 = SVGA_CAP2_CURSOR_MOB | SVGA_CAP2_GROW_OTABLE | SVGA_CAP2_INTRA_SURFACE_COPY |
                       SVGA_CAP2_DX2 | SVGA_CAP2_GB_MEMSIZE_2 | SVGA_CAP2_OTABLE_PTDEPTH_2 | SVGA_CAP2_DX3;
        }
        m->mem_regs = SVGA_FIFO_NUM_REGS;
        m->hwversion = SVGA3D_HWVERSION_WS8_B1;
        break;
    case PROFILE_FIFO_RESERVE:
    case PROFILE_FIFO_PLAIN:
    case PROFILE_FIFO_NOIRQ:
        m->caps = SVGA_CAP_EXTENDED_FIFO | SVGA_CAP_PITCHLOCK | SVGA_CAP_RECT_COPY | SVGA_CAP_TRACES | SVGA_CAP_3D;
        if (p != PROFILE_FIFO_NOIRQ) m->caps |= SVGA_CAP_IRQMASK;
        m->fifo_caps = SVGA_FIFO_CAP_FENCE | SVGA_FIFO_CAP_PITCHLOCK | SVGA_FIFO_CAP_3D_HWVERSION_REVISED;
        if (p == PROFILE_FIFO_RESERVE) m->fifo_caps |= SVGA_FIFO_CAP_RESERVE;
        m->mem_regs = SVGA_FIFO_NUM_REGS;
        m->hwversion = SVGA3D_HWVERSION_WS8_B1;
        m->fifo_bytes = 32u << 10;     /* small: reservations wrap and wait */
        break;
    case PROFILE_NO3D:
        m->caps = SVGA_CAP_EXTENDED_FIFO | SVGA_CAP_PITCHLOCK | SVGA_CAP_RECT_COPY | SVGA_CAP_IRQMASK;
        m->fifo_caps = SVGA_FIFO_CAP_FENCE | SVGA_FIFO_CAP_PITCHLOCK;
        m->mem_regs = SVGA_FIFO_NUM_REGS;
        break;
    case PROFILE_OLD3D:
        m->caps = SVGA_CAP_EXTENDED_FIFO | SVGA_CAP_PITCHLOCK | SVGA_CAP_RECT_COPY | SVGA_CAP_IRQMASK | SVGA_CAP_3D;
        m->fifo_caps = SVGA_FIFO_CAP_FENCE | SVGA_FIFO_CAP_PITCHLOCK;
        m->mem_regs = SVGA_FIFO_NUM_REGS;
        m->hwversion = 0x00010000u;    /* SVGA3D_MAKE_HWVERSION(1, 0) < WS8_B1 */
        break;
    }
    m->fifo = calloc(m->fifo_bytes / 4, 4);
    m->regs[SVGA_REG_ID] = SVGA_ID_2;
    m->regs[SVGA_REG_ENABLE] = SVGA_REG_ENABLE_ENABLE;
    m->regs[SVGA_REG_WIDTH] = 1024; m->regs[SVGA_REG_HEIGHT] = 768;
    m->regs[SVGA_REG_MAX_WIDTH] = 2368; m->regs[SVGA_REG_MAX_HEIGHT] = 1770;
    m->regs[SVGA_REG_VRAM_SIZE] = m->vram_bytes; m->regs[SVGA_REG_FB_SIZE] = m->vram_bytes;
    m->regs[SVGA_REG_CAPABILITIES] = m->caps;
    m->regs[SVGA_REG_MEM_SIZE] = m->fifo_bytes;
    m->regs[SVGA_REG_MEM_REGS] = m->mem_regs;
    m->regs[SVGA_REG_CAP2] = m->caps2;
    if (m->caps & SVGA_CAP_GMR2) {
        m->regs[SVGA_REG_GMR_MAX_IDS] = 8192; m->regs[SVGA_REG_GMRS_MAX_PAGES] = 65536;
        m->regs[SVGA_REG_MEMORY_SIZE] = m->vram_bytes + (256u << 20);
    }
    if (m->caps & SVGA_CAP_GBOBJECTS) {
        m->regs[SVGA_REG_SUGGESTED_GBOBJECT_MEM_SIZE_KB] = 512u << 10;
        m->regs[SVGA_REG_GBOBJECT_MEM_SIZE_KB] = 768u << 10;
        m->regs[SVGA_REG_MAX_PRIMARY_MEM] = m->vram_bytes;
        m->regs[SVGA_REG_MOB_MAX_SIZE] = 256u << 20;
        m->regs[SVGA_REG_SCREENTARGET_MAX_WIDTH] = 8192; m->regs[SVGA_REG_SCREENTARGET_MAX_HEIGHT] = 8192;
        for (unsigned i = 0; i < SVGA3D_DEVCAP_MAX; i++) m->devcaps[i] = 0x1000u + i;
        m->devcaps[SVGA3D_DEVCAP_3D] = 1;
        m->devcaps[SVGA3D_DEVCAP_MAX_TEXTURE_WIDTH] = 8192;
        m->devcaps[SVGA3D_DEVCAP_MAX_TEXTURE_HEIGHT] = 8192;
        m->devcaps[SVGA3D_DEVCAP_DXCONTEXT] = 1;
    }
    if (m->caps & SVGA_CAP_HP_CMD_QUEUE) m->contexts = 2;
    if (m->caps & SVGA_CAP_EXTENDED_FIFO) {
        m->fifo[SVGA_FIFO_CAPABILITIES] = m->fifo_caps;
        m->fifo[SVGA_FIFO_3D_HWVERSION] = m->hwversion;
        m->fifo[SVGA_FIFO_3D_HWVERSION_REVISED] = m->hwversion;
        if (m->caps & SVGA_CAP_3D) {
            /* One SVGA3dFifoCapsRecordHeader + devcap pairs (linux:svga_reg.h:502-513). */
            uint32_t *rec = &m->fifo[SVGA_FIFO_3D_CAPS];
            unsigned pairs = 20;
            rec[0] = 2 + pairs * 2; rec[1] = SVGA3D_FIFO_CAPS_RECORD_DEVCAPS;
            for (unsigned i = 0; i < pairs; i++) { rec[2 + 2 * i] = i; rec[3 + 2 * i] = i ? 0x2000u + i : 1; }
        }
    }
    memcpy(m->fifo_initial, m->fifo, sizeof(m->fifo_initial) < m->fifo_bytes ? sizeof(m->fifo_initial) : m->fifo_bytes);
}

static void model_free(struct svga_model *m)
{
    model_stop_thread(m);
    free(m->fifo); m->fifo = NULL;
    pthread_mutex_destroy(&m->lock);
}
#endif
