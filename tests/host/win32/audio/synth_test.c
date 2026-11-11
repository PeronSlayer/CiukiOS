#define _POSIX_C_SOURCE 200809L
#include "../../../../sdk/win32/audio/synth.c"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static uint32_t bytes, peak;
void *wa_alloc(uint32_t n) {
  uint32_t *p = calloc(1, n + 16);
  assert(p);
  *p = n;
  bytes += n;
  if (bytes > peak)
    peak = bytes;
  return p + 4;
}
void wa_free(void *p) {
  if (p) {
    uint32_t *q = (uint32_t *)p - 4;
    bytes -= *q;
    free(q);
  }
}
static uint64_t cpu(void) {
  struct timespec t;
  assert(!clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t));
  return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}
static void render(int32_t *p, uint32_t n) {
  memset(p, 0, n * 8);
  wa_synth_render(0, p, n, 44100);
}
static void source_control_oracle(void) {
  /* Exercise the real SoundFont renderer through the same summation path
   * as waveOut/DirectSound and digital CD, with independent stereo lines. */
  static struct wa_engine e;
  struct wa_transport transport={0};
  struct wa_format format={1,2,44100,176400,4,16,0};
  struct wa_samples *wave=wa_alloc(sizeof(*wave)+4),*cd=wa_alloc(sizeof(*cd)+4);
  wave->refs=cd->refs=1;wave->bytes=cd->bytes=4;
  w32_put16(wave->data,4000);w32_put16(wave->data+2,(uint16_t)-4000);
  w32_put16(cd->data,2000);w32_put16(cd->data+2,1000);
  int32_t reference[256];int16_t result[256];
  wa_synth_reset();wa_synth_short(0x7f3c90);render(reference,128);
  bool sounding=false;for(unsigned i=0;i<256;i++)sounding|=reference[i]!=0;assert(sounding);
  static const unsigned cases[][6]={{100,100,100,100,100,100},{0,0,100,100,100,100},
      {100,100,0,0,100,100},{100,100,100,100,0,0},{0,100,100,0,25,75},
      {100,0,0,100,75,25},{31,63,47,89,29,11},{0,0,0,0,0,0}};
  for(unsigned test=0;test<sizeof(cases)/sizeof(*cases);test++) {
    wa_init(&e,&transport);e.synth=wa_synth_render;
    struct wa_source a,b;wa_source_init(&a,&format);wa_source_init(&b,&format);
    a.samples=wave;b.samples=cd;a.playing=b.playing=a.looping=b.looping=1;b.route=2;
    assert(!wa_register(&e,&a) && !wa_register(&e,&b));
    for(unsigned line=0;line<3;line++)for(unsigned channel=0;channel<2;channel++)
      e.line_gain[line][channel]=cases[test][line*2+channel];
    wa_synth_reset();wa_synth_short(0x7f3c90);
    assert(wa_render(&e,result,128)==128);
    for(unsigned i=0;i<128;i++)for(unsigned channel=0;channel<2;channel++) {
      int expected=(channel ? -4000 : 4000)*(int)cases[test][channel]/100+
          reference[i*2+channel]*(int)cases[test][2+channel]/100+
          (channel ? 1000 : 2000)*(int)cases[test][4+channel]/100;
      if(expected>32767)expected=32767;else if(expected< -32768)expected= -32768;
      assert(result[i*2+channel]==expected);
    }
    wa_unregister(&e,&a);wa_unregister(&e,&b);
  }
  wa_free(wave);wa_free(cd);
  puts("PASS actual SoundFont/Wave/digital-CD source isolation: mute, balance and independent stereo gains");
}
int main(int argc, char **argv) {
  assert(argc == 2);
  FILE *f = fopen(argv[1], "rb");
  assert(f);
  assert(!fseek(f, 0, SEEK_END));
  long n = ftell(f);
  rewind(f);
  void *data = malloc(n);
  assert(data);
  assert(fread(data, 1, n, f) == (size_t)n);
  fclose(f);
  assert(!wa_synth_load(data, (uint32_t)n));
  assert(synth->fontSamples >= (const short *)data &&
         (const char *)synth->fontSamples < (const char *)data + n);
  assert(tsf_get_presetcount(synth) == 129);
  source_control_oracle();
  assert(!wa_bank_full(64, 32) && !wa_bank_full(128, 120) &&
         !wa_bank_full(256, 240) && !wa_bank_full(512, 128) &&
         wa_bank_full(512, 300));
  int32_t a[1024], b[1024];
  wa_synth_reset();
  assert(!wa_synth_short(0x7f3c90));
  render(a, 512);
  assert(wa_synth_voices() == 1);
  int nonzero = 0;
  for (unsigned i = 0; i < 1024; i++)
    nonzero |= a[i] != 0;
  assert(nonzero);
  wa_synth_reset();
  assert(!wa_synth_short(0x01c0));
  assert(program[0] == 1);
  assert(!wa_synth_short(0x7f3c90));
  render(b, 512);
  assert(memcmp(a, b, sizeof(a)));
  wa_synth_reset();
  wa_synth_short(0x7f3c90);
  wa_synth_short(0x0040b0);
  wa_synth_short(0x007bb0);
  render(b, 512); /* all notes off enters release */
  wa_synth_reset();
  wa_synth_short(0x7f40b0);
  wa_synth_short(0x7f3c90);
  wa_synth_short(0x003c80);
  assert(synth->voices[0].heldSustain);
  wa_synth_short(0x0040b0);
  assert(synth->voices[0].ampenv.segment == TSF_SEGMENT_RELEASE);
  wa_synth_reset();
  wa_synth_short(0x7f3c90);
  wa_synth_short(0x0007b0);
  render(b, 512);
  for (unsigned i = 0; i < 1024; i++)
    assert(!b[i]);
  wa_synth_short(0x7f07b0);
  wa_synth_short(0x000bb0);
  render(b, 512);
  for (unsigned i = 0; i < 1024; i++)
    assert(!b[i]);
  wa_synth_short(0x0065b0);
  wa_synth_short(0x0064b0);
  wa_synth_short(0x0c06b0);
  assert(tsf_channel_get_pitchrange(synth, 0) == 12);
  wa_synth_short(0x7f7fe0);
  assert(tsf_channel_get_pitchwheel(synth, 0) == 16383);
  /* fx-bc-ax9: Data Increment/Decrement step the selected RPN. */
  wa_synth_short(0x0060b0);
  assert(tsf_channel_get_pitchrange(synth, 0) == 13);
  wa_synth_short(0x0061b0);
  wa_synth_short(0x0061b0);
  assert(tsf_channel_get_pitchrange(synth, 0) == 11);
  wa_synth_short(0x0060b0);
  wa_synth_short(0x0264b0); /* RPN 2, coarse tuning */
  wa_synth_short(0x0060b0);
  assert(tsf_channel_get_tuning(synth, 0) == 1);
  wa_synth_short(0x0061b0);
  assert(tsf_channel_get_tuning(synth, 0) == 0);
  wa_synth_short(0x0064b0);
  /* Reset All Controllers follows MIDI RP-015 (FluidSynth
   * fluid_channel_init_ctrl): pitch bend, pressure, wheel, pedals and
   * expression reset; volume, pan and the pitch-bend range stay. */
  wa_synth_short(0x3007b0);
  wa_synth_short(0x200ab0);
  wa_synth_short(0x7f40b0);
  wa_synth_short(0x50d0);
  wa_synth_short(0x4001b0);
  assert(synth->channels->channels[0].vibratoCents > 56.6f &&
         synth->channels->channels[0].vibratoCents < 56.8f); /* 50*80/127 + 50*64/127 */
  wa_synth_short(0x0079b0);
  assert(bend[0] == 8192 && tsf_channel_get_pitchwheel(synth, 0) == 8192);
  assert(tsf_channel_get_pitchrange(synth, 0) == 12);
  assert(synth->channels->channels[0].midiVolume >> 7 == 0x30 &&
         synth->channels->channels[0].midiPan >> 7 == 0x20 &&
         synth->channels->channels[0].midiExpression == 16383 &&
         !synth->channels->channels[0].sustain &&
         synth->channels->channels[0].midiRPN == 0x3fff &&
         !modulation[0] && !pressure[0] &&
         synth->channels->channels[0].vibratoCents == 0.0f);
  /* SF2.01 8.4.3/8.4.4: channel pressure and CC1 each give up to 50 cents
   * of vibrato LFO depth on the sounding voices; polyphonic pressure has no
   * default modulator. */
  wa_synth_reset();
  wa_synth_short(0x7f3c90);
  render(a, 512);
  wa_synth_reset();
  wa_synth_short(0x7f3c90);
  wa_synth_short(0x7f3ca0);
  render(b, 512);
  assert(!memcmp(a, b, sizeof(a)));
  wa_synth_short(0x7fd0);
  assert(synth->channels->channels[0].vibratoCents == 50.0f);
  wa_synth_reset();
  wa_synth_short(0x7f3c90);
  wa_synth_short(0x7fd0);
  render(b, 512);
  assert(memcmp(a, b, sizeof(a)));
  wa_synth_short(0x7f01b0);
  assert(synth->channels->channels[0].vibratoCents == 100.0f);
  /* Mode messages (124-127) turn the channel's notes off. */
  wa_synth_short(0x007eb0);
  assert(synth->voices[0].ampenv.segment == TSF_SEGMENT_RELEASE);
  wa_synth_short(0x007bb0);
  uint8_t reset[] = {0xf0, 0x7e, 0x7f, 9, 1, 0xf7},
          quiet[] = {0xf0, 0x7f, 0x7f, 4, 1, 0, 0, 0xf7};
  assert(!wa_synth_long(quiet, sizeof(quiet)) && master == 0);
  assert(!wa_synth_long(reset, sizeof(reset)) && master == 16383);
  quiet[3] = 8;
  assert(wa_synth_long(quiet, sizeof(quiet)) == 8);
  assert(wa_synth_long(quiet, 4) == 11);
  wa_synth_reset();
  for (unsigned i = 0; i < 65; i++)
    wa_synth_short(0x7f0090 | ((i + 24) << 8));
  assert(wa_synth_voices() == 64);
  unsigned found = 0;
  for (unsigned i = 0; i < 64; i++)
    found |= synth->voices[i].playingKey == 88;
  assert(found);
  /* Exact batch invariance of the production synth state. */
  wa_synth_reset();
  wa_synth_short(0x7f3c90);
  render(a, 512);
  wa_synth_reset();
  wa_synth_short(0x7f3c90);
  memset(b, 0, sizeof(b));
  for (unsigned i = 0; i < 512; i++)
    wa_synth_render(0, b + i * 2, 1, 44100);
  assert(!memcmp(a, b, sizeof(a)));
  for (unsigned voices = 1; voices <= 64; voices *= 8) {
    wa_synth_reset();
    for (unsigned i = 0; i < voices; i++)
      wa_synth_short(0x7f0090 | ((i % 48 + 36) << 8));
    uint64_t start = cpu();
    for (unsigned batch = 0; batch < 172; batch++)
      render(b, 256);
    uint64_t elapsed = cpu() - start;
    printf("synth cost authored voices=%u frames=44032 cpu_ns=%llu "
           "ns_per_frame_voice=%.2f\n",
           voices, (unsigned long long)elapsed,
           (double)elapsed / (44032 * voices));
  }
  assert(peak + sizeof(struct wa_engine) < WA_PRIVATE_LIMIT);
  printf("synth private metadata=%u peak=%u engine=%zu decoded_cache=0\n",
         bytes, peak, sizeof(struct wa_engine));
  tsf_close(synth);
  synth = 0;
  assert(!bytes);
  free(data);
  puts("PASS synth "
       "programs/controllers/sustain/RPN/bend/GM-reset/master-volume/"
       "voice-stealing/banks/cache/batches");
  return 0;
}
