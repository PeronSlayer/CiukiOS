/* Authored DPMI boundary declarations, no emulated checker implementation. */
#ifndef CIUKI_RESCUE_MOCK_DOS_H
#define CIUKI_RESCUE_MOCK_DOS_H
#include <stdint.h>
#define FP_SEG(p) ((unsigned)0x77)
#define FP_OFF(p) ((uintptr_t)(p))
void movedata(unsigned,uintptr_t,unsigned,uintptr_t,unsigned);
#endif
