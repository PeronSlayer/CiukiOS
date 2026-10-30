#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <assert.h>
#include <ciuki/abi.h>
static unsigned waits,wakes,locks;
void wa_media_wait(void);
void CiukiMediaActive(uint32_t);
int mp_idle_native(uint32_t n,uintptr_t a,uintptr_t b)
{
    assert(a);
    if(n==CIUKI_SYS_WAIT_WORD){assert(!b);waits++;CiukiMediaActive(1);return -11;}
    assert(n==CIUKI_SYS_WAKE_WORD && b==0x7fffffffu);wakes++;return 0;
}
void mci_lock(void){locks++;}void mci_unlock(void){locks--;}
void CiukiAudioLock(void){locks++;}void CiukiAudioUnlock(void){locks--;}
int main(void)
{
    setbuf(stdout,NULL);
    wa_media_wait();assert(!waits);
    CiukiMediaActive(0);assert(!locks);
    wa_media_wait();assert(waits==1 && wakes==2);
    wa_media_wait();assert(waits==1);puts("PASS idle blocks on WAIT_WORD; active wake cannot be lost");
}
