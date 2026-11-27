/* fx-pmwvesa: the shell's input wait is what DOS announces, not the count of
 * empty keyboard peeks.
 *
 * acc-t23 run a6d9e315 (image 97a4e40b, acc-dos-extenders): G20RUN.BAT ran
 * GWPROOF.EXE, and the "close on exit" DOS Box closed 1 serial line after
 * its DPMI exit ("dosbox: program returned ... early=0"); PMWPROOF.EXE was
 * never loaded, so its 4F02h(101h) never came and step pmw-vesa timed out.
 * Between the two lines FreeCOM makes ordinary DOS calls (4Dh, open, seek,
 * read and close of the batch file, the search for the next program). With
 * BREAK ON, the FreeDOS default (kernel.asm _break_ena db 1), the kernel
 * peeks the console at the entry of every INT 21h call (inthndlr.c
 * "if (break_ena || ...) check_handle_break(&syscon)", break.c, chario.c
 * ndread: the CON driver's INT 16h 01h/11h). In a focused text window those
 * peeks count across host ticks (fx-doswinlag, idle_poll_return), the eighth
 * sleeps the VM as DOSVM_IDLE_16, and that sleep was reported as
 * CIUKI_DOSVM_SHELL_READY beside PROGRAM_RETURNED.
 *
 * DOS says that a program waits for keyboard input with INT 28h, which only
 * its character input functions 01h-0Ch issue while they wait (RBIL INT 28h;
 * FreeDOS chario.c read_char_sft_dev: "if (user_r->AH < 0xd) DosIdle_int()").
 * FreeCOM's prompt reads with getch (lib/cgetch.c cgetchar), so its prompt
 * is announced; nothing between two batch lines is.
 *
 * Each trap below goes through the production dosvm_trap, interrupt service
 * and idle waits; STATUS is read with the production status_flags while the
 * VM sleeps, as /Programs/dosbox reads it. Included by dosvm_test.c after
 * dosvm_doswinlag_test.inc. SPDX-License-Identifier: GPL-2.0-only */
static struct dosvm *pmw_vm;
static unsigned pmw_sleeps, pmw_closes, pmw_ready, pmw_idle;
/* One STATUS read while the VM sleeps, then the wake a device would give. */
static void pmw_status(void)
{
    struct dosvm *v = pmw_vm;
    CHECK(v->idle.sleeping && v->info.state == DOSVM_BLOCKED);
    uint32_t flags = status_flags(v);
    pmw_sleeps++;
    if (flags & CIUKI_DOSVM_SHELL_READY) pmw_ready++;
    if ((flags & CIUKI_DOSVM_SHELL_READY) && (flags & CIUKI_DOSVM_PROGRAM_RETURNED)) pmw_closes++;
    if (dosvm_shell_idle(v)) pmw_idle++;
    sleep_hook = 0; dosvm_idle_wake(v);
}
static void pmw_reset(void) { pmw_sleeps = pmw_closes = pmw_ready = pmw_idle = 0; }
/* A real-mode DOS call: INT 21h reflected to the guest's handler, its IRET. */
static void pmw_dos(struct dosvm *v, uint16_t ax)
{
    cur.tf.eax = ax; v86_int(v, 0x21);
    CHECK(cur.tf.cs == IRET_SEG); step(v, 13, 0);
    CHECK(cur.tf.cs == CODE_SEG);
}
/* DOS's character input loop announces its wait: INT 28h, sampled asleep. */
static void pmw_int28(struct dosvm *v)
{
    sleep_hook = pmw_status;
    v86_int(v, 0x28);
    CHECK(cur.tf.cs == IRET_SEG && !sleep_hook); step(v, 13, 0);
    CHECK(cur.tf.cs == CODE_SEG);
}
/* The kernel's Ctrl-C check of `calls` DOS calls: one empty console peek per
 * call, two host ticks apart. The peek that reaches the threshold sleeps. */
