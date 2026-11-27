/* Private native UI / per-instance MCI broker protocol. SPDX-License-Identifier: MIT */
#ifndef CIUKI_MPLAYER_H
#define CIUKI_MPLAYER_H
#include <stdint.h>
#include <stddef.h>
#define MP_VERSION 1u
#define MP_PATH 224u
#define MP_REFERENCE "CiukiOS.MediaReference.v1"
enum mp_operation { MP_OPEN=1, MP_PLAY, MP_PAUSE, MP_STOP, MP_SEEK, MP_STATUS, MP_CLOSE, MP_TRACK };
enum mp_kind { MP_WAVE, MP_MIDI, MP_AVI, MP_CD };
enum mp_scale { MP_TIME, MP_FRAMES, MP_TRACKS };
enum mp_mode { MP_STOPPED, MP_PLAYING, MP_PAUSED };
struct mp_request {
    uint32_t version, serial, operation, kind, position, end, reserved[2];
    char path[MP_PATH];
};
struct mp_reply {
    uint32_t version, serial, error, kind, mode, position, length, tracks, track, milliseconds, start, has_video;
    uint32_t old_closed; /* MP_OPEN: previous MCI owner is confirmed released */
};
struct mp_selection {
    uint32_t length, position, in, out, kind, scale, rewind, repeat;
};
struct mp_reference {
    uint32_t version, size, kind, scale, in, out;
    char path[MP_PATH];
};
_Static_assert(sizeof(struct mp_request)==256,"channel payload");
void mp_selection_open(struct mp_selection *, uint32_t, uint32_t);
int mp_mark(struct mp_selection *, int);
uint32_t mp_pixel_position(uint32_t, unsigned, unsigned);
int mp_copy_reference(const struct mp_selection *, const char *, struct mp_reference *, void *, size_t, size_t *);
/* Broker session uses the existing MCI implementation through this callback. */
typedef uint32_t (*mp_mci)(void *,uint32_t,uint32_t,uint32_t,void *);
struct mp_session { mp_mci command; void *context; uint32_t device,kind,has_video; };
void mp_session_command(struct mp_session *, const struct mp_request *, struct mp_reply *);
#endif
