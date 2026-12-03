/* CiukiOS host harness: Intel740 vendor-driver command capture (fx-i740). */
#ifndef I740_CAPTURE_H
#define I740_CAPTURE_H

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

/* ddraw.c: DirectDraw emulation and the recording GFXDD32 replacement */
void *ddraw_resolve(const char *dll, const char *name);
void *gfxdd32_resolve(const char *dll, const char *name);
void ddraw_reset_log(void);
void ddraw_dump_agp_blocks(void);
void ddraw_dump_agp_words(const char *path);

/* Fake bus addresses.  The i740 executes instructions and samples textures
 * from AGP memory and renders into its local memory; the harness gives each
 * a distinct, recognisable range so the decoder can classify every address
 * field the driver emits. */
#define FAKE_LOCAL_BASE 0x00000000u   /* local-memory offsets (frame buffer) */
#define FAKE_LOCAL_SIZE (8u << 20)
#define FAKE_AGP_BASE   0x40000000u   /* AGP aperture (DMA buffers, textures) */
#define FAKE_AGP_SIZE   (16u << 20)
#define FAKE_FENCE_PHYS 0x7ff00000u   /* hardware-written status page */

uint8_t *fake_local_mem(void);         /* host view of local memory */
uint8_t *fake_agp_mem(void);           /* host view of the AGP aperture */
uint32_t fake_agp_phys(const void *p); /* host pointer -> fake AGP address */

/* capture.c */
int capture_width(void);
int capture_height(void);
int capture_pixel_format(void);
int capture_describe_pixel_format(void *dc, int i, uint32_t n, void *pfd);
void capture_note(const char *kind, const char *text);
/* A submitted DMA chain: every buffer the driver handed back, in order. */
void capture_record_buffer(uint32_t phys, const uint32_t *words, uint32_t count);
void capture_record_fifo(uint32_t w0, uint32_t w1);

#endif
