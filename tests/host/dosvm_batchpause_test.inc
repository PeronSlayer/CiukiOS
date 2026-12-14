/* fx-batchpause: a launched command has ended when the session shell says it
 * waits at its own prompt again, not at a key wait inside the command.
 *
 * fx-pmwvesa made the shell's input wait the one DOS announces with INT 28h.
 * PAUSE, a (Y/N) question and the prompt are that same wait (FreeCOM
 * lib/cgetch.c cgetchar: INT 21h AX=0700h for all of them), so a "close on
 * exit" DOS Box still closed at the first PAUSE after a program of the batch,
 * and a batch that paused before its first program was reported as "did not
 * start". Windows 98 closes the window when the command it started has ended
 * (Resource Kit chapter 25, Close on exit: "after the batch file has
 * finished"). The CiukiDOS FreeCOM fork announces its state (patch 0003,
 * shell/batch.c ciukiShellState): INT 2Fh AX=C149h BX=4853h CX=2, DH = 0 a
 * command line was taken, 1 waiting for an interactive command line, 2 a
 * batch file started or ended, DL = batch files in progress.
 *
 * Every trap goes through the production dosvm_trap, interrupt service and
 * idle waits; STATUS is read with the production status_flags while the VM
 * sleeps (pmw_status of dosvm_pmwvesa_test.inc), as /Programs/dosbox reads
 * it. Included by dosvm_test.c after dosvm_pmwvesa_test.inc.
 * SPDX-License-Identifier: GPL-2.0-only */
/* The shell's announcement: answered by the monitor, never reflected. */
static void bp_say(struct dosvm *v, unsigned state, unsigned batch)
{
    uint32_t cs = cur.tf.cs, ip = cur.tf.eip;
    cur.tf.eax = 0x1234C149u; cur.tf.ebx = 0x4853; cur.tf.ecx = 2; cur.tf.edx = 0x56780000u | state << 8 | batch;
    v86_int(v, 0x2F);
    CHECK(cur.tf.cs == cs && cur.tf.eip == ip + 2);
    CHECK(cur.tf.eax == 0x12340000u && cur.tf.ebx == 0x4853 && cur.tf.ecx == 2 &&
          cur.tf.edx == (0x56780000u | state << 8 | batch));
}
/* FreeCOM reads the next line of a batch: open, seek, read, close. */
static void bp_batch_line(struct dosvm *v)
{
    pmw_dos(v, 0x3D00); pmw_dos(v, 0x4200); pmw_dos(v, 0x3F00); pmw_dos(v, 0x3E00);
}
/* A key wait of the shell itself (PAUSE, a (Y/N) question): its text, then
 * DOS's input loop. One STATUS read while the VM sleeps there. */
static void bp_shell_key_wait(struct dosvm *v)
{
    pmw_dos(v, 0x4000);
    pmw_reset(); pmw_int28(v);
    CHECK(pmw_sleeps == 1 && v->idle.input_wait);
}
static struct dosvm *bp_vm(void)
{
    struct dosvm *v = idle_test_vm(); v86_start();
    pmw_vm = v;
    v->monitor.pic[0].imr = 0xFF;   /* isolate the waits from IRQ injection */
    uint16_t hook[] = {0, IRET_SEG};
    CHECK(!dosvm_write(v, 0x21 * 4, hook, sizeof(hook)) && !dosvm_write(v, 0x28 * 4, hook, sizeof(hook)));
    CHECK(v->window_input && !v->exec_pending && !v->shell.aware && !v->shell.prompt);
    return v;
}
/* The session's start: FDAUTO.BAT, then the first prompt. */
static void bp_boot(struct dosvm *v)
{
    bp_say(v, DOSVM_SHELL_BATCH, 1);
    CHECK(v->shell.aware && !v->shell.prompt && v->shell.batch == 1 && !v->shell.launch_batch);
    bp_batch_line(v);
    bp_say(v, DOSVM_SHELL_BATCH, 0);
    bp_say(v, DOSVM_SHELL_PROMPT, 0);
    CHECK(v->shell.prompt && !v->shell.batch && v->shell.announces == 3);
    pmw_dos(v, 0x4000);
    pmw_reset(); pmw_int28(v);
    CHECK(pmw_sleeps == 1 && pmw_ready == 1 && pmw_idle == 1 && !pmw_closes);
}
/* The DOS Box arms the launch and types the command line; its Enter. */
static void bp_launch(struct dosvm *v)
{
    v->launch_armed = true; v->launch_enter_consumed = true;
    v->launch_exec = v->launch_ready = v->launch_failed = v->launch_returned = false;
    bp_say(v, DOSVM_SHELL_BUSY, 0);
    CHECK(!v->shell.prompt && !dosvm_shell_idle(v));
}
static void bp_end(struct dosvm *v) { destroy(v, true); empty(); idle_vm = pmw_vm = 0; }

