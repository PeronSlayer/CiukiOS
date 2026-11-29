/* f3-05 T0 "DOS audio" state parts: production SB16 DSP/mixer, 8237A, OPL3
 * and the F4 queues through dosvm_io/v86_io and dosvm_tick, with a fake output
 * clock. Migrates the audio cases of src/vm/test_guest_peripherals.cpp.
 * Included by dosvm_test.c after dosvm_devices_test.inc (device_in/out). */
#define SB 0x220u
static void a_out(struct dosvm *v, uint16_t p, uint8_t b) { device_out(v, p, b); }
static uint8_t a_in(struct dosvm *v, uint16_t p) { return device_in(v, p); }
static void dsp(struct dosvm *v, uint8_t b) { CHECK(!(a_in(v, SB + 0xC) & 0x80)); a_out(v, SB + 0xC, b); }
static uint8_t dsp_read(struct dosvm *v) { CHECK(a_in(v, SB + 0xE) & 0x80); return a_in(v, SB + 0xA); }
static void dsp_reset(struct dosvm *v)
{
    a_out(v, SB + 6, 1); CHECK(a_in(v, SB + 0xC) == 0xFF); a_out(v, SB + 6, 0);
    CHECK(dsp_read(v) == 0xAA); CHECK(!(a_in(v, SB + 0xE) & 0x80));
}
static void mixer_w(struct dosvm *v, uint8_t i, uint8_t x) { a_out(v, SB + 4, i); a_out(v, SB + 5, x); }
static uint8_t mixer_r(struct dosvm *v, uint8_t i) { a_out(v, SB + 4, i); return a_in(v, SB + 5); }
static void opl_w(struct dosvm *v, uint16_t base, unsigned bank, uint8_t reg, uint8_t x)
{ a_out(v, base + bank * 2, reg); a_out(v, base + bank * 2 + 1, x); }
static void ms(unsigned n) { for (unsigned i = 0; i < n; i++) { g_ticks++; host_clock_tick(); } }
static void dma8(struct dosvm *v, unsigned ch, uint32_t address, uint16_t count, bool autoinit)
{
    static const uint8_t page[4] = {0x87, 0x83, 0x81, 0x82};
    a_out(v, 0x0A, 4 | ch); a_out(v, 0x0C, 0);
    a_out(v, ch * 2, address); a_out(v, ch * 2, address >> 8);
    a_out(v, ch * 2 + 1, count); a_out(v, ch * 2 + 1, count >> 8);
    a_out(v, page[ch], address >> 16);
    a_out(v, 0x0B, 0x48 | ch | (autoinit ? 0x10 : 0)); a_out(v, 0x0A, ch);
}
static void dma16(struct dosvm *v, unsigned ch, uint32_t address, uint16_t words, bool autoinit)
{
    static const uint8_t page[4] = {0, 0x8B, 0x89, 0x8A};
    unsigned c = ch & 3;
    a_out(v, 0xD4, 4 | c); a_out(v, 0xD8, 0);
    a_out(v, 0xC0 + c * 4, address >> 1); a_out(v, 0xC0 + c * 4, address >> 9);
    a_out(v, 0xC2 + c * 4, words); a_out(v, 0xC2 + c * 4, words >> 8);
    a_out(v, page[c], (address >> 16) & 0xFE);
    a_out(v, 0xD6, 0x48 | c | (autoinit ? 0x10 : 0)); a_out(v, 0xD4, c);
}
static struct dosvm *audio_vm_create(void)
{
    struct dosvm *v = create(); CHECK(!dosvm_boot(v)); v->monitor.vif = false;
    device_pic_reset(v, 1); device_out(v, 0x21, 0xDF); device_out(v, 0xA1, 0xFF); /* IRQ5 only: the SB16's factory line (fx-sbirq5) */
    v->monitor.pic[0].irr = 0;
    return v;
}
static struct dosvm_audio_info ainfo(struct dosvm *v) { struct dosvm_audio_info i; CHECK(dosvm_audio_info(dosvm_key(v), &i)); return i; }

/* Fake F4 consumer: drains segments in small fetches (partial segments kept). */
struct a_seg { struct dosvm_audio_block b; int16_t pcm[4096 * 2]; unsigned n, first; };
static struct a_seg segs[80];
static unsigned nsegs;
static void drain(struct dosvm *v, uint32_t token, unsigned quantum)
{
    for (;;) {
        struct dosvm_audio_block b; int16_t buf[1024]; CHECK(quantum <= 512);
        int n = dosvm_audio_fetch(dosvm_key(v), token, &b, buf, quantum);
        if (n == -EAGAIN) return;
        CHECK(n >= 0 && (unsigned)n <= quantum);
        struct a_seg *s = nsegs && segs[nsegs - 1].b.sequence == b.sequence && segs[nsegs - 1].b.start == b.start &&
                          !segs[nsegs - 1].b.closed ? &segs[nsegs - 1] : 0;
        if (!s) { CHECK(nsegs < ARRAY_SIZE(segs)); s = &segs[nsegs++]; memset(s, 0, sizeof(*s)); s->first = b.offset; }
        CHECK(b.offset == s->first + s->n && s->n + (unsigned)n <= 4096); /* first > 0: continued from an earlier drain */
        memcpy(s->pcm + s->n * 2, buf, (size_t)n * 4); s->n += (unsigned)n; s->b = b;
        if (!n && !b.closed) return; /* open segment, nothing new */
    }
}

static void test_audio_detect(void)
{
    struct dosvm *v = audio_vm_create(), *w = create();
    dsp_reset(v);
    dsp(v, 0xE1); CHECK(dsp_read(v) == 4 && dsp_read(v) == 5);
    dsp(v, 0xE0); dsp(v, 0x55); CHECK(dsp_read(v) == 0xAA);
    dsp(v, 0xE4); dsp(v, 0x5A); dsp(v, 0xE8); CHECK(dsp_read(v) == 0x5A);
    dsp(v, 0xD8); CHECK(dsp_read(v) == 0x00);
    dsp(v, 0xD1); dsp(v, 0xD8); CHECK(dsp_read(v) == 0xFF);
    dsp(v, 0xD3); dsp(v, 0xD8); CHECK(dsp_read(v) == 0x00);
    dsp(v, 0xE3); { const char *c = "COPYRIGHT (C) CREATIVE TECHNOLOGY LTD, 1992."; while (*c) CHECK(dsp_read(v) == (uint8_t)*c++); CHECK(dsp_read(v) == 0); }
    CHECK(a_in(v, SB + 0xA) == 0); /* empty: last byte again */
    /* BLASTER=A220 I5 D1 H5 T6 (CIUKIDOS environment) agrees with 80h/81h (fx-sbirq5: 80h = 02h, IRQ 5). */
    CHECK(mixer_r(v, 0x80) == 0x02 && mixer_r(v, 0x81) == 0x22 && mixer_r(v, 0x82) == 0x20);
    CHECK(mixer_r(v, 0x30) == 0xF8 && mixer_r(v, 0x31) == 0xF8 && mixer_r(v, 0x22) == 0xFF && mixer_r(v, 0x04) == 0xFF);
    CHECK(mixer_r(v, 0x3C) == 0x1F && mixer_r(v, 0x3D) == 0x15 && mixer_r(v, 0x3E) == 0x0B && mixer_r(v, 0x44) == 0x80);
    CHECK(mixer_r(v, 0x36) == 0xF8 && mixer_r(v, 0x28) == 0xFF && mixer_r(v, 0x0A) == 0);
    mixer_w(v, 0x22, 0xA5); CHECK(mixer_r(v, 0x30) == 0xA8 && mixer_r(v, 0x31) == 0x50 && mixer_r(v, 0x22) == 0xA5);
    mixer_w(v, 0x32, 0xFF); CHECK(mixer_r(v, 0x32) == 0xF8 && (mixer_r(v, 0x04) >> 4) == 0xF);
    mixer_w(v, 0x3B, 0xFF); CHECK(mixer_r(v, 0x3B) == 0xC0);
    mixer_w(v, 0x0A, 5); CHECK(mixer_r(v, 0x0A) == 5);
    uint32_t word = 0xE834; CHECK(!v86_io(&v->monitor, SB + 4, 2, true, &word) && mixer_r(v, 0x34) == 0xE8); /* index/data word idiom */
    struct dosvm_audio_info i = ainfo(v); CHECK(i.master[0] == 0x15 && i.master[1] == 0x0A && i.voice[0] == 31 && i.fm[0] == 29);
    mixer_w(v, 0x00, 0); CHECK(mixer_r(v, 0x30) == 0xF8 && mixer_r(v, 0x34) == 0xF8 && mixer_r(v, 0x80) == 0x02);
    mixer_w(v, 0x22, 0); mixer_w(v, 0x04, 0); mixer_w(v, 0x26, 0); mixer_w(v, 0x28, 0);
    CHECK(!mixer_r(v,0x30) && !mixer_r(v,0x32) && !mixer_r(v,0x34) && !mixer_r(v,0x36));
    mixer_w(v,0x00,0);
    unsigned bad = ainfo(v).unsupported;
    mixer_w(v, 0x80, 0x02); CHECK(v->audio.sb.irq == 5 && mixer_r(v, 0x80) == 0x02);
    mixer_w(v, 0x80, 0x06); CHECK(v->audio.sb.irq == 5 && ainfo(v).unsupported == bad + 1);
    mixer_w(v, 0x80, 0x04); CHECK(v->audio.sb.irq == 7 && mixer_r(v, 0x80) == 0x04);   /* a title may select the former default */
    mixer_w(v, 0x80, 0x02); CHECK(v->audio.sb.irq == 5 && mixer_r(v, 0x80) == 0x02);
    mixer_w(v, 0x81, 0x41); CHECK(v->audio.sb.dma8 == 0 && v->audio.sb.dma16 == 6 && mixer_r(v, 0x81) == 0x41);
    mixer_w(v, 0x81, 0x02); CHECK(v->audio.sb.dma8 == 1 && v->audio.sb.dma16 == 1 && mixer_r(v, 0x81) == 0x02);
    mixer_w(v, 0x81, 0x60); CHECK(v->audio.sb.dma8 == 1 && ainfo(v).unsupported == bad + 2);
    mixer_w(v, 0x81, 0x22);
    mixer_w(v, 0x82, 0xFF); CHECK(mixer_r(v, 0x82) == 0x20);
    /* Unclaimed SB offsets and wide reads are byte cycles of an 8-bit bus. */
    CHECK(a_in(v, SB + 7) == 0xFF && a_in(v, SB + 0xB) == 0xFF);
    uint32_t wide = 0; CHECK(!v86_io(&v->monitor, SB + 0xC, 2, false, &wide) && (wide & 0xFF) == 0x7F);
    /* The second VM's device is untouched by all of the above. */
    CHECK(w->audio.sb.irq == 5 && w->audio.sb.mixer[0x30] == 0xF8 && !w->audio.sb.out_count && w->audio.sb.mixer[0x34] == 0xF8);
    destroy(v, true); destroy(w, true); empty();
}

