/* Production prompt idle, indexed text diff and input-to-present policy.
 * Clock/scheduler/surface seams are deterministic, not T23 timing evidence.
 * SPDX-License-Identifier: GPL-2.0-only */
static bool accreg_input_idle;
static void accreg_shell_wait(void)
{
    CHECK(idle_vm->idle.sleeping);
    CHECK(dosvm_shell_idle(idle_vm)==accreg_input_idle);
    sleep_hook=0;dosvm_idle_wake(idle_vm);
}
static void test_doswinlag(void)
{
    /* An EXEC return between batch lines followed by a device HLT or
     * cooperative yield must not close the DOS Box as a finished program.
     * DOSVM_IDLE_16 through idle_wait is the blocking BIOS keyboard read;
     * the count of empty peeks is not an input wait (dosvm_pmwvesa_test.inc). */
    for(unsigned reason=0;reason<DOSVM_IDLE_REASONS;reason++) {
        struct dosvm *batch=idle_test_vm();v86_start();batch->monitor.pic[0].imr=255;
        batch->launch_armed=batch->launch_exec=batch->launch_returned=true;
        accreg_input_idle=reason==DOSVM_IDLE_28 || reason==DOSVM_IDLE_16;
        sleep_hook=accreg_shell_wait;idle_wait(batch,(enum dosvm_idle_reason)reason);
        CHECK(dosvm_shell_idle(batch)==accreg_input_idle);
        destroy(batch,true);empty();idle_vm=0;
    }
    puts("PASS fx-accreg batch completion: HLT/cooperative yields keep running, shell input permits completion");
    struct dosvm *v=idle_test_vm(); v86_start();
    v->monitor.pic[0].imr=255;
    /* Empty prompt peeks slower than one host tick must still release CPU.
     * A key wakes the sleep in 1 ms, before its default 55 ms PIT deadline. */
    for (unsigned i=0;i<DOSVM_IDLE_POLLS;i++) {
        g_ticks+=2;
        if (i==DOSVM_IDLE_POLLS-1) {
            idle_action=0; idle_at=g_ticks+1; sleep_hook=idle_test_event;
        }
        cur.tf.eax=0x0100; rom_int(v,0x16);
    }
    CHECK(v->idle.count[DOSVM_IDLE_16]==1 && g_ticks==idle_at && v->key_count==1);
    cur.tf.eax=0; rom_int(v,0x16);
    CHECK((uint16_t)cur.tf.eax==0x1e61 && !v->key_count);
    /* The shipped lowest sensitivity keeps its 16-poll threshold. */
    v->window_idle=1;
    for (unsigned i=0;i<16;i++) {
        if (i==15) { idle_action=3; idle_at=g_ticks+1; sleep_hook=idle_test_event; }
        cur.tf.eax=0x0100; rom_int(v,0x16);
        CHECK(v->idle.blocks==(i==15 ? 2u : 1u));
    }
    destroy(v,true); empty(); idle_vm=0;

    window_fixtures(); v=create();
    struct ciuki_rect d;
    struct row_target target={&fake_surface[0],true,v};
    g_ticks=1000;
    CHECK(dosvm_vga_present(v,put_row,&target,g_ticks,&d)==1);
    target.force=false;
    unsigned writes=surface_written_bytes, conversions=v->perf.converted_bytes;
    for (unsigned i=0;i<100;i++)
        CHECK(!dosvm_vga_present(v,put_row,&target,g_ticks,&d));
    CHECK(surface_written_bytes==writes && v->perf.converted_bytes==conversions);
    struct binding b={.observed=true,.changes=v->vga.changes,.display=v->vga.display_changes,
        .starts=v->video_starts,.mode=v->vbe_mode,.phase=wait_phase()};
    struct present_request request={&b,v,fake_current,0};
    v->present_due_us=(g_ticks+15)*1000; /* preceding frame's unused credit */
    const uint8_t cell[2]={'A',7};
    CHECK(!dosvm_write(v,0xb8000+12*160+40*2,cell,sizeof(cell)));
    int10(v,0x0200,0,0,0x0c29); /* cursor follows the echoed key */
    CHECK(present_events(&request)&CIUKI_DOSVM_EVENT_VIDEO);
    CHECK(dosvm_vga_present(v,put_row,&target,++g_ticks,&d)==1);
    unsigned echo_bytes=surface_written_bytes-writes;
    unsigned echo_indexes=v->perf.converted_bytes-conversions;
    CHECK(echo_bytes && echo_bytes<2048);
    CHECK(echo_indexes && echo_indexes<32*640);
    /* No pixel outside the written glyph or the old/new cursor may differ. */
    memcpy(reference_buffer,fake_surface[0].pixels,sizeof(reference_buffer));
    v->video_presented=false;
    CHECK(dosvm_vga_present(v,capture_row,frame_buffer,g_ticks,&d)==1);
    CHECK(!memcmp(reference_buffer,frame_buffer,sizeof(frame_buffer)));
    writes=surface_written_bytes;
    CHECK(!dosvm_write(v,0xb8000+12*160+40*2,cell,sizeof(cell)));
    CHECK(!dosvm_vga_present(v,put_row,&target,g_ticks,&d) && surface_written_bytes==writes);
    printf("PASS fx-doswinlag: prompt polling across ticks, low sensitivity=16 polls, key wake=1ms, text event before frame deadline, echo bytes=%u indexes=%u, idle/repeated-store writes=0, full-render equivalence\n",echo_bytes,echo_indexes);
    destroy(v,true); empty();
}
