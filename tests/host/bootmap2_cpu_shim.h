/* Compile cold driver code without issuing CPU/port instructions on the host. */
#include "audio/crystal_shim.h"
#include <stdbool.h>
extern bool g_cpu_tsc;
uint64_t read_tsc_serialized(void);
uint32_t read_eflags(void);
uint8_t inb(uint16_t);
uint16_t inw(uint16_t);
uint32_t inl(uint16_t);
void outb(uint16_t,uint8_t);
void outw(uint16_t,uint16_t);
void outl(uint16_t,uint32_t);
uint8_t cpu_inb(uint16_t);
uint16_t cpu_inw(uint16_t);
uint32_t cpu_inl(uint16_t);
void cpu_outb(uint16_t,uint8_t);
void cpu_outw(uint16_t,uint16_t);
void cpu_outl(uint16_t,uint32_t);

void cpuid(uint32_t,uint32_t *,uint32_t *,uint32_t *,uint32_t *);