static void test_audio_dma8_single(void)
{
    /* Migrated cvgp test_sb_dma: 4 bytes, DSP 4.xx speaker off still plays. */
    struct dosvm *v = audio_vm_create(); struct dosvm_key key = dosvm_key(v); uint32_t token;
    const uint32_t physical = 0x12340; const uint8_t data[4] = {0, 64, 192, 255};
    CHECK(!dosvm_write(v, physical, data, 4));
    CHECK(!dosvm_audio_attach(key, &token) && token);
    dsp_reset(v);
    dma8(v, 1, physical, 3, false);
    dsp(v, 0xD3); dsp(v, 0x41); dsp(v, 0x1F); dsp(v, 0x40); /* 8000 Hz */
    dsp(v, 0x14); dsp(v, 3); dsp(v, 0);
    CHECK(v->audio.sb.x.active && ainfo(v).active && ainfo(v).bits == 8);
    ms(1);
    struct dosvm_audio_info i = ainfo(v);
    CHECK(!i.active && i.boundaries == 1 && i.irq_edges == 1 && i.units == 4 && i.causes == 1);
    CHECK((v->monitor.pic[0].irr & 0x20) && v86_irq_pending(&v->monitor) == 5);
    CHECK(a_in(v, 0x08) & 2); CHECK(!(a_in(v, 0x08) & 2)); /* TC bit clears on read */
    CHECK(v->audio.dma.ch[1].masked && v->audio.dma.ch[1].count == 0xFFFF);
    nsegs = 0; drain(v, token, 3);
    CHECK(nsegs == 1 && segs[0].n == 4 && segs[0].b.closed && segs[0].b.cause == 1 && segs[0].b.rate == 8000);
    CHECK(segs[0].b.flags == DOSVM_BLOCK_COMPLETE && segs[0].b.sequence == 1 && segs[0].b.generation == key.generation);
    CHECK(segs[0].b.format == 0 && segs[0].b.start == 6); /* first frame completes 125 us = 6 frames in */
    const int16_t want[4] = {-32768, -16384, 16384, 32512};
    for (unsigned k = 0; k < 4; k++) CHECK(segs[0].pcm[k * 2] == want[k] && segs[0].pcm[k * 2 + 1] == want[k]);
    CHECK(dosvm_pic_ack(&v->monitor) == 0x0D);
    CHECK(mixer_r(v, 0x82) == 0x21);
    CHECK(a_in(v, SB + 0xE) == 0x7F && mixer_r(v, 0x82) == 0x20 && ainfo(v).services == 1);
    device_out(v, 0x20, 0x20);
    dsp(v, 0xF3); CHECK(mixer_r(v, 0x82) == 0x22 && (v->monitor.pic[0].irr & 0x20) && ainfo(v).forced == 1);
    /* fx-dukeirq: the DSP line fell before INTA, so the 8259A's transparent
     * request latch drops the request (data sheet, Figure 9; VPICD_Clear_
     * Int_Request); an INTA now finds none: default IR7, no ISR bit. */
    a_in(v, SB + 0xF); CHECK(mixer_r(v, 0x82) == 0x20 && !(v->monitor.pic[0].irr & 0x20));
    CHECK(dosvm_pic_ack(&v->monitor) == 0x0F && !(v->monitor.pic[0].isr & 0x80)); device_out(v, 0x20, 0x20); /* the 8259's default vector base+7, whatever IRQ the card uses */
    ms(5); CHECK(ainfo(v).frames == 4); /* a stopped DSP produces nothing */
    unsigned bad = ainfo(v).unsupported;
    dsp(v, 0x20); CHECK(dsp_read(v) == 0x80 && ainfo(v).unsupported == bad + 1); /* direct ADC midpoint only */
    dsp(v, 0x24); dsp(v, 3); dsp(v, 0); dsp(v, 0xCC); dsp(v, 0); dsp(v, 3); dsp(v, 0);
    ms(2); CHECK(!ainfo(v).active && ainfo(v).unsupported == bad + 3 && ainfo(v).boundaries == 1);
    /* An address outside the VM fails locally: no IRQ, DSP usable, VM alive. */
    CHECK(!dosvm_audio_detach(key, token) && dosvm_audio_fetch(key, token, &segs[0].b, segs[0].pcm, 1) == -EINVAL);
    dma8(v, 1, 0xFFFFF0, 3, false); dsp(v, 0xD1); dsp(v, 0x14); dsp(v, 3); dsp(v, 0);
    ms(2); i = ainfo(v);
    CHECK(!i.active && i.dma_faults == 1 && i.last_error == DOSVM_AUDIO_DMA_FAULT && i.boundaries == 1 && !(v->monitor.pic[0].irr & 0x20));
    CHECK(dosvm_valid(key) && i.frames == 4 && !i.discarded_frames);
    dsp_reset(v); CHECK(mixer_r(v, 0x82) == 0x20);
    /* A write-type channel (I/O to memory) is refused as a mode error. */
    dma8(v, 1, physical, 3, false); a_out(v, 0x0B, 0x45); dsp(v, 0x14); dsp(v, 3); dsp(v, 0); ms(1);
    CHECK(ainfo(v).last_error == DOSVM_AUDIO_DMA_MODE && ainfo(v).dma_faults == 2 && !ainfo(v).active);
    destroy(v, true); CHECK(dosvm_audio_attach(key, &token) == -EINVAL && !dosvm_audio_info(key, &i)); empty();
}

/* One complete transfer of every advertised PCM layout; checks decoding,
 * frame count, cause and nominal duration on the 48 kHz timeline. */
static void audio_mode(struct dosvm *v, uint32_t token, uint8_t cmd, uint8_t mode, unsigned units, const uint8_t *bytes, unsigned nbytes)
{
    bool bits16 = cmd < 0xC0, stereo = mode & 0x20, sign = mode & 0x10, autoinit = cmd & 4;
    uint32_t address = 0x20000;
    CHECK(!dosvm_write(v, address, bytes, nbytes));
    if (bits16) dma16(v, 5, address, (uint16_t)(nbytes / 2 - 1), autoinit); else dma8(v, 1, address, (uint16_t)(nbytes - 1), autoinit);
    uint32_t edges = ainfo(v).irq_edges, boundaries = ainfo(v).boundaries;
    dsp(v, 0x41); dsp(v, 0x56); dsp(v, 0x22); /* 22050 */
    dsp(v, cmd); dsp(v, mode); dsp(v, (uint8_t)(units - 1)); dsp(v, (uint8_t)((units - 1) >> 8));
    if (autoinit) {
        CHECK(ainfo(v).auto_init); dsp(v, bits16 ? 0xD9 : 0xDA); /* exit at the end of this block */
        for (unsigned t = 0; t < 40 && ainfo(v).active; t++) { ms(1); a_in(v, SB + (bits16 ? 0xF : 0xE)); }
    } else ms(20);
    struct dosvm_audio_info i = ainfo(v);
    CHECK(!i.active && i.irq_edges == edges + 1 && i.boundaries == boundaries + 1);
    a_in(v, SB + 0xE); a_in(v, SB + 0xF); v->monitor.pic[0].irr = 0;
    nsegs = 0; drain(v, token, 7);
    CHECK(nsegs >= 1);
    struct a_seg *s = &segs[0];
    unsigned frames = stereo ? units / 2 : units;
    CHECK(s->n == frames && s->b.closed && s->b.cause == (bits16 ? 2 : 1) && s->b.rate == 22050);
    CHECK(s->b.format == ((bits16 ? DOSVM_FORMAT_16BIT : 0) | (sign ? DOSVM_FORMAT_SIGNED : 0) | (stereo ? DOSVM_FORMAT_STEREO : 0)));
    for (unsigned f = 0; f < frames; f++) for (unsigned c = 0; c < 2; c++) {
        unsigned unit = stereo ? f * 2 + c : f;
        int32_t x;
        if (bits16) { uint16_t w = (uint16_t)(bytes[unit * 2] | (bytes[unit * 2 + 1] << 8)); x = sign ? (int16_t)w : (int32_t)w - 32768; }
        else x = sign ? (int8_t)bytes[unit] * 256 : ((int)bytes[unit] - 128) * 256;
        CHECK(s->pcm[f * 2 + c] == x);
    }
}
static void test_audio_modes(void)
{
    struct dosvm *v = audio_vm_create(); struct dosvm_key key = dosvm_key(v); uint32_t token;
    CHECK(!dosvm_audio_attach(key, &token)); dsp_reset(v);
    uint8_t bytes[64]; for (unsigned i = 0; i < sizeof(bytes); i++) bytes[i] = (uint8_t)(i * 37 + 11);
    for (unsigned bits16 = 0; bits16 < 2; bits16++) for (unsigned autoinit = 0; autoinit < 2; autoinit++)
        for (unsigned mode = 0; mode < 4; mode++) {
            uint8_t cmd = (uint8_t)((bits16 ? 0xB0 : 0xC0) | (autoinit ? 6 : 0));
            audio_mode(v, token, cmd, (uint8_t)(mode << 4), bits16 ? 16 : 32, bytes, bits16 ? 32 : 32);
        }
    /* 16-bit data on the 8-bit channel (81h without a high DMA). */
    mixer_w(v, 0x81, 0x02);
    dma8(v, 1, 0x20000, 15, false); CHECK(!dosvm_write(v, 0x20000, bytes, 16));
    dsp(v, 0xB0); dsp(v, 0x10); dsp(v, 7); dsp(v, 0); ms(2);
    nsegs = 0; drain(v, token, 64);
    CHECK(nsegs == 1 && segs[0].n == 8 && segs[0].b.cause == 2 && segs[0].pcm[2] == (int16_t)(bytes[2] | (bytes[3] << 8)));
    a_in(v, SB + 0xF); mixer_w(v, 0x81, 0x22);
    /* Legacy 14h with SB Pro stereo (mixer 0Eh) and a stereo time constant:
     * TC = 256 - 1000000/(2 x 11025) gives 11111 frames/s. */
    mixer_w(v, 0x0E, 0x02); dsp(v, 0x40); dsp(v, 211);
    dma8(v, 1, 0x20000, 7, false); dsp(v, 0x14); dsp(v, 7); dsp(v, 0); ms(2);
    nsegs = 0; drain(v, token, 64);
    CHECK(nsegs == 1 && segs[0].n == 4 && segs[0].b.rate == 11111 && segs[0].b.format == DOSVM_FORMAT_STEREO);
    CHECK(segs[0].pcm[0] == ((int)bytes[0] - 128) * 256 && segs[0].pcm[1] == ((int)bytes[1] - 128) * 256);
    mixer_w(v, 0x0E, 0); a_in(v, SB + 0xE);
    /* 80h silence: frames of zero, 8-bit cause, flagged SILENCE. */
    dsp(v, 0x41); dsp(v, 0x1F); dsp(v, 0x40); dsp(v, 0x80); dsp(v, 79); dsp(v, 0); ms(9);
    CHECK(ainfo(v).active); ms(2); CHECK(!ainfo(v).active && (ainfo(v).causes & 1));
    nsegs = 0; drain(v, token, 128);
    CHECK(nsegs == 1 && segs[0].n == 80 && (segs[0].b.flags & DOSVM_BLOCK_SILENCE) && segs[0].b.cause == 1 && !segs[0].pcm[10]);
    a_in(v, SB + 0xE);
    /* ADPCM keeps DMA, timing and IRQ (4-bit: 2 samples per byte). */
    dma8(v, 1, 0x20000, 9, false); dsp(v, 0x74); dsp(v, 9); dsp(v, 0);
    ms(2); CHECK(ainfo(v).active); ms(1); CHECK(!ainfo(v).active && ainfo(v).adpcm_blocks == 1);
    nsegs = 0; drain(v, token, 128);
    CHECK(nsegs == 1 && segs[0].n == 20 && !(segs[0].b.flags & DOSVM_BLOCK_UNSUPPORTED));
    a_in(v, SB + 0xE);
    /* Direct DAC: timestamped events, no PCM. */
    struct dosvm_audio_event e[4];
    while (dosvm_audio_events(key, token, e, 4) > 0) {}
    dsp(v, 0x10); dsp(v, 0x90); ms(1); dsp(v, 0x10); dsp(v, 0x70);
    CHECK(dosvm_audio_events(key, token, e, 4) == 2 && e[0].kind == DOSVM_EVENT_DAC && e[0].value == 0x90 && e[1].value == 0x70 &&
          e[1].clock == e[0].clock + 48 && e[0].generation == key.generation && ainfo(v).direct_dac == 2);
    /* High-speed 90h: commands ignored until reset; reset restores the rate. */
    dsp(v, 0x40); dsp(v, 233); dsp(v, 0x48); dsp(v, 63); dsp(v, 0);
    uint8_t ring[128]; memset(ring, 0x80, sizeof(ring)); CHECK(!dosvm_write(v, 0x20000, ring, 128));
    dma8(v, 1, 0x20000, 127, true); dsp(v, 0x90);
    CHECK(ainfo(v).highspeed && ainfo(v).active);
    unsigned ignored = ainfo(v).unsupported; dsp(v, 0xD0); dsp(v, 0xDA); CHECK(ainfo(v).unsupported == ignored + 2 && !ainfo(v).paused);
    ms(3); a_in(v, SB + 0xE);
    dsp_reset(v); CHECK(!ainfo(v).active && !ainfo(v).highspeed && v->audio.sb.rate == 1000000u / 23u && v->audio.sb.rate_from_tc);
    CHECK(mixer_r(v, 0x82) == 0x20);
    nsegs = 0; drain(v, token, 512); CHECK(nsegs >= 1);
    destroy(v, true); empty();
}

