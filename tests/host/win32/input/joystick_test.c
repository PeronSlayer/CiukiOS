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
static unsigned pid_enabled,pid_owner,pid_next,pid_downloads,pid_starts,pid_stops,pid_releases,pid_gain;
static unsigned pid_playing[256],pid_effect_gain[256],pid_last_iterations,pid_fail_download;
static unsigned pid_fail_status,pid_statuses,pid_stop_commands;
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
/* fx-gtamenu round 2 (review r1 L3): the Pointer records DirectInput sent. */
static unsigned pointer_records;
void w32_diag(const char *a, const char *b, const char *c) {
  (void)b;
  if (!strcmp(a, "dinput") && !strncmp(c, "Pointer:", 8))
    pointer_records++;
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
static unsigned pointer_flip, pointer_calls; /* fx-gtamenu round 2: USER alternates its answer */
BOOL W32API CiukiUserInputPointer(HWND h, UINT flags) {
  assert(!h && !flags);
  return !pointer_flip || (++pointer_calls & 1);
}
int32_t w32_ciuki_call(void *p, uint32_t size) {
  struct ciuki_w32_system_args *a = p;
  assert(size == sizeof(*a) && a->action == W32_S_JOYSTICK && a->low == 1);
  if (!attached) {
    a->error = 1167;
    return 0;
  }
  if (a->value == 4) {
    struct ciuki_force_control *q=(void *)pointer_value;
    assert(a->extra==sizeof(*q)&&q->version==1&&q->size==sizeof(*q));
    if(!pid_enabled||q->device!=1||q->generation!=gen){a->error=1167;return 0;}
    q->types=0x7ff;
    if(q->operation==CIUKI_FORCE_QUERY)q->axes=1;
    else if(q->operation==CIUKI_FORCE_ACQUIRE){assert(!pid_owner||pid_owner==q->token);pid_owner=q->token;}
    else {assert(pid_owner==q->token&&pid_owner);
      if(q->operation==CIUKI_FORCE_RELEASE){pid_releases++;pid_owner=0;memset(pid_playing,0,sizeof(pid_playing));}
      else if(q->operation==CIUKI_FORCE_GAIN){assert(q->gain<=10000);pid_gain=q->gain;}
      else if(q->operation==CIUKI_FORCE_DOWNLOAD){if(pid_fail_download){pid_fail_download=0;a->error=112;return 0;}assert(q->axes==1&&q->type<11&&q->duration==123456&&q->gain<=10000&&q->trigger==DI_INFINITE);assert(pid_next+1<sizeof(pid_playing)/sizeof(*pid_playing));q->effect=++pid_next;pid_effect_gain[q->effect]=q->gain;pid_downloads++;}
      else if(q->operation==CIUKI_FORCE_START){assert(q->effect&&q->effect<=pid_next&&q->iterations);pid_starts++;pid_last_iterations=q->iterations;pid_playing[q->effect]=1;}
      else if(q->operation==CIUKI_FORCE_STOP||q->operation==CIUKI_FORCE_UNLOAD){assert(q->effect&&q->effect<=pid_next);pid_playing[q->effect]=0;pid_stops++;pid_stop_commands+=q->operation==CIUKI_FORCE_STOP;}
      else if(q->operation==CIUKI_FORCE_STATUS){pid_statuses++;if(pid_fail_status){pid_fail_status=0;a->error=1167;return 0;}assert(q->effect<=pid_next);q->state=pid_playing[q->effect];}
      else if(q->operation==CIUKI_FORCE_STATE){q->state=1;for(unsigned i=0;i<sizeof(pid_playing)/sizeof(*pid_playing);i++)if(pid_playing[i])q->state|=4;}
      else if(q->operation==CIUKI_FORCE_COMMAND){assert(q->state>=1&&q->state<=6);if(q->state<=2)memset(pid_playing,0,sizeof(pid_playing));}
      else assert(0);
    }
    a->result=1;return 0;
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
  /* fx-cxkeys: keep the first three arrivals (X, POV, button 0); the
   * remaining button transitions are truncated without changing acquisition. */
  assert(events[0].dwOfs == 0 && events[0].dwData == 65535 && events[0].dwTimeStamp == 1234);
  assert(events[1].dwOfs == 32 && events[1].dwData == DI_INFINITE && events[1].dwTimeStamp == 1234);
  assert(events[2].dwOfs == 48 && !events[2].dwData && events[2].dwTimeStamp == 1234);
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
static unsigned effect_infos,created_effects;
static BOOL W32API enumerate_force(const void *data,void *context){(void)context;const DIEFFECTINFOA *info=data;assert(info->dwSize==sizeof(*info)&&info->dwStaticParams==DIEP_ALLPARAMS&&info->dwDynamicParams==0&&info->tszName[0]);effect_infos++;return 1;}
static BOOL W32API enumerate_created(const void *data,void *context){(void)context;IDirectInputEffect *effect=(void *)data;GUID g;assert(!effect->lpVtbl->GetEffectGuid(effect,&g));created_effects++;return 1;}
static void completed_force(IDirectInputEffect *effect){
 for(unsigned mode=0;mode<5;mode++){
  assert(!effect->lpVtbl->Start(effect,1,0));
  /* The device completes a finite effect. Do not call GetEffectStatus first. */
  pid_playing[pid_next]=0;
  unsigned starts=pid_starts,downloads=pid_downloads,stops=pid_stop_commands;
  DIEFFECT update={.dwSize=sizeof(update),.dwGain=9000+mode};
  if(mode<2){
   assert(!effect->lpVtbl->SetParameters(effect,&update,DIEP_GAIN|(mode?0:DIEP_NORESTART)));
  }else{
   unsigned queries=pid_statuses;
   assert(effect->lpVtbl->SetParameters(effect,&update,DIEP_GAIN|DIEP_NODOWNLOAD)==DI_DOWNLOADSKIPPED);
   assert(pid_statuses==queries && pid_downloads==downloads && pid_starts==starts);
   if(mode==2)assert(!effect->lpVtbl->Download(effect));
   else if(mode==3){assert(!effect->lpVtbl->Start(effect,2,0));starts++;}
   else{
    /* A failed provider query must not unload/download/restart or commit
     * replacement parameters. Retry after a fresh successful query. */
    update.dwGain=9500;pid_fail_status=1;
    assert(effect->lpVtbl->SetParameters(effect,&update,DIEP_GAIN|DIEP_NORESTART)==DIERR_INPUTLOST);
    DIEFFECT saved={.dwSize=sizeof(saved)};
    assert(!effect->lpVtbl->GetParameters(effect,&saved,DIEP_GAIN) && saved.dwGain==9004);
    assert(pid_downloads==downloads && pid_starts==starts && pid_stop_commands==stops);
    pid_fail_status=1;assert(effect->lpVtbl->Download(effect)==DIERR_INPUTLOST);
    pid_fail_status=1;assert(effect->lpVtbl->Start(effect,1,0)==DIERR_INPUTLOST);
    assert(pid_downloads==downloads && pid_starts==starts && pid_stop_commands==stops);
    assert(!effect->lpVtbl->SetParameters(effect,&update,DIEP_GAIN|DIEP_NORESTART));
   }
  }
  assert(pid_downloads==downloads+1 && pid_effect_gain[pid_next]==update.dwGain);
  assert(pid_starts==starts && pid_stop_commands==stops);
  assert(pid_playing[pid_next]==(mode==3));
 }
}
static void check_force(void){
 pid_enabled=1;attached=1;wheel_only=0;reordered=0;enums=0;
 IDirectInput *input;assert(!DirectInputCreateA(0,0x700,&input,0));
 assert(!input->lpVtbl->EnumDevices(input,4,enumerate_device,0,DIEDFL_FORCEFEEDBACK)&&enums==1);
 IDirectInputDevice *usb;assert(!input->lpVtbl->CreateDevice(input,&found[0],&usb,0));
 assert(!usb->lpVtbl->SetDataFormat(usb,&c_dfDIJoystick));
 assert(!usb->lpVtbl->SetCooperativeLevel(usb,(HWND)1,DISCL_FOREGROUND|DISCL_EXCLUSIVE));
 DIDEVCAPS caps={.dwSize=44};assert(!usb->lpVtbl->GetCapabilities(usb,&caps)&&(caps.dwFlags&DIDC_FORCEFEEDBACK));
 assert(!usb->lpVtbl->EnumEffects(usb,enumerate_force,0,DIEFT_ALL)&&effect_infos==11);
 DWORD axis=0;LONG direction=0;DIPERIODIC periodic={5000,-2000,18000,100000};DICONDITION condition={0,5000,-5000,10000,10000,10};
 DIEFFECT desc={.dwSize=sizeof(desc),.dwFlags=DIEFF_OBJECTOFFSETS|DIEFF_CARTESIAN,.dwDuration=123456,.dwGain=10000,.dwTriggerButton=DI_INFINITE,.cAxes=1,.rgdwAxes=&axis,.rglDirection=&direction};
 const GUID *guids[]={&GUID_ConstantForce,&GUID_RampForce,&GUID_Square,&GUID_Sine,&GUID_Triangle,&GUID_SawtoothUp,&GUID_SawtoothDown,&GUID_Spring,&GUID_Damper,&GUID_Inertia,&GUID_Friction};
 for(unsigned type=0;type<11;type++){
  DICONSTANTFORCE constant={-7500};DIRAMPFORCE ramp={-1000,1000};
  desc.lpvTypeSpecificParams=type==0?(void *)&constant:type==1?(void *)&ramp:type<7?(void *)&periodic:&condition;
  desc.cbTypeSpecificParams=type==0?4:type==1?8:type<7?16:24;
  IDirectInputEffect *effect;assert(!usb->lpVtbl->CreateEffect(usb,guids[type],&desc,(void **)&effect,0));
  assert(effect->lpVtbl->Download(effect)==DIERR_NOTEXCLUSIVEACQUIRED);
  assert(!usb->lpVtbl->Acquire(usb)&&pid_owner&&pid_gain==10000);
  assert(!effect->lpVtbl->Download(effect));
  unsigned downloaded=pid_downloads;
  DIEFFECT deferred={.dwSize=sizeof(deferred),.dwGain=6000};
  assert(effect->lpVtbl->SetParameters(effect,&deferred,DIEP_GAIN|DIEP_NODOWNLOAD)==DI_DOWNLOADSKIPPED);
  assert(pid_downloads==downloaded);
  assert(!effect->lpVtbl->Start(effect,1,DIES_NODOWNLOAD));
  assert(pid_downloads==downloaded && pid_effect_gain[pid_next]==10000);
  assert(!effect->lpVtbl->Stop(effect));
  assert(!effect->lpVtbl->Start(effect,2,0));
  assert(pid_downloads==downloaded+1 && pid_effect_gain[pid_next]==6000);
  deferred.dwGain=7000;
  assert(effect->lpVtbl->SetParameters(effect,&deferred,DIEP_GAIN|DIEP_NODOWNLOAD)==DI_DOWNLOADSKIPPED);
  assert(!effect->lpVtbl->Start(effect,3,DIES_NODOWNLOAD));
  assert(pid_downloads==downloaded+1 && pid_effect_gain[pid_next]==6000);
  assert(!effect->lpVtbl->Start(effect,4,0));
  assert(pid_downloads==downloaded+2 && pid_effect_gain[pid_next]==7000);
  DWORD state;assert(!effect->lpVtbl->GetEffectStatus(effect,&state)&&state==DIEGES_PLAYING);
  DIEFFECT changed={.dwSize=sizeof(changed),.dwGain=5000};assert(effect->lpVtbl->SetParameters(effect,&changed,DIEP_GAIN|DIEP_NORESTART)==DIERR_EFFECTPLAYING);
  LONG rejected_direction=42;DIENVELOPE rejected_envelope={sizeof(DIENVELOPE),100,200,300,400};
  uint8_t rejected_specific[48];memcpy(rejected_specific,desc.lpvTypeSpecificParams,desc.cbTypeSpecificParams);rejected_specific[0]^=1;
  DIEFFECT rejected=desc;rejected.dwGain=5000;rejected.dwDuration=234567;rejected.dwSamplePeriod=100;
  rejected.dwTriggerRepeatInterval=20;rejected.dwStartDelay=30;rejected.rglDirection=&rejected_direction;
  rejected.lpEnvelope=&rejected_envelope;rejected.lpvTypeSpecificParams=rejected_specific;
  assert(effect->lpVtbl->SetParameters(effect,&rejected,DIEP_ALLPARAMS|DIEP_NORESTART)==DIERR_EFFECTPLAYING);
  DWORD saved_axis=99;LONG saved_direction=99;uint8_t specific[48];DIEFFECT saved={.dwSize=sizeof(saved),.cAxes=1,.rgdwAxes=&saved_axis,.rglDirection=&saved_direction,.cbTypeSpecificParams=sizeof(specific),.lpvTypeSpecificParams=specific};
  assert(!effect->lpVtbl->GetParameters(effect,&saved,DIEP_ALLPARAMS)&&saved.dwGain==7000&&saved_axis==0&&saved_direction==0&&saved.cbTypeSpecificParams==desc.cbTypeSpecificParams);
  assert(!memcmp(specific,desc.lpvTypeSpecificParams,desc.cbTypeSpecificParams));
  assert(saved.dwDuration==123456 && !saved.dwSamplePeriod && !saved.dwTriggerRepeatInterval && !saved.dwStartDelay && !saved.lpEnvelope);
  assert(effect->lpVtbl->Download(effect)==DI_NOEFFECT); /* rejection did not even mark it dirty */
  deferred.dwGain=8000;
  assert(effect->lpVtbl->SetParameters(effect,&deferred,DIEP_GAIN|DIEP_START|DIEP_NORESTART)==DIERR_INVALIDPARAM);
  assert(!effect->lpVtbl->SetParameters(effect,&deferred,DIEP_GAIN|DIEP_START));
  assert(pid_downloads==downloaded+3 && pid_effect_gain[pid_next]==8000 && pid_last_iterations==1);
  if(!type) {
    deferred.dwGain=8500;
    assert(effect->lpVtbl->SetParameters(effect,&deferred,DIEP_GAIN|DIEP_NODOWNLOAD)==DI_DOWNLOADSKIPPED);
    pid_fail_download=1;
    assert(effect->lpVtbl->Start(effect,1,0)==DIERR_DEVICEFULL);
    assert(effect->lpVtbl->Start(effect,1,DIES_NODOWNLOAD)==DIERR_NOTDOWNLOADED);
    assert(!effect->lpVtbl->GetParameters(effect,&saved,DIEP_GAIN) && saved.dwGain==8500);
    assert(!effect->lpVtbl->Start(effect,1,0) && pid_effect_gain[pid_next]==8500);
  }
  completed_force(effect);
  assert(!effect->lpVtbl->Stop(effect));assert(effect->lpVtbl->Download(effect)==DI_NOEFFECT);
  assert(!usb->lpVtbl->EnumCreatedEffectObjects(usb,enumerate_created,0,0));
  assert(!usb->lpVtbl->Unacquire(usb));assert(effect->lpVtbl->Start(effect,1,DIES_NODOWNLOAD)==DIERR_NOTEXCLUSIVEACQUIRED);
  assert(!effect->lpVtbl->Release(effect));
 }
 assert(created_effects==11&&pid_downloads==100&&pid_starts==122&&pid_releases==11&&pid_stops>=11);
 assert(!usb->lpVtbl->Acquire(usb));
 IDirectInputEffect *empty;assert(!usb->lpVtbl->CreateEffect(usb,&GUID_ConstantForce,0,(void **)&empty,0));assert(empty->lpVtbl->Download(empty)==DIERR_INCOMPLETEEFFECT);assert(!empty->lpVtbl->Release(empty));
 /* Focus loss must send a real release, unloading device effect handles. */
 unsigned releases=pid_releases;snapshot.foreground=(HWND)2;receive(0,0,0,3);assert(pid_releases==releases+1&&!pid_owner);snapshot.foreground=(HWND)1;
 assert(!usb->lpVtbl->Release(usb));assert(!input->lpVtbl->Release(input));assert(!allocations&&!devices);
 pid_enabled=0;
 puts("PASS DirectInput PID effects: 11 GUIDs, real provider calls, gain/parameter buffers, no-restart dirty download, exclusive acquisition, unload and focus-loss stop");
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
static void cxkeys_overflow(BOOL releases) {
  /* Production queue and GetDeviceData, with a two-record mouse buffer. */
  DIDEVICEOBJECTDATA buffer[2] = {0}, peeked, read[2];
  struct device d = {.refs=1,.version=0x800,.acquired=1,.capacity=2,.buffer=buffer};
  for (UINT i=0;i<MAX_OBJECTS;i++) d.offsets[i]=DI_INFINITE;
  d.offsets[3]=12; d.offsets[4]=13; d.offsets[5]=14;
  d.views[0]=(struct device_view){{&device_vtable},&d,0};
  IDirectInputDevice *p=&d.views[0].iface;
  if (!releases) {
    data(&d,3,128,1,1); data(&d,4,128,2,2);
    DWORD n=1;
    assert(get_data(p,20,&peeked,&n,DIGDD_PEEK)==DI_OK && n==1);
    data(&d,3,0,3,3);
    n=1;
    assert(get_data(p,20,read,&n,0)==DI_BUFFEROVERFLOW && n==1);
    assert(!memcmp(&peeked,read,sizeof(peeked)));
    assert(d.acquired && !d.lost);
    puts("PASS fx-cxkeys finding 2: overflow preserves peeked record byte for byte");
  } else {
    /* The three downs have already been consumed. Three releases cannot
     * fit: truncated delivery is success and does not require Acquire. */
    for (UINT i=3;i<6;i++) {
      data(&d,i,128,i,i);
      DWORD n=2; assert(get_data(p,20,read,&n,0)==DI_OK && n==1);
    }
    for (UINT i=3;i<6;i++) data(&d,i,0,i+3,i+3);
    DWORD n=2;
    assert(get_data(p,20,read,&n,DIGDD_PEEK)==DI_BUFFEROVERFLOW && n==2);
    assert(read[0].dwOfs==12 && !read[0].dwData && read[1].dwOfs==13 && !read[1].dwData);
    n=1; assert(get_data(p,20,&peeked,&n,0)==DI_BUFFEROVERFLOW && n==1);
    assert(d.acquired && !d.lost && status(&d)==DI_OK);
    /* Overflow has been acknowledged. Preserve the remaining release and
     * the next press even when its release overflows this buffer again. */
    data(&d,5,128,7,7); data(&d,5,0,8,8);
    n=2; assert(get_data(p,20,read,&n,0)==DI_BUFFEROVERFLOW && n==2);
    assert(read[0].dwOfs==13 && !read[0].dwData && read[1].dwOfs==14 && read[1].dwData==128);
    assert(d.acquired && !d.lost);
    puts("PASS fx-cxkeys finding 3: release-only overflow is truncated success; next overflow preserves unread prefix");
  }
}
/* fx-gtamenu round 2 (review r1 L3): every pointer-mode change is a change
 * of USER's answer here; forty of them send the process's first eight. */
static void pointer_cap(void) {
  pointer_flip = 1;
  for (unsigned i = 0; i < 40; i++)
    pointer();
  assert(pointer_calls == 40 && pointer_records == DI_POINTER_RECORDS);
  puts("PASS fx-gtamenu round 2 Pointer records: the first eight mode changes of a process");
}
int main(int argc, char **argv) {
  setvbuf(stdout, 0, _IONBF, 0);
  if (argc==2 && !strcmp(argv[1],"pointer")) { pointer_cap(); return 0; }
  if (argc==2) { cxkeys_overflow(!strcmp(argv[1],"releases")); return 0; }
  check_factories();
  assert(!di_com_probe(probe_create,DllGetClassObject,DllCanUnloadNow,(HINSTANCE)1));
  check_devices();
  check_force();
  puts("PASS DirectInput USB/game-port enumeration, calibrated axes, buttons, "
       "POV, range/deadzone, buffered polling, stale identity and unsupported "
       "force feedback");
}
