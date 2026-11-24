/* fx-instacc round 4 (finding 1): the restart engine's rw_fs.check bound to
 * the kernel's resolved access decision (call 101 CIUKI_SECURITY_PATH_CHECK,
 * abi.h; docs/validation/fx-instacc.md "Finding 1"). The REGISTRY service
 * changes files as SYSTEM; every path of a WININIT line or a RunOnce image is
 * evaluated by the kernel as the initiating account, on the object the
 * kernel itself resolves (8.3 aliases, case, layout views).
 * SPDX-License-Identifier: MIT */
#include "restart_work.h"
#include "../accounts/kernel_sys.h"
#include <ciuki/abi.h>
#include <errno.h>
#include <string.h>
_Static_assert(RW_ACCESS_READ==CIUKI_PATH_ACCESS_READ&&RW_ACCESS_EXEC==CIUKI_PATH_ACCESS_EXEC&&
               RW_ACCESS_TRAVERSE==CIUKI_PATH_ACCESS_TRAVERSE&&RW_ACCESS_WRITE==CIUKI_PATH_ACCESS_WRITE&&
               RW_ACCESS_ADD==CIUKI_PATH_ACCESS_ADD&&RW_ACCESS_REMOVE==CIUKI_PATH_ACCESS_REMOVE&&
               RW_ACCESS_RENAME==CIUKI_PATH_ACCESS_RENAME,"access bits");
_Static_assert(RW_UID_NONE==CIUKI_UID_INVALID,"no profile");
_Static_assert(RW_CHECK_MISSING==CIUKI_SECURITY_PATH_CHECK_MISSING&&RW_CHECK_PIN==CIUKI_SECURITY_PATH_CHECK_PIN&&
               RW_CHECK_PIN_PARENT==CIUKI_SECURITY_PATH_CHECK_PIN_PARENT,"check flags");
_Static_assert(RW_STATE_OBJECT_PINNED==CIUKI_PATH_STATE_OBJECT_PINNED&&RW_STATE_PARENT_PINNED==CIUKI_PATH_STATE_PARENT_PINNED&&
               RW_STATE_OBJECT_TOUCHED==CIUKI_PATH_STATE_OBJECT_TOUCHED&&RW_STATE_PARENT_TOUCHED==CIUKI_PATH_STATE_PARENT_TOUCHED,"state bits");
_Static_assert(RW_PHYSICAL==sizeof(((struct ciuki_security_path_check *)0)->physical),"physical path");
int rw_kernel_check(void *context,const char *path,const struct rb_identity *as,unsigned access,unsigned parent_access,
                    unsigned flags,struct rw_check *out)
{
    (void)context;
    if(!path||!as||!out||!as->group_count||as->group_count>CIUKI_SECURITY_GROUP_MAX)return -EINVAL;
    struct ciuki_security_path_check in,result;memset(&in,0,sizeof(in));memset(&result,0,sizeof(result));
    size_t n=strlen(path);if(!n||n>=sizeof(in.path))return -ENAMETOOLONG;
    in.version=CIUKI_SECURITY_PATH_CHECK_VERSION;in.size=sizeof(in);in.access=access;in.parent_access=parent_access;
    in.uid=as->uid;in.group_count=as->group_count;memcpy(in.groups,as->groups,sizeof(uint32_t)*as->group_count);
    in.flags=flags&(RW_CHECK_MISSING|RW_CHECK_PIN|RW_CHECK_PIN_PARENT);memcpy(in.path,path,n+1);
    struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_PATH_CHECK};
    int e=acct_sys_security(&a,&in,sizeof(in),&result,sizeof(result));
    if(e)return e;
    if(result.kind>CIUKI_PATH_KIND_DIRECTORY||result.result>0)return -EIO;
    if(!memchr(result.physical,0,sizeof(result.physical)))return -EIO;
    out->kind=(int)result.kind;out->result=result.result;out->profile_uid=result.profile_uid;
    memcpy(out->object,result.object,32);memcpy(out->parent,result.parent,32);
    /* fx-instacc round 5: state (D2) and the physical path walked (D1) */
    out->state=result.state;memcpy(out->physical,result.physical,sizeof(out->physical));
    return 0;
}
/* fx-instacc round 5 (D2): call 101 CIUKI_SECURITY_PATH_PINS. */
int rw_kernel_pins(void *context,unsigned action,unsigned *count)
{
    (void)context;
    if(!count||(action!=CIUKI_SECURITY_PATH_PINS_BEGIN&&action!=CIUKI_SECURITY_PATH_PINS_COMMIT))return -EINVAL;
    struct ciuki_security_path_pins in={CIUKI_SECURITY_PATH_PINS_VERSION,sizeof(in),action,0},result;memset(&result,0,sizeof(result));
    struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_PATH_PINS};
    int e=acct_sys_security(&a,&in,sizeof(in),&result,sizeof(result));
    if(e)return e;
    *count=result.count;return 0;
}