/* Simulated guest: deliver the SB IRQ when eligible, refill the half just
 * played with the next sequence number, acknowledge, EOI. */
struct a_guest { struct dosvm *v; uint32_t buffer; unsigned half, units, seq, serviced, stop_at; bool bits16, eligible; };
static unsigned a_refill_value(unsigned seq) { return 0x20 + seq; }
static void a_fill(struct a_guest *g, unsigned half, unsigned seq)
{
    uint8_t b[256]; unsigned n = g->units * (g->bits16 ? 2 : 1);
    for (unsigned i = 0; i < n; i++) b[i] = g->bits16 ? (i & 1 ? (uint8_t)seq : 0) : (uint8_t)a_refill_value(seq);
    CHECK(!dosvm_write(g->v, g->buffer + half * n, b, n));
}
static void a_service(struct a_guest *g)
{
    struct dosvm *v = g->v;
    for (unsigned guard = 0; guard < 64 && g->eligible && v86_irq_pending(&v->monitor) == 5; guard++) {
        CHECK(dosvm_pic_ack(&v->monitor) == 0x0D);
        uint8_t status = mixer_r(v, 0x82);
        CHECK(status & (g->bits16 ? 2 : 1));
        g->serviced++;
        a_fill(g, g->half, g->seq++); g->half ^= 1;
        if (g->serviced == g->stop_at) dsp(v, g->bits16 ? 0xD9 : 0xDA);
        a_in(v, SB + (g->bits16 ? 0xF : 0xE));
        device_out(v, 0x20, 0x20);
    }
}
static void test_audio_double_buffer(void)
{
    /* Timer-driven 64-unit double buffer: a responsive guest gets a service
     * opportunity every millisecond, before the DMA wraps onto that half. */
    struct dosvm *v = audio_vm_create(); struct dosvm_key key = dosvm_key(v); uint32_t token;
    CHECK(!dosvm_audio_attach(key, &token)); dsp_reset(v);
    struct a_guest g = { v, 0x30000, 0, 64, 0, 0, 31, false, true };
    a_fill(&g, 0, g.seq++); a_fill(&g, 1, g.seq++);
    dma8(v, 1, g.buffer, 127, true);
    dsp(v, 0x41); dsp(v, 0x56); dsp(v, 0x22); dsp(v, 0x48); dsp(v, 63); dsp(v, 0); dsp(v, 0x1C);
    nsegs = 0;
    for (unsigned step = 0; step < 100 && ainfo(v).active; step++) {
        ms(1); a_service(&g);
        drain(v, token, 50); /* output quantum smaller than a block: partial fetches */
    }
    a_service(&g); drain(v, token, 50);
    struct dosvm_audio_info i = ainfo(v);
    CHECK(!i.active && i.boundaries == 32 && g.serviced == 32 && i.services == 32 && !i.late && !i.stale_blocks);
    CHECK(i.units == 2048 && nsegs == 32);
    for (unsigned k = 0; k < 32; k++) {
        CHECK(segs[k].b.sequence == k + 1 && segs[k].n == 64 && segs[k].b.closed && segs[k].b.cause == 1 && segs[k].b.flags == DOSVM_BLOCK_COMPLETE);
        for (unsigned f = 0; f < 64; f++) CHECK(segs[k].pcm[f * 2] == ((int)a_refill_value(k) - 128) * 256);
        if (k) { uint64_t d = segs[k].b.start - segs[k - 1].b.start; CHECK(d == 139 || d == 140); }
    }
    CHECK(segs[31].b.start - segs[0].b.start == 4318 || segs[31].b.start - segs[0].b.start == 4319);
    /* The same program without service chances: guest
     * never eligible. Blocks keep nominal pace, late and stale are counted,
     * exactly one edge and one pending request, guest IF never forced. */
    dsp_reset(v); v->monitor.pic[0].irr = 0; nsegs = 0;
    g = (struct a_guest){ v, 0x30000, 0, 64, 0, 0, 0, false, false };
    a_fill(&g, 0, g.seq++); a_fill(&g, 1, g.seq++);
    dma8(v, 1, g.buffer, 127, true); dsp(v, 0x48); dsp(v, 63); dsp(v, 0); dsp(v, 0x1C);
    uint32_t edges = ainfo(v).irq_edges, before = ainfo(v).boundaries;
    for (unsigned t = 0; t < 100; t++) { ms(1); drain(v, token, 512); }
    i = ainfo(v);
    CHECK(i.boundaries - before >= 33 && i.boundaries - before <= 35); /* 100 ms / 2.902 ms */
    CHECK(i.irq_edges == edges + 1 && (v->monitor.pic[0].irr & 0x20) && !v->monitor.pic[0].isr && i.causes == 1 && !v->monitor.vif);
    CHECK(i.late >= 30 && i.stale_blocks >= 30 && (segs[3].b.flags & DOSVM_BLOCK_STALE) && (segs[3].b.flags & DOSVM_BLOCK_LATE));
    CHECK(segs[2].pcm[0] == ((int)a_refill_value(0) - 128) * 256); /* stale half replayed, as the card would */
    dsp_reset(v); v->monitor.pic[0].irr = 0;
    destroy(v, true); empty();
}

/* Virtual IF clear, IMR mask or ISR in service for 100 ms (T0 DOS audio row). */
static void test_audio_if_clear(void)
{
    for (unsigned variant = 0; variant < 3; variant++) {
        struct dosvm *v = audio_vm_create(), *w = audio_vm_create();
        dsp_reset(v);
        uint8_t ring[160]; memset(ring, 0x90, sizeof(ring)); CHECK(!dosvm_write(v, 0x30000, ring, sizeof(ring)));
        dma8(v, 1, 0x30000, 159, true);
        dsp(v, 0x41); dsp(v, 0x1F); dsp(v, 0x40); dsp(v, 0x48); dsp(v, 79); dsp(v, 0); dsp(v, 0x1C); /* 10 ms blocks */
        ms(10); CHECK(ainfo(v).boundaries == 1 && v86_irq_pending(&v->monitor) == 5);
        if (variant == 1) device_out(v, 0x21, 0xFF);
        if (variant == 2) { CHECK(dosvm_pic_ack(&v->monitor) == 0x0D); a_in(v, SB + 0xE); } /* ISR busy, no EOI */
        struct dosvm_audio_info b = ainfo(v); uint64_t pit = v->pit.edges;
        ms(100);
        struct dosvm_audio_info a = ainfo(v);
        CHECK(a.boundaries - b.boundaries == 10 && a.units - b.units == 800 && a.dsp_clock + 480 >= a.clock);
        CHECK(a.late >= 9 && a.irq_edges == b.irq_edges + (variant == 2) && a.causes == 1 && (v->monitor.pic[0].irr & 0x20));
        CHECK(!v->monitor.vif && v->pit.edges > pit); /* time advances in the timer hook, IF stays clear */
        CHECK(!v->monitor.stats.delivered[5]);
        /* Eligibility: STI shadow defers, then exactly one delivery. */
        if (variant == 1) device_out(v, 0x21, 0xDF);
        if (variant == 2) { CHECK(v86_irq_pending(&v->monitor) < 0); device_out(v, 0x20, 0x20); }
        CHECK(v86_irq_pending(&v->monitor) == 5);
        struct v86_frame f = {0}; f.tf.cs = 0x200; f.tf.user_ss = 0x300; f.tf.user_esp = 0x100; f.tf.eflags = V86_VM | V86_IF | 2;
        v->monitor.vif = true; v->monitor.shadow = true;
        CHECK(v86_irq_deliver(&v->monitor, &f) == 0);
        v->monitor.shadow = false;
        CHECK(v86_irq_deliver(&v->monitor, &f) == 1 && v->monitor.stats.last_vector == 0x0D && f.tf.cs == 0xF000);
        CHECK(v86_irq_deliver(&v->monitor, &f) == 0 && v->monitor.stats.delivered[5] == 1); /* no inflation */
        a_in(v, SB + 0xE); device_out(v, 0x20, 0x20);
        CHECK(ainfo(v).services >= 1 && !(ainfo(v).causes & 1));
        CHECK(!ainfo(w).boundaries && !ainfo(w).frames && !(w->monitor.pic[0].irr & 0x20)); /* other VM untouched */
        dsp_reset(v); destroy(v, true); destroy(w, true); empty();
    }
}

