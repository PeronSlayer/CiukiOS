#define CIUKI_CPU_H
#include "pci_model.h"
#define irq_save iso_route_irq_save
#define irq_restore iso_route_irq_restore
#define P2V(p) iso_route_memory(p)
static uint8_t inb(uint16_t p) {return iso_pci_read(p,1);}
static uint32_t inl(uint16_t p) {return iso_pci_read(p,4);}
static void outb(uint16_t p,uint8_t v) {iso_pci_write(p,v,1);}
static void outl(uint16_t p,uint32_t v) {iso_pci_write(p,v,4);}
#include "../../../src/kernel/core/pci_irq.c"
