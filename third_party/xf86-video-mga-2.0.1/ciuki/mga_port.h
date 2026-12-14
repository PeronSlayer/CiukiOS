/* Private kernel boundary; SPDX-License-Identifier: MIT */
#ifndef CIUKI_MGA_PORT_H
#define CIUKI_MGA_PORT_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"
int mga_port_mode_valid(uint16_t,const struct xddx_layout *,const struct xddx_mode *,unsigned);
int mga_port_open(const struct xddx_pci *,const struct xddx_services *,const struct xddx_option *,unsigned,struct xddx **);
/* Failed destruction retains the instance for retry; only success frees it. */
int mga_port_destroy(struct xddx *);
int mga_port_enter(struct xddx *,const struct xddx_layout *,const struct xddx_mode *);
int mga_port_leave(struct xddx *);
int mga_port_close(struct xddx *);
/* Platform serialized, idle and cursor hidden; rebind cached pointers only. */
int mga_port_rebind(struct xddx *,void *registers,void *framebuffer,void *vga);
int mga_port_sync(struct xddx *);
const char *mga_port_fault(const struct xddx *);
struct mga_info {
    enum xddx_state state;
    unsigned width,height,bpp,depth,pitch_bytes,vram_kb;
    uint32_t cursor_offset,fb_offset,maccess;
    unsigned engine_timeouts,retrace_timeouts,config_writes,bios_bytes;
    bool accel,hw_cursor,edid;
};
void mga_port_info(const struct xddx *,struct mga_info *);
/* Called only after the platform proved primary/secondary/WARP DMA idle. */
int mga_port_restore(struct xddx *);
int mga_port_fill(struct xddx *,int,int,int,int,uint32_t);
int mga_port_copy(struct xddx *,int,int,int,int,int,int);
int mga_port_pattern(struct xddx *,int,int,int,int,const uint8_t [8],uint32_t,uint32_t);
int mga_port_expand(struct xddx *,int,int,int,int,const uint8_t *,unsigned,uint32_t,uint32_t);
int mga_port_image(struct xddx *,int,int,int,int,const void *,unsigned,int);
int mga_port_cursor_image(struct xddx *,const uint8_t [512],const uint8_t [512]);
int mga_port_cursor_colors(struct xddx *,uint32_t,uint32_t);
int mga_port_cursor_move(struct xddx *,int,int);
int mga_port_cursor_show(struct xddx *,bool);
int mga_port_dpms(struct xddx *,int);
int mga_port_blank(struct xddx *,bool);
int mga_port_palette(struct xddx *,unsigned,unsigned,const uint8_t *);
/* Serialized indexed lease, only the temporary register aperture is mapped. */
int mga_port_palette_mapped(struct xddx *,void *,unsigned,unsigned,const uint8_t *);
#endif

int mga_port_resident_rows(struct xddx *,unsigned);
int mga_port_adjust_frame(struct xddx *,unsigned);
int mga_port_wait_vblank(struct xddx *);