static void test_audio_pause_exit(void)
{
    struct dosvm *v = audio_vm_create(); struct dosvm_key key = dosvm_key(v); uint32_t token;
    CHECK(!dosvm_audio_attach(key, &token)); dsp_reset(v);
    uint8_t ring[160]; memset(ring, 0xA0, sizeof(ring)); CHECK(!dosvm_write(v, 0x30000, ring, sizeof(ring)));
    dma8(v, 1, 0x30000, 159, true);
    dsp(v, 0x41); dsp(v, 0x1F); dsp(v, 0x40); dsp(v, 0xC6); dsp(v, 0); dsp(v, 79); dsp(v, 0); /* Cxh auto 80 units */
    ms(4);
    uint32_t units = ainfo(v).units; a_out(v, 0x0C, 0);
    uint16_t count = a_in(v, 0x03); count |= (uint16_t)(a_in(v, 0x03) << 8);
    CHECK(units >= 31 && units <= 33 && count == 159 - units);
    dsp(v, 0xD5); CHECK(!ainfo(v).paused); /* 16-bit pause does not touch an 8-bit transfer */
    dsp(v, 0xD0); CHECK(ainfo(v).paused);
    ms(50); CHECK(ainfo(v).units == units && !ainfo(v).boundaries);
    a_out(v, 0x0C, 0); uint16_t frozen = a_in(v, 0x03); frozen |= (uint16_t)(a_in(v, 0x03) << 8); CHECK(frozen == count);
    dsp(v, 0xD4); CHECK(!ainfo(v).paused);
    ms(10); CHECK(ainfo(v).boundaries == 1); a_in(v, SB + 0xE);
    nsegs = 0; drain(v, token, 512);
    CHECK(nsegs >= 2 && segs[0].b.closed && !(segs[0].b.flags & DOSVM_BLOCK_COMPLETE) && (segs[1].b.flags & DOSVM_BLOCK_COMPLETE));
    CHECK(segs[0].b.sequence == segs[1].b.sequence && segs[1].b.start >= segs[0].b.start + 50 * 48);
    CHECK(segs[0].n + segs[1].n == 80);
    /* DAh then 45h: the exit is cancelled and auto-init continues. */
    dsp(v, 0xDA); dsp(v, 0x45); ms(10); a_in(v, SB + 0xE); CHECK(ainfo(v).active && ainfo(v).boundaries == 2);
    /* A new command during auto-init applies at the end of the current block
     * (Creative 3-6): a single-cycle 16-unit tail, then stop. */
    dsp(v, 0x14); dsp(v, 15); dsp(v, 0);
    CHECK(ainfo(v).active && ainfo(v).auto_init && v->audio.sb.next_valid);
    for (unsigned t = 0; t < 12; t++) { ms(1); a_in(v, SB + 0xE); }
    CHECK(!ainfo(v).active && ainfo(v).boundaries == 4 && !ainfo(v).late);
    nsegs = 0; drain(v, token, 512);
    CHECK(nsegs >= 1 && segs[nsegs - 1].b.sequence == 4 && segs[nsegs - 1].n == 16 && (segs[nsegs - 1].b.flags & DOSVM_BLOCK_COMPLETE));
    /* Reset inside a block ends its segment as ABORTED. */
    dma8(v, 1, 0x30000, 79, false); dsp(v, 0x14); dsp(v, 79); dsp(v, 0); ms(3);
    dsp_reset(v); nsegs = 0; drain(v, token, 512);
    CHECK(nsegs == 1 && segs[0].n == 24 && (segs[0].b.flags & DOSVM_BLOCK_ABORTED) && !(segs[0].b.flags & DOSVM_BLOCK_COMPLETE));
    dsp(v, 0x41); dsp(v, 0x1F); dsp(v, 0x40);
    /* 16-bit pause/continue and D9h exit. */
    uint8_t words[64]; memset(words, 0x11, sizeof(words)); CHECK(!dosvm_write(v, 0x40000, words, 64));
    dma16(v, 5, 0x40000, 31, true);
    dsp(v, 0xB6); dsp(v, 0x30); dsp(v, 15); dsp(v, 0); /* signed stereo, 16 samples = 8 frames */
    dsp(v, 0xD5); CHECK(ainfo(v).paused && ainfo(v).bits == 16 && ainfo(v).stereo); dsp(v, 0xD6);
    dsp(v, 0xD9); for (unsigned t = 0; t < 5; t++) { ms(1); a_in(v, SB + 0xF); }
    CHECK(!ainfo(v).active && (mixer_r(v, 0x82) & 2) == 0);
    destroy(v, true); empty();
}

static void test_audio_dma_controller(void)
{
    struct dosvm *v = audio_vm_create();
    struct dosvm_dma *d = &v->audio.dma;
    /* Flip-flop, base/current, readback. */
    a_out(v, 0x0C, 0); a_out(v, 0x04, 0x34); a_out(v, 0x04, 0x12);
    CHECK(d->ch[2].base_address == 0x1234 && d->ch[2].address == 0x1234);
    a_out(v, 0x0C, 0); CHECK(a_in(v, 0x04) == 0x34 && a_in(v, 0x04) == 0x12);
    a_out(v, 0x81, 0x56); CHECK(a_in(v, 0x81) == 0x56 && a_in(v, 0x80) == 0 && d->page[1] == 0x56);
    a_out(v, 0x80, 0x99); CHECK(a_in(v, 0x80) == 0x99); /* POST/extra page: storage */
    /* Request bits read back as status bits 4-7; temporary register; illegal reads. */
    a_out(v, 0x09, 0x06); CHECK((a_in(v, 0x08) & 0xF0) == 0x40); a_out(v, 0x09, 0x02);
    CHECK(a_in(v, 0x0D) == 0 && a_in(v, 0x0A) == 0xFF && a_in(v, 0xC1) == 0xFF);
    /* Mask commands, master clear. */
    a_out(v, 0x0E, 0); for (unsigned i = 0; i < 4; i++) CHECK(!d->ch[i].masked);
    a_out(v, 0x0F, 0x05); CHECK(d->ch[0].masked && !d->ch[1].masked && d->ch[2].masked && !d->ch[3].masked);
    a_out(v, 0x08, 0x04); a_out(v, 0x0D, 0); CHECK(!d->command[0] && d->ch[1].masked && d->ch[3].masked && !d->flipflop[0]);
    a_out(v, 0xDA, 0); CHECK(d->ch[4].masked && d->ch[7].masked);
    /* 8-bit page wrap: the address counter wraps inside its 64 KiB page. */
    uint8_t buf[8], tail[4] = {1, 2, 3, 4}, head[4] = {5, 6, 7, 8};
    CHECK(!dosvm_write(v, 0x2FFFE, tail, 2) && !dosvm_write(v, 0x20000, head, 4));
    dma8(v, 3, 0x2FFFE, 3, false); bool tc;
    CHECK(dosvm_dma_read(v, 3, buf, 8, &tc) == 4 && tc && buf[0] == 1 && buf[1] == 2 && buf[2] == 5 && buf[3] == 6);
    CHECK(d->ch[3].masked && d->ch[3].address == 2 && (a_in(v, 0x08) & 8));
    CHECK(dosvm_dma_read(v, 3, buf, 1, &tc) == 0); /* masked after TC: DSP would stall */
    /* Auto-init reloads at TC and stays unmasked. */
    dma8(v, 3, 0x20000, 1, true);
    CHECK(dosvm_dma_read(v, 3, buf, 3, &tc) == 2 && tc && !d->ch[3].masked && d->ch[3].address == 0);
    CHECK(dosvm_dma_read(v, 3, buf, 3, &tc) == 2 && buf[0] == 5 && buf[1] == 6);
    /* Decrement mode. */
    dma8(v, 3, 0x20003, 3, false); a_out(v, 0x0B, 0x6B);
    CHECK(dosvm_dma_read(v, 3, buf, 4, &tc) == 4 && buf[0] == 8 && buf[3] == 5 && tc);
    /* Verify transfers read nothing (open bus), cascade and disabled controllers stall. */
    dma8(v, 3, 0x20000, 1, false); a_out(v, 0x0B, 0x43);
    CHECK(dosvm_dma_read(v, 3, buf, 2, &tc) == 2 && buf[0] == 0xFF);
    dma8(v, 3, 0x20000, 1, false); a_out(v, 0x0B, 0xCB); CHECK(dosvm_dma_read(v, 3, buf, 1, &tc) == 0);
    dma8(v, 3, 0x20000, 1, false); a_out(v, 0x08, 0x04); CHECK(dosvm_dma_read(v, 3, buf, 1, &tc) == 0); a_out(v, 0x08, 0);
    /* 16-bit channel: word address and count, page bit 0 ignored, 128 KiB wrap. */
    uint8_t w[6] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15}; CHECK(!dosvm_write(v, 0x3FFFE, w, 2) && !dosvm_write(v, 0x20000, w + 2, 4));
    dma16(v, 7, 0x3FFFE, 2, false); a_out(v, 0x8A, 0x03);
    CHECK(dosvm_dma_read(v, 7, buf, 3, &tc) == 3 && tc && buf[0] == 0x10 && buf[1] == 0x11 && buf[2] == 0x12 && buf[5] == 0x15);
    CHECK((a_in(v, 0xD0) & 8) && d->ch[7].masked);
    CHECK(dosvm_dma_read(v, 4, buf, 1, &tc) == -EINVAL);
    /* Outside the VM: local failure, counted. */
    uint32_t faults = d->faults;
    dma8(v, 3, 0x900000, 1, false); CHECK(dosvm_dma_read(v, 3, buf, 2, &tc) == -EFAULT && d->faults == faults + 1);
    destroy(v, true); empty();
}

/* fx-oplfix: neither a counter write nor a diagnostic snapshot may defer
 * accounting for elapsed timer cycles. Fake TSC has one tick per us. */
static void test_opl_timer_consistency(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    g_tsc_per_ms = 1000;
    const uint16_t ports[] = {0x388, SB, SB + 8};
    for (unsigned timer = 0; timer < 2; timer++)
    for (unsigned alias = 0; alias < ARRAY_SIZE(ports); alias++) {
        struct dosvm *v = audio_vm_create();
        uint16_t port = ports[alias];
        unsigned tick = timer ? 320 : 80;
        uint8_t status = timer ? 0xA0 : 0xC0;
        opl_w(v, port, 0, 2 + timer, 251); /* five prescaler ticks */
        opl_w(v, port, 0, 4, 1u << timer);
        uint64_t start = v->audio.opl.timer_us - v->audio.opl.timer_us % tick;
        uint64_t first = start + 5u * tick;
        CHECK(!v->audio.opl.timer[timer].overflow && !v->audio.opl.timer[timer].flag_us);
        fake_tsc += first - v->audio.opl.timer_us;
        /* The snapshot itself must discover the first overflow and copy its
         * timestamp in the same observation as the status. No status IN. */
        struct dosvm_audio_info info = ainfo(v);
        CHECK(info.opl_status == status && info.opl_flag_us[timer] == first);

        /* Leave several overflows unobserved, then change from five ticks
         * to two. The cycle already running retains its old deadline. */
        fake_tsc += 11u * tick + 7;
        opl_w(v, port, 0, 2 + timer, 254);
        opl_w(v, port, 0, 4, 0x80);
        uint64_t deadline = start + 20u * tick;
        dosvm_opl_sync(v);
        fake_tsc += deadline - 1 - v->audio.opl.timer_us;
        CHECK(dosvm_opl_status(v) == 0);
        fake_tsc++;
        info = ainfo(v);
        CHECK(info.opl_status == status && info.opl_flag_us[timer] == deadline);
        CHECK(info.opl_period_us[timer] == 2u * tick);
        opl_w(v, port, 0, 4, 0x80);
        dosvm_opl_sync(v);
        fake_tsc += deadline + 2u * tick - 1 - v->audio.opl.timer_us;
        CHECK(dosvm_opl_status(v) == 0);
        fake_tsc++;
        info = ainfo(v);
        CHECK(info.opl_status == status && info.opl_flag_us[timer] == deadline + 2u * tick);
        printf("fx-oplfix timer=%u port=%03x: first snapshot, counter reload, reset deadlines PASS\n",
               timer + 1, port);
        destroy(v, true); empty();
    }
    g_tsc_per_ms = calibration; fake_tsc = stamp;
}

