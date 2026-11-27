/* Frozen-runtime handoff: literal Pascal push order and export facts.
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/ui/runtime_adapter.h"
#include <assert.h>
int main(void) {
    struct w16_export e;
    assert(w16ui_runtime_export("USER",111,0,&e));
    assert(e.ordinal==111 && e.kind==W16_EXPORT_STUB && e.convention==W16_CC_PASCAL);
    assert(e.arg_bytes==10 && e.returns==W16_RET_LONG && e.implementation==(void *)w16ui_runtime_invoke);
    assert(w16ui_runtime_export("USER",0,"MessageBox",&e) && e.arg_bytes==12 && e.returns==W16_RET_WORD);
    assert(w16ui_runtime_export("USER",420,0,&e) && e.convention==W16_CC_CDECL && e.arg_bytes==8);
    assert(!w16ui_runtime_export("USER",65535,0,&e));
    struct w16ui_message m={0x123,0x111,0x456,0x89abcdef};
    struct w16_callback_frame frame;
    assert(w16ui_runtime_callback(&m,0x00870020,W16_CB_WNDPROC,&frame));
    assert(frame.count==5 && frame.returns==W16_RET_LONG && frame.target==0x00870020);
    assert(frame.words[0]==0x123 && frame.words[1]==0x111 && frame.words[2]==0x456 && frame.words[3]==0x89ab && frame.words[4]==0xcdef);
    assert(w16ui_runtime_callback(&m,0x00870020,W16_CB_TIMERPROC,&frame) && frame.returns==W16_RET_VOID);
    assert(!w16ui_runtime_callback(&m,0x00870020,W16_CB_LIBENTRY,&frame));
    return 0;
}
