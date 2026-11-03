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
static unsigned wheel_only, reordered, ambiguous, identity_unavailable, allocation_failure, subscription_failure;
static unsigned hat = 2, button_bits = 0x80000001u;
static GUID found[2];
static struct w32_input_snapshot snapshot = {.foreground = (HWND)1};
HANDLE W32API GetProcessHeap(void) { return (HANDLE)1; }
void *W32API HeapAlloc(HANDLE heap, DWORD flags, DWORD bytes) {
  (void)heap;
  (void)flags;
  if (allocation_failure) return 0;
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
  if (add && subscription_failure) return 0;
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
  if (a->value == CIUKI_JOY_IDENTITY_QUERY) {
    struct ciuki_joystick_identity *id=(void *)pointer_value;
    assert(a->extra==sizeof(*id) && id->generation==gen && !id->flags && !id->session);
    if (identity_unavailable) { a->error=1167; return 0; }
    id->session=session; id->flags=ambiguous ? CIUKI_JOY_IDENTITY_AMBIGUOUS : CIUKI_JOY_IDENTITY_UNIQUE;
    unsigned usb=id->device==(reordered ? 2u : 1u);
    for (unsigned i=0;i<32;i++) id->identity[i]=(uint8_t)(i*(usb ? 3 : 7)+usb);
  } else if (a->value == 0) {
    struct ciuki_joystick_control *q = (void *)pointer_value;
    assert(a->extra == sizeof(*q));
    struct ciuki_joystick_control request={.version=1,.size=sizeof(request),
        .operation=q->operation,.device=q->device,.generation=q->generation};
    assert(!memcmp(q,&request,sizeof(request)));
    if (q->operation == CIUKI_JOY_NEXT) {
      assert(!q->generation);
      if (q->device >= 257) {
        a->error = 1167;
        return 0;
      }
      q->device = q->device ? 257 : (reordered ? 2 : 1);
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
    c->axes = c->device == (reordered ? 2u : 1u) ? (wheel_only ? 0x100 : 0x25) : 15;
    c->hats = c->device == (reordered ? 2u : 1u) ? 1 : 0;
    c->buttons = c->device == (reordered ? 2u : 1u) ? 0x80000003u : 15;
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
  assert(enums == 2 && !same(&found[0],&found[1]));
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
  assert(input->lpVtbl->GetDeviceStatus(input, &found[0]) == DI_OK);
  GUID saved=found[0];
  gen++; reordered=1;
  IDirectInputDevice *reconnected;
  assert(!input->lpVtbl->CreateDevice(input,&saved,&reconnected,0));
  assert(dv(reconnected)->owner->locator.device==2 && dv(reconnected)->owner->locator.generation==gen);
  assert(usb->lpVtbl->GetDeviceState(usb,sizeof(state),&state)==DIERR_INPUTLOST);
  reconnected->lpVtbl->Release(reconnected);
  enums=0;
  assert(!input->lpVtbl->EnumDevices(input,4,enumerate_device,0,0));
  assert(same(&saved,&found[0]));
  ambiguous=1;
  assert(input->lpVtbl->CreateDevice(input,&saved,&reconnected,0)==DIERR_NOTFOUND);
  ambiguous=0; identity_unavailable=1;
  assert(input->lpVtbl->CreateDevice(input,&saved,&reconnected,0)==DIERR_NOTFOUND);
  identity_unavailable=0;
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
static unsigned registry_present, registry_sets, registry_closes, registry_failure;
static LONG W32API registry_create(DWORD root,const char *path,DWORD reserved,char *cls,
    DWORD options,DWORD access,void *security,DWORD *key,DWORD *disposition) {
  assert(root==0x80000000u && !reserved && !cls && !options && access==0x20006 && !security && !disposition);
  if(registry_failure) return 5;
  assert(strstr(path,"InprocServer32"));
  *key=strstr(path,"25E609E4") ? 2 : 1; registry_present|=1u<<*key;return 0;
}
static LONG W32API registry_set(DWORD key,const char *name,DWORD reserved,DWORD type,
    const uint8_t *data,DWORD bytes) {
  assert(key>=1 && key<=2 && !reserved && type==1 && bytes==strlen((const char *)data)+1);
  assert(!strcmp(name,"ThreadingModel") ? !strcmp((const char *)data,"Both") :
      !strcmp((const char *)data,key==1 ? "dinput.dll" : "dinput8.dll"));
  registry_sets++;return 0;
}
static LONG W32API registry_close(DWORD key) { assert(key==1 || key==2);registry_closes++;return 0; }
static LONG W32API registry_delete(DWORD root,const char *path) {
  assert(root==0x80000000u);unsigned key=strstr(path,"25E609E4") ? 2 : 1;
  if(!(registry_present&(1u<<key)))return 2;
  registry_present&=~(1u<<key);return 0;
}
HANDLE W32API LoadLibraryA(const char *name) { assert(!strcmp(name,"advapi32.dll"));return (HANDLE)1; }
BOOL W32API FreeLibrary(HANDLE h) { assert(h==(HANDLE)1);return 1; }
void *W32API GetProcAddress(HANDLE h,const char *name) {
  assert(h==(HANDLE)1);
  if(!strcmp(name,"RegCreateKeyExA")) return (void *)registry_create;
  if(!strcmp(name,"RegSetValueExA")) return (void *)registry_set;
  if(!strcmp(name,"RegCloseKey")) return (void *)registry_close;
  if(!strcmp(name,"RegDeleteKeyA")) return (void *)registry_delete;
  return 0;
}
static void check_factories(void) {
  const GUID *classes[]={&cls_input,&cls_input8};
  const GUID *ids[]={&IID_IDirectInputA,&IID_IDirectInputW,&IID_IDirectInput2A,
    &IID_IDirectInput2W,&IID_IDirectInput7A,&IID_IDirectInput7W,
    &IID_IDirectInput8A,&IID_IDirectInput8W};
  GUID bad={0xdeadbeef,0,0,{0}}, unk={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
  assert(!DllCanUnloadNow());
  void *out=(void *)1;
  assert(DllGetClassObject(&bad,&iid_factory,&out)==CLASS_NOT_AVAILABLE && !out);
  assert(DllGetClassObject(&cls_input,&bad,&out)==DIERR_NOINTERFACE && !out);
  assert(DllGetClassObject(&cls_input,&iid_factory,0)==E_POINTER);
  for (unsigned family=0;family<2;family++) {
    struct factory *f;
    assert(!DllGetClassObject(classes[family],&iid_factory,(void **)&f));
    assert(DllCanUnloadNow()==1);
    assert(!f->vt->query(f,&unk,&out) && out==f); f->vt->release(f);
    assert(!f->vt->lock(f,1));
    assert(!f->vt->create(f,0,&unk,&out));
    IDirectInput *uninitialized=out;
    assert(uninitialized->lpVtbl->QueryInterface(uninitialized,&bad,&out)==DIERR_NOINTERFACE && !out);
    assert(!uninitialized->lpVtbl->Release(uninitialized));
    allocation_failure=1;
    assert(f->vt->create(f,0,family ? &IID_IDirectInput8A : &IID_IDirectInputA,&out)==DIERR_OUTOFMEMORY && !out);
    allocation_failure=0;
    assert(!f->vt->create(f,0,family ? &IID_IDirectInput8A : &IID_IDirectInputA,&out));
    uninitialized=out;subscription_failure=1;
    assert(uninitialized->lpVtbl->Initialize(uninitialized,(HINSTANCE)1,family ? 0x800 : 0x700)==DIERR_OUTOFMEMORY);
    assert(uninitialized->lpVtbl->GetDeviceStatus(uninitialized,&GUID_SysKeyboard)==DIERR_NOTINITIALIZED);
    subscription_failure=0;
    assert(!uninitialized->lpVtbl->Initialize(uninitialized,(HINSTANCE)1,family ? 0x800 : 0x700));
    assert(!uninitialized->lpVtbl->Release(uninitialized));

    for (unsigned i=0;i<8;i++) {
      IDirectInput *input=0;
      HRESULT hr=f->vt->create(f,0,ids[i],(void **)&input);
      if ((i>=6)!=!!family) { assert(hr==DIERR_NOINTERFACE && !input);continue; }
      assert(!hr && input);
      IDirectInputDevice *d=(void *)1;
      assert(input->lpVtbl->CreateDevice(input,&GUID_SysKeyboard,&d,0)==DIERR_NOTINITIALIZED && !d);
      assert(input->lpVtbl->EnumDevices(input,0,enumerate_device,0,0)==DIERR_NOTINITIALIZED);
      assert(input->lpVtbl->GetDeviceStatus(input,&GUID_SysKeyboard)==DIERR_NOTINITIALIZED);
      DWORD version=family ? 0x800 : 0x700;
      assert(input->lpVtbl->Initialize(input,0,version)==DIERR_INVALIDPARAM);
      assert(input->lpVtbl->Initialize(input,(HINSTANCE)1,0)==DIERR_NOTINITIALIZED);
      assert(input->lpVtbl->Initialize(input,(HINSTANCE)1,version+1)==(HRESULT)0x8007047eu);
      assert(input->lpVtbl->Initialize(input,(HINSTANCE)1,0x400)==(HRESULT)0x80070481u);
      assert(!input->lpVtbl->Initialize(input,(HINSTANCE)1,version));
      assert(!input->lpVtbl->Initialize(input,(HINSTANCE)1,version));
      assert(!input->lpVtbl->QueryInterface(input,&unk,&out));
      ((IDirectInput *)out)->lpVtbl->Release(out);
      assert(!input->lpVtbl->CreateDevice(input,&GUID_SysKeyboard,&d,0));
      assert(!input->lpVtbl->Release(input));
      assert(DllCanUnloadNow()==1); assert(!d->lpVtbl->Release(d));
    }
    out=(void *)1;
    assert(f->vt->create(f,(void *)1,&unk,&out)==DIERR_NOAGGREGATION && !out);
    assert(f->vt->create(f,0,&bad,&out)==DIERR_NOINTERFACE && !out);
    assert(!f->vt->release(f)); assert(DllCanUnloadNow()==1);
    assert(!factory_lock(f,0)); assert(!DllCanUnloadNow());
    assert(!factory_lock(f,0)); assert(!DllCanUnloadNow());
  }
  assert(!allocations);
  assert(!DllRegisterServer() && registry_present==6 && registry_sets==4 && registry_closes==2);
  assert(!DllUnregisterServer() && !registry_present);
  assert(!DllUnregisterServer());
  registry_failure=1;assert(DllRegisterServer()==(HRESULT)0x80070005u);
  registry_failure=0;
}
#define CIUKI_DINPUT_COM_FACTORY_DEFINED
#define di_probe_factory factory
#include "../../../../src/probes/win32_input/com_activation.h"
#undef di_probe_factory
/* Only the COM boundary is modeled here. The guest probe resolves the real
 * ole32 CoCreateInstance; this host check validates its shared assertions. */
static HRESULT W32API probe_create(const GUID *cls,void *outer,DWORD context,
                                   const GUID *iid,void **out) {
  assert(context==1);struct factory *f=0;
  HRESULT hr=DllGetClassObject(cls,&iid_factory,(void **)&f);
  if(hr)return hr;
  hr=f->vt->create(f,outer,iid,out);f->vt->release(f);return hr;
}
int main(void) {
  setvbuf(stdout, 0, _IONBF, 0);
  check_factories();
  assert(!di_com_probe(probe_create,DllGetClassObject,DllCanUnloadNow,(HINSTANCE)1));
  check_devices();
  puts("PASS DirectInput USB/game-port enumeration, calibrated axes, buttons, "
       "POV, range/deadzone, buffered polling, stale identity and unsupported "
       "force feedback");
}
