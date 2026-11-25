/* Private bus/CPU boundary for separately compiled production Crystal units. */
#ifndef CIUKI_CRYSTAL_HOST_SHIM
#define CIUKI_CRYSTAL_HOST_SHIM
#include <stdint.h>
#include <stddef.h>
#define CIUKI_CPU_H
void *crystal_host_p2v(uint32_t);
#define P2V(p) crystal_host_p2v(p)
static inline uint32_t irq_save(void) {return 0;}
static inline void irq_restore(uint32_t f) {(void)f;}
#endif
