/* Simulated native device for real production PE audio, never image code.
 * The H1 game adapter supplies real threads and confines PE syscalls.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "linux.h"
#include <ciuki/abi.h>

#define FIRST_FD 1800u
static struct { int open, capture, running; uint64_t accepted; } streams[8];

int h1_audio_syscall(uint32_t call, uint32_t a, uint32_t b, uint32_t c,
                     uint32_t d, int32_t *out) {
    if (call == CIUKI_SYS_OPEN) {
        if (!a || w32_strcmp((const char *)(uintptr_t)a, "/dev/audio"))
            return 0;
        for (unsigned i = 0; i < 8; i++) {
            if (streams[i].open) continue;
            streams[i].open = 1;
            streams[i].capture = (b & O_ACCMODE) == O_RDONLY;
            streams[i].running = 0;
            streams[i].accepted = 0;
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
        host_print(streams[i].capture ? "AUDIO capture close\n" : "AUDIO playback close\n");
        *out = 0;
    } else if (call == CIUKI_SYS_WRITE && !streams[i].capture && c && !(c % 4)) {
        const int16_t *pcm = (const void *)(uintptr_t)b;
        for (unsigned n = 0; n < c / 2; n++) {
            if (pcm[n]) { host_print("AUDIO nonzero playback\n"); break; }
        }
        streams[i].accepted += c / 4;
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