static void test_audio_opl(void)
{
    struct dosvm *v = audio_vm_create(), *w = audio_vm_create(); struct dosvm_key key = dosvm_key(v); uint32_t token;
    /* No consumer: register file still authoritative, events counted as discarded. */
    opl_w(v, 0x388, 0, 0x20, 0x01); CHECK(ainfo(v).discarded_events == 1 && v->audio.opl.regs[0x20] == 1);
    CHECK(!dosvm_audio_attach(key, &token));
    /* AdLib/Linux detection: reset, status 00h; T1=FFh started, 80 us later C0h. */
    opl_w(v, 0x388, 0, 4, 0x60); opl_w(v, 0x388, 0, 4, 0x80);
    uint8_t s1 = a_in(v, 0x388);
    CHECK((s1 & 0xE0) == 0 && !(s1 & 6)); /* OPL3: low bits 0, not 06h */
    opl_w(v, 0x388, 0, 2, 0xFF); opl_w(v, 0x388, 0, 4, 0x21);
    uint8_t s2 = 0; for (unsigned i = 0; i < 100; i++) s2 = a_in(v, 0x388); /* ISA-time delay loop */
    CHECK((s2 & 0xE0) == 0xC0);
    opl_w(v, 0x388, 0, 4, 0x60); opl_w(v, 0x388, 0, 4, 0x80); CHECK(a_in(v, 0x388) == 0);
    CHECK(a_in(v, 0x389) == 0xFF && a_in(v, 0x38A) == 0xFF && a_in(v, 0x22B) == 0xFF);
    /* Migrated cvgp timer case: T1 count 0 = 256 x 80 us; RST clears. */
    ms(1);
    opl_w(v, 0x388, 0, 2, 0); opl_w(v, 0x388, 0, 3, 0); opl_w(v, 0x388, 0, 4, 0x03);
    struct dosvm_audio_info i = ainfo(v);
    CHECK(i.opl_period_us[0] == 20480 && i.opl_period_us[1] == 81920);
    ms(20); CHECK(!(a_in(v, 0x388) & 0x40));
    ms(1); CHECK(a_in(v, 0x388) == 0xC0);
    ms(61); CHECK(a_in(v, 0x388) == 0xE0);
    i = ainfo(v);
    CHECK(i.opl_flag_us[0] - i.opl_start_us[0] <= 20480 && i.opl_flag_us[0] - i.opl_start_us[0] > 20400);
    CHECK(i.opl_flag_us[1] - i.opl_start_us[1] <= 81920 && i.opl_flag_us[1] - i.opl_start_us[1] > 81600);
    opl_w(v, 0x388, 0, 4, 0x43); CHECK(a_in(v, 0x388) == 0xA0); /* masking T1 clears its flag */
    opl_w(v, 0x388, 0, 4, 0x80); CHECK(a_in(v, 0x388) == 0x00);
    opl_w(v, 0x388, 0, 4, 0x00);
    /* OPL2 compatibility: with NEW clear only 105h of array 1 is reachable. */
    opl_w(v, 0x388, 1, 0xC0, 0x31); CHECK(v->audio.opl.regs[0xC0] == 0x31 && !v->audio.opl.regs[0x1C0]);
    opl_w(v, 0x388, 1, 0x05, 0x01); CHECK(ainfo(v).opl_new == 1);
    opl_w(v, 0x388, 1, 0x04, 0x3F); opl_w(v, 0x388, 1, 0xC0, 0xF1); opl_w(v, 0x388, 0, 0xBD, 0x3F);
    CHECK(ainfo(v).opl_pairs == 0x3F && v->audio.opl.regs[0x1C0] == 0xF1 && v->audio.opl.regs[0xBD] == 0x3F);
    /* SB16 mirrors: 2x0h-2x3h both arrays, 2x8h/2x9h array 0. */
    opl_w(v, SB, 1, 0xB0, 0x31); opl_w(v, SB, 0, 0xA0, 0x98); a_out(v, SB + 8, 0x40); a_out(v, SB + 9, 0x10);
    CHECK(v->audio.opl.regs[0x1B0] == 0x31 && v->audio.opl.regs[0xA0] == 0x98 && v->audio.opl.regs[0x40] == 0x10);
    CHECK(a_in(v, SB + 8) == a_in(v, 0x388) && a_in(v, SB) == 0);
    struct dosvm_audio_event e[64]; int n = dosvm_audio_events(key, token, e, 64);
    static const uint16_t regs[] = {4, 4, 2, 4, 4, 4, 2, 3, 4, 4, 4, 4, 0xC0, 0x105, 0x104, 0x1C0, 0xBD, 0x1B0, 0xA0, 0x40};
    static const uint8_t vals[] = {0x60, 0x80, 0xFF, 0x21, 0x60, 0x80, 0, 0, 3, 0x43, 0x80, 0, 0x31, 1, 0x3F, 0xF1, 0x3F, 0x31, 0x98, 0x10};
    CHECK(n == (int)ARRAY_SIZE(regs));
    for (int k = 0; k < n; k++) {
        CHECK(e[k].kind == DOSVM_EVENT_OPL && e[k].reg == regs[k] && e[k].value == vals[k] && e[k].generation == key.generation);
        if (k) CHECK(e[k].clock >= e[k - 1].clock);
    }
    CHECK(e[3].clock > e[2].clock || e[4].clock > e[3].clock); /* I/O time inside the millisecond */
    CHECK(e[n - 1].clock >= 83 * 48);
    uint8_t snapshot[512]; uint64_t clock;
    CHECK(dosvm_audio_opl_registers(key, snapshot, &clock) && snapshot[0x105] == 1 && snapshot[0x104] == 0x3F && clock == dosvm_audio_now(v));
    /* Overflow: a GAP precedes the first event after loss; the register file resyncs. */
    for (unsigned k = 0; k < DOSVM_EVENTS + 10; k++) opl_w(v, 0x388, 0, 0x60, (uint8_t)k);
    CHECK(ainfo(v).lost_events == 10 && ainfo(v).events_queued == DOSVM_EVENTS);
    struct dosvm_audio_event big[DOSVM_EVENTS];
    CHECK(dosvm_audio_events(key, token, big, DOSVM_EVENTS) == (int)DOSVM_EVENTS);
    opl_w(v, 0x388, 0, 0x61, 0x77);
    CHECK(dosvm_audio_events(key, token, e, 4) == 2 && e[0].kind == DOSVM_EVENT_GAP && e[1].reg == 0x61 && e[1].value == 0x77);
    CHECK(v->audio.opl.regs[0x60] == (uint8_t)(DOSVM_EVENTS + 9));
    /* Two chips never share state. */
    CHECK(!w->audio.opl.regs[0x105] && !w->audio.opl.regs[0xBD] && !ainfo(w).events && !(a_in(w, 0x388) & 0xE0));
    CHECK(dosvm_audio_events(dosvm_key(w), token, e, 1) == -EINVAL); /* foreign token */
    destroy(v, true); destroy(w, true); empty();
}

static void test_audio_queue_limits(void)
{
    struct dosvm *v = audio_vm_create(), *w = audio_vm_create(); struct dosvm_key key = dosvm_key(v); uint32_t token, old;
    CHECK(!dosvm_audio_attach(key, &old) && !dosvm_audio_attach(key, &token) && token != old);
    struct dosvm_audio_block b; int16_t pcm[2];
    CHECK(dosvm_audio_fetch(key, old, &b, pcm, 1) == -EINVAL && dosvm_audio_fetch(key, token, &b, pcm, 1) == -EAGAIN);
    CHECK(dosvm_audio_fetch(key, token, &b, 0, 1) == -EINVAL && dosvm_audio_detach(key, old) == -EINVAL);
    dsp_reset(v);
    /* PCM ring overrun: 45 kHz stereo 16-bit for 200 ms without draining. */
    uint8_t ring[4096]; memset(ring, 0x40, sizeof(ring)); CHECK(!dosvm_write(v, 0x40000, ring, sizeof(ring)));
    dma16(v, 5, 0x40000, 2047, true);
    dsp(v, 0x41); dsp(v, 0xAF); dsp(v, 0xC8); /* 45000 */
    dsp(v, 0xB6); dsp(v, 0x30); dsp(v, 0xFF); dsp(v, 0x07); /* 2048 samples = 1024 frames, 22.7 ms */
    for (unsigned t = 0; t < 200; t++) { ms(1); a_in(v, SB + 0xF); }
    struct dosvm_audio_info i = ainfo(v);
    CHECK(i.pcm_queued == DOSVM_PCM_FRAMES && i.overrun_frames > 0 && i.frames == i.pcm_queued + i.overrun_frames);
    CHECK(i.boundaries >= 8 && !i.late && i.max_lag <= 3 * 48);
    nsegs = 0; drain(v, token, 512);
    CHECK(nsegs >= 4 && (segs[nsegs - 1].b.flags & DOSVM_BLOCK_OVERRUN));
    /* Long timer gaps: device work per tick is bounded, the timeline is not;
     * backlog beyond one second is dropped and counted. */
    uint32_t boundaries = ainfo(v).boundaries;
    g_ticks += 3000; host_clock_tick();
    i = ainfo(v);
    CHECK(i.dropped_frames >= 2000u * 48u && i.dropped_frames <= 2001u * 48u && i.boundaries <= boundaries + 3 && i.clock - i.dsp_clock <= 1000u * 48u);
    for (unsigned t = 0; t < 40; t++) { a_in(v, SB + 0xF); ms(1); }
    CHECK(ainfo(v).clock - ainfo(v).dsp_clock < 48 * 30); /* serviced blocks drain the backlog */
    dsp_reset(v);
    /* Segment ring: 64 descriptors; further short single-cycle blocks are dropped. */
    CHECK(!dosvm_audio_detach(key, token) && !dosvm_audio_attach(key, &token));
    dsp(v, 0x41); dsp(v, 0xAF); dsp(v, 0xC8);
    for (unsigned k = 0; k < DOSVM_SEGMENTS + 4; k++) {
        dma8(v, 1, 0x40000, 1, false); dsp(v, 0x14); dsp(v, 1); dsp(v, 0); ms(1); a_in(v, SB + 0xE);
    }
    i = ainfo(v); CHECK(i.blocks_queued == DOSVM_SEGMENTS && i.overrun_frames >= 4 && i.boundaries >= DOSVM_SEGMENTS + 4);
    /* A VM stop revokes the consumer; destroy frees every queue page. */
    CHECK(!dosvm_stop(key, DOSVM_TERMINATE) && dosvm_audio_fetch(key, token, &b, pcm, 1) == -EINVAL);
    CHECK(!ainfo(w).frames && !ainfo(w).consumer);
    destroy(v, true); destroy(w, true); empty();
}

extern void irq_model_phase(unsigned) __attribute__((weak));
static unsigned clock_peer_turns;
static void clock_peer(void *arg) { (void)arg; clock_peer_turns++; }
/* fx-9: every preemption point of the vm-clock service follows exactly one
 * bounded turn; a ready device task runs there, not after the catch-up. */
