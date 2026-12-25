/* fx-ndis round 34: call 109, copied CM inventory/Resources queries and
 * administrator-authorized forced/automatic boot settings.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "installed.h"
#include "isa_kernel.h"
#include "../fs/sysvc.h"
#include <ciuki/kernel.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
int32_t ndis_isa_syscall(uint32_t address,uint32_t bytes)
{
    struct process *p=proc_current();
    if(!p) return -EFAULT;
    if(bytes!=sizeof(struct ciuki_isa_device) && bytes!=sizeof(struct ciuki_isa_resources)) return -EINVAL;
    if(address>UINT32_MAX-bytes || !ua_range(p->memory,address,bytes,PROT_READ|PROT_WRITE)) return -EFAULT;
    if(bytes==sizeof(struct ciuki_isa_resources)) {
        struct ciuki_isa_resources r;
        int e=copy_from_user(&r,address,sizeof(r));if(e) return e;
        if(r.version!=CIUKI_ISA_RESOURCES_VERSION || r.size!=sizeof(r)) return -EINVAL;
        if((r.action==CIUKI_ISA_RES_SAVE || r.action==CIUKI_ISA_RES_AUTOMATIC) && !sysvc_admin(p->subject)) return -EPERM;
        e=ndis_isa_resources(&r);
        int copied=copy_to_user(address,&r,sizeof(r));return e?e:copied;
    }
    struct ciuki_isa_device row;
    int e=copy_from_user(&row,address,sizeof(row));if(e) return e;
    if(row.version!=CIUKI_ISA_DEVICE_VERSION || row.size!=sizeof(row)) return -EINVAL;
    e=ndis_installed_isa_query(&row);
    return e?e:copy_to_user(address,&row,sizeof(row));
}
