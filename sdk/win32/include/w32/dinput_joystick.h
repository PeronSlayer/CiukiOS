/* DirectInput joystick ABI, original declarations from SDK facts.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_W32_DINPUT_JOYSTICK_H
#define CIUKI_W32_DINPUT_JOYSTICK_H
#include <stdint.h>
#define DIEDFL_FORCEFEEDBACK 0x100u
#define DIDEVTYPE_JOYSTICK 4u
#define DI8DEVTYPE_JOYSTICK 0x14u
#define DIDFT_POV 16u
#define DIDOI_ASPECTPOSITION 0x100u
#define DIDOI_ASPECTVELOCITY 0x200u
#define DIDOI_ASPECTACCEL 0x300u
#define DIDOI_ASPECTFORCE 0x400u
typedef struct {
  int32_t lX;
  int32_t lY;
  int32_t lZ;
  int32_t lRx;
  int32_t lRy;
  int32_t lRz;
  int32_t rglSlider[2];
  uint32_t rgdwPOV[4];
  uint8_t rgbButtons[32];
} DIJOYSTATE;
typedef struct {
  int32_t lX;
  int32_t lY;
  int32_t lZ;
  int32_t lRx;
  int32_t lRy;
  int32_t lRz;
  int32_t rglSlider[2];
  uint32_t rgdwPOV[4];
  uint8_t rgbButtons[128];
  int32_t lVX;
  int32_t lVY;
  int32_t lVZ;
  int32_t lVRx;
  int32_t lVRy;
  int32_t lVRz;
  int32_t rglVSlider[2];
  int32_t lAX;
  int32_t lAY;
  int32_t lAZ;
  int32_t lARx;
  int32_t lARy;
  int32_t lARz;
  int32_t rglASlider[2];
  int32_t lFX;
  int32_t lFY;
  int32_t lFZ;
  int32_t lFRx;
  int32_t lFRy;
  int32_t lFRz;
  int32_t rglFSlider[2];
} DIJOYSTATE2;
#endif
