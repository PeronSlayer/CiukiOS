/* fx-bc-dospipe (AX-17): the armed program's exit status leaves the VM.
 * When the armed EXEC's frame retires (the completed IRET on the caller's
 * stack), the monitor keeps the word the DOS kernel holds in SDA+14h (K2043
 * _return_code: AL exit code, AH termination type), the value FreeCOM's
 * INT 21h/4Dh reads next; STATUS reports it with PROGRAM_RETURNED as
 * CIUKI_DOSVM_EXIT_VALID | AX. A new EXEC or a new LAUNCH forgets it
 * (dosvm.c interrupt_dispatch, dosvm_client.c LAUNCH).
 * Before this lane nothing carried the code out of the VM (the dosbox had
 * PROGRAM_RETURNED only). Included by dosvm_test.c after dosvm_acc28_test.inc.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct dos_unified *dospipe_session;
static int dospipe_bind(struct dosvm *v, uint16_t code, bool bound)
{
    /* The bound kernel's SDA at 3300:0000 (K2043 _internal_data, 78Ch). */
    dospipe_session->bound = bound; dospipe_session->dead = false;
    dospipe_session->layout.sda = (struct dos_file_far){0, 0x3300}; dospipe_session->layout.sda_bytes = 0x78c;
    uint8_t word[2] = {(uint8_t)code, (uint8_t)(code >> 8)};
    return dosvm_write(v, 0x33000 + DFV2_SDA_RETURN_CODE, word, 2);
}
static void dospipe_return(struct dosvm *v, uint16_t code, int error)
{
    uint16_t frame[3] = {0x123, CODE_SEG, V86_IF | 2};
    CHECK(!dosvm_write(v, (STACK_SEG << 4) + 0x7EA, frame, 6));
    v->exec_pending = 1; v->exec_frame[0].cs = CODE_SEG; v->exec_frame[0].ip = 0x123;
    v->exec_frame[0].ss = STACK_SEG; v->exec_frame[0].sp = 0x7F0; v->exec_frame[0].seq = ++v->observed_seq;
    v->launch_armed = true; v->launch_exec = true; v->launch_failed = false; v->launch_returned = false;
    v->launch_cs = CODE_SEG; v->launch_ip = 0x123; v->launch_ss = STACK_SEG; v->launch_sp = 0x7F0;
    CHECK(!dospipe_bind(v, code, !error));
    cur.tf.cs = IRET_SEG; cur.tf.eip = 0; cur.tf.user_ss = STACK_SEG; cur.tf.user_esp = 0x7EA; cur.tf.eax = 0;
    step(v, 13, 0);
    CHECK(!v->exec_pending && v->launch_returned);
}
static void test_dospipe_exit_status(void)
{
    struct dosvm *v = dpmi_vm(true); v86_start(); perfdos_settled(v); v86_set_vif(&v->monitor, true);
    v->info.dos_ready = true;
    dospipe_session = calloc(1, sizeof(*dospipe_session)); CHECK(dospipe_session);
    v->unified = dospipe_session;
    /* "EXIT 7" style return, a Ctrl+C termination (AH=1) and errorlevel 0. */
    static const uint16_t codes[] = {0x0007, 0x01ff, 0x0000};
    for (unsigned i = 0; i < 3; i++) {
        dospipe_return(v, codes[i], 0);
        CHECK(v->launch_exit_valid && v->launch_exit == codes[i]);
        uint32_t changed = CIUKI_DOSVM_PROGRAM_RETURNED;
        CHECK(status_exit(v, changed) == (CIUKI_DOSVM_EXIT_VALID | codes[i]));
        CHECK(!status_exit(v, 0));                /* not returned: nothing to report */
    }
    /* An unbound kernel (no SDA): returned, but no code. */
    dospipe_return(v, 0x0042, -EAGAIN);
    CHECK(dosvm_file_return_code(v, &(uint16_t){0}) == -EAGAIN);
    CHECK(!v->launch_exit_valid && !status_exit(v, CIUKI_DOSVM_PROGRAM_RETURNED));
    v->unified = NULL; free(dospipe_session); dospipe_session = NULL;
    destroy(v, true); empty();
    g_cpu_vme = false;
    puts("PASS fx-bc-dospipe: the armed program's INT 21h/4Dh word (exit code and termination type) at its EXEC completion, STATUS exit_status, unbound kernel");
}
