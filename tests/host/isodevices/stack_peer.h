/* The peer sees Ethernet frames only at the modelled physical wire. */
#ifndef ISO_STACK_PEER_H
#define ISO_STACK_PEER_H
#include <stdint.h>
#include <stdbool.h>
void iso_peer_tx(const uint8_t *,unsigned);
unsigned iso_peer_rx(uint8_t *);
void iso_stack_begin(void);
void iso_stack_barrier(void);
void iso_stack_finish(void);
void iso_stack_tick(unsigned);
uint32_t iso_stack_address(void);
void iso_stack_expire(void);
unsigned iso_peer_discovers(void);
unsigned iso_peer_requests(void);
#endif
