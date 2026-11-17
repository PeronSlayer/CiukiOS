/* Windows 98 WINMM exports that the CiukiOS WINMM lacked (fx-w32exports):
 * auxiliary audio devices (none: auxGetNumDevs is 0), the mixer's
 * capabilities, joystick configuration notices, the MMSYSTEM version and the
 * error texts. Behaviour and texts follow Wine 10.0 dlls/winmm (winmm.c,
 * waveform.c, joystick.c, playsound.c, winmm.rc) and the Microsoft Learn
 * reference of each function.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "audio.h"
#include <w32/kernel32.h>

#define MMSYSERR_NOERROR 0u
#define MMSYSERR_BADDEVICEID 2u
#define MMSYSERR_BADERRNUM 9u
#define MMSYSERR_INVALPARAM 11u
#define JOYERR_PARMS 165u
#define MIXER_HANDLE 0x434d4958u /* misc.c mixerOpen */

/* No auxiliary devices (CD audio goes through MCI, misc.c auxGetNumDevs). */
uint32_t W32API auxGetDevCapsA(uintptr_t id, void *caps, uint32_t size) {
  (void)id;
  (void)size;
  return caps ? MMSYSERR_BADDEVICEID : MMSYSERR_INVALPARAM;
}
uint32_t W32API auxGetDevCapsW(uintptr_t id, void *caps, uint32_t size) {
  return auxGetDevCapsA(id, caps, size);
}
uint32_t W32API auxGetVolume(uint32_t id, uint32_t *volume) {
  (void)id;
  return volume ? MMSYSERR_BADDEVICEID : MMSYSERR_INVALPARAM;
}
uint32_t W32API auxSetVolume(uint32_t id, uint32_t volume) {
  (void)id;
  (void)volume;
  return MMSYSERR_BADDEVICEID;
}
uint32_t W32API auxOutMessage(uint32_t id, uint32_t message, uintptr_t a, uintptr_t b) {
  (void)id;
  (void)message;
  (void)a;
  (void)b;
  return MMSYSERR_BADDEVICEID;
}

/* MIXERCAPS of the one CiukiOS mixer (misc.c): one destination (master),
 * Microsoft manufacturer id (MM_MICROSOFT), no product id. */
static uint32_t mixer_caps(uintptr_t id, uint8_t *caps, uint32_t size, int wide) {
  uint8_t full[80];
  static const char name[] = "CiukiOS Mixer";
  uint32_t total = wide ? 80u : 48u;
  if (!caps)
    return MMSYSERR_INVALPARAM;
  if (id && id != MIXER_HANDLE)
    return MMSYSERR_BADDEVICEID;
  w32_fill(full, 0, sizeof(full));
  w32_put16(full, 1);       /* wMid MM_MICROSOFT */
  w32_put32(full + 4, 0x0400);
  for (unsigned i = 0; name[i]; i++) {
    if (wide)
      w32_put16(full + 8 + i * 2, (uint16_t)name[i]);
    else
      full[8 + i] = (uint8_t)name[i];
  }
  uint8_t *tail = full + (wide ? 72 : 40);
  w32_put32(tail, 0);     /* fdwSupport */
  w32_put32(tail + 4, 1); /* cDestinations */
  w32_copy(caps, full, size < total ? size : total);
  return MMSYSERR_NOERROR;
}
uint32_t W32API mixerGetDevCapsA(uintptr_t id, void *caps, uint32_t size) {
  return mixer_caps(id, caps, size, 0);
}
uint32_t W32API mixerGetDevCapsW(uintptr_t id, void *caps, uint32_t size) {
  return mixer_caps(id, caps, size, 1);
}

/* Wine joystick.c joyConfigChanged: flags must be 0. */
uint32_t W32API joyConfigChanged(uint32_t flags) { return flags ? JOYERR_PARMS : 0; }
/* MMSYSTEM 3.10 (Wine playsound.c mmsystemGetVersion). */
uint32_t W32API mmsystemGetVersion(void) { return 0x030a; }

