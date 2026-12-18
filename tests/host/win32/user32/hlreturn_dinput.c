/* fx-hlreturn round 3 (review r2, finding 1): the production DirectInput
 * engine (sdk/win32/input/directinput.c) in the hlreturn fixture, through a
 * unit of its own so that dinput.h stays out of USER's internal headers.
 * hlreturn_test.inc references these entries weakly; only test_hlreturn.py
 * links this file (with directinput.c, formats.c and the play observer).
 * The device is the one the DirectX samples create: the system keyboard,
 * DISCL_FOREGROUND | DISCL_NONEXCLUSIVE, acquired at WM_ACTIVATE. */
#include <stdint.h>
#include <w32/dinput.h>

/* DirectInput signals a program's event (SetEventNotification); kernel32 is
 * not linked into the USER fixture and no device here has an event. */
BOOL W32API SetEvent(HANDLE h) {
  (void)h;
  return 1;
}
static IDirectInput *hr_di_input;
static IDirectInputDevice *hr_di_keyboard;

int hr_di_open(uintptr_t hwnd) {
  if (DirectInput8Create(0, 0x800, &IID_IDirectInput8A, (void **)&hr_di_input, 0) != DI_OK)
    return 0;
  if (hr_di_input->lpVtbl->CreateDevice(hr_di_input, &GUID_SysKeyboard, &hr_di_keyboard, 0) != DI_OK)
    return 0;
  return hr_di_keyboard->lpVtbl->SetDataFormat(hr_di_keyboard, &c_dfDIKeyboard) == DI_OK &&
         hr_di_keyboard->lpVtbl->SetCooperativeLevel(hr_di_keyboard, (HWND)hwnd,
                                                     DISCL_FOREGROUND | DISCL_NONEXCLUSIVE) == DI_OK;
}
long hr_di_acquire(void) {
  return hr_di_keyboard ? (long)hr_di_keyboard->lpVtbl->Acquire(hr_di_keyboard) : (long)DIERR_NOTINITIALIZED;
}
/* DI_OK while the device is acquired, DIERR_NOTACQUIRED otherwise. */
long hr_di_state(void) {
  unsigned char keys[256];
  return hr_di_keyboard ? (long)hr_di_keyboard->lpVtbl->GetDeviceState(hr_di_keyboard, sizeof(keys), keys)
                        : (long)DIERR_NOTINITIALIZED;
}
/* fx-hlreturn round 6 (review r5, the keyboard during a claim): the result of
 * GetDeviceState and the number of keys it reports down; KEY, when nonzero,
 * the DIK code whose state is returned in *HELD. */
long hr_di_keys(unsigned *down, unsigned key, unsigned *held) {
  unsigned char keys[256];
  if (!hr_di_keyboard)
    return (long)DIERR_NOTINITIALIZED;
  for (unsigned i = 0; i < 256; i++)
    keys[i] = 0;
  long r = (long)hr_di_keyboard->lpVtbl->GetDeviceState(hr_di_keyboard, sizeof(keys), keys);
  unsigned n = 0;
  for (unsigned i = 0; i < 256; i++)
    n += (keys[i] & 0x80) != 0;
  *down = n;
  if (held)
    *held = key < 256 && (keys[key] & 0x80) != 0;
  return r;
}
void hr_di_close(void) {
  if (hr_di_keyboard) {
    hr_di_keyboard->lpVtbl->Unacquire(hr_di_keyboard);
    hr_di_keyboard->lpVtbl->Release(hr_di_keyboard);
  }
  if (hr_di_input)
    hr_di_input->lpVtbl->Release(hr_di_input);
  hr_di_keyboard = 0;
  hr_di_input = 0;
}
/* fx-hlreturn round 5 (review r4, finding 5): the system mouse with
 * DISCL_FOREGROUND | DISCL_EXCLUSIVE, the game pattern that takes the pointer
 * (directinput.c pointer: CiukiUserInputPointer with the hidden, relative,
 * clipped state). */
static IDirectInputDevice *hr_di_mouse;
int hr_di_mouse_open(uintptr_t hwnd) {
  if (!hr_di_input && DirectInput8Create(0, 0x800, &IID_IDirectInput8A, (void **)&hr_di_input, 0) != DI_OK)
    return 0;
  if (hr_di_input->lpVtbl->CreateDevice(hr_di_input, &GUID_SysMouse, &hr_di_mouse, 0) != DI_OK)
    return 0;
  return hr_di_mouse->lpVtbl->SetDataFormat(hr_di_mouse, &c_dfDIMouse) == DI_OK &&
         hr_di_mouse->lpVtbl->SetCooperativeLevel(hr_di_mouse, (HWND)hwnd, DISCL_FOREGROUND | DISCL_EXCLUSIVE) == DI_OK;
}
long hr_di_mouse_acquire(void) {
  return hr_di_mouse ? (long)hr_di_mouse->lpVtbl->Acquire(hr_di_mouse) : (long)DIERR_NOTINITIALIZED;
}
/* DI_OK while acquired; DIERR_INPUTLOST or DIERR_NOTACQUIRED once it is not. */
long hr_di_mouse_state(void) {
  unsigned char state[16];
  return hr_di_mouse ? (long)hr_di_mouse->lpVtbl->GetDeviceState(hr_di_mouse, sizeof(state), state)
                     : (long)DIERR_NOTINITIALIZED;
}
void hr_di_mouse_close(void) {
  if (hr_di_mouse) {
    hr_di_mouse->lpVtbl->Unacquire(hr_di_mouse);
    hr_di_mouse->lpVtbl->Release(hr_di_mouse);
  }
  hr_di_mouse = 0;
  if (hr_di_input && !hr_di_keyboard) {
    hr_di_input->lpVtbl->Release(hr_di_input);
    hr_di_input = 0;
  }
}
