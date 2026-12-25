/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: the seam between the halves of the client-mapping
 * end-to-end host test (gallium_map_test.c, the user process;
 * gallium_map_kernel.c, the kernel), beside gallium_libdrm_test.h's. */
#ifndef GALLIUM_MAP_TEST_H
#define GALLIUM_MAP_TEST_H
#include <stdint.h>
struct kernel_map_counters {
    unsigned refaults, refusals, revoked_pages, presents;
    unsigned records, maps, unmaps, revokes, slots, set_caching, runs_live, vmaps_live;
    unsigned vram_maps;                /* round 6: VRAM frames mapped through the BAR window (D2 amended) */
};
/* A refused page fault (or any other SIGSEGV) siglongjmps to env (a
 * sigjmp_buf *) while armed; NULL disarms. */
void kernel_arm(void *env);
void kernel_map_counters(struct kernel_map_counters *);
/* LINUXDRM_CACHING_* of the mapping's first page, -1 when not a mapping. */
int kernel_map_caching(const void *address);
uint32_t kernel_map_phys(const void *address);
const uint32_t *kernel_fb(void);   /* 256 x 64 pixels */
void kernel_process_exit(void);
/* fx-gpuhist round 24: the next OPEN is a window drawable's (drm_dispatch
 * outside the present lease, core/display_drawable.c) and its
 * PRESENT_WINDOW is placed as the desktop does: the window's client area at
 * 100,50 of a 1024x768 XRGB8888 screen, two visible boxes (100,50)-(180,170)
 * and (180,50)-(260,110). kernel_screen: that screen. kernel_repaint: the
 * desktop's exposure repaint of the window (R3D_WINDOW_REPAINT). */
void kernel_window(int on);
const uint32_t *kernel_screen(void);
int kernel_repaint(void);
unsigned kernel_window_copies(void);
/* fx-gpuhist round 25 (lead decision 2): the screen cleared to 0, and the
 * layer's count of object references held (linuxdrm_stats.bo_holds_ciuki:
 * the adapter's window frame). */
void kernel_screen_clear(void);
unsigned kernel_frame_holds(void);
#endif
