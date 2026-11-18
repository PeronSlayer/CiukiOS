/* SPDX-License-Identifier: LGPL-2.1-or-later
 * fx-inst-dxredist: DSOUND ordinal 9, GetDeviceID (dsound.spec; Wine 10.0
 * dlls/dsound/dsound_main.c). dsound.c is linked unmodified; its audio
 * back-end symbols are never reached by this call. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
struct guid { uint32_t a; uint16_t b, c; uint8_t d[8]; };
int32_t GetDeviceID(const struct guid *src, struct guid *dest);
#define G(n) {0xdef00000u + (n), 0x9c6d, 0x47ed, {0xaa, 0xf1, 0x4d, 0xda, 0x8f, 0x2b, 0x5c, 3}}
int main(void) {
    struct guid playback = G(0), capture = G(1), voice_playback = G(2), voice_capture = G(3);
    struct guid other = {0x12345678, 1, 2, {3, 4, 5, 6, 7, 8, 9, 10}}, zero = {0}, out;
    int bad = 0;
    bad |= GetDeviceID(0, &out) != (int32_t)0x80070057;
    bad |= GetDeviceID(&playback, 0) != (int32_t)0x80070057;
    bad |= GetDeviceID(&playback, &out) || memcmp(&out, &playback, sizeof out);
    bad |= GetDeviceID(&voice_playback, &out) || memcmp(&out, &playback, sizeof out);
    bad |= GetDeviceID(&capture, &out) || memcmp(&out, &capture, sizeof out);
    bad |= GetDeviceID(&voice_capture, &out) || memcmp(&out, &capture, sizeof out);
    bad |= GetDeviceID(&other, &out) || memcmp(&out, &other, sizeof out);   /* any other GUID passes through */
    bad |= GetDeviceID(&zero, &out) || memcmp(&out, &zero, sizeof out);
    puts(bad ? "FAIL GetDeviceID" : "PASS GetDeviceID default GUIDs map to the device, others pass through");
    return bad;
}
