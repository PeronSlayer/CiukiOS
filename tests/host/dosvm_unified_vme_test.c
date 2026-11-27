/* Production unified critical-return branch and adapter; CPU execution is modeled.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../src/kernel/vm/dosvm_internal.h"
#include "../../src/kernel/vm/dos_unified.h"
static struct dosvm vm;
static struct dos_unified unified;
static uint8_t guest[0x10000];
static unsigned releases, completions, stops;
static bool check(void *arg, uint32_t at, size_t n, bool write)
{ (void)arg; (void)write; return at < sizeof(guest) && n <= sizeof(guest) - at; }
static void store(void *arg, uint32_t at, const void *data, size_t n)
{ assert(check(arg, at, n, true)); memcpy(guest + at, data, n); }
static void release(void *arg) { (void)arg; releases++; }
static enum dos_file_result complete(void *arg, unsigned reply, struct dfv2_call *call)
{ (void)arg; assert(reply == 1); completions++; call->ax = 0xBEEF; return DOS_FILE_DONE; }
int dosvm_stop(struct dosvm_key key, enum dosvm_reason reason)
{ assert(key.id == 1 && reason == DOSVM_FAULT); stops++; return 0; }
#include "vme_unified_return.inc"
int main(void)
{
    for (unsigned policy = 0; policy < 2; policy++) for (unsigned enabled = 0; enabled < 2; enabled++) {
        memset(&vm, 0, sizeof(vm)); memset(&unified, 0, sizeof(unified));
        releases = completions = stops = 0;
        vm.info.key.id = 1; vm.unified = &unified; vm.monitor.vme = policy != 0;
        vm.monitor.vif = enabled != 0;
        unified.memory = (struct dos_file_ops){.check=check, .write=store, .release=release};
        unified.backend.complete = complete;
        unified.layout.driver_seg = 0x200; unified.layout.call_off = 0x100;
        unified.layout.stack_off = 0x800; unified.layout.stack_bytes = 0x100;
        unified.pending = true;
        struct v86_frame original = {.tf={.cs=0x1234,.eip=0x5678,.eax=0xABCD1234,
            .user_ss=0x100,.user_esp=0x200,.eflags=V86_VM|V86_IF|2},.ds=0xABC};
        dosvm_context_save(&vm, &vm.unified_saved, &original);
        assert(!!(vm.unified_saved.tf.eflags & V86_VIF) == !!enabled);
        vm.unified_saved.tf.eflags |= V86_VIP; /* stale pending transport must not requeue work */
        vm.monitor.vif = !enabled;
        struct v86_frame callback = {.tf={.cs=DFV2_ROM_SEG,.eip=DFV2_CRITICAL+2,
            .user_ss=0x200,.user_esp=0x8FC,.eax=1,.eflags=V86_VM|V86_IF|2}};
        unsigned count = completions;
        assert(!unified_return(&vm, &callback) && !unified.pending);
        assert(completions == count + 1 && releases == completions && !stops);
        assert(!memcmp(&callback, &original, sizeof(callback)) && vm.monitor.vif == !!enabled);
        v86_flags_export(&vm.monitor, &callback, false);
        assert(!!(callback.tf.eflags & V86_VIF) == !!enabled && !(callback.tf.eflags & V86_VIP));
        /* The actual adapter refuses a second critical completion. */
        struct v86_frame duplicate = {.tf={.cs=DFV2_ROM_SEG,.eip=DFV2_CRITICAL+2,
            .user_ss=0x200,.user_esp=0x8FC,.eax=1,.eflags=V86_VM|V86_IF|2}};
        assert(!unified_return(&vm, &duplicate) && stops == 1 && completions == count + 1);
        stops = 0;
    }
    puts("VME unified-file critical returns: production adapter/DFV2 completion, IF=0/1, native/opt-out, stale VIP and once-only unwind PASS");
    fflush(stdout); return 0;
}