static void pmw_dos_calls(struct dosvm *v, unsigned calls, bool with_call)
{
    for (unsigned i = 0; i < calls; i++) {
        g_ticks += 2;
        if (with_call) pmw_dos(v, i & 1 ? 0x3F00 : 0x4200);
        sleep_hook = pmw_status;
        cur.tf.eax = 0x0100; rom_int(v, 0x16);
        CHECK(cur.tf.eflags & V86_ZF);
        sleep_hook = 0;
    }
}
/* INT 21h/4B00h from the shell's one EXEC site, as FreeCOM runs every line. */
static void pmw_exec(struct dosvm *v)
{
    v86_start();
    cur.tf.eax = 0x4B00; v86_int(v, 0x21);
    CHECK(cur.tf.cs == IRET_SEG && v->exec_pending == 1 && v->exec_frame[0].ss == STACK_SEG &&
          v->exec_frame[0].sp == 0x800);
}
/* DOS's termination IRET on the parent's saved stack (fx-acc28). */
static void pmw_exec_return(struct dosvm *v)
{
    uint16_t frame[3] = {0x102, CODE_SEG, V86_IF | 2};
    CHECK(!dosvm_write(v, (STACK_SEG << 4) + 0x7FA, frame, sizeof(frame)));
    cur.tf.cs = IRET_SEG; cur.tf.eip = 0; cur.tf.user_ss = STACK_SEG; cur.tf.user_esp = 0x7FA;
    step(v, 13, 0);
    CHECK(!v->exec_pending && cur.tf.cs == CODE_SEG && (uint16_t)cur.tf.user_esp == 0x800);
}
static void test_pmwvesa_batch(void)
{
    struct dosvm *v = idle_test_vm(); v86_start();
    pmw_vm = v;
    v->monitor.pic[0].imr = 0xFF;   /* isolate the waits from IRQ injection */
    uint16_t hook[] = {0, IRET_SEG};
    CHECK(!dosvm_write(v, 0x21 * 4, hook, sizeof(hook)) && !dosvm_write(v, 0x28 * 4, hook, sizeof(hook)));
    CHECK(v->window_input && !v->fullscreen && !v->exec_pending);

    /* 1. What the DOS Box sees (STATUS while the VM sleeps), in the order of
     * run a6d9e315. The prompt before the command: ready, nothing to close. */
    pmw_reset(); pmw_int28(v);
    CHECK(pmw_sleeps == 1 && pmw_ready == 1 && pmw_idle == 1 && !pmw_closes);
    /* The DOS Box arms the launch and types the batch's name; FreeCOM opens
     * and reads the batch. Line 1: GWPROOF.EXE, and its return. */
    v->launch_armed = true; v->launch_exec = v->launch_failed = v->launch_returned = false;
    pmw_dos(v, 0x3D00); pmw_dos(v, 0x3F00); pmw_dos(v, 0x3E00);
    pmw_exec(v);
    CHECK(v->launch_exec && !v->launch_returned);
    pmw_exec_return(v);
    CHECK(v->launch_returned && dosvm_program_returned(v) && v->audio.reset_pending);
    /* The gap: eight DOS calls of the batch, each with the kernel's console
     * peek, in the focused text window. The eighth peek sleeps the VM and
     * the DOS Box reads STATUS there. It must not see a finished command
     * (the pre-fix code fails here), and the audio devices stay for the
     * next line (fx-duke3daudio: "a setup return and then a launcher's
     * return must preserve parent state"). */
    uint32_t peeks = v->idle.count[DOSVM_IDLE_16], blocks = v->idle.blocks;
    pmw_reset(); pmw_dos_calls(v, DOSVM_IDLE_POLLS, true);
    CHECK(v->idle.count[DOSVM_IDLE_16] == peeks + 1 && v->idle.blocks == blocks + 1 && pmw_sleeps == 1);
    CHECK(!pmw_closes);
    CHECK(!pmw_ready && !pmw_idle && dosvm_program_returned(v) && !dosvm_shell_ready(v));
    CHECK(v->audio.reset_pending);
    /* Line 2: PMWPROOF.EXE from the same site; the armed record again. */
    pmw_exec(v);
    CHECK(!v->launch_returned && !dosvm_program_returned(v));
    pmw_exec_return(v);
    CHECK(dosvm_program_returned(v));
    pmw_reset(); pmw_dos_calls(v, DOSVM_IDLE_POLLS, true);
    CHECK(pmw_sleeps == 1 && !pmw_closes && !pmw_ready && v->audio.reset_pending);
    /* The batch is over: FreeCOM prints its prompt and reads a key through
     * DOS (cgetch.c: INT 21h AX=0700h), whose wait loop issues INT 28h. Now
     * the command has finished, and the devices retire at this boundary. */
    pmw_dos(v, 0x4000);
    pmw_reset(); pmw_int28(v);
    CHECK(pmw_sleeps == 1 && pmw_closes == 1 && pmw_ready == 1 && pmw_idle == 1 && !v->audio.reset_pending);

    /* 2. The rule. The prompt stays ready through its own hints: the
     * kernel's peeks between two INT 28h calls, a TSR's HLT or 1680h inside
     * INT 28h. */
    CHECK(v->idle.input_wait);
    pmw_reset(); pmw_dos_calls(v, DOSVM_IDLE_POLLS, false);
    sleep_hook = pmw_status; idle_wait(v, DOSVM_IDLE_HLT);
    sleep_hook = pmw_status; idle_wait(v, DOSVM_IDLE_2F);
    CHECK(pmw_sleeps == 3 && pmw_closes == 3 && pmw_idle == 3 && dosvm_shell_idle(v));
    /* A queued key is not an empty prompt. */
    CHECK(dosvm_keyboard(v->info.key, 0x1E61));
    CHECK(dosvm_shell_idle(v) && !dosvm_shell_ready(v));
    cur.tf.eax = 0; rom_int(v, 0x16);
    CHECK((uint16_t)cur.tf.eax == 0x1E61 && !v->key_count);
    /* Character I/O functions keep the announced wait (they announce their
     * own again when they block); any other DOS call ends it. */
    pmw_dos(v, 0x0B00); pmw_dos(v, 0x0200); pmw_dos(v, 0x0C00);
    CHECK(v->idle.input_wait && dosvm_shell_idle(v));
    pmw_dos(v, 0x0D00);
    CHECK(!v->idle.input_wait && !dosvm_shell_idle(v));
    /* Hints do not start an input wait either: the gap again without a DOS
     * call in between, then a device HLT and a cooperative yield (fx-accreg). */
    pmw_reset(); pmw_dos_calls(v, DOSVM_IDLE_POLLS, false);
    sleep_hook = pmw_status; idle_wait(v, DOSVM_IDLE_HLT);
    sleep_hook = pmw_status; idle_wait(v, DOSVM_IDLE_2F);
    CHECK(pmw_sleeps == 3 && !pmw_closes && !pmw_ready && !pmw_idle);
    /* A blocking BIOS keyboard read is an input wait as well (a shell that
     * reads the BIOS directly); the next DOS call ends it. */
    pmw_reset(); sleep_hook = pmw_status; idle_wait(v, DOSVM_IDLE_16);
    CHECK(pmw_sleeps == 1 && pmw_closes == 1 && v->idle.input_wait);
    pmw_dos(v, 0x3E00);
    CHECK(!v->idle.input_wait && !dosvm_shell_idle(v));
    /* A program that waits for a key through DOS announces it too; that
     * wait is its own, not its parent's, when it returns. */
    pmw_exec(v);
    cur.tf.cs = CODE_SEG + 0x100; cur.tf.eip = 0x100; cur.tf.user_ss = STACK_SEG + 0x100; cur.tf.user_esp = 0x400;
    v86_set_vif(&v->monitor, true);
    pmw_reset(); sleep_hook = pmw_status; v86_int(v, 0x28);
    CHECK(pmw_sleeps == 1 && !pmw_ready && !pmw_idle && !pmw_closes && v->idle.input_wait);
    pmw_exec_return(v);
    CHECK(dosvm_program_returned(v) && !v->idle.input_wait && !dosvm_shell_idle(v));
    destroy(v, true); empty(); idle_vm = pmw_vm = 0;
    puts("PASS fx-pmwvesa: batch gap after an EXEC return (kernel console peeks, HLT, 1680h) reports no finished "
         "command and keeps the audio devices; INT 28h and a blocking BIOS read are the input boundary; DOS calls "
         "above 0Ch and EXEC boundaries end it; the prompt stays ready through its own peeks");
}
