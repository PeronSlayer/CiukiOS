/* Real SB/DMA/OPL -> production sources/mixer -> bounded sink evidence.
 * Native mixing contention must not conceal a dropped individual source. */
static bool proof_energy_ok(const struct dosproof_energy *a, const struct dosproof_energy *b, unsigned divisor)
{
    uint64_t n = b->frames - a->frames;
    if (n < 48000u * 20u) return false;
    for (unsigned c = 0; c < 2; c++)
        if (b->energy[c] - a->energy[c] < n * 16 || b->nonzero[c] - a->nonzero[c] < n / divisor) return false;
    return true;
}
static bool proof_ok(const struct dosproof_output *a, const struct dosproof_output *b)
{
    return proof_energy_ok(&a->pcm, &b->pcm, 1000) && proof_energy_ok(&a->opl, &b->opl, 10) &&
           proof_energy_ok(&a->sink, &b->sink, 1000) && b->starved-a->starved < (b->sink.frames-a->sink.frames)/100 &&
           b->fifo == a->fifo && b->halts == a->halts;
}
static void test_dosproof_irq_publication(void)
{
    vq_begin();
    CHECK(!kwork_init());
    struct dosvm *v[DOSVM_LIMIT];
    memset(output_logs, 0, sizeof(output_logs));
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        v[i] = audio_vm_create(); unity(v[i]);
        /* OPL-only source, with no subsequent DSP programming to trigger
         * the evidence. Keep a guest hardware IRQ frame in flight too. */
        cli();
        opl_note(v[i], 0);
        dosvm_audio_record(v[i], DOSVM_AUDIO_PLAY, 1, 22050, 64);
        CHECK(!cpu_flags);
        v[i]->dpmi.depth = 1; v[i]->dpmi.rec[0].flags = DPMI_RF_HWINT;
        sti();
    }
    /* Publication and the legacy trigger both run IF-off; neither prints. */
    audio_mix(vq_out, AUDIO_QUANTUM);
    g_ticks += 1000;
    cli();
    audio_vm_published(); audio_vm_delivered(vq_out, AUDIO_QUANTUM);
    for (unsigned i = 0; i < DOSVM_LIMIT; i++)
        dosvm_audio_record(v[i], DOSVM_AUDIO_PLAY, 1, 22050, 64);
    audio_vm_output_poll(); /* even an accidental caller cannot print here */
    CHECK(!cpu_flags);
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) CHECK(!output_logs[i][0]);
    sti();
    dosvm_clock_service(); /* production IF-enabled task path, no trap */
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) CHECK(!output_logs[i][0]);
    vm_work_drain(); /* formatting belongs only to the existing worker */
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        struct dosproof_output out;
        CHECK(audio_vm_output(dosvm_key(v[i]), &out) && out.sink.frames == AUDIO_QUANTUM);
        for (unsigned p = 0; p < 3; p++) {
            CHECK(output_logs[i][p] == 1);
            CHECK(strstr(output_record[i][p], "frames=256 "));
        }
        CHECK(output_at[i] == g_ticks);
    }
    dosvm_clock_service();
    vm_work_drain();
    g_ticks += 999; dosvm_clock_service(); vm_work_drain();
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) CHECK(output_logs[i][2] == 1);
    g_ticks++; dosvm_clock_service(); vm_work_drain();
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        CHECK(output_logs[i][2] == 2 && g_ticks-output_at[i] < 3000);
        v[i]->dpmi.depth = 0;
        destroy(v[i], true);
    }
    g_ticks += 1000; dosvm_clock_service(); vm_work_drain();
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) CHECK(output_logs[i][2] == 2);
    struct dosvm *fresh = audio_vm_create();
    dosvm_clock_service(); vm_work_drain(); CHECK(output_logs[0][2] == 2);
    g_ticks += 1000; dosvm_clock_service(); vm_work_drain();
    CHECK(output_logs[0][2] == 3 && strstr(output_record[0][2], "frames=0 "));
    destroy(fresh, true); vq_end(); empty();
    puts("DOSPROOF publication: IF-off device trigger -> IF-on clock snapshot -> periodic device-work emission, all slots, OPL-only/idle/guest IRQ, 1 Hz, final snapshot and generation reuse PASS");
}
/* fx-accdos: a quiet boot (no selected run: acc-t23 boots as a normal PC,
 * as the trial machine does) keeps a snapshot a second on the serial wire,
 * which dos_output.py's freshness gate reads; the boot log gets the first
 * one and then one a minute (fx-t23logs D2). Before the fix the wire, too,
 * got one a minute and acc-t23's DOS play steps timed out. */
