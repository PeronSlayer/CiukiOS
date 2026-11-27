/* Dedicated native Media Player broker opt-in. Ordinary WinMM clients leave
 * this gate open. WAIT_WORD atomically checks the value before sleeping;
 * an active command cannot lose its wake to the worker's wait.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "audio.h"
#include "mci.h"
#include <ciuki/abi.h>
extern void mci_lock(void);
extern void mci_unlock(void);
static uint32_t active=1;
static int native(uint32_t n,uintptr_t a,uintptr_t b)
{
#ifdef W32_HOST_MODEL
    extern int mp_idle_native(uint32_t,uintptr_t,uintptr_t);
    return mp_idle_native(n,a,b);
#else
    int r;__asm__ volatile("int $0x80":"=a"(r):"a"(n),"b"(a),"c"(b),"d"(0),"S"(0):"memory","cc");return r;
#endif
}
void wa_media_wait(void)
{
    while(!__atomic_load_n(&active,__ATOMIC_ACQUIRE))
        native(CIUKI_SYS_WAIT_WORD,(uintptr_t)&active,0);
}
void W32API CiukiMediaActive(uint32_t value)
{
    __atomic_store_n(&active,!!value,__ATOMIC_RELEASE);
    native(CIUKI_SYS_WAKE_WORD,(uintptr_t)&active,0x7fffffffu);
    if(!value){
        /* Finish work already inside a service pass before replying idle. */
        mci_lock();mci_unlock();CiukiAudioLock();CiukiAudioUnlock();
    }
}
