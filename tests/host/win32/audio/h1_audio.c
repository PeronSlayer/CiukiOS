/* Simulated native device for real production PE audio, never image code.
 * The H1 game adapter supplies real threads and confines PE syscalls.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "linux.h"
#include <ciuki/abi.h>

#define FIRST_FD 1800u
/* fx-dsnotify: per playback stream, the frames written, those with a
 * nonzero sample and the first and last of them; "AUDIO nonzero playback"
 * once per stream; the counts at close ("AUDIO playback close frames=<hex>
 * nonzero=<hex> first=<hex> last=<hex> peak=<hex>", the largest magnitude)
 * and after every 48000 frames
 * ("AUDIO playback second ...", for a stream the process never closes). */
static struct { int open, capture, running, heard; uint64_t accepted, nonzero, first, last, peak; } streams[8];
static void print_count(const char *name, uint64_t v) {
    char b[40];
    unsigned n = 0;
    for (const char *p = name; *p && n < 20; p++) b[n++] = *p;
    b[n++] = '0'; b[n++] = 'x';
    for (int i = 7; i >= 0; i--) b[n++] = "0123456789abcdef"[(uint32_t)(v >> (4 * i)) & 15];
    b[n] = 0;
    host_print(b);
}
static void print_counts(const char *line, unsigned i) {
    host_print(line);
    print_count(" frames=", streams[i].accepted);
    print_count(" nonzero=", streams[i].nonzero);
    print_count(" first=", streams[i].first);
    print_count(" last=", streams[i].last);
    print_count(" peak=", streams[i].peak);
    host_print("\n");
}
/* /dev/mixer: the runtime opens it to enumerate endpoints (wa_output_endpoint,
 * wa_capture_endpoint) and to read the master volume. This device model has
 * no endpoint identities: ENUM_ENDPOINT answers like a legacy native service
 * (one default device), the master volume is full. */
#define MIXER_FIRST_FD 1900u
static int mixers[8];

int h1_audio_syscall(uint32_t call, uint32_t a, uint32_t b, uint32_t c,
                     uint32_t d, int32_t *out) {
    if (call == CIUKI_SYS_OPEN && a && !w32_strcmp((const char *)(uintptr_t)a, "/dev/mixer")) {
        for (unsigned i = 0; i < 8; i++) {
            if (mixers[i]) continue;
            mixers[i] = 1;
            *out = MIXER_FIRST_FD + i;
            return 1;
        }
        *out = -24;
        return 1;
    }
    if (a >= MIXER_FIRST_FD && a < MIXER_FIRST_FD + 8 && mixers[a - MIXER_FIRST_FD] &&
        (call == CIUKI_SYS_CLOSE || call == CIUKI_SYS_DEVCTL)) {
        if (call == CIUKI_SYS_CLOSE) {
            mixers[a - MIXER_FIRST_FD] = 0;
            *out = 0;
        } else if (b == MIXER_GET_MASTER && d == sizeof(struct ciuki_mixer_master)) {
            struct ciuki_mixer_master *m = (void *)(uintptr_t)c;
            m->left = m->right = 100;
            *out = 0;
        } else {
            *out = -22; /* MIXER_ENUM_ENDPOINT and the rest: legacy service, one default */
        }
        return 1;
    }
    if (call == CIUKI_SYS_OPEN) {
        if (!a || w32_strcmp((const char *)(uintptr_t)a, "/dev/audio"))
            return 0;
        for (unsigned i = 0; i < 8; i++) {
            if (streams[i].open) continue;
            streams[i].open = 1;
            streams[i].capture = (b & O_ACCMODE) == O_RDONLY;
            streams[i].running = streams[i].heard = 0;
            streams[i].accepted = streams[i].nonzero = streams[i].peak = 0;
            host_print(streams[i].capture ? "AUDIO capture open\n" : "AUDIO playback open\n");
            *out = FIRST_FD + i;
            return 1;
        }
        *out = -24;
        return 1;
    }
    if (a < FIRST_FD || a >= FIRST_FD + 8 || !streams[a - FIRST_FD].open)
        return 0;
    unsigned i = a - FIRST_FD;
    *out = -22;
    if (call == CIUKI_SYS_CLOSE) {
        streams[i].open = 0;
        if (streams[i].capture) {
            host_print("AUDIO capture close\n");
        } else {
            print_counts("AUDIO playback close", i);
        }
        *out = 0;
    } else if (call == CIUKI_SYS_WRITE && !streams[i].capture && c && !(c % 4)) {
        const int16_t *pcm = (const void *)(uintptr_t)b;
        uint64_t at = streams[i].accepted;
        for (unsigned n = 0; n < c / 4; n++)
            if (pcm[n * 2] || pcm[n * 2 + 1]) {
                for (unsigned ch = 0; ch < 2; ch++) {
                    int32_t v = pcm[n * 2 + ch];
                    if ((uint64_t)(v < 0 ? -v : v) > streams[i].peak) streams[i].peak = (uint64_t)(v < 0 ? -v : v);
                }
                if (!streams[i].nonzero) streams[i].first = at + n;
                streams[i].last = at + n;
                streams[i].nonzero++;
            }
        if (streams[i].nonzero && !streams[i].heard) {
            streams[i].heard = 1;
            host_print("AUDIO nonzero playback\n");
        }
        streams[i].accepted += c / 4;
        if (streams[i].accepted / 48000 != at / 48000) print_counts("AUDIO playback second", i);
        *out = c;
    } else if (call == CIUKI_SYS_DEVCTL) {
        void *record = (void *)(uintptr_t)c;
        if (b == AUDIO_SET_FORMAT && d == sizeof(struct ciuki_audio_format)) {
            ((struct ciuki_audio_format *)record)->output_rate = 48000;
            *out = 0;
        } else if (b == AUDIO_GET_STATUS && d == sizeof(struct ciuki_audio_status)) {
            struct ciuki_audio_status *s = record;
            s->accepted_frames = s->consumed_frames = streams[i].accepted;
            s->output_rate = 48000;
            s->stream_generation = 1;
            *out = 0;
        } else if (b == AUDIO_SET_PRODUCER_TARGET || b == AUDIO_SET_SOURCE || b == AUDIO_NOTIFY_SOUND) {
            *out = 0;
        } else if (streams[i].capture && d == sizeof(struct ciuki_audio_capture)) {
            struct ciuki_audio_capture *s = record;
            if (b == AUDIO_CAPTURE_CAPS) {
                s->available = 1; s->rate = 48000; s->channels = 2;
                s->format = CIUKI_AUDIO_S16LE;
                *out = 0;
            } else if (b == AUDIO_CAPTURE_ACQUIRE || b == AUDIO_CAPTURE_RELEASE) {
                *out = 0;
            } else if (b == AUDIO_CAPTURE_START || b == AUDIO_CAPTURE_STOP) {
                streams[i].running = b == AUDIO_CAPTURE_START;
                host_print(streams[i].running ? "AUDIO capture start\n" : "AUDIO capture stop\n");
                *out = 0;
            }
        } else if (streams[i].capture && b == AUDIO_CAPTURE_READ &&
                   d == sizeof(struct ciuki_audio_capture_data)) {
            *out = -EAGAIN;
        }
    }
    return 1;
}