static void test_dosproof_quiet_wire(void)
{
    vq_begin();
    CHECK(!kwork_init());
    bool was = evidence_active; evidence_active = false;
    memset(output_logs, 0, sizeof(output_logs)); wire_logs = 0;
    struct dosvm *v = audio_vm_create(); unity(v);
    for (unsigned second = 1; second <= 125; second++) {
        g_ticks += 1000; dosvm_clock_service(); vm_work_drain();
        for (unsigned p = 0; p < 3; p++) CHECK(output_logs[0][p] == second);
        CHECK(output_at[0] == g_ticks);   /* never older than one second */
        unsigned disk = second >= 121 ? 3 : second >= 61 ? 2 : 1;
        CHECK(wire_logs == (second - disk) * 3);
    }
    evidence_active = true;   /* a selected run: every snapshot is also on disk */
    for (unsigned second = 0; second < 5; second++) { g_ticks += 1000; dosvm_clock_service(); vm_work_drain(); }
    CHECK(output_logs[0][2] == 130 && wire_logs == 122 * 3);
    evidence_active = was;
    destroy(v, true); vq_end(); empty();
    puts("DOSPROOF quiet boot: [dos-output] a second on the serial wire, the boot-log copy at start and once a minute (fx-t23logs D2), every second in a selected run PASS");
}
static void test_dosproof_output(void)
{
    test_dosproof_irq_publication();
    test_dosproof_quiet_wire();
    for (unsigned fault = 0; fault < 12; fault++) {
        vq_begin(); audio.fifo = audio.halts = 0;
        struct dosvm *v = audio_vm_create(); struct dosvm_key key = dosvm_key(v);
        unity(v); dsp_reset(v); vq_time(1200); vq_run(3);
        struct vg g = {v, 0x30000, 0, 0, 0, 0, 64, true, true};
        vq_service = vg_service; vq_arg = &g;
        if (fault != 6) vg_start(&g, 22050);
        if (fault != 7) opl_note(v, 0);
        /* A competing native stream stays audible in every fault variant. */
        static struct audio_frame native_frames[2][1024];
        for (unsigned i = 0; i < 1024; i++) native_frames[0][i] = native_frames[1][i] = (struct audio_frame){1000, -1000};
        struct audio_stream native = {.rate=48000, .channels=2, .format=CIUKI_AUDIO_S16LE, .gain={100,100},
                                      .configured=true, .started=true, .ring={native_frames[0],native_frames[1]}};
        audio.streams[0] = &native;
        vq_run(100);
        struct dosproof_output before, after;
        CHECK(audio_vm_output(key, &before));
        if (fault == 1) audio.master.mute = true;
        if (fault == 2) { mixer_w(v, 0x32, 0); mixer_w(v, 0x33, 0); }
        if (fault == 3) { mixer_w(v, 0x34, 0); mixer_w(v, 0x35, 0); }
        if (fault == 4) mixer_w(v, 0x33, 0);
        if (fault == 5) mixer_w(v, 0x35, 0);
        for (unsigned q = 0; q < 4000; q++) {
            native.queued = AUDIO_RING;
            audio.played_output = audio.output - (audio.lead_periods-1)*AUDIO_QUANTUM;
            audio_mix(vq_out, AUDIO_QUANTUM);
            if (fault == 8) memset(vq_out, 0, sizeof(vq_out));
            if (fault != 9) { audio_vm_published(); audio_vm_delivered(vq_out, AUDIO_QUANTUM); }
            if (fault == 10) audio.fifo++;
            if (fault == 11) audio.halts++;
            vq_time(AUDIO_QUANTUM);
        }
        CHECK(audio_vm_output(key, &after));
        CHECK(proof_ok(&before, &after) == (fault == 0));
        audio.streams[0] = 0;
        /* Teardown discards unpublished samples and stale generation reads. */
        audio_mix(vq_out, AUDIO_QUANTUM);
        vq_service = 0; vq_arg = 0;
        destroy(v, true);
        CHECK(!audio_vm_output(key, &after));
        audio_vm_delivered(vq_out, AUDIO_QUANTUM);
        struct dosvm *fresh = audio_vm_create(); struct dosvm_key next = dosvm_key(fresh);
        CHECK(next.id == key.id && next.generation != key.generation);
        vq_run(3);
        CHECK(!audio_vm_output(key, &after) && audio_vm_output(next, &after));
        CHECK(!after.pcm.energy[0] && !after.pcm.energy[1] && !after.opl.energy[0] && !after.opl.energy[1]);
        CHECK(!after.sink.energy[0] && !after.sink.energy[1]);
        destroy(fresh, true); vq_run(2); vq_end(); empty();
    }
    puts("DOSPROOF output: 12 sustained 21s sink replays, PCM/OPL mute/drop/channel, master mute, sink silence/drop, FIFO/halt, native contention and teardown PASS");
}
