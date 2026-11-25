/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: host-OS helpers of the client-mapping test
 * (gallium_map_host.c). Pages are 4 KiB; arena pages count from 0. */
#ifndef GALLIUM_MAP_HOST_H
#define GALLIUM_MAP_HOST_H
unsigned char *hm_arena(unsigned pages);
void hm_arena_close(void);
unsigned char *hm_reserve(unsigned pages);               /* PROT_NONE address range */
int hm_map(unsigned char *va, unsigned arena_page, int writable);
int hm_absent(unsigned char *va, unsigned pages);        /* the pages fault again */
void hm_release(unsigned char *va, unsigned pages);
/* handler(address): 0 when the fault was resolved, else the test's (or fatal). */
int hm_fault_handler(int (*handler)(void *address));
#endif
