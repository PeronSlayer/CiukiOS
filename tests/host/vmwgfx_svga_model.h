/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 1: an independent host model of the VMware SVGA II device
 * for the vmwgfx port tests (tests/host/vmwgfx_port_test.c). It is written
 * from the protocol documentation of the MIT VMware headers, not from any
 * emulator: register semantics, the FIFO and its synchronization registers
 * (SVGA_REG_SYNC/BUSY, SVGA_FIFO_BUSY), SVGA_CMD_FENCE with
 * SVGA_FIFO_FENCE_GOAL, interrupts (SVGA_IRQSTATUS_PORT, SVGA_REG_IRQMASK),
 * command buffers (SVGA_REG_COMMAND_LOW/HIGH, SVGACBHeader status codes) and
 * the device context commands. Every protocol number below names its line
 * in the vendored headers ("mesa:" = third_party/mesa-21.3.9/src/gallium/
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
#define SVGA_REG_DEPTH 6u                           /* mesa:svga_reg.h:132 SVGA_REG_DEPTH */
#define SVGA_REG_BITS_PER_PIXEL 7u                  /* mesa:svga_reg.h:133 SVGA_REG_BITS_PER_PIXEL */
#define SVGA_REG_BYTES_PER_LINE 12u                 /* mesa:svga_reg.h:138 SVGA_REG_BYTES_PER_LINE */
#define SVGA_REG_FB_OFFSET 14u                      /* mesa:svga_reg.h:140 SVGA_REG_FB_OFFSET */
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
#define SVGA_FIFO_CAP_SCREEN_OBJECT 0x80u           /* mesa:svga_reg.h:1070 SVGA_FIFO_CAP_SCREEN_OBJECT */
#define SVGA_CMD_UPDATE 1u                          /* mesa:svga_reg.h:1294 SVGA_CMD_UPDATE */
#define SVGA_CMD_RECT_COPY 3u                       /* mesa:svga_reg.h:1295 SVGA_CMD_RECT_COPY */
#define SVGA_CMD_FENCE 30u                          /* mesa:svga_reg.h:1301 SVGA_CMD_FENCE */
#define SVGA_CMD_DEFINE_GMRFB 36u                   /* mesa:svga_reg.h:1305 SVGA_CMD_DEFINE_GMRFB */
#define SVGA_CMD_BLIT_GMRFB_TO_SCREEN 37u           /* mesa:svga_reg.h:1306 SVGA_CMD_BLIT_GMRFB_TO_SCREEN */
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
#define SVGA_3D_CMD_MAX 1303u                       /* linux:svga3d_cmd.h:329 SVGA_3D_CMD_MAX */
/* fx-svga round 2: GMR2, guest-backed objects and the commands whose
 * device-visible effect the model checks (Linux 6.1.100 device headers). */
#define SVGA_CMD_DEFINE_GMR2 41u                    /* linux:svga_reg.h:653 SVGA_CMD_DEFINE_GMR2 */
#define SVGA_CMD_REMAP_GMR2 42u                     /* linux:svga_reg.h:654 SVGA_CMD_REMAP_GMR2 */
#define SVGA_REMAP_GMR2_PPN32 0u                    /* linux:svga_reg.h:852 SVGA_REMAP_GMR2_PPN32 */
#define SVGA_REMAP_GMR2_VIA_GMR 0x1u                /* linux:svga_reg.h:853 SVGA_REMAP_GMR2_VIA_GMR */
#define SVGA_REMAP_GMR2_PPN64 0x2u                  /* linux:svga_reg.h:854 SVGA_REMAP_GMR2_PPN64 */
#define SVGA_REMAP_GMR2_SINGLE_PPN 0x4u             /* linux:svga_reg.h:855 SVGA_REMAP_GMR2_SINGLE_PPN */
#define SVGA_3D_CMD_SURFACE_DEFINE 1040u            /* linux:svga3d_cmd.h:46 SVGA_3D_CMD_SURFACE_DEFINE */
#define SVGA_3D_CMD_SURFACE_DESTROY 1041u           /* linux:svga3d_cmd.h:47 SVGA_3D_CMD_SURFACE_DESTROY */
#define SVGA_3D_CMD_SURFACE_DMA 1044u               /* linux:svga3d_cmd.h:50 SVGA_3D_CMD_SURFACE_DMA */
#define SVGA_3D_CMD_CONTEXT_DESTROY 1046u           /* linux:svga3d_cmd.h:52 SVGA_3D_CMD_CONTEXT_DESTROY */
#define SVGA_3D_CMD_SETRENDERSTATE 1049u            /* linux:svga3d_cmd.h:55 SVGA_3D_CMD_SETRENDERSTATE */
#define SVGA_3D_CMD_SETRENDERTARGET 1050u           /* linux:svga3d_cmd.h:56 SVGA_3D_CMD_SETRENDERTARGET */
#define SVGA_3D_CMD_CLEAR 1057u                     /* linux:svga3d_cmd.h:63 SVGA_3D_CMD_CLEAR */
#define SVGA_3D_CMD_SET_OTABLE_BASE 1091u           /* linux:svga3d_cmd.h:99 SVGA_3D_CMD_SET_OTABLE_BASE */
#define SVGA_3D_CMD_DESTROY_GB_MOB 1094u            /* linux:svga3d_cmd.h:103 SVGA_3D_CMD_DESTROY_GB_MOB */
#define SVGA_3D_CMD_DEFINE_GB_SURFACE 1097u         /* linux:svga3d_cmd.h:107 SVGA_3D_CMD_DEFINE_GB_SURFACE */
#define SVGA_3D_CMD_DESTROY_GB_SURFACE 1098u        /* linux:svga3d_cmd.h:108 SVGA_3D_CMD_DESTROY_GB_SURFACE */
#define SVGA_3D_CMD_BIND_GB_SURFACE 1099u           /* linux:svga3d_cmd.h:109 SVGA_3D_CMD_BIND_GB_SURFACE */
#define SVGA_3D_CMD_DEFINE_GB_CONTEXT 1107u         /* linux:svga3d_cmd.h:118 SVGA_3D_CMD_DEFINE_GB_CONTEXT */
#define SVGA_3D_CMD_DESTROY_GB_CONTEXT 1108u        /* linux:svga3d_cmd.h:119 SVGA_3D_CMD_DESTROY_GB_CONTEXT */
#define SVGA_3D_CMD_BIND_GB_CONTEXT 1109u           /* linux:svga3d_cmd.h:120 SVGA_3D_CMD_BIND_GB_CONTEXT */
#define SVGA_3D_CMD_SET_OTABLE_BASE64 1115u         /* linux:svga3d_cmd.h:128 SVGA_3D_CMD_SET_OTABLE_BASE64 */
#define SVGA_3D_CMD_DEFINE_GB_SURFACE_V2 1134u      /* linux:svga3d_cmd.h:154 SVGA_3D_CMD_DEFINE_GB_SURFACE_V2 */
#define SVGA_3D_CMD_DEFINE_GB_MOB64 1135u           /* linux:svga3d_cmd.h:155 SVGA_3D_CMD_DEFINE_GB_MOB64 */
#define SVGA_3D_CMD_DEFINE_GB_SURFACE_V4 1267u      /* linux:svga3d_cmd.h:304 SVGA_3D_CMD_DEFINE_GB_SURFACE_V4 */
/* fx-svga round 2, end-to-end (Gallium svga through the port): DX and
 * guest-backed image commands the harness counts. */
#define SVGA_3D_CMD_PRESENT 1058u                   /* linux:svga3d_cmd.h:64 SVGA_3D_CMD_PRESENT */
#define SVGA_3D_CMD_SET_SHADER 1061u                /* linux:svga3d_cmd.h:67 SVGA_3D_CMD_SET_SHADER */
#define SVGA_3D_CMD_DRAW_PRIMITIVES 1063u           /* linux:svga3d_cmd.h:69 SVGA_3D_CMD_DRAW_PRIMITIVES */
#define SVGA_3D_CMD_UPDATE_GB_IMAGE 1101u           /* linux:svga3d_cmd.h:111 SVGA_3D_CMD_UPDATE_GB_IMAGE */
#define SVGA_3D_CMD_READBACK_GB_IMAGE 1103u         /* linux:svga3d_cmd.h:113 SVGA_3D_CMD_READBACK_GB_IMAGE */
#define SVGA_3D_CMD_DX_DEFINE_CONTEXT 1143u         /* linux:svga3d_cmd.h:166 SVGA_3D_CMD_DX_DEFINE_CONTEXT */
#define SVGA_3D_CMD_DX_DESTROY_CONTEXT 1144u        /* linux:svga3d_cmd.h:167 SVGA_3D_CMD_DX_DESTROY_CONTEXT */
#define SVGA_3D_CMD_DX_BIND_CONTEXT 1145u           /* linux:svga3d_cmd.h:168 SVGA_3D_CMD_DX_BIND_CONTEXT */
#define SVGA_3D_CMD_DX_SET_SHADER 1150u             /* linux:svga3d_cmd.h:173 SVGA_3D_CMD_DX_SET_SHADER */
#define SVGA_3D_CMD_DX_DRAW 1152u                   /* linux:svga3d_cmd.h:175 SVGA_3D_CMD_DX_DRAW */
#define SVGA_3D_CMD_DX_DRAW_INDEXED 1153u           /* linux:svga3d_cmd.h:176 SVGA_3D_CMD_DX_DRAW_INDEXED */
#define SVGA_3D_CMD_DX_SET_VERTEX_BUFFERS 1158u     /* linux:svga3d_cmd.h:181 SVGA_3D_CMD_DX_SET_VERTEX_BUFFERS */
#define SVGA_3D_CMD_DX_SET_RENDERTARGETS 1161u      /* linux:svga3d_cmd.h:184 SVGA_3D_CMD_DX_SET_RENDERTARGETS */
#define SVGA_3D_CMD_DX_CLEAR_RENDERTARGET_VIEW 1176u /* linux:svga3d_cmd.h:199 SVGA_3D_CMD_DX_CLEAR_RENDERTARGET_VIEW */
#define SVGA_3D_CMD_DX_UPDATE_SUBRESOURCE 1182u     /* linux:svga3d_cmd.h:205 SVGA_3D_CMD_DX_UPDATE_SUBRESOURCE */
#define SVGA_3D_CMD_DX_READBACK_SUBRESOURCE 1183u   /* linux:svga3d_cmd.h:206 SVGA_3D_CMD_DX_READBACK_SUBRESOURCE */
#define SVGA_3D_CMD_DX_DEFINE_RENDERTARGET_VIEW 1187u /* linux:svga3d_cmd.h:210 SVGA_3D_CMD_DX_DEFINE_RENDERTARGET_VIEW */
#define SVGA_3D_CMD_DX_DEFINE_SHADER 1201u          /* linux:svga3d_cmd.h:224 SVGA_3D_CMD_DX_DEFINE_SHADER */
#define SVGA_3D_CMD_DX_BIND_SHADER 1203u            /* linux:svga3d_cmd.h:226 SVGA_3D_CMD_DX_BIND_SHADER */
#define SVGA_3D_CMD_DX_SET_COTABLE 1207u            /* linux:svga3d_cmd.h:230 SVGA_3D_CMD_DX_SET_COTABLE */
#define SVGA3D_MOBFMT_PT_0 0u                       /* linux:svga3d_types.h:1513 SVGA3D_MOBFMT_PT_0 */
#define SVGA3D_MOBFMT_PT_1 1u                       /* linux:svga3d_types.h:1515 SVGA3D_MOBFMT_PT_1 */
#define SVGA3D_MOBFMT_PT_2 2u                       /* linux:svga3d_types.h:1516 SVGA3D_MOBFMT_PT_2 */
#define SVGA3D_MOBFMT_RANGE 3u                      /* linux:svga3d_types.h:1517 SVGA3D_MOBFMT_RANGE */
#define SVGA3D_MOBFMT_PT64_0 4u                     /* linux:svga3d_types.h:1518 SVGA3D_MOBFMT_PT64_0 */
#define SVGA3D_MOBFMT_PT64_1 5u                     /* linux:svga3d_types.h:1519 SVGA3D_MOBFMT_PT64_1 */
#define SVGA3D_MOBFMT_PT64_2 6u                     /* linux:svga3d_types.h:1520 SVGA3D_MOBFMT_PT64_2 */
#define SVGA3D_MOBFMT_EMPTY 7u                      /* linux:svga3d_types.h:1522 SVGA3D_MOBFMT_EMPTY */
#define SVGA_OTABLE_DX_MAX 6u                       /* linux:svga3d_types.h:1481 SVGA_OTABLE_DX_MAX */
#define SVGA_GMR_NULL 0xffffffffu                   /* linux:svga_reg.h:237 SVGA_GMR_NULL */
#define SVGA_GMR_FRAMEBUFFER 0xfffffffeu            /* linux:svga_reg.h:238 SVGA_GMR_FRAMEBUFFER */
#define SVGA3D_INVALID_ID 0xffffffffu               /* linux:svga3d_types.h:40 SVGA3D_INVALID_ID */
#define SVGA3D_X8R8G8B8 1u                          /* linux:svga3d_types.h:146 SVGA3D_X8R8G8B8 */
#define SVGA3D_A8R8G8B8 2u                          /* linux:svga3d_types.h:149 SVGA3D_A8R8G8B8 */
#define SVGA3D_CLEAR_COLOR 0x1u                     /* linux:svga3d_types.h:905 SVGA3D_CLEAR_COLOR */
#define SVGA3D_RT_COLOR0 2u                         /* linux:svga3d_types.h:916 SVGA3D_RT_COLOR0 */
#define SVGA3D_WRITE_HOST_VRAM 1u                   /* linux:svga3d_types.h:1409 SVGA3D_WRITE_HOST_VRAM */
#define SVGA3D_READ_HOST_VRAM 2u                    /* linux:svga3d_types.h:1410 SVGA3D_READ_HOST_VRAM */
#define MODEL_GMRS 8192u                            /* the model's SVGA_REG_GMR_MAX_IDS */
#define MODEL_MOBS 16384u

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
#define MODEL_DMA 4096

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
    /* round 2: BAR1 contents (the owner's mapping, vmw_port_config.vram),
     * GMRs, MOBs and object tables as the device holds them. Every guest page
     * a GMR, MOB or page table names must be a live DMA page of the guest. */
    uint8_t *vram;
    /* Optional guest-memory window (end-to-end harness): one contiguous bus
     * range at `window`, page i live while window_live[i] is nonzero; checked
     * before the per-allocation table. */
    uint8_t *window;
    const uint8_t *window_live;
    uint64_t window_bus, window_bytes;
    struct model_region { uint32_t pages; uint64_t *ppn; bool live; } *gmr, *mob;
    struct { uint32_t bytes, pages; bool set; } otable[SVGA_OTABLE_DX_MAX];
    uint32_t pages_checked, gmr_defines, gmr_remaps, mob_defines, mob_destroys, otable_sets, otable_clears;
    uint32_t gmr_live, mob_live, dma_to_vram, dma_to_gmr, bind_checks;
    uint32_t pt_formats;               /* bit n: an SVGAMobFormat n page table was walked */
    uint32_t remaps_ppn32, remaps_ppn64;
    uint32_t cmd_count[SVGA_3D_CMD_MAX];   /* executed 3D commands by id */
    uint32_t last_payload[SVGA_3D_CMD_MAX][8], last_bytes[SVGA_3D_CMD_MAX];   /* the latest of each id */
    bool line;             /* INTx asserted: irq_status & IRQMASK */
    /* round 3: presentation. The GMRFB (SVGA_CMD_DEFINE_GMRFB) and the
     * BLIT_GMRFB_TO_SCREEN copies into screen 0, the legacy mode
     * (mesa:svga_reg.h "SVGA_CMD_DEFINE_SCREEN": the GFB mode registers
     * redefine screen #0); host-to-guest SURFACE_DMA writes a pattern derived
     * from the surface id and the destination coordinates
     * (model_surface_pattern), so readback and present checks compare
     * device-written bytes. */
    struct { uint32_t gmr, offset, pitch, format; bool set; } gmrfb;
    uint32_t blits, blit_pixels, blit_rejects, dma_readbacks;
    bool no_screen_objects;   /* test switch: refuse screen-object commands */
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
    if (m->window && bus >= m->window_bus && bytes <= m->window_bytes && bus - m->window_bus <= m->window_bytes - bytes) {
        uint64_t off = bus - m->window_bus;
        for (uint64_t pg = off / 4096; pg < (off + (bytes ? bytes : 1) + 4095) / 4096; pg++)
            if (!m->window_live[pg]) return NULL;
        return m->window + off;
    }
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

/* ---- guest memory descriptors (round 2) -------------------------------------
 * A page table (SVGAMobFormat, linux:svga3d_types.h:1510-1523): PT_n holds
 * 32-bit PPNs, PT64_n 64-bit PPNs, depth n levels of 4 KiB table pages above
 * the data pages; PT_0/PT64_0 name the single data page itself; RANGE is a
 * physically contiguous run. Fills ppn[] (data pages) when given. */
static bool model_page_ok(struct svga_model *m, uint64_t ppn)
{
    m->pages_checked++;
    return model_dma_ptr(m, ppn << 12, 4096) != NULL;
}
static bool model_pt_walk(struct svga_model *m, uint32_t fmt, uint64_t base, uint32_t bytes, uint64_t *ppn)
{
    uint32_t pages = (bytes + 4095) / 4096, esz, depth;
    if (fmt < 32) m->pt_formats |= 1u << fmt;
    if (fmt == SVGA3D_MOBFMT_EMPTY) return bytes == 0;
    if (fmt == SVGA3D_MOBFMT_RANGE) {
        for (uint32_t i = 0; i < pages; i++) { if (!model_page_ok(m, base + i)) return false; if (ppn) ppn[i] = base + i; }
        return true;
    }
    if (fmt <= SVGA3D_MOBFMT_PT_2) { esz = 4; depth = fmt - SVGA3D_MOBFMT_PT_0; }
    else if (fmt >= SVGA3D_MOBFMT_PT64_0 && fmt <= SVGA3D_MOBFMT_PT64_2) { esz = 8; depth = fmt - SVGA3D_MOBFMT_PT64_0; }
    else return false;
    uint32_t per = 4096 / esz;
    if (depth == 0) {
        if (pages > 1 || !model_page_ok(m, base)) return false;
        if (ppn && pages) ppn[0] = base;
        return true;
    }
    uint32_t span = depth == 1 ? 1 : per;             /* data pages per root entry */
    if (pages > per * span) return false;
    const uint8_t *root = model_dma_ptr(m, base << 12, 4096);
    if (!root) return false;
    m->pages_checked++;
    for (uint32_t i = 0, done = 0; done < pages; i++) {
        uint64_t e = esz == 8 ? ((const uint64_t *)root)[i] : ((const uint32_t *)root)[i];
        if (depth == 1) {
            if (!model_page_ok(m, e)) return false;
            if (ppn) ppn[done] = e;
            done++;
            continue;
        }
        const uint8_t *pt = model_dma_ptr(m, e << 12, 4096);
        if (!pt) return false;
        m->pages_checked++;
        for (uint32_t j = 0; j < per && done < pages; j++, done++) {
            uint64_t d = esz == 8 ? ((const uint64_t *)pt)[j] : ((const uint32_t *)pt)[j];
            if (!model_page_ok(m, d)) return false;
            if (ppn) ppn[done] = d;
        }
    }
    return true;
}

static void model_region_free(struct model_region *r) { free(r->ppn); r->ppn = NULL; r->pages = 0; r->live = false; }

/* SVGAGuestPtr of a SURFACE_DMA (linux:svga3d_types.h SVGAGuestPtr): the
 * framebuffer (VRAM offset) or a defined GMR; the transfer must stay in it. */
static bool model_guest_ptr(struct svga_model *m, uint32_t gmr, uint32_t offset, uint32_t bytes)
{
    if (gmr == SVGA_GMR_FRAMEBUFFER) { m->dma_to_vram++; return offset <= m->vram_bytes && bytes <= m->vram_bytes - offset; }
    if (gmr >= MODEL_GMRS || !m->gmr[gmr].live) return false;
    m->dma_to_gmr++;
    uint64_t end = (uint64_t)offset + bytes;
    if (end > (uint64_t)m->gmr[gmr].pages * 4096) return false;
    for (uint64_t pg = offset / 4096; pg < (end + 4095) / 4096; pg++)
        if (!m->gmr[gmr].ppn[pg] || !model_page_ok(m, m->gmr[gmr].ppn[pg])) return false;
    return true;
}

/* The byte at `offset` of a guest pointer's memory (the framebuffer, or a
 * defined GMR's page list); NULL outside it. */
static uint8_t *model_guest_byte(struct svga_model *m, uint32_t gmr, uint64_t offset)
{
    if (gmr == SVGA_GMR_FRAMEBUFFER) return offset < m->vram_bytes ? m->vram + offset : NULL;
    if (gmr >= MODEL_GMRS || !m->gmr[gmr].live || offset >= (uint64_t)m->gmr[gmr].pages * 4096) return NULL;
    uint64_t ppn = m->gmr[gmr].ppn[offset / 4096];
    uint8_t *page = ppn ? model_dma_ptr(m, ppn << 12, 4096) : NULL;
    return page ? page + offset % 4096 : NULL;
}

/* What the model "renders": byte x of row y of surface sid. */
static uint8_t model_surface_pattern(uint32_t sid, uint32_t x, uint32_t y)
{
    return (uint8_t)(sid * 37u + y * 7u + x * 3u + 1u);
}

/* Effect of a 3D command the model checks; false: the host rejects it. */
static bool model_3d(struct svga_model *m, uint32_t id, const uint32_t *b, uint32_t bytes)
{
    if (id < SVGA_3D_CMD_MAX) {
        m->cmd_count[id]++;
        m->last_bytes[id] = bytes;
        memcpy(m->last_payload[id], b, (bytes < 32 ? bytes : 32) & ~3u);
    }
    switch (id) {
    case SVGA_3D_CMD_SET_OTABLE_BASE:                    /* linux:svga3d_cmd.h:1087-1094, PPN32 base */
    case SVGA_3D_CMD_SET_OTABLE_BASE64: {                /* linux:svga3d_cmd.h:1097-1104, PPN64 base */
        bool wide = id == SVGA_3D_CMD_SET_OTABLE_BASE64;
        if (bytes < (wide ? 24u : 20u)) return false;
        uint32_t type = b[0], size = b[wide ? 3 : 2], fmt = b[wide ? 5 : 4];
        uint64_t base = wide ? (b[1] | (uint64_t)b[2] << 32) : b[1];
        if (type >= SVGA_OTABLE_DX_MAX) return false;
        m->otable_sets++;
        if (!size) { m->otable[type].set = false; m->otable_clears++; return true; }
        if (!model_pt_walk(m, fmt, base, size, NULL)) return false;
        m->otable[type].set = true; m->otable[type].bytes = size; m->otable[type].pages = (size + 4095) / 4096;
        return true;
    }
    case SVGA_3D_CMD_DEFINE_GB_MOB64: {                  /* linux:svga3d_cmd.h:1138-1144 */
        if (bytes < 20) return false;
        uint32_t mobid = b[0], fmt = b[1], size = b[4];
        uint64_t base = b[2] | (uint64_t)b[3] << 32;
        if (mobid >= MODEL_MOBS || m->mob[mobid].live) return false;
        uint32_t pages = (size + 4095) / 4096;
        uint64_t *ppn = calloc(pages ? pages : 1, sizeof(*ppn));
        if (!ppn || !model_pt_walk(m, fmt, base, size, ppn)) { free(ppn); return false; }
        m->mob[mobid] = (struct model_region){pages, ppn, true};
        m->mob_defines++; m->mob_live++;
        return true;
    }
    case SVGA_3D_CMD_DESTROY_GB_MOB:
        if (bytes < 4 || b[0] >= MODEL_MOBS || !m->mob[b[0]].live) return false;
        model_region_free(&m->mob[b[0]]);
        m->mob_destroys++; m->mob_live--;
        return true;
    case SVGA_3D_CMD_BIND_GB_SURFACE:                    /* {sid, mobid} */
    case SVGA_3D_CMD_BIND_GB_CONTEXT:                    /* {cid, mobid, validContents} */
        if (bytes < 8) return false;
        m->bind_checks++;
        return b[1] == SVGA3D_INVALID_ID || (b[1] < MODEL_MOBS && m->mob[b[1]].live);
    case SVGA_3D_CMD_SURFACE_DMA: {                      /* SVGA3dCmdSurfaceDMA + SVGA3dCopyBox[] + suffix */
        if (bytes < 28 + 36 + 12) return false;
        uint32_t gmr = b[0], offset = b[1], pitch = b[2];
        const uint32_t *box = b + 7;                     /* x y z w h d srcx srcy srcz */
        uint64_t span = (uint64_t)(box[7] + (box[4] ? box[4] - 1 : 0)) * pitch + (uint64_t)(box[6] + box[3]) * 4;
        if (span > 0xffffffffu || !model_guest_ptr(m, gmr, offset, (uint32_t)span)) return false;
        if (b[6] == SVGA3D_READ_HOST_VRAM) {             /* host -> guest: the surface's pixels */
            m->dma_readbacks++;
            for (uint32_t y = 0; y < box[4]; y++)
                for (uint32_t x = 0; x < box[3] * 4; x++) {
                    uint8_t *d = model_guest_byte(m, gmr, offset + (uint64_t)(box[7] + y) * pitch + box[6] * 4u + x);
                    if (d) *d = model_surface_pattern(b[3], box[0] * 4u + x, box[1] + y);
                }
        }
        return true;
    }
    default:
        return true;
    }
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
    case SVGA_CMD_DEFINE_GMR2:                           /* linux:svga_reg.h SVGAFifoCmdDefineGMR2 */
        if (avail < 3) return -1;
        if (w[1] >= MODEL_GMRS) return 0;
        model_region_free(&m->gmr[w[1]]);
        if (w[2]) {
            m->gmr[w[1]].ppn = calloc(w[2], sizeof(uint64_t));
            if (!m->gmr[w[1]].ppn) return 0;
            m->gmr[w[1]].pages = w[2]; m->gmr[w[1]].live = true;
        }
        m->gmr_defines++;
        model_log(m, id, w[1]);
        return 3;
    case SVGA_CMD_REMAP_GMR2: {                          /* linux:svga_reg.h:858-865 + PPN array */
        if (avail < 5) return -1;
        uint32_t gid = w[1], flags = w[2], first = w[3], n = w[4];
        uint32_t esz = (flags & SVGA_REMAP_GMR2_PPN64) ? 2 : 1;
        uint32_t entries = (flags & SVGA_REMAP_GMR2_SINGLE_PPN) ? 1 : n;
        if (flags & SVGA_REMAP_GMR2_VIA_GMR) return 0;   /* not used by vmwgfx (vmw_gmr2_bind) */
        if (avail < 5 + entries * esz) return -1;
        if (gid >= MODEL_GMRS || !m->gmr[gid].live || first > m->gmr[gid].pages || n > m->gmr[gid].pages - first) return 0;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t k = (flags & SVGA_REMAP_GMR2_SINGLE_PPN) ? 0 : i;
            uint64_t ppn = esz == 2 ? (w[5 + 2 * k] | (uint64_t)w[6 + 2 * k] << 32) : w[5 + k];
            if (flags & SVGA_REMAP_GMR2_SINGLE_PPN) ppn += i;
            if (!model_page_ok(m, ppn)) return 0;
            m->gmr[gid].ppn[first + i] = ppn;
        }
        m->gmr_remaps++;
        if (esz == 2) m->remaps_ppn64++; else m->remaps_ppn32++;
        model_log(m, id, gid);
        return (int)(5 + entries * esz);
    }
    case SVGA_CMD_DEFINE_GMRFB:                          /* mesa:svga_reg.h SVGAFifoCmdDefineGMRFB */
        if (!(m->fifo_caps & (SVGA_FIFO_CAP_SCREEN_OBJECT | SVGA_FIFO_CAP_SCREEN_OBJECT_2)) || m->no_screen_objects)
            return 0;
        if (avail < 5) return -1;
        m->gmrfb.gmr = w[1]; m->gmrfb.offset = w[2]; m->gmrfb.pitch = w[3]; m->gmrfb.format = w[4];
        m->gmrfb.set = true;
        model_log(m, id, w[1]);
        return 5;
    case SVGA_CMD_BLIT_GMRFB_TO_SCREEN: {                /* mesa:svga_reg.h SVGAFifoCmdBlitGMRFBToScreen */
        if (!(m->fifo_caps & (SVGA_FIFO_CAP_SCREEN_OBJECT | SVGA_FIFO_CAP_SCREEN_OBJECT_2)) || m->no_screen_objects)
            return 0;
        if (avail < 8) return -1;
        int32_t sx = (int32_t)w[1], sy = (int32_t)w[2], l = (int32_t)w[3], t = (int32_t)w[4];
        int32_t r = (int32_t)w[5], btm = (int32_t)w[6];
        uint32_t screen = w[7];
        uint32_t bpp = m->regs[SVGA_REG_BITS_PER_PIXEL], Bpp = (bpp + 7) / 8;
        uint32_t sw = m->regs[SVGA_REG_WIDTH], sh = m->regs[SVGA_REG_HEIGHT];
        uint32_t spitch = m->regs[SVGA_REG_PITCHLOCK] ? m->regs[SVGA_REG_PITCHLOCK] : sw * Bpp;
        model_log(m, id, screen);
        /* Only screen 0 exists (the legacy mode); the GMRFB must be defined
         * and have the screen's bits per pixel (the device's own check). */
        if (screen != 0 || !m->gmrfb.set || (m->gmrfb.format & 0xffu) != bpp) { m->blit_rejects++; return 8; }
        /* Clip to the screen (the device clips; nothing to do when empty). */
        int32_t cl = l < 0 ? 0 : l, ct = t < 0 ? 0 : t;
        int32_t cr = r > (int32_t)sw ? (int32_t)sw : r, cb = btm > (int32_t)sh ? (int32_t)sh : btm;
        if (cr <= cl || cb <= ct) return 8;
        int32_t srcx = sx + (cl - l), srcy = sy + (ct - t);
        if (srcx < 0 || srcy < 0) { m->blit_rejects++; return 8; }
        for (int32_t y = ct; y < cb; y++)
            for (uint32_t x = 0; x < (uint32_t)(cr - cl) * Bpp; x++) {
                uint64_t so = (uint64_t)m->gmrfb.offset + (uint64_t)(srcy + (y - ct)) * m->gmrfb.pitch +
                              (uint64_t)srcx * Bpp + x;
                const uint8_t *src = model_guest_byte(m, m->gmrfb.gmr, so);
                uint64_t dof = (uint64_t)m->regs[SVGA_REG_FB_OFFSET] + (uint64_t)y * spitch + (uint64_t)cl * Bpp + x;
                if (!src || dof >= m->vram_bytes) { m->blit_rejects++; return 8; }
                m->vram[dof] = *src;
            }
        m->blits++;
        m->blit_pixels += (uint32_t)((cr - cl) * (cb - ct));
        return 8;
    }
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
            if (!model_3d(m, id, w + 2, bytes)) { fprintf(stderr, "model: 3D command %u rejected\n", id); return 0; }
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
    case SVGA_REG_DEPTH: case SVGA_REG_BITS_PER_PIXEL: case SVGA_REG_BYTES_PER_LINE: case SVGA_REG_FB_OFFSET:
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
    case SVGA_REG_BYTES_PER_LINE:   /* mesa:svga_reg.h: PITCHLOCK when set, else the mode's packed pitch */
        return m->regs[SVGA_REG_PITCHLOCK] ? m->regs[SVGA_REG_PITCHLOCK]
                                           : m->regs[SVGA_REG_WIDTH] * ((m->regs[SVGA_REG_BITS_PER_PIXEL] + 7) / 8);
    case SVGA_REG_DEPTH:
        return m->regs[SVGA_REG_BITS_PER_PIXEL] == 32 ? 24 : m->regs[SVGA_REG_BITS_PER_PIXEL];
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
    case SVGA_REG_MEM_REGS: case SVGA_REG_CAP2: case SVGA_REG_DEPTH: case SVGA_REG_BYTES_PER_LINE:
    case SVGA_REG_FB_OFFSET:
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
    m->gmr = calloc(MODEL_GMRS, sizeof(*m->gmr));
    m->mob = calloc(MODEL_MOBS, sizeof(*m->mob));
    m->vram = calloc(1, m->vram_bytes);
    m->regs[SVGA_REG_ID] = SVGA_ID_2;
    m->regs[SVGA_REG_ENABLE] = SVGA_REG_ENABLE_ENABLE;
    m->regs[SVGA_REG_WIDTH] = 1024; m->regs[SVGA_REG_HEIGHT] = 768;
    m->regs[SVGA_REG_BITS_PER_PIXEL] = 32; m->regs[SVGA_REG_FB_OFFSET] = 0;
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
    for (unsigned i = 0; m->gmr && i < MODEL_GMRS; i++) model_region_free(&m->gmr[i]);
    for (unsigned i = 0; m->mob && i < MODEL_MOBS; i++) model_region_free(&m->mob[i]);
    free(m->gmr); free(m->mob); free(m->vram);
    m->gmr = m->mob = NULL; m->vram = NULL;
    pthread_mutex_destroy(&m->lock);
}
#endif
