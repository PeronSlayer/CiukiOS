/* Private Matrox DDX platform provider. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_MATROX_DDX_H
#define CIUKI_MATROX_DDX_H
#include "matrox.h"
#include "../../../../../third_party/xf86-video-mga-2.0.1/ciuki/mga_port.h"
int matrox_ddx_start(struct matrox_engine *,const struct fb_device *,const struct matrox_io *,
                     volatile uint8_t *registers,volatile uint8_t *cursor,uint32_t cursor_page,
                     const struct pci_func *,uint32_t vram_bytes);
int matrox_ddx_stop(struct matrox_engine *);
extern const struct display_mode_provider matrox_ddx_modes;
bool matrox_ddx_allowed(void);
#endif

int matrox_ddx_resident_rows(struct matrox_engine *,uint32_t first,uint32_t end);