static struct dosvm *clock_turn_vm;
static uint64_t clock_turn_pos;
static unsigned clock_turn_points, clock_turn_peer_at;
static void clock_turn_check(void)
{
    struct dosvm *v = clock_turn_vm;
    CHECK(v->audio.sb.pos - clock_turn_pos <= DOSVM_AUDIO_TURN);
    clock_turn_pos = v->audio.sb.pos;
    if (++clock_turn_points == clock_turn_peer_at) g_need_resched = true;
}
static unsigned clock_turn_schedules;
static void clock_turn_schedule(void) { clock_turn_schedules++; }
static void test_audio_tiny_auto_init(void)
{
    struct dosvm *v = audio_vm_create(); dsp_reset(v);
    dma16(v, 5, 0x30000, 511, true);
    dsp(v, 0x41); dsp(v, 0xAF); dsp(v, 0xC8); /* 45000 Hz */
    dsp(v, 0xB6); dsp(v, 0x30); dsp(v, 1); dsp(v, 0); /* one stereo frame per block */
    ms(1);
    CHECK(v->audio.sb.units == 90 && v->audio.sb.boundaries == 45 && v->audio.sb.irq_merged == 44);
    CHECK(v->audio.sb.pos == v->audio.clock && v->audio.sb.x.waiting);
    a_in(v, SB + 0xE); CHECK(v->audio.sb.causes == 2 && v->audio.sb.units == 90);
    a_in(v, SB + 0xF); CHECK(!v->audio.sb.causes && v->audio.sb.units == 90 && !v->audio.sb.x.waiting);
    unsigned allocations = allocation_calls, signals = vm_clock_signals;
    struct kwork_stats before, after;
    kwork_snapshot(&before);
    uint64_t pos = v->audio.sb.pos;
    g_ticks += 40;
    for (unsigned n = 0; n < 1000; n++) dosvm_tick();
    kwork_snapshot(&after);
    /* fx-9: the PIT top half only signals the vm-clock task: nothing enters
     * the shared device ring and no VM state advances in the capture. */
    CHECK(vm_clock_signals == signals + 1000 && after.queued == before.queued && !after.pending);
    CHECK(v->audio.sb.pos == pos);
    clock_turn_vm = v; clock_turn_pos = pos; clock_turn_points = 0; clock_turn_peer_at = 0;
    unsigned points = preempt_points;
    preempt_hook = clock_turn_check;
    if (irq_model_phase) irq_model_phase(40);
    dosvm_clock_service();
    if (irq_model_phase) irq_model_phase(0);
    preempt_hook = 0;
    /* 40 ms of DSP time in 80 turns of DOSVM_AUDIO_TURN: 79 safe points. */
    CHECK(clock_turn_points == 79 && preempt_points == points + 79 && allocation_calls == allocations);
    CHECK(v->audio.sb.pos - clock_turn_pos <= DOSVM_AUDIO_TURN);
    CHECK(v->audio.sb.units == 3690 && v->audio.sb.boundaries == 1845 && v->audio.sb.irq_edges == 2);
    CHECK(v->audio.sb.irq_merged == 1843 && v->audio.sb.pos == v->audio.clock);
    /* A higher-priority wake during the catch-up is served at the next
     * safe point, one turn later, not after the 64 ms allowance. */
    clock_turn_pos = v->audio.sb.pos; clock_turn_points = 0; clock_turn_peer_at = 3; clock_turn_schedules = 0;
    preempt_hook = clock_turn_check; schedule_hook = clock_turn_schedule;
    g_ticks += 10; dosvm_tick(); dosvm_clock_service();
    preempt_hook = 0; schedule_hook = 0;
    CHECK(clock_turn_points == 19 && clock_turn_schedules == 1 && v->audio.sb.pos == v->audio.clock);
    /* The other deferred work keeps its own ring and turns. */
    unsigned peer = clock_peer_turns;
    CHECK(kwork_queue(clock_peer, 0)); vm_work_drain(); CHECK(clock_peer_turns == peer + 1);
    destroy(v, true); empty();
    puts("f3-40/fx-9 tiny auto-init: 45 blocks/tick and 1800-block timer catch-up in 80 turns with a safe point after each, top half signals only, one edge while asserted, acknowledgements never clock DMA PASS");
}

static void test_audio_clock_lifetime(void)
{
    struct dosvm *v = audio_vm_create();
    CHECK(!kwork_init()); vm_work_drain();
    CHECK(vm_clock_starts >= 1); /* dosvm_create starts the vm-clock task */
    struct dosvm_key old = dosvm_key(v);
    uint64_t tick = v->ticks;
    /* fx-9: a full shared device ring (or a demoted device worker) cannot
     * delay the VM clock: it no longer has an entry there. */
    struct kwork_stats before, after;
    kwork_snapshot(&before);
    for (unsigned n = 0; n < KWORK_CAPACITY; n++)
        CHECK(kwork_queue(clock_peer, (void *)(uintptr_t)n));
    g_ticks += 40; dosvm_tick(); dosvm_clock_service();
    kwork_snapshot(&after);
    CHECK(after.lost == before.lost && v->ticks == tick + 40 && v->clock_ms == 40);
    vm_work_drain();
    /* Stop: the next service no longer touches the VM. A service pinned to
     * the old generation stops at a reused slot. */
    g_ticks++; CHECK(!dosvm_stop(old, DOSVM_TERMINATE));
    dosvm_tick(); dosvm_clock_service(); CHECK(v->ticks == tick + 40);
    destroy(v, true); empty();
    uint32_t generation = old.generation;
    CHECK(!dosvm_clock_turn(old.id - 1, &generation));
    struct dosvm *next = audio_vm_create();
    CHECK(next == v && dosvm_key(next).generation != old.generation);
    tick = next->ticks; g_ticks += 3;
    CHECK(!dosvm_clock_turn(old.id - 1, &generation));
    CHECK(next->ticks == tick && !next->audio.clock && !next->clock_ms && !next->pit.clocks);
    dosvm_tick(); dosvm_clock_service();
    CHECK(next->audio.clock == 3 * DOSVM_AUDIO_PER_MS && next->pit.clocks == 3 * 1193182u / 1000u);
    destroy(next, true); empty();
    puts("f0-46/fx-9 VM clock: full device ring cannot delay it, stopped/reused generation rejection, catch-up in bounded turns PASS");
}

#include "audio/vm_late_test.inc"

static void test_mpu_uart(void)
{
    struct dosvm *v=audio_vm_create(),*w=create(); uint32_t token;
    CHECK(v->audio.midi.master==16383); /* before the first MPU reset */
    CHECK(!dosvm_audio_attach(v->info.key,&token));
    uint8_t adlib[512]; memcpy(adlib,v->audio.opl.regs,sizeof(adlib));
    CHECK(a_in(v,0x331)==0xbf);
    a_out(v,0x331,0xac); CHECK(a_in(v,0x331)==0xbf); /* no intelligent mode */
    a_out(v,0x331,0xff); CHECK(a_in(v,0x331)==0x3f && a_in(v,0x330)==0xfe);
    CHECK(a_in(v,0x331)==0xbf && a_in(v,0x330)==0xff);
    CHECK(!v->audio.mpu_uart && !w->audio.mpu_ack);
    /* UART-only: data reaches MIDI out even before 3Fh (HMI, Descent II). */
    a_out(v,0x330,0x91); a_out(v,0x330,64); a_out(v,0x330,90);
    CHECK(v->audio.sb.midi_bytes==3 && v->audio.midi.age && v->audio.midi.master==16383);
    CHECK(v->audio.midi_regs[0x43]<63);
    a_out(v,0x330,0x81); a_out(v,0x330,64); a_out(v,0x330,0);
    a_out(v,0x331,0xff); CHECK(a_in(v,0x330)==0xfe);
    a_out(v,0x331,0x3f); CHECK(a_in(v,0x330)==0xfe && v->audio.mpu_uart);
    a_out(v,0x388,0x40); unsigned address=v->audio.opl.address;
    a_out(v,0x330,0x90); a_out(v,0x330,60);
    CHECK(!v->audio.midi.voice[0].key);
    a_out(v,0x330,0xf8); a_out(v,0x330,100);
    CHECK(v->audio.midi.voice[0].key && v->audio.midi.voice[0].note==60);
    CHECK(v->audio.midi_regs[0xb0]&32); CHECK(v->audio.opl.address==address);
    CHECK(!memcmp(adlib,v->audio.opl.regs,sizeof(adlib)));
    a_out(v,0x330,64); a_out(v,0x330,80); CHECK(v->audio.midi.voice[1].key);
    CHECK(!w->audio.midi.voice[0].key && !w->audio.mpu_uart);
    a_out(v,0x330,60); a_out(v,0x330,0); CHECK(!v->audio.midi.voice[0].key);
    struct dosvm_audio_event events[128];
    int n=dosvm_audio_events(v->info.key,token,events,128); CHECK(n>30);
    bool key=false;
    do {
    for (int i=0;i<n;i++) {
        CHECK((events[i].kind==DOSVM_EVENT_MIDI || events[i].kind==DOSVM_EVENT_MIDI_BYTE) &&
              events[i].generation==v->info.key.generation);
        CHECK(events[i].clock<=v->audio.clock+48);
        if (events[i].kind==DOSVM_EVENT_MIDI && events[i].reg==0xb0 && (events[i].value&32)) key=true;
    }
    n=dosvm_audio_events(v->info.key,token,events,128); CHECK(n>=0);
    } while (n);
    CHECK(key);
    a_out(v,0x331,0xff); CHECK(!v->audio.mpu_uart && !v->audio.midi.voice[1].key);
    CHECK(a_in(v,0x331)==0xbf && a_in(v,0x330)==0xff);
    CHECK(!memcmp(adlib,v->audio.opl.regs,sizeof(adlib)));
    destroy(v,true); destroy(w,true); empty();
    puts("DOS MPU-401 UART: reset/ACK/status/running MIDI/realtime/OPL events/VM isolation/no intelligent mode PASS");
}

