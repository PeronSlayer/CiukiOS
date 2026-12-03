/* Copied call-109 records: version/range validation, copy failures and
 * administrator checks before either boot-setting mutation.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "src/kernel/ndis/isa_syscall.c"
static struct process process;
static struct ciuki_isa_device user_record;
static struct ciuki_isa_resources resource_record;
static bool admin_rights;static unsigned writes;
static bool present=true,accessible=true,read_fail,write_fail;
static unsigned queries;
struct process *proc_current(void) { return present?&process:NULL; }
bool ua_range(const struct uaddr *m,uint32_t a,uint32_t n,uint32_t flags)
{ (void)m;return accessible && a==0x10000 && (n==sizeof(user_record) || n==sizeof(resource_record)) && flags==(PROT_READ|PROT_WRITE); }
int copy_from_user(void *out,uint32_t address,uint32_t bytes)
{ assert(address==0x10000);if(read_fail) return -EFAULT;memcpy(out,bytes==sizeof(user_record)?(void *)&user_record:(void *)&resource_record,bytes);return 0; }
int copy_to_user(uint32_t address,const void *in,uint32_t bytes)
{ assert(address==0x10000);if(write_fail) return -EFAULT;memcpy(bytes==sizeof(user_record)?(void *)&user_record:(void *)&resource_record,in,bytes);return 0; }
int ndis_installed_isa_query(struct ciuki_isa_device *r)
{ queries++;assert(r->index==3);memset(r,0,sizeof(*r));r->version=1;r->size=sizeof(*r);r->index=3;r->total=8;r->problem=12;return 0; }
bool sysvc_admin(const struct security_subject *s) { (void)s;return admin_rights; }
int ndis_isa_resources(struct ciuki_isa_resources *r)
{ writes++;assert(r->action==CIUKI_ISA_RES_SAVE || r->action==CIUKI_ISA_RES_AUTOMATIC ||
                  r->action==CIUKI_ISA_RES_STATE || r->action==CIUKI_ISA_RES_CURRENT);return 0; }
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
    write_fail=false;
    resource_record=(struct ciuki_isa_resources){.version=1,.size=sizeof(resource_record),.action=CIUKI_ISA_RES_SAVE};
    assert(ndis_isa_syscall(0x10000,sizeof(resource_record))==-EPERM && !writes);
    admin_rights=true;assert(!ndis_isa_syscall(0x10000,sizeof(resource_record)) && writes==1);
    admin_rights=false;resource_record.action=CIUKI_ISA_RES_AUTOMATIC;
    assert(ndis_isa_syscall(0x10000,sizeof(resource_record))==-EPERM && writes==1);
    admin_rights=true;assert(!ndis_isa_syscall(0x10000,sizeof(resource_record)) && writes==2);
    read_fail=true;assert(ndis_isa_syscall(0x10000,sizeof(resource_record))==-EFAULT && writes==2);read_fail=false;
    resource_record.version++;assert(ndis_isa_syscall(0x10000,sizeof(resource_record))==-EINVAL && writes==2);resource_record.version--;
    admin_rights=false;resource_record.action=CIUKI_ISA_RES_STATE;
    assert(!ndis_isa_syscall(0x10000,sizeof(resource_record)) && writes==3);
    resource_record.action=CIUKI_ISA_RES_CURRENT;
    assert(!ndis_isa_syscall(0x10000,sizeof(resource_record)) && writes==4 && !admin_rights);
    puts("PASS round 34 call 109 copied ISA inventory, version/size/range checks and copy failures");
    return 0;
}
