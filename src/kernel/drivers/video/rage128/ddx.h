/* Private display glue. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_R128_DDX_H
#define CIUKI_R128_DDX_H
#include "rage128.h"
#include "../../../../../third_party/xf86-video-r128-6.12.1/ciuki/r128_port.h"
#define R128_ARENA_BYTES (256u*1024u)
struct r128_arena { uint8_t *bytes; bool ready; uint32_t in_use,peak,refused,backings,releases; };
void *r128_arena_alloc(struct r128_arena *,size_t);
void r128_arena_free(struct r128_arena *,void *);
int r128_arena_reserve(struct r128_arena *);
void r128_arena_trim(struct r128_arena *);
int r128_ddx_start(struct r128_engine *,const struct xddx_pci *,const struct xddx_services *,const struct fb_device *,struct r128_io);
void r128_ddx_close(void);
bool r128_ddx_leased(void);
int r128_ddx_mode(const struct xddx_pci *,const struct xddx_services *,unsigned,unsigned,unsigned,unsigned);
int r128_ddx_mode_end(void);
/* fx-e500cursor round 2: the next port opened (start or mode) runs with
 * Option "SWcursor" (r128_driver.c OPTION_SW_CURSOR) while set; and the
 * port's own record (zeroed without a port), for the glue's cursor check. */
void r128_ddx_software_cursor(bool);
void r128_ddx_info(struct r128_port_info *);
#endif

int r128_ddx_resident_rows(struct r128_engine *,uint32_t first,uint32_t end);
