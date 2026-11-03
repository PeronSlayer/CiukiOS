/* Run the physical probe's actual commands through production MCI and mixer.
 * Also compare complete extracted PCM with an independent effects oracle.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "mci_host.h"
#include "cd_model.h"
uint32_t cdaccept_run(uintptr_t);
void cdaccept_notify(uint32_t, uint32_t);
uint32_t waveOutOpen(uintptr_t *, uint32_t, const struct wa_format *, uintptr_t, uintptr_t, uint32_t);
uint32_t waveOutPrepareHeader(uintptr_t, struct wa_header *, uint32_t);
uint32_t waveOutUnprepareHeader(uintptr_t, struct wa_header *, uint32_t);
uint32_t waveOutWrite(uintptr_t, struct wa_header *, uint32_t);
uint32_t waveOutReset(uintptr_t);
uint32_t waveOutClose(uintptr_t);
uint32_t waveOutSetVolume(uintptr_t, uint32_t);
static void notified(uintptr_t window, uint32_t status, uint32_t id)
{ assert(window == 0x1234); cdaccept_notify(status, id); }
static void cmd(const char *s, uint32_t error)
{ assert(mciSendStringA(s, 0, 0, 0x1234) == error); }
static void replace_disc(void) { cd_model.generation++; }
static void remove_disc(void) { cd_model.generation++; cd_model.present = 0; }
static void finish(void)
{
    cmd("close all", 0); cd_tick(); cd_destroy(); wa_dispatch(&engine);
    if (engine.source_count || engine.header_count || engine.callback_count)
        fprintf(stderr, "cleanup sources=%u headers=%u callbacks=%u\n", engine.source_count, engine.header_count, engine.callback_count);
    assert(!engine.source_count && !engine.header_count && !engine.callback_count);
    assert(!live_allocations && !cd_model.handles && !hf_open_handles());
}
/* Byte-order-independent hash over canonical little-endian S16 samples. */
static uint32_t hash(uint32_t h, int16_t sample)
{
    h = (h ^ ((uint16_t)sample & 255)) * 16777619u;
    return (h ^ ((uint16_t)sample >> 8)) * 16777619u;
}
static void pcm_case(unsigned volume, int effects_on, int data_only)
{
    cd_load(data_only ? "data" : "mixed");
    cmd("open cdaudio alias c", 0); cmd("set c time format tmsf", 0);
    uintptr_t effect = 0;
    struct wa_header header = {0};
    static int16_t samples[2 * 256];
    const struct wa_format pcm = {1, 2, 44100, 176400, 4, 16, 0};
    if (effects_on) {
        for (unsigned i = 0; i < 256; i++) { samples[2*i] = 1000; samples[2*i+1] = -500; }
        assert(!waveOutOpen(&effect, 0, &pcm, 0, 0, 0));
        header.data = (char *)samples; header.bytes = sizeof(samples);
        header.flags = WA_BEGINLOOP | WA_ENDLOOP; header.loops = 0xffffffffu;
        assert(!waveOutPrepareHeader(effect, &header, sizeof(header)));
        assert(!waveOutWrite(effect, &header, sizeof(header)));
    }
    /* Ensure the singleton exists for the silence negative as well. */
    uint32_t error; assert(CiukiAudioAcquire(44100, &error) && !error);
    assert(!waveOutSetVolume(0, volume | volume << 16));
    capture = malloc(4); assert(capture); capture_cap = 1; capture_frames = 0;
    cmd(data_only ? "play c from 1" : "play c from 2 to 3 notify", data_only ? MCIERR_OUTOFRANGE : 0);
    cd_tick(); advance(1000); cd_tick();
    uint32_t got = 2166136261u, want = got;
    if (!data_only && volume) {
        size_t first = 0;
        const int left = (-6000 + (effects_on ? 1000 : 0)) * (int)volume / 65535;
        while (first < capture_frames && capture[first*2] != left) first++;
        if (first + 36*588 > capture_frames)
            fprintf(stderr, "PCM volume=%u effects=%d frames=%zu first=%zu expected=%d reads=%u first_sample=%d\n",
                    volume, effects_on, capture_frames, first, left, cd_model.reads, capture[0]);
        assert(first + 36*588 <= capture_frames);
        for (unsigned i = 0; i < 36*588; i++) {
            int l = (i/32 % 2 ? 6000 : -6000) + (effects_on ? 1000 : 0);
            int r = (i/48 % 2 ? 3000 : -3000) + (effects_on ? -500 : 0);
            /* mix.c scales magnitudes, then restores the sign (truncates toward zero). */
            int16_t expected[] = {(int16_t)(l * (int)volume / 65535), (int16_t)(r * (int)volume / 65535)};
            for (unsigned ch = 0; ch < 2; ch++) {
                assert(capture[(first+i)*2+ch] == expected[ch]);
                got = hash(got, capture[(first+i)*2+ch]); want = hash(want, expected[ch]);
            }
        }
        assert(got == want && got != 2166136261u && !cd_model.plays && cd_model.reads);
    } else {
        assert(capture_frames > 1000);
        for (size_t i = 0; i < capture_frames*2; i++) {
            assert(!capture[i]); got = hash(got, capture[i]); want = hash(want, 0);
        }
        assert(got == want);
        assert(!data_only || !cd_model.reads);
    }
    printf("PCM volume=%u effects=%d data_only=%d hash=%08x match=1 silence=%d\n",
           volume, effects_on, data_only, got, data_only || !volume);
    free(capture); capture = 0; capture_cap = capture_frames = 0;
    if (effect) {
        assert(!waveOutReset(effect));
        assert(!waveOutUnprepareHeader(effect, &header, sizeof(header)));
        assert(!waveOutClose(effect));
    }
    assert(!waveOutSetVolume(0, 0xffffffffu)); finish();
}
int main(int argc, char **argv)
{
    setbuf(stdout, 0);
    assert(argc == 3 && !hf_chdir(argv[1])); trace = fopen(argv[2], "w"); assert(trace);
    cd_load("acceptance"); cd_model.notify = notified;
    assert(!cdaccept_run(0x1234));
    assert(cd_model.reads && !cd_model.plays && cd_model.tray == 1);
    assert(cd_model.notifications == 4 && cd_model.last_notify == MCI_NOTIFY_SUCCESSFUL);
    finish();
    cd_load("acceptance"); cd_model.notify = notified; cd_model.force = 2; cd_model.auto_analog = 1;
    assert(!cdaccept_run(0x1234));
    assert(!cd_model.reads && cd_model.plays == 3 && cd_model.positions && cd_model.actions);
    assert(cd_model.notifications == 4); finish();
    /* Probe negative: data-only medium cannot pass the mixed-track gate. */
    cd_load("data"); cd_model.notify = notified;
    assert(cdaccept_run(0x1234) && !cd_model.reads && !cd_model.plays); finish();
    pcm_case(65535, 0, 0); pcm_case(65535, 1, 0); pcm_case(32767, 1, 0);
    pcm_case(0, 1, 0); pcm_case(65535, 0, 1);
    /* A changed/removed medium during unlocked READ CD must never submit its
     * bytes or fall back to analog on the new generation. Exactly one failure. */
    for (unsigned i = 0; i < 2; i++) {
        cd_load("mixed"); cmd("open cdaudio alias c", 0); cmd("set c time format tmsf", 0);
        capture = malloc(4); assert(capture); capture_cap = 1; capture_frames = 0;
        cmd("play c from 2 to 3 notify", 0);
        cd_model.during_read = i ? remove_disc : replace_disc;
        cd_tick(); advance(1000); cd_tick();
        assert(cd_model.notifications == 1 && cd_model.last_notify == MCI_NOTIFY_FAILURE && !cd_model.plays);
        assert(capture_frames > 1000);
        for (size_t n = 0; n < capture_frames * 2; n++) assert(!capture[n]);
        free(capture); capture = 0; capture_cap = capture_frames = 0;
        finish();
    }
    wa_close(&engine); fclose(trace);
    puts("PASS mixed CD acceptance: actual probe, notify lifetime, effects, volume, PCM hashes and negative silence");
    return 0;
}
