/* Private WINMEM32 object/alias ledger. SDK Appendix E API, no guest pointers.
 * SPDX-License-Identifier: MIT */
#ifndef W16_HOST_WINMEM_H
#define W16_HOST_WINMEM_H
#include "../rt/mixed16.h"
struct w16_winmem {
    struct w16_selector_manager *selectors;
    uintptr_t (*resolve)(void *,const char *,const char *);
    void *cookie;
    struct {uint32_t base,size,maximum;uint16_t selector;} objects[W16_LDT_CAPACITY];
    struct {uint32_t offset,bytes;uint16_t selector,owner;uint8_t code;} aliases[W16_LDT_CAPACITY];
};
enum w16_winmem_operation {W16_MEM_VERSION,W16_MEM_ALLOC,W16_MEM_REALLOC,W16_MEM_FREE,
    W16_MEM_POINTER,W16_MEM_POINTER_FREE,W16_MEM_CODE,W16_MEM_CODE_FREE};
uint32_t w16_winmem_call(struct w16_winmem *,unsigned,const uint32_t *,uint32_t *);
void w16_winmem_destroy(struct w16_winmem *);
#endif
