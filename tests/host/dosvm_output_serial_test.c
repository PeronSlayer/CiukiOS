/* fx-dosproof3: production clock service, snapshot publisher, deferred work,
 * logger, wait queues and serial transmitter. Only CPU/PIC/UART transport,
 * scheduling and the VM's device-turn boundary are modeled. No klog stub.
 * SPDX-License-Identifier: GPL-2.0-only */
#define SERIAL_REAL_WORK
#define SERIAL_RECORD_LIBRARY
#include "serial_record_test.c"

static struct task log_worker, vm_clock;
static unsigned worker_yields;
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    CHECK(!strcmp(name, "device-work") && fn && !arg && prio == P_DEVICE);
    log_worker.state = T_BLOCKED;
    return &log_worker;
}
static void output_worker_start(struct task *t) { CHECK(t == &log_worker); t->state = T_READY; }
void task_yield(void) { CHECK(g_current == &log_worker && flags == 0x200); worker_yields++; }
#define task_start output_worker_start
#define ring output_work_ring
#include "../../src/kernel/core/work.c"
#undef ring
#undef task_start
#define DOSVM_CLOCK_HOST_TRANSPORT
#include "../../src/kernel/vm/dosvm_clock.c"
#undef DOSVM_CLOCK_HOST_TRANSPORT
#define ring vm_source_ring
#include "../../src/kernel/audio/vm_source.c"
#undef ring
struct audio_state audio;

static unsigned pit_progress[DOSVM_LIMIT], dsp_progress[DOSVM_LIMIT];
bool dosvm_clock_turn(unsigned slot, uint32_t *generation)
{
    CHECK(g_current == &vm_clock && flags == 0x200 && slot < DOSVM_LIMIT);
    /* Two half-ms device turns per tick, through the real clock loop. The
     * real PIT/SB/DMA semantics are covered by run_dosproof_audio.sh. */
    dsp_progress[slot] += 24;
    if (*generation) return false;
    *generation = 1;
    pit_progress[slot]++;
    return true;
}
void kpreempt_point(void) { CHECK(g_current == &vm_clock && flags == 0x200); }
static void forbidden_uart_wait(void)
{
    fputs("DOSPROOF forbidden UART wait in vm-clock\n", stderr);
    CHECK(false);
}
static void run_output_work(void)
{
    g_current = &log_worker;
    unsigned guard = 0;
    while (kwork_run_one()) CHECK(++guard <= KWORK_CAPACITY);
    g_current = &vm_clock;
}
static void service_tick(void)
{
    g_ticks++;
    uint64_t at = g_ticks;
    unsigned ports = io_count, sleeps = evidence_sleeps;
    dosvm_clock_service();
    CHECK(g_ticks == at && io_count == ports && evidence_sleeps == sleeps);
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        CHECK(pit_progress[i] == g_ticks);
        CHECK(dsp_progress[i] == g_ticks * 48);
    }
}
/* fx-t23logs D2: the boot-log copy follows evidence collection: a snapshot a
 * second in a selected run that began (calibrations, the conformance battery),
 * otherwise the first one and then one a minute. fx-accdos: the serial wire
 * always gets a snapshot a second. evidence=false is an acc-t23 boot (a
 * normal PC boot, no selected run) or a hardware boot; a selected run that
 * has not begun is rec_active()==false too, as no selection at all. */
static bool evidence = true;
static void setup(bool with_fifo, bool full)
{
    rec_set_run("d05e0001");
    if (evidence) rec_emit("dosproof", "BEGIN", NULL);
    reset_uart(with_fifo);
    ring_dos_output = blackbox_dos_output = 0;
    memset(vm_slots, 0, sizeof(vm_slots));
    memset(output_snapshots, 0, sizeof(output_snapshots));
    memset(pit_progress, 0, sizeof(pit_progress));
    memset(dsp_progress, 0, sizeof(dsp_progress));
    vm_clock.state = T_RUNNING;
    g_current = &vm_clock;
    CHECK(!kwork_init());
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        vm_slots[i].key = (struct dosvm_key){i + 1, 7};
        vm_slots[i].epoch = vm_slots[i].live_epoch = 9;
        vm_slots[i].state = AUDIO_VM_ACTIVE;
        vm_slots[i].proof_log = 1000;
        vm_slots[i].proof.rate = 48000;
    }
    g_current = NULL;
    if (full) fill_queue(true);
    g_current = &vm_clock;
    ready = false; /* no TX interrupt can drain the full/stalled UART */
    evidence_wait_hook = forbidden_uart_wait;
}
static void stalled_uart(bool with_fifo, bool full, bool slow)
{
    setup(with_fifo, full);
    for (unsigned ms = 0; ms < 5000; ms++) {
        service_tick();
        unsigned ports = io_count;
        run_output_work();
        CHECK(io_count == ports && !evidence_sleeps);
        if (slow && !(ms % 100)) {
            uint32_t f = irq_save(); in_irq = true;
            serial_tick(); ready = true;
            if (irq_pending()) deliver_one();
            ready = false; in_irq = false; irq_restore(f);
        }
    }
    struct serial_stats transport; serial_snapshot(&transport);
    unsigned records = 5 * DOSVM_LIMIT * 3;   /* the wire: a snapshot a second */
    unsigned disk = (evidence ? 5 : 1) * DOSVM_LIMIT * 3;
    CHECK(ring_dos_output == disk && blackbox_dos_output == disk);
    CHECK(!evidence_sleeps && !transport.evidence_dropped);
    if (full) CHECK(transport.periodic_dropped == records && transport.dropped == records);
    else CHECK(!transport.dropped && transport.accepted == records);
    CHECK(!stats.pending);
    if (full && !slow) CHECK(transport.queued == UART_LOG_BYTES && !tx_writes);
    if (slow) CHECK(tx_writes && transport.queued > UART_LOG_BYTES - UART_EVIDENCE_BYTES);
    evidence_wait_hook = NULL;
    g_current = NULL; drain_uart();
    if (!full) CHECK(strstr(emitted, "[dos-output] vm=1 gen=7 path=sink"));
    printf("DOSPROOF serial: %s full=%u slow=%u evidence=%u, 5000 clock ticks/240000 DSP frames per slot, UART waits=0 drops=%u boot-log copies=%u PASS\n",
           with_fifo ? "16550" : "16450", full, slow, evidence, transport.periodic_dropped, ring_dos_output);
}
/* fx-accdos: 125 s of a quiet boot (acc-t23, the trial machine). Every
 * second each path's snapshot reaches the wire, so dos_output.py always has
 * one within its 3 s freshness bound and the 20 s play window holds about 20
 * of them; the boot log gets the snapshots of seconds 1, 61 and 121 only.
 * The UART drains each second, as a 115200-baud line easily does. */