static void test_mpu_uart_exit(void)
{
    struct dosvm *v=audio_vm_create(), *w=create();
    unsigned logs=dosvm_logs;
    /* Normal GM startup: command-mode reset and UART entry each ACK.
     * Status polling alone must not consume either response. */
    a_out(v,0x331,0xff);
    for (unsigned i=0;i<16;i++) CHECK(a_in(v,0x331)==0x3f);
    CHECK(a_in(v,0x330)==0xfe && a_in(v,0x331)==0xbf);
    a_out(v,0x331,0x3f);
    a_out(v,0x331,0x3f); /* ignored, must leave the existing ACK intact */
    CHECK(a_in(v,0x331)==0x3f && a_in(v,0x330)==0xfe);
    CHECK(a_in(v,0x331)==0xbf && a_in(v,0x330)==0xff);
    /* Audit the entire UART command class: no extra replies or mode changes. */
    for (unsigned cmd=0;cmd<0xff;cmd++) {
        a_out(v,0x331,(uint8_t)cmd);
        CHECK(v->audio.mpu_uart && a_in(v,0x331)==0xbf);
    }
    a_out(v,0x330,0x90); a_out(v,0x330,60); a_out(v,0x330,100);
    CHECK(v->audio.midi.voice[0].key);
    /* fx-gamecal D1: keyboard-only IMR, UART reset, then only status reads.
     * No tick, data read or interrupt is allowed to rescue this loop. */
    a_out(v,0x21,0xfd); a_out(v,0xa1,0xff);
    unsigned reads=v->audio.mpu_diag.rd[0];
    a_out(v,0x331,0xff);
    unsigned polls=0;
    while (polls<128 && !(a_in(v,0x331)&0x80)) polls++;
    CHECK(polls==0 && v->audio.mpu_diag.rd[0]==reads);
    CHECK(!v->audio.mpu_uart && !v->audio.mpu_ack && !v->audio.midi.voice[0].key);
    CHECK(v->monitor.pic[0].imr==0xfd && v->monitor.pic[1].imr==0xff);
    CHECK(dosvm_logs==logs); /* no serial I/O from the port trap */
    CHECK(a_in(w,0x331)==0xbf && !w->audio.mpu_uart && !w->audio.mpu_diag.reset_pending);
    /* A stale, unread Enter-UART ACK is also discarded by UART reset. */
    a_out(v,0x331,0x3f); CHECK(a_in(v,0x331)==0x3f);
    a_out(v,0x331,0xff); CHECK(a_in(v,0x331)==0xbf && a_in(v,0x330)==0xff);
    /* Reset again is now command-mode and ACKs, allowing the next game to
     * reinitialize normally. No title-specific exit behavior is needed. */
    a_out(v,0x331,0xff); CHECK(a_in(v,0x331)==0x3f && a_in(v,0x330)==0xfe);
    a_out(v,0x331,0x3f); CHECK(a_in(v,0x330)==0xfe && v->audio.mpu_uart);
    destroy(v,true); destroy(w,true); empty();
    puts("fx-mpuuart: UART shutdown status loop ends without data/IRQ/tick, stale ACK flushed, command class and GM restart PASS");
}

/* fx-descent2: instruction-exact replays of the MPU-401 code that the
 * games20 titles run at start-up and at exit (docs/validation/fx-descent2.md).
 * Every r_st/r_data/a_out below is one guest IN/OUT, in the binary's order,
 * with the binary's own loop bounds. r_poll is "L: in al,dx; test/and al,
 * mask; jcc done; <count>; L" with at most `bound` reads (x86 LOOP: ECX is
 * decremented after each body; DMX's INC EBX/CMP 7D00h ends the same way). */
struct mpu_replay { struct dosvm *v; unsigned st, data; };
static uint8_t r_st(struct mpu_replay *r) { r->st++; return a_in(r->v,0x331); }
static uint8_t r_data(struct mpu_replay *r) { r->data++; return a_in(r->v,0x330); }
static unsigned r_poll(struct mpu_replay *r, uint32_t bound, uint8_t mask, bool until_set, bool *timed_out)
{
    for (unsigned n=1;;n++) {
        uint8_t al=r_st(r);
        if (until_set ? (al&mask)!=0 : !(al&mask)) { *timed_out=false; return n; }
        if (n==bound) { *timed_out=true; return n; }
    }
}

/* HMI SOS MIDI driver "mpu401.com", device A001h, in HMIMDRV.386 (Descent
 * II demo d2demo10.zip and Descent shareware: byte-identical 2A5h-byte image,
 * SHA-256 52e7c4b4…c366). Offsets are the driver's own; its code selector's
 * base is the image start, so fx-gamecal's hang PCs 0267:01FF and 0267:0212
 * are the instructions after the IN at 01FEh (loop 1) and 0211h (loop 2). */
struct hmi_mpu { struct mpu_replay r; uint16_t err; uint8_t imr; unsigned loop1, loop2; uint8_t last; };
static void hmi_init(struct hmi_mpu *h)          /* 0137h, table entry 4 */
{
    struct dosvm *v=h->r.v; bool t;
    h->imr=a_in(v,0x21); a_out(v,0x21,h->imr|0xfd);          /* 014Dh-015Dh: only IRQ 1 open */
    a_out(v,0x331,0xff);                                       /* 015Eh-0169h: reset */
    r_poll(&h->r,0xffff,0x80,false,&t); if (t) h->err=8;       /* 016Ah-017Ah: DSR=0 (ACK) */
    (void)r_data(&h->r);                                       /* 0183h-0185h: read it */
    r_poll(&h->r,0xffff,0x40,false,&t); if (t) h->err=8;       /* 0188h-0198h: DRR=0 */
    a_out(v,0x331,0x3f);                                       /* 01A1h-01A3h: UART mode */
    for (uint32_t ecx=0xffff;ecx;ecx--) (void)r_st(&h->r);     /* 01A4h-01AAh: fixed delay */
    (void)r_data(&h->r);                                       /* 01ACh-01B3h: discard ACK */
    a_out(v,0x20,0x20); a_out(v,0x21,h->imr);                  /* 01B4h-01C5h */
}
static void hmi_send(struct hmi_mpu *h, const uint8_t *b, unsigned n)   /* 024Ch, entry 2 */
{
    if (h->err) return;                                        /* 025Ah-0262h: init failed */
    for (unsigned i=0;i<n;i++) {                               /* 027Eh-0299h */
        bool t; r_poll(&h->r,0xffff,0x40,false,&t); a_out(h->r.v,0x330,b[i]);
    }
}
static void hmi_uninit(struct hmi_mpu *h)        /* 01D2h, entry 6 */
{
    struct dosvm *v=h->r.v; bool t;
    h->imr=a_in(v,0x21); a_out(v,0x21,h->imr|0xfd);          /* 01DFh-01EFh: imr=fd */
    h->loop1=r_poll(&h->r,0x3ffff,0x80,false,&t);              /* 01F9h-0207h: until DSR=0 */
    a_out(v,0x331,0xff);                                       /* 0209h-020Bh: reset */
    h->loop2=r_poll(&h->r,0xfffff,0x80,true,&t);               /* 020Ch-021Ah: until DSR=1 */
    h->last=r_data(&h->r);                                     /* 021Ch-021Eh */
    a_out(v,0x20,0x20); a_out(v,0x21,h->imr);                  /* 021Fh-0230h */
}
static void test_mpu_hmi_sos_replay(void)
{
    struct dosvm *v=audio_vm_create(); unsigned logs=dosvm_logs;
    uint8_t imr=v->monitor.pic[0].imr;
    struct hmi_mpu h={{v,0,0},0,0,0,0,0};
    hmi_init(&h);
    /* Command-mode reset and Enter UART both ACK; the driver reads both. */
    CHECK(!h.err && h.r.st==1+1+0xffff && h.r.data==2);
    CHECK(v->audio.mpu_uart && !v->audio.mpu_ack && a_in(v,0x331)==0xbf);
    CHECK(v->audio.mpu_diag.ncmd==2 && v->audio.mpu_diag.cmd[0]==0xff && v->audio.mpu_diag.cmd[1]==0x3f);
    CHECK(v->monitor.pic[0].imr==imr);
    static const uint8_t on[]={0x90,60,100}, off[]={0x80,60,0};
    unsigned st=h.r.st, bytes=v->audio.sb.midi_bytes;
    hmi_send(&h,on,3); CHECK(v->audio.midi.voice[0].key && v->audio.midi.voice[0].note==60);
    hmi_send(&h,off,3); CHECK(!v->audio.midi.voice[0].key);
    CHECK(h.r.st==st+6 && v->audio.sb.midi_bytes==bytes+6);   /* one DRR read per byte */
    hmi_send(&h,on,3);                                         /* a note still sounding at exit */
    st=h.r.st;
    hmi_uninit(&h);
    /* Loop 1 waits for a received byte; nothing is at MIDI IN, so its whole
     * 3FFFFh bound runs, as on a Roland MPU-401 or an SB16 MPU port. */
    CHECK(h.loop1==0x3ffff);
    /* Roland MPU-401 Technical Reference 4.1/5.3: "An ACK will not be sent
     * back upon sending a SYSTEM RESET to leave the UART MODE". DSR stays 1
     * and loop 2 ends at its first read. With the FEh ACK that the reset
     * queued before fx-mpuuart, DSR stayed 0 for all FFFFFh reads, more
     * than a million trapped INs (fx-gamecal D1, runs 556883af/569305d5). */
    if (h.loop2!=1) printf("fx-descent2: exit loop2=%u last=%02x (expected 1, ff)\n",h.loop2,h.last);
    CHECK(h.loop2==1 && h.last==0xff && h.r.st==st+0x3ffff+1);
    CHECK(!v->audio.mpu_uart && !v->audio.mpu_ack && a_in(v,0x331)==0xbf);
    CHECK(!v->audio.midi.voice[0].key && (v->audio.mpu_diag.reset_pending&2));
    CHECK(v->monitor.pic[0].imr==imr && dosvm_logs==logs);
    /* The next start of either Descent re-initializes from command mode. */
    struct hmi_mpu again={{v,0,0},0,0,0,0,0};
    hmi_init(&again); CHECK(!again.err && v->audio.mpu_uart);
    hmi_uninit(&again); CHECK(again.loop2==1 && !v->audio.mpu_uart);
    /* A start that inherits UART mode gets no ACK from its single reset and
     * flags error 8, as on Roland hardware. The VM never hands that state to
     * a new program: the shell-input boundary resets the devices
     * (fx-duke3daudio, dosvm_audio_reset), and every replayed exit leaves
     * command mode. */
    a_out(v,0x331,0x3f); CHECK(a_in(v,0x330)==0xfe && v->audio.mpu_uart);
    struct hmi_mpu inherited={{v,0,0},0,0,0,0,0};
    hmi_init(&inherited); CHECK(inherited.err==8);
    destroy(v,true); empty();
    printf("fx-descent2: HMI SOS mpu401.com (Descent, Descent II) init status_reads=%u, exit loop1=%u loop2=%u "
           "(FEh ACK before fx-mpuuart: %u) PASS\n", 1+1+0xffff, h.loop1, h.loop2, 0xfffff);
}

/* DMX (DOOM 1.9 shareware, Heretic 1.2 shareware, Hexen demo, Raptor 1.2):
 * the same command routine, DOOM.EXE file offset 51F04h (HERETIC.EXE 74924h,
 * HEXEN.EXE 8FDE4h, RAP.EXE 5E174h): DRR poll up to 7D00h reads, OUT, DSR
 * poll up to 7D00h reads, then FEh ends it. Called with 3Fh at start-up and
 * FFh at shutdown. */
static bool dmx_cmd(struct mpu_replay *r, uint8_t cmd, unsigned *dsr_reads)
{
    bool t; *dsr_reads=0;
    r_poll(r,0x7d00,0x40,false,&t); if (t) return false;
    a_out(r->v,0x331,cmd);
    for (;;) {
        unsigned n=r_poll(r,0x7d00,0x80,false,&t); *dsr_reads+=n;
        if (t) return false;
        if (r_data(r)==0xfe) return true;
    }
}
static bool dmx_detect(struct mpu_replay *r)    /* DOOM.EXE 52324h */
{
    bool t; (void)r_data(r);
    a_out(r->v,0x331,0xff);                                    /* first reset: no ACK wait */
    r_poll(r,0x7d00,0x40,false,&t); if (t) return false;
    a_out(r->v,0x331,0xff);
    for (unsigned n=0;n<0x7d00;n++)
        if (!(r_st(r)&0x80) && r_data(r)==0xfe) return true;
    return true;                                               /* 5238Eh: found either way */
}
/* Apogee Sound System MPU401.C (Duke Nukem 3D, Shadow Warrior, Rise of the
 * Triad; DUKE3D.EXE file offsets ED1A8h MPU_SendCommand, ED1D8h MPU_Reset):
 * MPU_Reset = MPU_SendCommand(FFh) (DRR poll up to FFFFh), then up to FFFFh
 * status reads, reading the data port when DSR=0 and accepting FEh.
 * MUSIC_Shutdown calls MPU_Reset for GenMidi/SoundCanvas/SoundScape/
 * WaveBlaster and ignores its result. */