static void test_batchpause(void)
{
    /* 1. The batch of the directive in one armed launch:
     *      PAUSE / P1.EXE / PAUSE / CALL SUB.BAT (P2.EXE, PAUSE) / PAUSE /
     *      KEYWAIT.EXE (a program that waits for a key) / end. */
    struct dosvm *v = bp_vm();
    bp_boot(v);
    bp_launch(v);
    bp_say(v, DOSVM_SHELL_BATCH, 1);
    CHECK(v->shell.launch_batch && v->shell.batch == 1);
    /* PAUSE before the batch's first program. Not the prompt: nothing has
     * ended, nothing failed to start, and the DOS Box shows the screen that
     * asks for the key (the pre-fix monitor sets LAUNCH_FAILED here). */
    bp_batch_line(v); bp_shell_key_wait(v);
    CHECK(!pmw_ready && !pmw_idle && !pmw_closes && !dosvm_shell_idle(v));
    CHECK(v->launch_ready && !v->launch_failed && !v->launch_exec && !v->launch_returned);
    CHECK(status_flags(v) & CIUKI_DOSVM_VIDEO_READY);
    CHECK(!(status_flags(v) & (CIUKI_DOSVM_LAUNCH_FAILED | CIUKI_DOSVM_PROGRAM_RETURNED)));
    /* P1.EXE and its return, then PAUSE: the armed EXEC has returned and the
     * shell waits for a key. fx-pmwvesa's rule closes the window here. */
    bp_batch_line(v); pmw_exec(v);
    CHECK(v->launch_exec && !v->shell.prompt);
    pmw_exec_return(v);
    CHECK(dosvm_program_returned(v) && v->audio.reset_pending);
    bp_batch_line(v); bp_shell_key_wait(v);
    CHECK(!pmw_closes);
    CHECK(!pmw_ready && !pmw_idle && dosvm_program_returned(v) && !dosvm_shell_ready(v));
    /* The audio devices stay for the batch's next program (fx-duke3daudio). */
    CHECK(v->audio.reset_pending);
    /* The window's hints inside that wait change nothing. */
    pmw_reset(); pmw_dos_calls(v, DOSVM_IDLE_POLLS, false);
    sleep_hook = pmw_status; idle_wait(v, DOSVM_IDLE_HLT);
    CHECK(pmw_sleeps == 2 && !pmw_closes && !pmw_ready && !pmw_idle);
    /* CALL SUB.BAT: a second batch file, its program, its PAUSE, its end. */
    bp_batch_line(v);
    bp_say(v, DOSVM_SHELL_BATCH, 2);
    CHECK(v->shell.batch == 2);
    bp_batch_line(v); pmw_exec(v); pmw_exec_return(v);
    bp_batch_line(v); bp_shell_key_wait(v);
    CHECK(!pmw_closes && !pmw_ready && !pmw_idle);
    bp_batch_line(v);
    bp_say(v, DOSVM_SHELL_BATCH, 1);
    /* Back in the outer batch, which is not over: its own PAUSE. */
    CHECK(v->shell.batch == 1 && !v->shell.prompt);
    bp_batch_line(v); bp_shell_key_wait(v);
    CHECK(!pmw_closes && !pmw_ready && !pmw_idle && v->audio.reset_pending);
    /* The last line: a program that waits for a key through DOS. Its wait
     * is announced with INT 28h too, under its own EXEC record. */
    bp_batch_line(v); pmw_exec(v);
    cur.tf.cs = CODE_SEG + 0x100; cur.tf.eip = 0x100; cur.tf.user_ss = STACK_SEG + 0x100; cur.tf.user_esp = 0x400;
    v86_set_vif(&v->monitor, true);
    pmw_reset(); sleep_hook = pmw_status; v86_int(v, 0x28);
    CHECK(pmw_sleeps == 1 && !pmw_ready && !pmw_idle && !pmw_closes && v->exec_pending == 1);
    pmw_exec_return(v);
    CHECK(dosvm_program_returned(v) && !dosvm_shell_idle(v));
    /* End of file: the batch is over, but the command has ended only when
     * the shell is at its prompt and waits there. */
    bp_batch_line(v);
    bp_say(v, DOSVM_SHELL_BATCH, 0);
    CHECK(!v->shell.batch && !v->shell.prompt && !dosvm_shell_idle(v));
    bp_say(v, DOSVM_SHELL_PROMPT, 0);
    CHECK(v->shell.prompt && !dosvm_shell_ready(v) && !v->launch_failed);
    pmw_dos(v, 0x4000);
    pmw_reset(); pmw_int28(v);
    CHECK(pmw_sleeps == 1 && pmw_closes == 1 && pmw_ready == 1 && pmw_idle == 1);
    CHECK(!v->audio.reset_pending);
    /* The user's next line: taken, so no prompt any more; a key wait of one
     * of the shell's own commands (DATE, DEL's question) is not the prompt. */
    bp_say(v, DOSVM_SHELL_BUSY, 0);
    bp_shell_key_wait(v);
    CHECK(!pmw_ready && !pmw_idle && !pmw_closes);
    bp_say(v, DOSVM_SHELL_PROMPT, 0);
    pmw_reset(); pmw_int28(v);
    CHECK(pmw_ready == 1 && pmw_idle == 1);
    /* A program started from the prompt ends the prompt by itself, and a
     * COMMAND.COM that runs as its child describes itself, not the session:
     * its announcements are answered and not kept. */
    pmw_exec(v);
    CHECK(!v->shell.prompt);
    uint32_t heard = v->shell.announces;
    cur.tf.cs = CODE_SEG + 0x100; cur.tf.eip = 0x100; cur.tf.user_ss = STACK_SEG + 0x100; cur.tf.user_esp = 0x400;
    v86_set_vif(&v->monitor, true);
    bp_say(v, DOSVM_SHELL_PROMPT, 0);
    CHECK(!v->shell.prompt && v->shell.announces == heard);
    pmw_reset(); sleep_hook = pmw_status; v86_int(v, 0x28);
    CHECK(pmw_sleeps == 1 && !pmw_ready && !pmw_idle);
    pmw_exec_return(v);
    bp_shell_key_wait(v);
    CHECK(!pmw_ready && !pmw_idle && !v->shell.prompt);
    /* An unknown state is answered and changes nothing. */
    bp_say(v, DOSVM_SHELL_PROMPT, 0);
    heard = v->shell.announces;
    bp_say(v, 3, 0);
    CHECK(v->shell.prompt && v->shell.announces == heard);
    bp_end(v);

    /* 2. A batch file that runs no program (ECHO, PAUSE, end). No EXEC
     * record will ever return: the command has ended at the prompt. */
    v = bp_vm(); bp_boot(v); bp_launch(v);
    bp_say(v, DOSVM_SHELL_BATCH, 1);
    bp_batch_line(v); bp_shell_key_wait(v);
    CHECK(v->launch_ready && !pmw_closes && !pmw_ready && !dosvm_program_returned(v));
    bp_batch_line(v);
    bp_say(v, DOSVM_SHELL_BATCH, 0);
    CHECK(!dosvm_program_returned(v));
    bp_say(v, DOSVM_SHELL_PROMPT, 0);
    CHECK(dosvm_program_returned(v) && !v->launch_failed && !v->launch_exit_valid && !v->launch_exec);
    pmw_dos(v, 0x4000);
    pmw_reset(); pmw_int28(v);
    CHECK(pmw_closes == 1 && pmw_ready == 1);
    bp_end(v);
    /* The same without a key wait: ended at the prompt, never "failed". */
    v = bp_vm(); bp_boot(v); bp_launch(v);
    bp_say(v, DOSVM_SHELL_BATCH, 1); bp_batch_line(v); bp_say(v, DOSVM_SHELL_BATCH, 0);
    bp_say(v, DOSVM_SHELL_PROMPT, 0);
    CHECK(dosvm_program_returned(v) && !v->launch_failed && !v->launch_ready);
    pmw_reset(); pmw_int28(v);
    CHECK(pmw_closes == 1);
    bp_end(v);

    /* 3. A name the shell does not find: no batch, no EXEC, the prompt
     * again. That is the failed launch, decided at the prompt. */
    v = bp_vm(); bp_boot(v); bp_launch(v);
    pmw_dos(v, 0x4E00); pmw_dos(v, 0x4000);
    CHECK(!v->launch_failed);
    bp_say(v, DOSVM_SHELL_PROMPT, 0);
    CHECK(v->launch_failed && !v->launch_ready && !dosvm_program_returned(v));
    CHECK(status_flags(v) & CIUKI_DOSVM_LAUNCH_FAILED);
    bp_end(v);
    /* A program that ran, drew nothing and returned (output redirected to a
     * pipe or NUL) did start: the prompt announcement, which precedes the
     * prompt's own text, must not call that a failed launch. The DOS Box's
     * pipe and waited-program outcomes read LAUNCH_FAILED first
     * (apps/dosbox/pipe.h). */
    v = bp_vm(); bp_boot(v); bp_launch(v);
    pmw_exec(v); pmw_exec_return(v);
    bp_say(v, DOSVM_SHELL_PROMPT, 0);
    CHECK(!v->launch_failed && dosvm_program_returned(v));
    CHECK(!(status_flags(v) & CIUKI_DOSVM_LAUNCH_FAILED));
    pmw_dos(v, 0x4000);
    pmw_reset(); pmw_int28(v);
    CHECK(pmw_closes == 1 && !v->launch_failed);
    bp_end(v);
    /* A command of the shell itself that asks for a key (DATE, a question):
     * shown at its wait, ended at the prompt. */
    v = bp_vm(); bp_boot(v); bp_launch(v);
    bp_shell_key_wait(v);
    CHECK(v->launch_ready && !v->launch_failed && !pmw_ready && !dosvm_program_returned(v));
    bp_say(v, DOSVM_SHELL_PROMPT, 0);
    CHECK(dosvm_program_returned(v) && !v->launch_failed && !v->shell.launch_batch);
    bp_end(v);
    /* A program that reads a key before it draws anything has started. */
    v = bp_vm(); bp_boot(v); bp_launch(v);
    pmw_exec(v);
    cur.tf.cs = CODE_SEG + 0x100; cur.tf.eip = 0x100; cur.tf.user_ss = STACK_SEG + 0x100; cur.tf.user_esp = 0x400;
    v86_set_vif(&v->monitor, true);
    pmw_reset(); sleep_hook = pmw_status; v86_int(v, 0x28);
    CHECK(pmw_sleeps == 1 && v->launch_ready && !v->launch_failed && !pmw_closes);
    bp_end(v);

    /* 4. A shell that announces nothing keeps fx-pmwvesa's rule: its
     * announced input wait is its prompt, and a return to it with no frame
     * is the failed launch. */
    v = bp_vm();
    pmw_reset(); pmw_int28(v);
    CHECK(pmw_ready == 1 && pmw_idle == 1 && !v->shell.aware);
    v->launch_armed = true; v->launch_enter_consumed = true;
    pmw_dos(v, 0x4E00);
    pmw_reset(); pmw_int28(v);
    CHECK(v->launch_failed && !v->launch_ready && pmw_ready == 1 && pmw_idle == 1 && !v->shell.aware);
    bp_end(v);
    /* fx-stfiles: AREAIDLE/AREALFN read BIOS input before drawing. The
     * session shell may be silent; the outstanding EXEC proves a child. */
    v=bp_vm();
    v->launch_armed=true;v->launch_enter_consumed=true;
    pmw_exec(v);
    v86_set_vif(&v->monitor,true);
    pmw_reset();sleep_hook=pmw_status;v86_int(v,0x28);
    CHECK(v->exec_pending && !v->shell.aware && v->launch_ready && !v->launch_failed && !pmw_closes);
    bp_end(v);
    puts("PASS fx-batchpause: PAUSE before and after a batch's programs, a CALLed batch, a program's key wait and "
         "the end of file report no finished command and keep the audio devices; the announced prompt ends it once; "
         "a batch that pauses first is shown, not failed; a batch without a program ends at the prompt; a child "
         "shell's announcements are not kept; a silent shell keeps the INT 28h rule");
}
