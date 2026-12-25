/* Compile the unchanged production handoff with only privileged CPU seams. */
#define CIUKI_CPU_H
#include <stdint.h>
uint32_t iso_net_irq_save(void);
void iso_net_irq_restore(uint32_t);
uint64_t iso_net_tsc(void);
#define irq_save iso_net_irq_save
#define irq_restore iso_net_irq_restore
#define read_tsc_serialized iso_net_tsc
#include "../../../src/kernel/net/lwip_handoff.c"