/* Error texts: Wine dlls/winmm/winmm.rc (the Windows wording). */
static const char *const system_errors[] = {
    "The specified command was carried out.",
    "Undefined external error.",
    "A device ID has been used that is out of range for your system.",
    "The driver was not enabled.",
    "The specified device is already in use. Wait until it is free, and then try again.",
    "The specified device handle is invalid.",
    "There is no driver installed on your system!",
    "Not enough memory available for this task. Quit one or more applications to increase "
    "available memory, and then try again.",
    "This function is not supported. Use the Capabilities function to determine which "
    "functions and messages the driver supports.",
    "An error number was specified that is not defined in the system.",
    "An invalid flag was passed to a system function.",
    "An invalid parameter was passed to a system function."};
static const char *const wave_errors[] = {
    "The specified format is not supported or cannot be translated. Use the Capabilities "
    "function to determine the supported formats.",
    "Cannot perform this operation while media data is still playing. Reset the device, or "
    "wait until the data is finished playing.",
    "The wave header was not prepared. Use the Prepare function to prepare the header, and "
    "then try again.",
    "Cannot open the device without using the WAVE_ALLOWSYNC flag. Use the flag, and then try "
    "again."};
static const char *const midi_errors[] = {
    "The MIDI header was not prepared. Use the Prepare function to prepare the header, and "
    "then try again.",
    "Cannot perform this operation while media data is still playing. Reset the device, or "
    "wait until the data is finished playing.",
    "A MIDI map was not found. There may be a problem with the driver, or the MIDIMAP.CFG "
    "file may be corrupt or missing.",
    "The port is transmitting data to the device. Wait until the data has been transmitted, "
    "and then try again.",
    "The current MIDI Mapper setup refers to a MIDI device that is not installed on the "
    "system.",
    "The current MIDI setup is damaged. Copy the original MIDIMAP.CFG file to the Windows "
    "SYSTEM directory, and then try again."};
static uint32_t error_text(uint32_t error, void *out, uint32_t size, int wide, int midi) {
  const char *text = 0;
  if (!out)
    return MMSYSERR_INVALPARAM;
  if (!size)
    return MMSYSERR_NOERROR;
  if (error < sizeof(system_errors) / sizeof(*system_errors))
    text = system_errors[error];
  else if (!midi && error >= 32 && error < 32 + sizeof(wave_errors) / sizeof(*wave_errors))
    text = wave_errors[error - 32];
  else if (midi && error >= 64 && error < 64 + sizeof(midi_errors) / sizeof(*midi_errors))
    text = midi_errors[error - 64];
  if (!text)
    return MMSYSERR_BADERRNUM;
  uint32_t i = 0;
  for (; text[i] && i + 1 < size; i++) {
    if (wide)
      w32_put16((uint8_t *)out + i * 2, (uint8_t)text[i]);
    else
      ((char *)out)[i] = text[i];
  }
  if (wide)
    w32_put16((uint8_t *)out + i * 2, 0);
  else
    ((char *)out)[i] = 0;
  return MMSYSERR_NOERROR;
}
uint32_t W32API waveOutGetErrorTextA(uint32_t e, char *out, uint32_t n) {
  return error_text(e, out, n, 0, 0);
}
uint32_t W32API waveOutGetErrorTextW(uint32_t e, WCHAR *out, uint32_t n) {
  return error_text(e, out, n, 1, 0);
}
uint32_t W32API midiOutGetErrorTextA(uint32_t e, char *out, uint32_t n) {
  return error_text(e, out, n, 0, 1);
}
uint32_t W32API midiOutGetErrorTextW(uint32_t e, WCHAR *out, uint32_t n) {
  return error_text(e, out, n, 1, 1);
}
uint32_t W32API midiInGetErrorTextA(uint32_t e, char *out, uint32_t n) {
  return error_text(e, out, n, 0, 1);
}
uint32_t W32API midiInGetErrorTextW(uint32_t e, WCHAR *out, uint32_t n) {
  return error_text(e, out, n, 1, 1);
}
