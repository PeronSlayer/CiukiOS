/* fx-filesops: the real native undo guard, rather than its host atomic fallback.
 * SPDX-License-Identifier: MIT */
#include "replay_base.h"
#include "fake_vfs.h"
#include "../../../apps/files/operations.h"
#include "../../../apps/files/transfer_ui.h"
#include "../../../sdk/win32/include/w32/server.h"
#include <assert.h>
#include <errno.h>
#include <string.h>
static unsigned calls;
static uint32_t transport_error,reply_error;
static uint32_t exchange(const void *input,uint32_t n,void *output,uint32_t cap,uint32_t *used)
{
    const struct w32r_request *in=input;
    if(in->op!=W32R_PROFILE_ACQUIRE && in->op!=W32R_PROFILE_RELEASE)return 2;
    assert(n==sizeof(*in)+2 && cap==sizeof(struct w32r_reply));
    assert(in->op==W32R_PROFILE_ACQUIRE || in->op==W32R_PROFILE_RELEASE);
    calls++;
    if(transport_error)return transport_error;
    *(struct w32r_reply *)output=(struct w32r_reply){.version=W32R_VERSION,.error=reply_error};
    *used=sizeof(struct w32r_reply);return 0;
}
int main(int argc,char **argv)
{
    (void)argv;
    fake_reset();fake_create("/system",FM_DIR);fake_create("/system/settings",FM_DIR);
    fake_create("/work",FM_DIR);fake_file("/work/old.txt",3,1);
    struct fm_model m;fm_init(&m,&fake_vfs);assert(!fm_navigate(&m,"/work"));
    assert(fm_select_name(&m,"old.txt",0)>=0);fm_registry_exchange=exchange;
    if(argc>1) {
        transport_error=5;
        assert(fm_rename_undo(&m,m.active,"bad?.bin")==-EINVAL && !calls);
        assert(!fm_rename_undo(&m,m.active,"old.txt") && !calls);
        fm_destroy(&m);fm_registry_exchange=NULL;fake_reset();fake_assert_clean();
        puts("PASS fx-filesops validation before undo guard: invalid name and unchanged name perform no IPC");return 0;
    }
    const uint32_t errors[]={5,8,1062,19,32,112,87,206,183,4};
    const int expected[]={-EACCES,-ENOMEM,-EPIPE,-EROFS,-EBUSY,-ENOSPC,-EINVAL,-ENAMETOOLONG,-EBUSY,-EMFILE};
    for(unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++) {
        transport_error=errors[i];unsigned before=calls;
        assert(fm_rename_undo(&m,m.active,"new.txt")==expected[i]);
        assert(calls==before+1 && fake_lookup("/work/old.txt")>=0 && fake_lookup("/work/new.txt")<0);
        assert(!strstr(fm_error_reason(expected[i]),"I/O error"));
    }
    transport_error=0;reply_error=5;
    assert(fm_rename_undo(&m,m.active,"new.txt")==-EACCES);
    reply_error=170;assert(fm_rename_undo(&m,m.active,"new.txt")==-EBUSY);
    reply_error=0;assert(!fm_rename_undo(&m,m.active,"new.txt"));
    assert(fake_lookup("/work/new.txt")>=0 && fake_lookup(FM_UNDO_FILE)>=0);
    fm_destroy(&m);fm_registry_exchange=NULL;fake_reset();fake_assert_clean();
    puts("PASS fx-filesops native undo guard: access denied is EACCES, memory/service/busy causes retained, no rename on failure, successful journal publication");
    return 0;
}
