/* Native register-service boundary. Linux socket operations may sleep:
 * docs/design/ndis-fullmac-host.md, protected Card Services continuation.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "vxd_provider.h"
#include "userhost.h"
#include <ciuki/cpu.h>
#include <ciuki/task.h>
int ndis_vxd_provider_native_call(struct ndis_user_host *h,const struct ndis_vxd_provider *p,
                                  uint16_t device,uint16_t service,struct trap_frame *frame)
{
    if(!h || !p || !frame || !g_current || g_current->ndis_user_host!=h || !g_current->user ||
       g_current->state!=T_RUNNING || (read_eflags()&0x200u) || h->syscall_active ||
       !ndis_host_live(h) || p->generation!=h->generation) return 0;
    const uint32_t generation=h->generation;
    struct trap_frame next=*frame;
    /* A timer can fence the host while the socket mutex sleeps, but must
     * not kill this task and abandon its owned locks/kernel stack. */
    h->syscall_active=true;
    const bool may_sleep=device==0x97c && service==1;
    if(may_sleep) sti();
    const int result=ndis_vxd_provider_call(p,device,service,&next);
    if(may_sleep) cli();
    h->syscall_active=false;
    if(!result || h->generation!=generation || !ndis_host_live(h)) return 0;
    *frame=next;return 1;
}
