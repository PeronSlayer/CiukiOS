/* CiukiOS host harness: Trident Blade vendor-ICD command capture
 * (fx-tridentxp round 2; layout of the fx-i740 harness). */
#ifndef TRIDENT_CAPTURE_H
#define TRIDENT_CAPTURE_H

#include <malloc.h>
#include <stdint.h>

#include "pe32.h"

#define malloc_usable_size_shim(p) malloc_usable_size(p)

/* pe32.c */
struct pe_image *pe_image_at(int i);
void *pe_make_trap(const char *dll, const char *name);

/* shims.c */
void *shim_resolve(const char *dll, const char *name, uint16_t ordinal);
void shim_set_verbose(int v);
void *shim_window_hook(int *id);

/* ddraw.c: DirectDraw emulation */
void *ddraw_resolve(const char *dll, const char *name);
void ddraw_dump_surfaces(void);
uint32_t ddraw_vram_offset(uint32_t linear);

/* Fake frame buffer: the Blade renders into and samples from its local
 * memory; the harness gives it a recognisable host block. */
#define FAKE_LOCAL_BASE 0x00000000u
#define FAKE_LOCAL_SIZE (16u << 20)
#define FAKE_AGP_BASE   0x40000000u
#define FAKE_AGP_SIZE   (4u << 20)

uint8_t *fake_local_mem(void);
uint8_t *fake_agp_mem(void);
uint32_t fake_agp_phys(const void *p);

/* capture.c */
int capture_width(void);
int capture_height(void);
int capture_pixel_format(void);
int capture_describe_pixel_format(void *dc, int i, uint32_t n, void *pfd);
void capture_note(const char *kind, const char *text);
int capture_escape(int code, int in_size, const void *in, int out_size, void *out);

#endif
