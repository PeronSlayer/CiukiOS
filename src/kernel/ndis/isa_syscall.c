/* fx-ndis round 34: call 109, a copied read-only CM inventory.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "installed.h"
#include <ciuki/kernel.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
int32_t ndis_isa_syscall(uint32_t address,uint32_t bytes)
{
    struct process *p=proc_current();
    if(!p) return -EFAULT;
    if(bytes!=sizeof(struct ciuki_isa_device)) return -EINVAL;
    if(address>UINT32_MAX-bytes || !ua_range(p->memory,address,bytes,PROT_READ|PROT_WRITE)) return -EFAULT;
    struct ciuki_isa_device row;
    int e=copy_from_user(&row,address,sizeof(row));if(e) return e;
    if(row.version!=CIUKI_ISA_DEVICE_VERSION || row.size!=sizeof(row)) return -EINVAL;
    e=ndis_installed_isa_query(&row);
    return e?e:copy_to_user(address,&row,sizeof(row));
}
