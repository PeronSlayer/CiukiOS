#ifndef ISO_PCI_MODEL_H
#define ISO_PCI_MODEL_H
#include <stdint.h>
uint32_t iso_pci_read(uint16_t,unsigned);
void iso_pci_write(uint16_t,uint32_t,unsigned);
void *iso_route_memory(uint32_t);
uint32_t iso_route_irq_save(void);
void iso_route_irq_restore(uint32_t);
#endif
