/* Copied call-109 record: size/version, full-range validation and no mutation.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "src/kernel/ndis/isa_syscall.c"
static struct process process;
static struct ciuki_isa_device user_record;
static bool present=true,accessible=true,read_fail,write_fail;
static unsigned queries;
struct process *proc_current(void) { return present?&process:NULL; }
bool ua_range(const struct uaddr *m,uint32_t a,uint32_t n,uint32_t flags)
{ (void)m;return accessible && a==0x10000 && n==sizeof(user_record) && flags==(PROT_READ|PROT_WRITE); }
int copy_from_user(void *out,uint32_t address,uint32_t bytes)
{ assert(address==0x10000 && bytes==sizeof(user_record));if(read_fail) return -EFAULT;memcpy(out,&user_record,bytes);return 0; }
int copy_to_user(uint32_t address,const void *in,uint32_t bytes)
{ assert(address==0x10000 && bytes==sizeof(user_record));if(write_fail) return -EFAULT;memcpy(&user_record,in,bytes);return 0; }
int ndis_installed_isa_query(struct ciuki_isa_device *r)
{ queries++;assert(r->index==3);memset(r,0,sizeof(*r));r->version=1;r->size=sizeof(*r);r->index=3;r->total=8;r->problem=12;return 0; }
int main(void)
{
    const uint32_t n=sizeof(user_record);
    user_record=(struct ciuki_isa_device){.version=1,.size=n,.index=3};
    present=false;assert(ndis_isa_syscall(0x10000,n)==-EFAULT);present=true;
    assert(ndis_isa_syscall(0x10000,n-1)==-EINVAL && !queries);
    assert(ndis_isa_syscall(UINT32_MAX-10,n)==-EFAULT && !queries);
    accessible=false;assert(ndis_isa_syscall(0x10000,n)==-EFAULT);accessible=true;
    user_record.version=2;assert(ndis_isa_syscall(0x10000,n)==-EINVAL && !queries);user_record.version=1;
    user_record.size=n-1;assert(ndis_isa_syscall(0x10000,n)==-EINVAL && !queries);user_record.size=n;
    read_fail=true;assert(ndis_isa_syscall(0x10000,n)==-EFAULT && !queries);read_fail=false;
    assert(!ndis_isa_syscall(0x10000,n) && queries==1 && user_record.total==8 && user_record.problem==12);
    write_fail=true;assert(ndis_isa_syscall(0x10000,n)==-EFAULT && queries==2);
    puts("PASS round 34 call 109 copied ISA inventory, version/size/range checks and copy failures");
    return 0;
}
