/* Synthetic known-answer DMA streams, not game data. The expected U8
 * predictor values below are calculated from the original DSP firmware.
 * SPDX-License-Identifier: GPL-2.0-only */
static void adpcm_expect(struct dosvm *v, uint32_t token, const uint8_t *expected, unsigned n)
{
    nsegs = 0; drain(v, token, 128);
    if (nsegs != 1 || segs[0].n != n)
        fprintf(stderr, "ADPCM cmd=%02x rate=%u segments=%u first_frames=%u expected=%u units=%u left=%u phase=%u\n",
                v->audio.sb.command, v->audio.sb.x.rate, nsegs, nsegs ? segs[0].n : 0, n,
                v->audio.sb.units, v->audio.sb.x.left, v->audio.sb.phase);
    CHECK(nsegs == 1 && segs[0].n == n);
    CHECK(segs[0].b.closed && segs[0].b.cause == 1 &&
          !(segs[0].b.flags & (DOSVM_BLOCK_UNSUPPORTED | DOSVM_BLOCK_OVERRUN)));
    for (unsigned i = 0; i < n; i++) {
        int16_t sample = ((int)expected[i] - 128) * 256;
        if (segs[0].pcm[2 * i] != sample)
            fprintf(stderr, "ADPCM sample %u: got=%d expected=%d\n", i, segs[0].pcm[2 * i], sample);
        CHECK(segs[0].pcm[2 * i] == sample && segs[0].pcm[2 * i + 1] == sample);
    }
    a_in(v, SB + 0xE);
}
static void adpcm_start(struct dosvm *v, uint8_t command, const uint8_t *bytes, unsigned n)
{
    CHECK(n && n <= 256 && !dosvm_write(v, 0x20000, bytes, n));
    dma8(v, 1, 0x20000, (uint16_t)(n - 1), false);
    dsp(v, command); dsp(v, (uint8_t)(n - 1)); dsp(v, 0);
}
static void adpcm_service(void *arg)
{
    struct dosvm *v = arg;
    if (v->audio.sb.causes & 1) { a_in(v, SB + 0xE); device_out(v, 0x20, 0x20); }
}
static void adpcm_frames(struct dosvm *v, unsigned frames)
{
    /* Sub-ms device-clock fixture, at the supported 8000 Hz rate. */
    v->audio.clock += frames; v->audio.advance_end = v->audio.clock;
    unsigned turns = 0;
    while (dosvm_audio_advance(v, 0)) CHECK(++turns <= frames);
}
static void adpcm_partial_pause(uint8_t command, const uint8_t *bytes,
                                const uint8_t *expected, unsigned count)
{
    unsigned samples = (count - 1) / 3;
    static const uint8_t steps[][13] = {
        {1,2,4,8,4,2,1},
        {1,2,4,4,8,16,16,8,4,2},
        {1,2,4,8,16,32,32,32,32,16,8,4,2},
    };
    for (unsigned mode = 0; mode < 3; mode++)
    for (unsigned packed = 0; packed < 3; packed++)
    for (unsigned split = 1; split < samples; split++)
    for (unsigned fractional = 0; fractional <= 3; fractional += 3) {
        struct dosvm *v = audio_vm_create(); uint32_t token;
        CHECK(!dosvm_audio_attach(v->info.key, &token)); dsp_reset(v);
        dsp(v, 0x41); dsp(v, 0x1F); dsp(v, 0x40);
        unsigned skip = mode == 1;
        if (skip) {
            adpcm_start(v, command, bytes, 1); adpcm_frames(v, 6);
            adpcm_expect(v, token, bytes, 1);
        }
        if (mode == 2) {
            CHECK(!dosvm_write(v, 0x20000, bytes, 4));
            dma8(v, 1, 0x20000, 3, true);
            dsp(v, 0x48); dsp(v, 3); dsp(v, 0);
            dsp(v, samples == 2 ? 0x7D : samples == 3 ? 0x7F : 0x1F);
            dsp(v, 0xDA); /* Finish only after the final packed code. */
        } else adpcm_start(v, command - skip, bytes + skip, 4 - skip);
        unsigned prefix = 1 - skip + packed * samples + split;
        unsigned units = ainfo(v).units, boundaries = ainfo(v).boundaries;
        uint64_t start = v->audio.clock;
        /* Sample-aligned and fractional pauses, including in the last byte.
         * For 2-bit reference playback prefix=8 is the review's exact 1 ms. */
        adpcm_frames(v, prefix * 6 + fractional);
        CHECK(v->audio.q.pcm_count == prefix);
        CHECK(v->audio.sb.adpcm_sample == expected[skip + prefix - 1]);
        CHECK(v->audio.sb.adpcm_step == steps[samples-2][skip+prefix-1]);
        CHECK(v->audio.sb.adpcm_left == samples - split && v->audio.sb.x.left == 3 - packed);
        CHECK(ainfo(v).units == units + 2 - skip + packed);
        CHECK(ainfo(v).boundaries == boundaries && ainfo(v).active);
        struct dosvm_dma_channel dma = v->audio.dma.ch[1];
        unsigned predictor = v->audio.sb.adpcm_sample, step = v->audio.sb.adpcm_step;
        dsp(v, 0xD0);
        nsegs = 0; drain(v, token, 128);
        CHECK(nsegs == 1 && segs[0].n == prefix && segs[0].b.closed);
        CHECK(segs[0].b.start == start + 6 && !segs[0].b.cause);
        for (unsigned k = 0; k < prefix; k++)
            CHECK(segs[0].pcm[2*k] == ((int)expected[skip+k] - 128) * 256 &&
                  segs[0].pcm[2*k+1] == segs[0].pcm[2*k]);
        adpcm_frames(v, 480);
        CHECK(!memcmp(&dma, &v->audio.dma.ch[1], sizeof(dma)));
        CHECK(v->audio.sb.adpcm_sample == predictor && v->audio.sb.adpcm_step == step);
        CHECK(!v->audio.q.pcm_count && ainfo(v).boundaries == boundaries);
        /* Cached codes must still play with DMA masked and their source
         * byte overwritten. Only the next packed byte needs DREQ. */
        uint8_t overwritten = 0;
        CHECK(!dosvm_write(v, 0x20000 + 1 - skip + packed, &overwritten, 1));
        a_out(v, 0x0A, 5); dma.masked = true;
        uint64_t resume = v->audio.clock;
        dsp(v, 0xD4); adpcm_frames(v, 5 - fractional);
        CHECK(!v->audio.q.pcm_count);
        adpcm_frames(v, 1);
        CHECK(v->audio.q.pcm_count == 1 && v->audio.sb.adpcm_sample == expected[skip+prefix]);
        CHECK(v->audio.sb.adpcm_step == steps[samples-2][skip+prefix]);
        CHECK(!memcmp(&dma, &v->audio.dma.ch[1], sizeof(dma)));
        unsigned remaining = count - skip - prefix;
        unsigned cached = samples - split;
        adpcm_frames(v, (cached - 1) * 6);
        CHECK(v->audio.q.pcm_count == cached && !v->audio.sb.adpcm_left);
        CHECK(!memcmp(&dma, &v->audio.dma.ch[1], sizeof(dma)));
        a_out(v, 0x0A, 1);
        adpcm_frames(v, (remaining - cached) * 6);
        CHECK(!ainfo(v).active && ainfo(v).boundaries == boundaries + 1);
        CHECK(ainfo(v).units == units + 4 - skip);
        CHECK(v->audio.sb.adpcm_step == steps[samples-2][count-1]);
        nsegs = 0; drain(v, token, 128);
        CHECK(nsegs == 1 && segs[0].n == remaining && segs[0].b.closed && segs[0].b.cause == 1);
        CHECK(segs[0].b.start == resume + 6 - fractional); /* Never inside the pause. */
        for (unsigned k = 0; k < remaining; k++)
            CHECK(segs[0].pcm[2*k] == ((int)expected[skip+prefix+k] - 128) * 256 &&
                  segs[0].pcm[2*k+1] == segs[0].pcm[2*k]);
        CHECK(!dosvm_audio_detach(v->info.key, token)); destroy(v, true); empty();
    }
    printf("fx-acc18 ADPCM cmd=%02x: %u partial-byte pause cases, PCM/deadlines/predictor/DMA PASS\n",
           command, 18 * (samples - 1));
    fflush(stdout);
}
static void adpcm_sustained(unsigned command)
{
    vq_begin(); audio.fifo = audio.halts = 0;
    struct dosvm *v = audio_vm_create(); unity(v); dsp_reset(v);
    vq_time(1200); vq_run(3);
    uint8_t bytes[64];
    for (unsigned i = 0; i < sizeof(bytes); i++) bytes[i] = (uint8_t[]){0x77,0xff,0,0x88}[i % 4];
    bytes[0] = 128;
    CHECK(!dosvm_write(v, 0x20000, bytes, sizeof(bytes)));
    dma8(v, 1, 0x20000, sizeof(bytes) - 1, true);
    dsp(v, 0x41); dsp(v, 0x1F); dsp(v, 0x40);
    dsp(v, 0x48); dsp(v, sizeof(bytes) - 1); dsp(v, 0); dsp(v, command);
    vq_service = adpcm_service; vq_arg = v;
    vq_run(100);
    struct dosproof_output before, after;
    CHECK(audio_vm_output(v->info.key, &before));
    vq_run(4000);
    CHECK(audio_vm_output(v->info.key, &after));
    CHECK(proof_energy_ok(&before.pcm, &after.pcm, 1000) &&
          proof_energy_ok(&before.sink, &after.sink, 1000));
    CHECK(after.starved - before.starved < (after.sink.frames - before.sink.frames) / 100 &&
          after.fifo == before.fifo && after.halts == before.halts);
    CHECK(!vstats(v).unsupported_blocks && !ainfo(v).dma_faults);
    printf("fx-acc18 ADPCM cmd=%02x: sustained PCM/sink frames=%llu/%llu, both channels audible PASS\n",
           command, (unsigned long long)(after.pcm.frames - before.pcm.frames),
           (unsigned long long)(after.sink.frames - before.sink.frames));
    destroy(v, true); vq_end(); empty();
}
static void test_audio_adpcm(void)
{
    static const struct {
        uint8_t command, bytes[4], expected[13], count;
    } vectors[] = {
        {0x75, {128, 0x77, 0xF0, 0x08}, {128,135,150,120,124,126,125}, 7},
        {0x77, {128, 0x6F, 0xFF, 0x00}, {128,131,138,132,118,90,66,74,78,80}, 10},
        {0x17, {128, 0x55, 0xFF, 0x00}, {128,129,132,138,150,126,78,30,0,16,24,28,30}, 13},
    };
    for (unsigned i = 0; i < ARRAY_SIZE(vectors); i++) {
        adpcm_partial_pause(vectors[i].command, vectors[i].bytes, vectors[i].expected, vectors[i].count);
        struct dosvm *v = audio_vm_create(); uint32_t token;
        CHECK(!dosvm_audio_attach(v->info.key, &token)); dsp_reset(v);
        dsp(v, 0x41); dsp(v, 0x1F); dsp(v, 0x40); /* 8000 decoded samples/s */
        adpcm_start(v, vectors[i].command, vectors[i].bytes, 4);
        ms(3); CHECK(!ainfo(v).active && ainfo(v).units == 4);
        adpcm_expect(v, token, vectors[i].expected, vectors[i].count);
        /* No-reference command carries the predictor across blocks. */
        static const uint8_t zero = 0;
        uint8_t final = vectors[i].expected[vectors[i].count - 1];
        uint8_t more[4] = {final, final, final, final};
        if (i == 2) { more[0] = 31; more[1] = more[2] = more[3] = 31; }
        else if (i == 1) { more[0] = more[1] = more[2] = 81; }
        adpcm_start(v, vectors[i].command - 1, &zero, 1); ms(1);
        adpcm_expect(v, token, more, i == 0 ? 2 : i == 1 ? 3 : 4);
        /* A new reference resets adaptation, even following other modes. */
        adpcm_start(v, vectors[i].command, vectors[i].bytes, 4); ms(3);
        adpcm_expect(v, token, vectors[i].expected, vectors[i].count);
        /* Reference-only blocks have one frame, not samples-per-byte frames. */
        adpcm_start(v, vectors[i].command, vectors[i].bytes, 1); ms(1);
        adpcm_expect(v, token, vectors[i].bytes, 1);
        /* Pause before any DMA byte: no elapsed playback or predictor loss. */
        adpcm_start(v, vectors[i].command, vectors[i].bytes, 4);
        dsp(v, 0xD0); unsigned units = ainfo(v).units; ms(10);
        CHECK(ainfo(v).units == units && !v->audio.q.pcm_count);
        dsp(v, 0xD4); ms(3);
        adpcm_expect(v, token, vectors[i].expected, vectors[i].count);
        /* Auto-init keeps the decoder after its FIRST reference byte. */
        uint8_t steady[] = {200,0,0,0}, first[13]; memset(first, 200, sizeof(first));
        CHECK(!dosvm_write(v, 0x20000, steady, sizeof(steady)));
        dma8(v, 1, 0x20000, 3, true); dsp(v, 0x48); dsp(v, 3); dsp(v, 0);
        dsp(v, i == 0 ? 0x7D : i == 1 ? 0x7F : 0x1F);
        unsigned boundaries = ainfo(v).boundaries;
        uint64_t start = v->audio.clock;
        adpcm_frames(v, (vectors[i].count - 1) * 6);
        CHECK(ainfo(v).boundaries == boundaries && ainfo(v).active);
        CHECK(v->audio.sb.x.left == 1);
        adpcm_frames(v, 6); CHECK(ainfo(v).boundaries == boundaries + 1);
        adpcm_expect(v, token, first, vectors[i].count);
        CHECK(segs[0].b.start == start + 6 && segs[0].b.rate == 8000);
        dsp(v, 0xDA); /* exit at the NEXT complete compressed block */
        unsigned decoded = i == 0 ? 8 : i == 1 ? 12 : 16;
        adpcm_frames(v, (decoded - 1) * 6); CHECK(ainfo(v).active);
        adpcm_frames(v, 6); CHECK(!ainfo(v).active);
        nsegs = 0; drain(v, token, 128);
        CHECK(nsegs == 1 && segs[0].n == decoded && segs[0].b.cause == 1);
        CHECK(segs[0].b.start == start + (vectors[i].count + 1) * 6);
        CHECK(segs[0].pcm[0] == ((i == 0 ? 196 : i == 1 ? 198 : 199) - 128) * 256);
        a_in(v, SB + 0xE);
        /* A queued single-cycle reference command takes effect only at the
         * auto-init boundary and resets the predictor for the new block. */
        dma8(v, 1, 0x20000, 3, true); dsp(v, i == 0 ? 0x7D : i == 1 ? 0x7F : 0x1F);
        adpcm_frames(v, 6);
        dsp(v, vectors[i].command); dsp(v, 0); dsp(v, 0);
        CHECK(v->audio.sb.next_valid && v->audio.sb.x.auto_init);
        adpcm_frames(v, vectors[i].count * 6);
        CHECK(!ainfo(v).active && !v->audio.sb.next_valid);
        nsegs = 0; drain(v, token, 128);
        CHECK(nsegs == 2 && segs[0].n == vectors[i].count && segs[1].n == 1);
        CHECK(segs[1].pcm[0] == (200 - 128) * 256 && segs[1].pcm[1] == segs[1].pcm[0]);
        a_in(v, SB + 0xE);
        /* Reset invalidates a partial compressed transfer and its predictor. */
        adpcm_start(v, vectors[i].command, steady, 4); adpcm_frames(v, 12);
        CHECK(v->audio.sb.adpcm_left == i + 1);
        dsp_reset(v); CHECK(!ainfo(v).active && !v->audio.sb.next_valid && !v->audio.sb.adpcm_left);
        nsegs = 0; drain(v, token, 128);
        CHECK(nsegs == 1 && segs[0].n == 2 && (segs[0].b.flags & DOSVM_BLOCK_ABORTED));
        uint8_t midpoint[4] = {128,128,128,128};
        adpcm_start(v, vectors[i].command - 1, &zero, 1); ms(1);
        adpcm_expect(v, token, midpoint, i == 0 ? 2 : i == 1 ? 3 : 4);
        /* Immediate replacement also drops pending packed codes. */
        dsp(v, 0x41); dsp(v, 0x1F); dsp(v, 0x40); /* Reset restored 22050 Hz. */
        adpcm_start(v, vectors[i].command, vectors[i].bytes, 4); adpcm_frames(v, 12);
        adpcm_start(v, vectors[i].command, midpoint, 1); adpcm_frames(v, 6);
        nsegs = 0; drain(v, token, 128);
        CHECK(nsegs == 2 && segs[0].n == 2 && (segs[0].b.flags & DOSVM_BLOCK_ABORTED));
        CHECK(segs[1].n == 1 && segs[1].pcm[0] == 0 && segs[1].b.cause == 1);
        CHECK(!v->audio.sb.adpcm_left && v->audio.sb.adpcm_sample == 128 && v->audio.sb.adpcm_step == 1);
        CHECK(!dosvm_audio_detach(v->info.key, token)); destroy(v, true); empty();
    }
    puts("fx-acc18 ADPCM: 2/2.6/4-bit known answers, reference and continuation, stereo publication PASS");
    adpcm_sustained(0x7D); adpcm_sustained(0x7F); adpcm_sustained(0x1F);
}
