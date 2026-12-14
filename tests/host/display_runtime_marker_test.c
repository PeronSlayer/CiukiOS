/* Durable common ownership markers against production VFS transactions.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "isofallback_asd_fixture.inc"
#include "../../src/kernel/drivers/video/runtime_marker.h"
void display_attempt_host_boot(void);
#define RUNTIME "C:/System/Settings/accel-s3savage-5333-8c2e-runtime.cfg"
static void fresh_runtime(void) { fresh(0); }
static int runtime(bool clear)
{ return display_attempt_runtime(&storage,savage_decl.id,&savage_pci,clear); }
int main(void)
{
    bool retained=true;
    /* Two interrupted healthy runtime sessions, with classified reset and
     * no GPU fault, must never consume ASD's two display failures. */
    fresh(40);
    for (unsigned boot=0;boot<2;boot++) {
        assert(!prepare_prod(&retained) && !retained && !runtime(false));
        next_boot(false,HD_EVENT_NONE,0);
        assert(!prepare_prod(&retained) && !retained && !size_of(RUNTIME) && !size_of(RECORD));
        assert(logged("decision=retry reason=reset_without_display_fault"));
    }
    puts("PASS unrelated runtime resets: two interrupted healthy sessions leave no failure history");

    /* Only the exact BEGIN is resettable; annotations and malformed payloads
     * remain evidence even when the previous boot looks like a reset. */
    static const char *const damaged[]={"accel=runtime\nstatus=deadbeef\n",
        "accel=runtime", "accel=runtime\naccel=attempt\n", "accel=runtimeX\n"};
    for (unsigned i=0;i<sizeof(damaged)/sizeof(damaged[0]);i++) {
        fresh(40); put(RUNTIME,damaged[i]);
        next_boot(false,HD_EVENT_NONE,0);
        assert(!prepare_prod(&retained) && !retained && record_is(1,0,ARMED));
        put(RUNTIME,damaged[i]); next_boot(false,HD_EVENT_NONE,0);
        assert(!prepare_prod(&retained) && retained && record_is(2,0,HELD) && size_of(RUNTIME));
    }
    puts("PASS annotated/malformed runtime markers: reset never excuses fault evidence");

    fresh_runtime();
    assert(!runtime(false) && size_of(RUNTIME)==14 && commits==1 && !opened && !table_open);
    assert(!prepare(&savage_decl,&savage_pci,&retained) && !retained);
    reboot(); display_attempt_host_boot();
    assert(!runtime(true) && size_of(RUNTIME)==14); /* no cold erase */
    assert(runtime(false)==-EIO);
    assert(!prepare(&savage_decl,&savage_pci,&retained) && retained);
    put(DISPLAY_RETRY_PATH,savage_request);
    assert(!prepare(&savage_decl,&savage_pci,&retained) && !retained && !size_of(RUNTIME));
    assert(!runtime(false) && !runtime(true) && !size_of(RUNTIME));
    assert(!runtime(false)); put(DISPLAY_RETRY_PATH,savage_request);
    assert(!prepare(&savage_decl,&savage_pci,&retained) && !retained && !size_of(RUNTIME));
    assert(!runtime(false) && size_of(RUNTIME)==14); /* retry must forget old ownership */
    puts("PASS common runtime persistence: committed before ownership, retained after reboot, cold CLEAR refused, explicit keyed retry");

    fresh(40); assert(!prepare_prod(&retained) && !retained && !runtime(false));
    next_boot(true,HD_EVENT_GPU,0);
    assert(!prepare_prod(&retained) && !retained && record_is(1,0,ARMED));
    assert(!runtime(false));
    next_boot(true,HD_EVENT_GPU,0);
    assert(!prepare_prod(&retained) && retained && record_is(2,0,HELD) && size_of(RUNTIME));
    assert(!runtime(true) && size_of(RUNTIME));
    puts("PASS runtime GPU hangs: one ASD retry, second failed boot held, cold shutdown preserves failure evidence");

    fresh_runtime(); assert(!runtime(false)); unsigned begin_steps=step;
    for (unsigned cut=1;cut<=begin_steps;cut++) {
        fresh_runtime(); fail_step=cut;
        assert(runtime(false)<0); /* no hardware admission after any failed boundary */
        reboot(); display_attempt_host_boot();
        assert(!prepare(&savage_decl,&savage_pci,&retained));
        assert(retained==(size_of(RUNTIME)!=0));
    }
    fresh_runtime(); assert(!runtime(false)); step=0; assert(!runtime(true)); unsigned clear_steps=step;
    for (unsigned cut=1;cut<=clear_steps;cut++) {
        fresh_runtime(); assert(!runtime(false)); step=0; fail_step=cut;
        assert(runtime(true)<0);
        reboot(); display_attempt_host_boot();
        assert(!prepare(&savage_decl,&savage_pci,&retained));
        assert(retained==(size_of(RUNTIME)!=0));
    }
    fresh_runtime(); volume.readonly=true; assert(runtime(false)==-FS_EROFS && !writes);
    volume.readonly=false; short_write=true; assert(runtime(false)==-FS_EIO);
    fresh_runtime(); display_attempt_shutdown(true); assert(runtime(false)==-ECANCELED && !writes);
    printf("PASS common runtime storage cuts: %u BEGIN and %u CLEAR boundaries, read-only/short-write/shutdown fail closed\n",begin_steps,clear_steps);
    return 0;
}