static void quiet_boot_minutes(void)
{
    setup(true, false);
    unsigned wire = 0;
    for (unsigned ms = 1; ms <= 125000; ms++) {
        service_tick(); run_output_work();
        if (!(ms % 1000)) {
            evidence_wait_hook = NULL;
            uint64_t now = g_ticks;   /* the UART model's own clock advances while draining */
            g_current = NULL; emitted_count = 0; drain_uart(); g_current = &vm_clock; ready = false;
            g_ticks = now;
            evidence_wait_hook = forbidden_uart_wait;
            unsigned rows = 0;
            for (const char *line = emitted; (line = strstr(line, "[dos-output] vm=")); line++) rows++;
            CHECK(rows == DOSVM_LIMIT * 3);   /* this second's snapshot of every path */
            CHECK(strstr(emitted, "[dos-output] vm=1 gen=7 path=sink"));
            wire += rows;
        }
    }
    evidence_wait_hook = NULL;
    struct serial_stats transport; serial_snapshot(&transport);
    CHECK(wire == 125 * DOSVM_LIMIT * 3 && !transport.dropped && !evidence_sleeps);
    CHECK(ring_dos_output == 3 * DOSVM_LIMIT * 3 && blackbox_dos_output == ring_dos_output);
    g_current = NULL;
    printf("fx-accdos [dos-output] quiet boot: %u wire snapshots in 125 s (one a second per path and VM), %u boot-log copies (s 1, 61, 121) PASS\n",
           wire, ring_dos_output);
}
static void no_op(void *arg) { (void)arg; }
static void delayed_worker(void)
{
    setup(true, false);
    /* Queue saturation is bounded and accounted; the clock retries. */
    for (unsigned i = 0; i < KWORK_CAPACITY; i++) CHECK(kwork_queue(no_op, (void *)(uintptr_t)i));
    uint64_t lost = stats.lost;
    for (unsigned i = 0; i < 1000; i++) service_tick();
    CHECK(stats.lost == lost + DOSVM_LIMIT && !uart_accepted);
    run_output_work();
    uint64_t accepted = uart_accepted; /* worker's accounted queue-loss report */
    service_tick();
    CHECK(stats.pending == DOSVM_LIMIT && uart_accepted == accepted);
    for (unsigned i = 0; i < 2000; i++) service_tick();
    CHECK(stats.pending == DOSVM_LIMIT && uart_accepted == accepted); /* no mailbox overwrite/flood */
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) CHECK(output_snapshots[i].epoch == 9);
    /* Invalidate every queued generation before the worker gets CPU. */
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        vm_slots[i].epoch++;
        vm_slots[i].key.generation++;
    }
    run_output_work();
    CHECK(uart_accepted == accepted);
    service_tick(); run_output_work();
    CHECK(uart_accepted == accepted + DOSVM_LIMIT * 3 && !evidence_sleeps);
    evidence_wait_hook = NULL;
    g_current = NULL; drain_uart();
    CHECK(!strstr(emitted, "gen=7 ") && strstr(emitted, "gen=8 "));
    puts("DOSPROOF serial: full work ring counted/retried, delayed worker bounded, stale generations discarded, fresh publication recovered PASS");
}
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    for (unsigned fifo_kind = 0; fifo_kind < 2; fifo_kind++) {
        stalled_uart(fifo_kind, true, false);
        stalled_uart(fifo_kind, true, true);
        stalled_uart(fifo_kind, false, false);
    }
    delayed_worker();
    CHECK(worker_yields);
    /* Outside evidence collection: the boot log gets one snapshot of each
     * path in 5 s (the next one a minute later), not five (trial upd12n boot
     * 58); the serial wire still gets five (fx-accdos). */
    evidence = false;
    stalled_uart(true, false, false);
    stalled_uart(true, true, false);
    quiet_boot_minutes();
    puts("fx-t23logs D2 + fx-accdos [dos-output]: the wire a snapshot a second always, the boot log a second under evidence and a minute otherwise PASS");
    return 0;
}
