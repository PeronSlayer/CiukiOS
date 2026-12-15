/* Private one-way, resident-only diagnostic transport. No SDK export.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef W32_OBSERVATION_H
#define W32_OBSERVATION_H
/* kind=0 retains the module observation convention; DIAG_TRACE selects the
 * closed set of scalar heap boundaries. Neither route copies a response back. */
#if defined(W32_HOST_MODEL) || defined(W32_KERNEL_MODEL)
extern void w32_model_observe_resident(void *,uint32_t,uint32_t) __attribute__((weak));
#endif
static inline void w32_observe_resident(void *record,uint32_t size,uint32_t kind){
#if defined(W32_HOST_MODEL) || defined(W32_KERNEL_MODEL)
    /* H0 bridge only; native kernel frames test the actual trap contract. */
    if(w32_model_observe_resident)w32_model_observe_resident(record,size,kind);
    else w32_ciuki_call(record,size);
#else
    int32_t ignored;
    __asm__ volatile("pushl %%ebp; xorl %%ebp,%%ebp; int $0x80; popl %%ebp"
                     : "=a"(ignored)
                     : "a"(CIUKI_SYS_W32), "b"(record), "c"(size), "d"(W32_DIAGNOSTIC), "S"(kind), "D"(0)
                     : "memory", "cc");
    (void)ignored;
#endif
}
#endif
