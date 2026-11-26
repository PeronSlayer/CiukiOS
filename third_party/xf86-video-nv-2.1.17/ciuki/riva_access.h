/* Mechanical volatile-lvalue access in generated upstream views. MIT. */
#ifndef CIUKI_RIVA_ACCESS_H
#define CIUKI_RIVA_ACCESS_H
#include "compiler.h"
#define RIVA_READ32(lvalue) MMIO_IN32((const void *)&(lvalue), 0)
#define RIVA_READ16(lvalue) MMIO_IN16((const void *)&(lvalue), 0)
#define RIVA_WRITE32(lvalue, value) MMIO_OUT32((void *)&(lvalue), 0, (value))
int ciuki_riva_fault(void);
void ciuki_riva_fail(const char *);
int ciuki_riva_vram_ok(unsigned);
int ciuki_riva_keep(void);
int ciuki_riva_attach_mode(void *scrn, void *mode);
int ciuki_riva_clock_ok(void *scrn);
int ciuki_riva_kept_restore(void *scrn);
void ciuki_riva_restore_done(void);
#endif