static bool apogee_cmd(struct mpu_replay *r, uint8_t cmd, unsigned *dsr_reads)
{
    bool t; r_poll(r,0xffff,0x40,false,&t); a_out(r->v,0x331,cmd);
    for (*dsr_reads=1;*dsr_reads<=0xffff;(*dsr_reads)++)
        if (!(r_st(r)&0x80) && r_data(r)==0xfe) return true;
    (*dsr_reads)--; return false;
}
static bool apogee_init(struct mpu_replay *r, unsigned *resets)   /* MPU_Init */
{
    unsigned n;
    for (*resets=1;*resets<=4;(*resets)++)
        if (apogee_cmd(r,0xff,&n)) return apogee_cmd(r,0x3f,&n);
    return false;
}
static void awe32_shutdown_mpu(struct mpu_replay *r, uint8_t *first, uint8_t *second)   /* AWE32.C ShutdownMPU */
{
    bool t;
    r_poll(r,0x2000,0x40,false,&t); a_out(r->v,0x331,0xff); *first=r_data(r);
    r_poll(r,0x2000,0x40,false,&t); a_out(r->v,0x331,0xff); *second=r_data(r);
}
static void test_mpu_exit_class(void)
{
    struct dosvm *v=audio_vm_create(); struct mpu_replay r={v,0,0};
    unsigned n;
    /* DMX: detect (two resets), Enter UART, all notes off, reset at exit. */
    CHECK(dmx_detect(&r) && !v->audio.mpu_uart && !v->audio.mpu_ack);
    CHECK(dmx_cmd(&r,0x3f,&n) && n==1 && v->audio.mpu_uart);
    for (unsigned c=0;c<16;c++) { a_out(v,0x330,(uint8_t)(0xb0|c)); a_out(v,0x330,0x7b); a_out(v,0x330,0); }
    r.st=0;
    CHECK(!dmx_cmd(&r,0xff,&n) && n==0x7d00 && r.st==1+0x7d00);  /* no ACK: bounded timeout */
    CHECK(!v->audio.mpu_uart && !v->audio.mpu_ack && a_in(v,0x331)==0xbf);
    CHECK(dmx_detect(&r) && dmx_cmd(&r,0x3f,&n) && n==1);          /* the next start */
    /* DMX detect from inherited UART mode: its first reset is the one
     * without an ACK, the second ACKs (the reason for the double reset). */
    CHECK(v->audio.mpu_uart && dmx_detect(&r) && !v->audio.mpu_uart && !v->audio.mpu_ack);
    /* Apogee: MPU_Init, music, MUSIC_Shutdown's MPU_Reset (result ignored). */
    unsigned resets;
    CHECK(apogee_init(&r,&resets) && resets==1 && v->audio.mpu_uart);
    a_out(v,0x330,0x90); a_out(v,0x330,64); a_out(v,0x330,90);
    r.st=r.data=0;
    CHECK(!apogee_cmd(&r,0xff,&n) && n==0xffff && r.st==1+0xffff && !r.data);
    CHECK(!v->audio.mpu_uart && !v->audio.mpu_ack);
    CHECK(apogee_init(&r,&resets) && resets==1);                     /* the next start */
    /* MPU_Init's four resets cover an inherited UART mode: one timeout. */
    CHECK(v->audio.mpu_uart && apogee_init(&r,&resets) && resets==2 && v->audio.mpu_uart);
    /* AWE32 ShutdownMPU from UART mode: the first reset leaves UART without
     * an ACK, the second ACKs and its read consumes it. */
    uint8_t first,second; awe32_shutdown_mpu(&r,&first,&second);
    CHECK(first==0xff && second==0xfe && !v->audio.mpu_uart && !v->audio.mpu_ack && a_in(v,0x331)==0xbf);
    destroy(v,true); empty();
    puts("fx-descent2: DMX (DOOM/Heretic/Hexen/Raptor), Apogee MPU401.C (Duke3D/SW/ROTT) and AWE32 ShutdownMPU "
         "exits bounded (32000/65535/2 resets), every next start ACKs, inherited UART recovered PASS");
}

/* fx-midisf: the SB DSP MIDI port (38h, UART mode 34h) feeds the same MIDI
 * output as the MPU-401 data port: timestamped bytes for the system synth
 * and the in-VM FM converter. Before fx-midisf both only counted bytes. */
static void test_sb_midi(void)
{
    struct dosvm *v=audio_vm_create(); uint32_t token;
    CHECK(!dosvm_audio_attach(v->info.key,&token));
    dsp_reset(v);
    static const uint8_t on[]={0x92,62,110},off[]={0x82,62,0};
    for (unsigned i=0;i<3;i++) { dsp(v,0x38); dsp(v,on[i]); }
    CHECK(v->audio.sb.midi_bytes==3 && v->audio.midi.voice[0].key && v->audio.midi.voice[0].note==62);
    dsp(v,0x34); CHECK(v->audio.sb.uart);
    for (unsigned i=0;i<3;i++) a_out(v,SB+0xC,off[i]);
    CHECK(v->audio.sb.midi_bytes==6 && !v->audio.midi.voice[0].key);
    dsp_reset(v); CHECK(!v->audio.sb.uart);
    dsp(v,0xE1); CHECK(dsp_read(v)==4 && dsp_read(v)==5); /* commands again after the reset */
    CHECK(v->audio.sb.midi_bytes==6);
    struct dosvm_audio_event events[128]; uint8_t seen[8]; unsigned bytes=0;
    for (int n; (n=dosvm_audio_events(v->info.key,token,events,128))>0;)
        for (int i=0;i<n;i++) if (events[i].kind==DOSVM_EVENT_MIDI_BYTE) {
            CHECK(!events[i].reg && bytes<sizeof(seen)); seen[bytes++]=events[i].value;
        }
    CHECK(bytes==6 && !memcmp(seen,on,3) && !memcmp(seen+3,off,3));
    destroy(v,true); empty();
    puts("fx-midisf SB DSP MIDI: 38h and UART mode 34h reach the MIDI output (synth bytes + FM), reset leaves UART mode PASS");
}
static void test_mpu_reset_log(void)
{
    struct dosvm *v=audio_vm_create();
    uint32_t boot_flags=g_boot.flags;
    g_boot.flags=0; /* evidence is required on ordinary boots after notes */
    v->audio.diag.attachment=true; v->audio.diag.midi_activity=true;
    v->audio.diag.next_log=0;
    unsigned logs=dosvm_logs;
    for (unsigned i=0;i<1000;i++) {
        a_out(v,0x331,0x3f); a_out(v,0x331,0xff);
        a_out(v,0x331,0xff);
    }
    CHECK(dosvm_logs==logs && v->audio.mpu_diag.reset_pending==3);
    uint32_t flags=cpu_flags; cpu_flags &= ~V86_IF;
    dosvm_audio_log(v); CHECK(dosvm_logs==logs && v->audio.mpu_diag.reset_pending==3);
    cpu_flags=flags;
    v->dpmi.depth=1; v->dpmi.rec[0].flags=DPMI_RF_HWINT;
    dosvm_audio_log(v); CHECK(dosvm_logs==logs && v->audio.mpu_diag.reset_pending==3);
    v->dpmi.depth=0;
    dosvm_audio_log(v);
    CHECK(dosvm_logs==logs+1 && v->audio.mpu_diag.reset_pending==1);
    CHECK(strstr(last_dosvm_log,"[dosvm] mpu reset mode=uart ack=0 vm=") &&
          strstr(last_dosvm_log," gen="));
    dosvm_audio_log(v); CHECK(dosvm_logs==logs+1); /* same tick: rate limited */
    g_ticks+=100; dosvm_audio_log(v);
    CHECK(dosvm_logs==logs+2 && !v->audio.mpu_diag.reset_pending);
    CHECK(strstr(last_dosvm_log,"[dosvm] mpu reset mode=intelligent ack=1 vm="));
    g_ticks+=100; dosvm_audio_log(v); CHECK(dosvm_logs==logs+2);
    /* Startup cannot exhaust a lifetime budget and hide the real exit. */
    a_out(v,0x331,0x3f); a_out(v,0x331,0xff);
    g_ticks+=100; dosvm_audio_log(v);
    CHECK(dosvm_logs==logs+3 && !v->audio.mpu_diag.reset_pending);
    CHECK(strstr(last_dosvm_log,"[dosvm] mpu reset mode=uart ack=0 vm="));
    g_boot.flags=boot_flags;
    destroy(v,true); empty();
    puts("fx-mpuuart: reset evidence after notes, pre-reset mode, IF/IRQ guards, coalescing and 100 ms rate limit PASS");
}

static void test_audio(void)
{
    /* A window presenter makes no calls during 300 ms of desktop work.
     * Keep the independent device clock and the modeled guest ISR running. */
    struct dosvm *busy=audio_vm_create(); uint32_t token;
    CHECK(!dosvm_audio_attach(busy->info.key,&token)); dsp_reset(busy);
    struct a_guest guest={busy,0x30000,0,64,0,0,1000000,false,true};
    a_fill(&guest,0,guest.seq++); a_fill(&guest,1,guest.seq++);
    dma8(busy,1,guest.buffer,127,true);
    dsp(busy,0x41); dsp(busy,0x56); dsp(busy,0x22);
    dsp(busy,0x48); dsp(busy,63); dsp(busy,0); dsp(busy,0x1c);
    for (unsigned i=0;i<300;i++) {
        ms(1);
        if (busy->audio.sb.irq_entry_pending) dosvm_audio_irq_enter(busy,5);
        a_service(&guest); nsegs=0; drain(busy,token,512);
    }
    CHECK(guest.serviced>=100 && busy->audio.sb.cadence.irq_entries>=100 &&
        busy->audio.sb.cadence.irq_latency_max_us<=33000 && !busy->audio.sb.cadence.parked);
    printf("F1-87 window presenter absent=300ms SB16 blocks=%u IRQ_latency_max_us=%u parked=0 PASS\n",
        guest.serviced,busy->audio.sb.cadence.irq_latency_max_us);
    destroy(busy,true); empty();
    test_mpu_uart(); test_sb_midi();
    test_mpu_uart_exit(); test_mpu_reset_log();
    test_mpu_hmi_sos_replay(); test_mpu_exit_class();
    test_vm_late();
    test_audio_tiny_auto_init();
    test_audio_clock_lifetime();
    test_audio_detect(); test_audio_dma8_single(); test_audio_modes(); test_audio_double_buffer();
    test_audio_if_clear(); test_audio_pause_exit(); test_audio_dma_controller(); test_opl_timer_consistency(); test_audio_opl(); test_audio_queue_limits();
    puts("DOS audio: PASS (SB16 DSP 4.05 detection/mixer/80h-82h, every PCM mode, 32 fresh blocks with a fake output clock, IF/mask/ISR 100 ms, pause/exit/continue, 8237A, OPL3 timers/banks/events, queue limits)");
}
