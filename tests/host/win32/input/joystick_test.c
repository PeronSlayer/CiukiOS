/* Production DirectInput with calibrated USB/game-port fixture devices.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <w32/kernel32.h>
static const void *pointer_value;
static DWORD model_pointer(const void *p) {
  pointer_value = p;
  return 1;
}
#undef K32_PTR
#define K32_PTR(p) model_pointer(p)
#include "../../../../sdk/win32/input/directinput.c"
static unsigned attached = 1, gen = 7, session = 11, allocations, notified,
                enums, object_enums;
static LONG calibrated = -32767;
static unsigned wheel_only;
static unsigned hat = 2, button_bits = 0x80000001u;
static GUID found[2];
static struct w32_input_snapshot snapshot = {.foreground = (HWND)1};
HANDLE W32API GetProcessHeap(void) { return (HANDLE)1; }
void *W32API HeapAlloc(HANDLE heap, DWORD flags, DWORD bytes) {
  (void)heap;
  (void)flags;
  void *p = calloc(1, bytes);
  if (p)
    allocations++;
  return p;
}
BOOL W32API HeapFree(HANDLE heap, DWORD flags, void *p) {
  (void)heap;
  (void)flags;
  if (p) {
    assert(allocations);
    allocations--;
    free(p);
  }
  return 1;
}
BOOL W32API SetEvent(HANDLE h) {
  assert(h == (HANDLE)77);
  notified++;
  return 1;
}
DWORD W32API GetCurrentProcessId(void) { return 1; }
DWORD W32API GetTickCount(void) { return 1234; }
void W32API SetLastError(DWORD e) { (void)e; }
void w32_diag(const char *a, const char *b, const char *c) {
  (void)a;
  (void)b;
  (void)c;
}
BOOL W32API IsWindow(HWND h) { return h == (HWND)1; }
LONG W32API GetWindowLongA(HWND h, int n) {
  (void)h;
  (void)n;
  return WS_VISIBLE;
}
DWORD W32API GetWindowThreadProcessId(HWND h, DWORD *pid) {
  if (pid)
    *pid = 1;
  return h == (HWND)1;
}
int W32API GetKeyNameTextA(LONG lp, char *out, int bytes) {
  (void)lp;
  if (bytes)
    out[0] = 0;
  return 0;
}
void W32API CiukiUserInputLock(void) {}
void W32API CiukiUserInputUnlock(void) {}
void W32API CiukiUserInputPump(void) {}
BOOL W32API CiukiUserInputSubscribe(W32_INPUT_SINK sink, void *ctx, BOOL add) {
  (void)sink;
  (void)ctx;
  (void)add;
  return 1;
}
void W32API CiukiUserInputSnapshot(struct w32_input_snapshot *s) {
  *s = snapshot;
}
BOOL W32API CiukiUserInputPointer(HWND h, UINT flags) {
  assert(!h && !flags);
  return 1;
}
int32_t w32_ciuki_call(void *p, uint32_t size) {
  struct ciuki_w32_system_args *a = p;
  assert(size == sizeof(*a) && a->action == W32_S_JOYSTICK && a->low == 1);
  if (!attached) {
    a->error = 1167;
    return 0;
  }
  if (a->value == 0) {
    struct ciuki_joystick_control *q = (void *)pointer_value;
    assert(a->extra == sizeof(*q));
    if (q->operation == CIUKI_JOY_NEXT) {
      assert(!q->generation);
      if (q->device >= 257) {
        a->error = 1167;
        return 0;
      }
      q->device = q->device ? 257 : 1;
      q->generation = gen;
    } else {
      assert(q->operation == CIUKI_JOY_QUERY);
      if (q->generation != gen) {
        a->error = 1167;
        return 0;
      }
    }
    q->attached = 1;
    q->session = session;
  } else if (a->value == 1) {
    struct ciuki_hid_caps *c = (void *)pointer_value;
    assert(a->extra == sizeof(*c) && c->generation == gen);
    c->classes = CIUKI_HID_JOYSTICK;
    c->attached = 1;
    c->axes = c->device == 1 ? (wheel_only ? 0x100 : 0x25) : 15;
    c->hats = c->device == 1 ? 1 : 0;
    c->buttons = c->device == 1 ? 0x80000003u : 15;
  } else {
    struct ciuki_hid_state *s = (void *)pointer_value;
    assert(a->value == 2 && a->extra == sizeof(*s) && s->generation == gen);
    s->attached = 1;
    s->axes[0] = calibrated;
    s->axes[1] = 32767;
    s->axes[2] = 0;
    s->axes[5] = 16384;
    s->axes[8] = 32767;
    s->buttons = button_bits;
    for (unsigned i = 0; i < 4; i++)
      s->hats[i] = -1;
    s->hats[0] = (int32_t)hat;
  }
  a->result = 1;
  return 0;
}
static BOOL W32API enumerate_device(const void *record, void *ctx) {
  (void)ctx;
  assert(enums < 2);
  const DIDEVICEINSTANCEA *d = record;
  assert(d->dwSize == 580 && strstr(d->tszInstanceName, "joystick"));
  assert((d->dwDevType & 255) == DIDEVTYPE_JOYSTICK);
  found[enums++] = d->guidInstance;
  return 1;
}
static BOOL W32API enumerate_object(const void *record, void *ctx) {
  (void)ctx;
  const DIDEVICEOBJECTINSTANCEA *o = record;
  assert(o->dwSize == 316 && o->dwOfs < 80);
  object_enums++;
  return 1;
}
static void check_devices(void) {
  IDirectInput *input;
  assert(!DirectInputCreateA(0, 0x700, &input, 0));
  assert(!input->lpVtbl->EnumDevices(input, DIDEVTYPE_JOYSTICK,
                                     enumerate_device, 0, 0));
  assert(enums == 2);
  assert(!input->lpVtbl->EnumDevices(
      input, DIDEVTYPE_JOYSTICK, enumerate_device, 0, DIEDFL_FORCEFEEDBACK));
  assert(enums == 2);
  IDirectInputDevice *usb, *port;
  assert(!input->lpVtbl->CreateDevice(input, &found[0], &usb, 0));
  assert(!input->lpVtbl->CreateDevice(input, &found[1], &port, 0));
  DIDEVCAPS caps = {.dwSize = 44};
  assert(!usb->lpVtbl->GetCapabilities(usb, &caps));
  assert(caps.dwAxes == 3 && caps.dwButtons == 3 && caps.dwPOVs == 1 &&
         !(caps.dwFlags & 0x100));
  assert(!usb->lpVtbl->EnumObjects(usb, enumerate_object, 0, 0) &&
         object_enums == 7);
  assert(!usb->lpVtbl->SetDataFormat(usb, &c_dfDIJoystick2));
  assert(!port->lpVtbl->SetDataFormat(port, &c_dfDIJoystick));
  DIPROPRANGE range = {{24, 16, 0, DIPH_DEVICE}, -1000, 1000};
  assert(!port->lpVtbl->SetProperty(port, DIPROP_RANGE, &range.diph));
  DIPROPDWORD deadzone = {{20, 16, 0, DIPH_DEVICE}, 1000},
              buffer = {{20, 16, 0, DIPH_DEVICE}, 3};
  assert(!port->lpVtbl->SetProperty(port, DIPROP_DEADZONE, &deadzone.diph));
  assert(!usb->lpVtbl->SetProperty(usb, DIPROP_BUFFERSIZE, &buffer.diph));
  assert(!usb->lpVtbl->SetEventNotification(usb, (HANDLE)77));
  assert(!usb->lpVtbl->SetCooperativeLevel(usb, (HWND)1,
                                           DISCL_BACKGROUND | DISCL_EXCLUSIVE));
  assert(!port->lpVtbl->SetCooperativeLevel(
      port, (HWND)1, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE));
  assert(!usb->lpVtbl->Acquire(usb));
  assert(!port->lpVtbl->Acquire(port));
  DIJOYSTATE2 state;
  DIJOYSTATE ps;
  assert(!usb->lpVtbl->GetDeviceState(usb, sizeof(state), &state));
  assert(state.lX == 0 && state.lY == 0 && state.lZ == 32767 &&
         state.lRz > 49000);
  assert(state.rgbButtons[0] == 128 && state.rgbButtons[2] == 128 &&
         !state.rgbButtons[127]);
  assert(state.rgdwPOV[0] == 9000 && state.rgdwPOV[1] == DI_INFINITE &&
         !state.lFX);
  assert(!port->lpVtbl->GetDeviceState(port, sizeof(ps), &ps));
  assert(ps.lX == -1000 && ps.lY == 1000 && ps.lZ == 0 &&
         ps.rgdwPOV[0] == DI_INFINITE);
  calibrated = 1000;
  assert(!port->lpVtbl->GetDeviceState(port, sizeof(ps), &ps) &&
         ps.lX == 0); /* dead zone on calibrated data */
  calibrated = 32767;
  button_bits = 2;
  hat = UINT32_MAX;
  assert(!usb->lpVtbl->Poll(usb));
  assert(notified >= 3);
  DWORD count = 8;
  DIDEVICEOBJECTDATA_DX3 events[8];
  assert(usb->lpVtbl->GetDeviceData(usb, 16, events, &count, 0) ==
             DI_BUFFEROVERFLOW &&
         count == 3);
  assert(events[0].dwOfs == 0 && events[0].dwData == 65535 &&
         events[0].dwTimeStamp == 1234);
  assert(!usb->lpVtbl->GetDeviceState(usb, sizeof(state), &state) &&
         state.lX == 65535 && state.rgdwPOV[0] == DI_INFINITE);
  assert(!state.rgbButtons[0] && state.rgbButtons[1] == 128 &&
         !state.rgbButtons[2]);
  void *effect_out = (void *)1;
  assert(usb->lpVtbl->CreateEffect(usb, 0, 0, &effect_out, 0) ==
             DIERR_UNSUPPORTED &&
         !effect_out);
  DWORD ff = 99;
  assert(usb->lpVtbl->GetForceFeedbackState(usb, &ff) == DIERR_UNSUPPORTED &&
         !ff);
  void *device2;
  assert(
      !usb->lpVtbl->QueryInterface(usb, &IID_IDirectInputDevice2A, &device2));
  ((IDirectInputDevice *)device2)->lpVtbl->Release(device2);
  session++;
  assert(usb->lpVtbl->GetDeviceState(usb, sizeof(state), &state) ==
         DIERR_INPUTLOST);
  assert(input->lpVtbl->GetDeviceStatus(input, &found[0]) == DIERR_NOTFOUND);
  attached = 0;
  assert(port->lpVtbl->Poll(port) == DIERR_INPUTLOST);
  assert(!usb->lpVtbl->Release(usb));
  assert(!port->lpVtbl->Release(port));
  assert(!input->lpVtbl->Release(input));
  assert(!allocations && !devices);
  attached = 1;
  wheel_only = 1;
  enums = 0;
  assert(!DirectInputCreateA(0, 0x700, &input, 0));
  assert(!input->lpVtbl->EnumDevices(input, 4, enumerate_device, 0, 0) &&
         enums == 2);
  assert(!input->lpVtbl->CreateDevice(input, &found[0], &usb, 0));
  assert(!usb->lpVtbl->SetDataFormat(usb, &c_dfDIJoystick));
  assert(!usb->lpVtbl->SetCooperativeLevel(
      usb, (HWND)1, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE));
  assert(!usb->lpVtbl->Acquire(usb));
  assert(!usb->lpVtbl->GetDeviceState(usb, sizeof(ps), &ps) && ps.lX == 65535);
  assert(!usb->lpVtbl->Unacquire(usb));
  /* Custom layout: POV, highest button, and wheel mapped into X. */
  DIOBJECTDATAFORMAT objects[] = {
      {&GUID_POV, 0, DIDFT_POV, 0},
      {&GUID_Button, 4, DIDFT_BUTTON | DIDFT_MAKEINSTANCE(31), 0},
      {&GUID_XAxis, 8, DIDFT_ABSAXIS, 0}};
  DIDATAFORMAT custom = {sizeof(custom), sizeof(*objects), DIDF_RELAXIS, 12, 3,
                         objects};
  assert(!usb->lpVtbl->SetDataFormat(usb, &custom));
  assert(!usb->lpVtbl->Acquire(usb));
  uint32_t relative[3];
  assert(!usb->lpVtbl->GetDeviceState(usb, 12, relative) && relative[2] == 0);
  assert(!usb->lpVtbl->Release(usb));
  assert(!input->lpVtbl->Release(input));
  assert(!allocations && !devices);
}
int main(void) {
  setvbuf(stdout, 0, _IONBF, 0);
  check_devices();
  puts("PASS DirectInput USB/game-port enumeration, calibrated axes, buttons, "
       "POV, range/deadzone, buffered polling, stale identity and unsupported "
       "force feedback");
}
