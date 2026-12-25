/* Original keyboard/mouse/joystick engine; SDK ABI facts, no Wine
 * implementation. SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/dinput.h>
#include <w32/input_bridge.h>
#include <w32/kernel32.h>
#include "../../../src/probes/win32_play/notify.h"
#include "../../../src/probes/win32_play/protocol.h"
extern BOOL W32API SetEvent(HANDLE);
extern HANDLE W32API LoadLibraryA(const char *);
extern BOOL W32API FreeLibrary(HANDLE);
extern void *W32API GetProcAddress(HANDLE,const char *);
extern DWORD W32API GetCurrentProcessId(void);
#define MAX_OBJECTS 256u
#define MAX_BUFFER 65536u
struct input;
struct device;
struct force_effect;
struct input_view {
  IDirectInput iface;
  struct input *owner;
  UINT index;
};
struct device_view {
  IDirectInputDevice iface;
  struct device *owner;
  UINT index;
};
struct input {
  struct input_view views[8];
  ULONG refs;
  DWORD version;
  BOOL family8;
};
struct device {
  struct device_view views[8];
  DWORD play_id;
  struct force_effect *effects;
  BOOL force_acquired;
  DWORD force_gain;
  ULONG refs;
  DWORD version;
  BOOL keyboard;
  BOOL joystick;
  GUID guid;
  struct ciuki_joystick_control locator;
  struct ciuki_hid_caps caps;
  DWORD objects[44], values[44], previous[8];
  UINT axis_map[8];
  DWORD pov_defaults[4];
  UINT pov_count;
  UINT object_count, axis_count, button_count;
  BOOL sampled;
  struct device *next;
  HWND window;
  DWORD coop, bytes, mode, requested, capacity, head, count;
  BOOL acquired, lost, overflow, formatted;
  UINT noted;   /* overflow diagnostic already written */
  /* fx-gtamenu: the dinput records (di_record): calls per API, the
   * distinct results recorded per API (at most four), the APIs recorded at
   * least once. */
  DWORD rec_calls[9];
  HRESULT rec_results[9][4];
  uint8_t rec_count[9];
  UINT rec_seen;
  HANDLE event;
  DWORD offsets[MAX_OBJECTS];
  uint8_t keys[256], buttons[8];
  LONG axes[3], minimum[8], maximum[8];
  DWORD deadzone[8];
  DIDEVICEOBJECTDATA *buffer;
};
static struct device *devices;
static DWORD sequence;
static DWORD play_device_id;
static ULONG live, server_locks;
#define E_POINTER ((HRESULT)0x80004003u)
#define CLASS_NOT_AVAILABLE ((HRESULT)0x80040111u)
#define OLD_VERSION ((HRESULT)0x8007047eu)
#define BETA_VERSION ((HRESULT)0x80070481u)
static const GUID cls_input = {0x25e609e0,0xb259,0x11cf,{0xbf,0xc7,0x44,0x45,0x53,0x54,0,0}};
static const GUID cls_input8 = {0x25e609e4,0xb259,0x11cf,{0xbf,0xc7,0x44,0x45,0x53,0x54,0,0}};
static const GUID iid_factory = {1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static BOOL subscribed;
static const IDirectInputVtbl input_vtable;
static const IDirectInput8Vtbl input8_vtable;
static const IDirectInputDeviceVtbl device_vtable;
static void W32API receive(void *, HWND, const struct ciuki_input_event *,
                           UINT);
static void unlock(int *unused) {
  (void)unused;
  CiukiUserInputUnlock();
}
#define GUARD                                                                  \
  int guard __attribute__((cleanup(unlock))) = (CiukiUserInputLock(), 0)
static void *allocate(DWORD n) { return HeapAlloc(GetProcessHeap(), 8, n); }
static void drop(void *p) {
  if (p)
    HeapFree(GetProcessHeap(), 0, p);
}
static BOOL same(const GUID *a, const GUID *b) {
  if (!a || !b)
    return 0;
  const uint8_t *x = (const void *)a, *y = (const void *)b;
  for (UINT i = 0; i < 16; i++)
    if (x[i] != y[i])
      return 0;
  return 1;
}
static BOOL unknown(const GUID *g) {
  static const GUID iid = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
  return same(g, &iid);
}
static DWORD force_types(struct device *);
static BOOL force_axis(struct device *,UINT);
static void force_release(struct device *);
static HRESULT force_claim(struct device *);
static HRESULT force_gain_property(struct device *,DIPROPHEADER *,BOOL,UINT);
static BOOL joy_call(UINT op, void *record, UINT bytes) {
  struct ciuki_w32_system_args a = {.header = K32_HEADER(W32_SYSTEM, a),
                                    .action = W32_S_JOYSTICK,
                                    .value = op,
                                    .low = K32_PTR(record),
                                    .extra = bytes};
  return !w32_ciuki_call(&a, sizeof(a)) && !a.error && a.result;
}
static GUID joy_guid(const struct ciuki_joystick_control *q) {
  struct ciuki_joystick_identity id = {.version=CIUKI_JOY_IDENTITY_VERSION,
      .size=sizeof(id),.device=q->device,.generation=q->generation};
  GUID g;
  if (joy_call(CIUKI_JOY_IDENTITY_QUERY,&id,sizeof(id)) &&
      id.session==q->session && id.flags==CIUKI_JOY_IDENTITY_UNIQUE) {
    uint8_t *bytes=(void *)&g;
    for (UINT i=0;i<16;i++) bytes[i]=id.identity[i]^id.identity[i+16];
    /* RFC variant, version 8: deterministic project-specific identity. */
    g.Data3=(g.Data3&0x0fff)|0x8000;
    g.Data4[0]=(g.Data4[0]&0x3f)|0x80;
    return g;
  }
  g=(GUID){0xc10d1a00, q->device, 0xc105, {0}};
  w32_put32(g.Data4, q->generation);
  w32_put32(g.Data4 + 4, q->session);
  return g;
}
static BOOL joy_next(struct ciuki_joystick_control *q,
                     struct ciuki_hid_caps *caps) {
  *q=(struct ciuki_joystick_control){.version=1,.size=sizeof(*q),
      .operation=CIUKI_JOY_NEXT,.device=q->device};
  if (!joy_call(0, q, sizeof(*q)) || !q->attached)
    return 0;
  *caps = (struct ciuki_hid_caps){.version = 1,
                                  .size = sizeof(*caps),
                                  .device = q->device,
                                  .generation = q->generation};
  return joy_call(1, caps, sizeof(*caps)) && caps->attached &&
         (caps->classes & CIUKI_HID_JOYSTICK);
}
static BOOL joy_find(const GUID *guid, struct ciuki_joystick_control *q,
                     struct ciuki_hid_caps *caps) {
  if (!guid)
    return 0;
  *q = (struct ciuki_joystick_control){.version = 1, .size = sizeof(*q)};
  for (unsigned i = 0; i < CIUKI_JOYSTICK_LAST; i++) {
    if (!joy_next(q, caps))
      return 0;
    GUID g = joy_guid(q);
    if (same(guid, &g))
      return 1;
  }
  return 0;
}
static void joy_objects(struct device *d) {
  for (UINT i = 0; i < 8; i++)
    d->axis_map[i] = i;
  /* HID Wheel is the ninth native usage. Put it in a free DirectInput axis
   * slot, preferring X for wheel-only controllers; standard DIJOYSTATE has
   * eight axis slots. Never overwrite another reported axis. */
  if (d->caps.axes & (1u << 8))
    for (UINT i = 0; i < 8; i++)
      if (!(d->caps.axes & (1u << i))) {
        d->caps.axes |= 1u << i;
        d->axis_map[i] = 8;
        break;
      }
  for (UINT i = 0; i < 8; i++)
    if (d->caps.axes & (1u << i)) {
      d->objects[d->object_count++] = i;
      d->axis_count++;
    }
  for (UINT i = 0; i < 4; i++)
    if (d->caps.hats & (1u << i))
      d->objects[d->object_count++] = 8 + i;
  for (UINT i = 0; i < 32; i++)
    if (d->caps.buttons & (1u << i)) {
      d->objects[d->object_count++] = 12 + i;
      d->button_count++;
    }
}
static int input_index(const GUID *g) {
  const GUID *ids[] = {&IID_IDirectInputA,  &IID_IDirectInputW,
                       &IID_IDirectInput2A, &IID_IDirectInput2W,
                       &IID_IDirectInput7A, &IID_IDirectInput7W,
                       &IID_IDirectInput8A, &IID_IDirectInput8W};
  for (int i = 0; i < 8; i++)
    if (same(g, ids[i]))
      return i;
  return -1;
}
static int device_index(const GUID *g) {
  const GUID *ids[] = {&IID_IDirectInputDeviceA,  &IID_IDirectInputDeviceW,
                       &IID_IDirectInputDevice2A, &IID_IDirectInputDevice2W,
                       &IID_IDirectInputDevice7A, &IID_IDirectInputDevice7W,
                       &IID_IDirectInputDevice8A, &IID_IDirectInputDevice8W};
  for (int i = 0; i < 8; i++)
    if (same(g, ids[i]))
      return i;
  return -1;
}
static struct input_view *iv(IDirectInput *p) { return (void *)p; }
static struct device_view *dv(IDirectInputDevice *p) { return (void *)p; }
static BOOL subscribe(void) {
  if (!subscribed)
    subscribed = CiukiUserInputSubscribe(receive, 0, 1);
  return subscribed;
}
static void release_subscription(void) {
  if (!live && subscribed) {
    CiukiUserInputSubscribe(receive, 0, 0);
    subscribed = 0;
  }
}
static DWORD device_type(struct device *d) {
  if (d->joystick)
    return 0x100u |
           (d->version >= 0x800 ? DI8DEVTYPE_JOYSTICK : DIDEVTYPE_JOYSTICK);
  return (d->keyboard ? 0x400u : 0x200u) |
         ((d->version >= 0x800 ? 0x10u : 0) + (d->keyboard ? 3u : 2u));
}
static DWORD object_count(struct device *d) {
  return d->joystick ? d->object_count : d->keyboard ? 256 : 11;
}
static DWORD object_type(struct device *d, UINT id) {
  if (d->joystick) {
    UINT obj = d->objects[id];
    return obj < 8    ? DIDFT_ABSAXIS | (obj << 8) | (force_axis(d,obj)?DIDFT_FFACTUATOR:0)
           : obj < 12 ? DIDFT_POV | ((obj - 8) << 8)
                      : DIDFT_PSHBUTTON | ((obj - 12) << 8);
  }
  return d->keyboard ? DIDFT_PSHBUTTON | (id << 8)
         : id < 3    ? DIDFT_RELAXIS | (id << 8)
                     : DIDFT_PSHBUTTON | ((id - 3) << 8);
}
static DWORD object_size(struct device *d, UINT id) {
  if (d->joystick)
    return d->objects[id] < 12 ? 4 : 1;
  return !d->keyboard && id < 3 ? 4 : 1;
}
static DWORD default_offset(struct device *d, UINT id) {
  if (d->joystick)
    return d->objects[id] < 12 ? d->objects[id] * 4 : 48 + d->objects[id] - 12;
  return d->keyboard ? id : id < 3 ? id * 4 : 12 + id - 3;
}
static const GUID *object_guid(struct device *d, UINT id) {
  if (d->joystick) {
    static const GUID *const axes[] = {&GUID_XAxis,  &GUID_YAxis,  &GUID_ZAxis,
                                       &GUID_RxAxis, &GUID_RyAxis, &GUID_RzAxis,
                                       &GUID_Slider, &GUID_Slider};
    UINT obj = d->objects[id];
    return obj < 8 ? axes[obj] : obj < 12 ? &GUID_POV : &GUID_Button;
  }
  return d->keyboard ? &GUID_Key
         : id == 0   ? &GUID_XAxis
         : id == 1   ? &GUID_YAxis
         : id == 2   ? &GUID_ZAxis
                     : &GUID_Button;
}
static int object_id(struct device *d, DWORD obj, DWORD how) {
  if (how == DIPH_BYOFFSET) {
    for (UINT i = 0; i < object_count(d); i++)
      if (d->offsets[i] == obj)
        return i;
  } else if (how == DIPH_BYID) {
    for (UINT i = 0; i < object_count(d); i++) {
      DWORD type = object_type(d, i);
      if ((obj & 0xffff00) == (type & 0xffff00) && (obj & 255) & (type & 255))
        return i;
    }
  }
  return -1;
}
static DWORD play_family(const struct device *d);
static void play_input_notify(const struct device *, const char *, DWORD, DWORD, DWORD);
/* fx-gtamenu (directive item 4): numeric records of each device's calls, so
 * a trial log shows whether a program created, set up, acquired and read
 * its devices and what each answered. One record per device, API and
 * distinct result, at most four results per API (a result repeated by
 * every frame, or two that alternate, are recorded once each), plus the
 * first read that carried input; the kernel bounds them again
 * (src/kernel/proc/win32/diagnostics.c "dinput"). Fields: the API, the
 * device (1 mouse, 2 keyboard, 3 joystick), an argument (flags, format
 * size, bytes), the HRESULT, the device's calls of that API so far, and an
 * extra number. No handle, input value or program data. */
enum { DI_CREATE, DI_FORMAT, DI_COOP, DI_ACQUIRE, DI_UNACQUIRE, DI_STATE, DI_DATA, DI_INPUT, DI_POINTER, DI_RECORDS };
#define DI_POINTER_RECORDS 8u
static const char *const di_record_names[DI_RECORDS] = {"CreateDevice", "SetDataFormat", "SetCooperativeLevel",
    "Acquire", "Unacquire", "GetDeviceState", "GetDeviceData", "FirstInput", "Pointer"};
static DWORD di_kind(const struct device *d) { return !d ? 0 : d->keyboard ? 2 : d->joystick ? 3 : 1; }
static void di_send(UINT api, DWORD kind, DWORD arg, HRESULT hr, DWORD calls, DWORD extra) {
#ifdef W32_HOST_MODEL
  if (!w32_diag)
    return;
#endif
  char detail[80];
  UINT at = 0;
  for (const char *n = di_record_names[api]; *n;)
    detail[at++] = *n++;
  DWORD values[] = {kind, arg, (DWORD)hr, calls, extra};
  for (UINT i = 0; i < 5; i++) {
    detail[at++] = ':';
    int shift = 28;
    while (shift > 0 && !((values[i] >> shift) & 15))
      shift -= 4;
    for (; shift >= 0; shift -= 4)
      detail[at++] = "0123456789abcdef"[(values[i] >> shift) & 15];
  }
  detail[at] = 0;
  w32_diag("dinput", "dinput.dll", detail);
}
static void di_record(struct device *d, UINT api, DWORD arg, HRESULT hr, DWORD extra) {
  DWORD calls = ++d->rec_calls[api];
  for (UINT i = 0; i < d->rec_count[api]; i++)
    if (d->rec_results[api][i] == hr)
      return;
  if (d->rec_count[api] >= 4)
    return;
  d->rec_results[api][d->rec_count[api]++] = hr;
  d->rec_seen |= 1u << api;
  di_send(api, di_kind(d), arg, hr, calls, extra);
}
static void clear(struct device *d) {
  play_input_notify(d,"clear",play_family(d),0,0);
  w32_fill(d->keys, 0, 256);
  w32_fill(d->buttons, 0, 8);
  w32_fill(d->axes, 0, sizeof(d->axes));
  d->head = d->count = 0;
  d->overflow = 0;
  d->sampled = 0;
}
static BOOL pointer(void) {
  struct w32_input_snapshot state;
  CiukiUserInputSnapshot(&state);
  HWND window = 0;
  UINT flags = 0;
  for (struct device *d = devices; d; d = d->next)
    if (!d->keyboard && !d->joystick && d->acquired &&
        d->window == state.foreground) {
      if (d->coop & DISCL_EXCLUSIVE) {
        window = d->window;
        flags = 3;
        break;
      }
      window = d->window;
      flags = 1;
    }
  BOOL ok = CiukiUserInputPointer(window, flags);
  /* fx-gtamenu: the USER pointer mode DirectInput asks for (0 none, 1
   * relative, 3 exclusive), once per change of mode or answer. Round 2
   * (review r1 L3): bounded here too, like this DLL's other records: the
   * process's first DI_POINTER_RECORDS changes (a program that acquires
   * and loses its mouse every frame changes the mode twice a frame). */
  static UINT last = ~0u;
  UINT now = flags << 1 | (ok ? 1u : 0u);
  if (now != last) {
    static DWORD changes;
    last = now;
    if (changes < DI_POINTER_RECORDS)
      di_send(DI_POINTER, 1, flags, ok ? DI_OK : DIERR_OTHERAPPHASPRIO, ++changes, window ? 1u : 0u);
  }
  return ok;
}
static HRESULT status(struct device *d) {
  if (d->lost)
    return DIERR_INPUTLOST;
  return d->acquired ? DI_OK : DIERR_NOTACQUIRED;
}
static LONG sum(LONG a, LONG b) {
  int64_t n = (int64_t)a + b;
  return n > 0x7fffffff          ? 0x7fffffff
         : n < (-0x7fffffff - 1) ? (-0x7fffffff - 1)
                                 : (LONG)n;
}
static DWORD play_family(const struct device *d)
{ return d->keyboard ? PLAY_DI_KEYBOARD : d->joystick ? PLAY_DI_JOYSTICK : PLAY_DI_MOUSE; }
static int play_input_enabled(void)
{
#ifdef W32_HOST_MODEL
    return w32_diag!=0;
#else
    static int cached;
    int enabled=__atomic_load_n(&cached,__ATOMIC_RELAXED);
    if (!enabled) {
        struct ciuki_w32_diagnostic q={.header=K32_HEADER(W32_DIAGNOSTIC,q),.kind=1};
        w32_copy_string((char *)q.payload,sizeof(q.payload),"play-query check=v1 module=ntdll.dll");
        enabled=!w32_ciuki_call(&q,sizeof(q)) && q.tid==PLAY_QUERY_REPLY ? 1 : -1;
        __atomic_store_n(&cached,enabled,__ATOMIC_RELAXED);
    }
    return enabled>0;
#endif
}
static void play_input_notify(const struct device *d, const char *action, DWORD message, DWORD key, DWORD time)
{
    if (!d->play_id || !play_input_enabled()) return;
    char detail[64]; unsigned at=0;
    while (*action) detail[at++]=*action++;
    DWORD values[]={message,key,time,d->play_id};
    for (unsigned i=0; i<4; i++) {
        char digits[10]; unsigned n=0; DWORD value=values[i];
        do { digits[n++]=(char)('0'+value%10); value/=10; } while (value);
        detail[at++]='-';
        while (n) detail[at++]=digits[--n];
    }
    detail[at]=0;
    play_notify("dinput.dll",detail);
}
/* One serial record per device and kind, so that a trial log shows whether
 * (and how often the first time) the program's buffer overflowed. */
static void overflow_note(struct device *d, UINT bit, const char *what) {
  if (d->noted & bit)
    return;
  d->noted |= bit;
#ifdef W32_HOST_MODEL
  if (w32_diag)
#endif
    w32_diag("warning", "dinput.dll", what);
}
static void data(struct device *d, UINT id, DWORD value, DWORD time,
                 DWORD serial) {
  if (d->offsets[id] == DI_INFINITE)
    return;
  play_input_notify(d,"queue",play_family(d)+(value!=0),d->offsets[id],time);
  if (d->capacity) {
    /* fx-cxkeys: Microsoft GetDeviceData promises the same unread data
     * after DIGDD_PEEK. Wine 10.0 queue_event stops accepting new records
     * at overflow until a consuming read acknowledges it. Never cancel a
     * press, evict a sample or mutate an unread delta; DI_BUFFEROVERFLOW is
     * successful truncated delivery, not lost acquisition. Immediate state
     * is updated independently by receive/joy_refresh. */
    if (d->overflow || d->count == d->capacity) {
      d->overflow = 1;
      overflow_note(d, 1, "buffer-overflow");
    } else {
      UINT at = (d->head + d->count) % d->capacity;
      d->buffer[at] =
          (DIDEVICEOBJECTDATA){d->offsets[id], value, time, serial, 0};
      d->count++;
    }
  }
  if (d->event)
    SetEvent(d->event);
}
static HRESULT joy_refresh(struct device *d, BOOL emit) {
  struct ciuki_joystick_control q = {.version=1,.size=sizeof(q),
      .operation=CIUKI_JOY_QUERY,.device=d->locator.device,
      .generation=d->locator.generation};
  struct ciuki_hid_state s = {.version = 1,
                              .size = sizeof(s),
                              .device = q.device,
                              .generation = q.generation};
  if (!joy_call(0, &q, sizeof(q)) || q.session != d->locator.session ||
      !joy_call(2, &s, sizeof(s)) || !s.attached) {
    force_release(d);
    d->lost = 1;
    d->acquired = 0;
    if (d->event)
      SetEvent(d->event);
    return DIERR_INPUTLOST;
  }
  DWORD serial = ++sequence, time = GetTickCount();
  for (UINT i = 0; i < d->object_count; i++) {
    UINT obj = d->objects[i];
    DWORD value;
    if (obj < 8) {
      int64_t n = s.axes[d->axis_map[obj]];
      if (n < -32767)
        n = -32767;
      if (n > 32767)
        n = 32767;
      int64_t magnitude = n < 0 ? -n : n;
      int64_t zone = (int64_t)d->deadzone[obj] * 32767 / 10000;
      if (magnitude <= zone)
        n = 0;
      else
        n = (n < 0 ? -1 : 1) * (magnitude - zone) * 32767 / (32767 - zone);
      value = (DWORD)(d->minimum[obj] +
                      (n + 32767) *
                          ((int64_t)d->maximum[obj] - d->minimum[obj]) / 65534);
      if (d->mode == DIPROPAXISMODE_REL) {
        int64_t delta =
            d->sampled ? (int64_t)(LONG)value - (LONG)d->previous[obj] : 0;
        if (delta > 0x7fffffff)
          delta = 0x7fffffff;
        if (delta < (-0x7fffffff - 1))
          delta = (-0x7fffffff - 1);
        d->previous[obj] = value;
        value = (DWORD)(LONG)delta;
      }
    } else if (obj < 12) {
      int32_t hat = s.hats[obj - 8];
      value = hat < 0 || hat > 7 ? DI_INFINITE : (DWORD)hat * 4500;
    } else
      value = s.buttons & (1u << (obj - 12)) ? 128 : 0;
    if (emit && d->sampled &&
        (obj < 8 && d->mode == DIPROPAXISMODE_REL ? value != 0
                                                  : value != d->values[i]))
      data(d, i, value, time, serial);
    if (obj < 8 && d->mode == DIPROPAXISMODE_REL && d->sampled)
      d->values[i] = (DWORD)sum((LONG)d->values[i], (LONG)value);
    else
      d->values[i] = value;
  }
  d->sampled = 1;
  return DI_OK;
}
static void W32API receive(void *context, HWND window,
                           const struct ciuki_input_event *e, UINT kind) {
  (void)context;
  (void)window;
  struct w32_input_snapshot state;
  CiukiUserInputSnapshot(&state);
  if (kind == 2 || kind == 3) {
    for (struct device *d = devices; d; d = d->next) {
      /* fx-gamekeys: a reset of the input stream (USER's RESYNC) keeps an
       * acquired background keyboard's unread records and appends a release
       * for every key it still holds: a program reading buffered data sees
       * each key go up, never a key left down (USER posts the releases it
       * synthesises just before; those are already here). */
      if (kind == 2 && d->keyboard && d->acquired && !(d->coop & DISCL_FOREGROUND)) {
        DWORD time = GetTickCount(), serial = ++sequence;
        for (UINT code = 0; code < 256; code++)
          if (d->keys[code]) {
            d->keys[code] = 0;
            data(d, code, 0, time, serial);
          }
        continue;
      }
      if (kind == 2 || d->window != state.foreground)
        clear(d);
      if (d->acquired && (d->coop & DISCL_FOREGROUND) &&
          (kind == 2 || d->window != state.foreground)) {
        force_release(d);
        d->acquired = 0;
        d->lost = 1;
        if (d->event)
          SetEvent(d->event);
      }
    }
    pointer();
    return;
  }
  if (!e)
    return;
  DWORD time = (DWORD)(e->monotonic_ns / 1000000), serial = ++sequence;
  for (struct device *d = devices; d; d = d->next)
    if (d->acquired) {
      if (d->keyboard && !kind && e->type == CIUKI_INPUT_KEY) {
        UINT code = e->code == 0x200 ? 0xc5
                    : e->code >= 0x100 && e->code < 0x180
                        ? (e->code & 127) | 128
                        : (UINT)e->code;
        if (code >= 256 || !code)
          continue;
        uint8_t value = e->value ? 128 : 0;
        if (d->keys[code] != value) {
          d->keys[code] = value;
          data(d, code, value, time, serial);
        }
      } else if (!d->keyboard && !d->joystick) {
        /* Microsoft "Interpreting Mouse Axis Data": absolute mouse axes are
         * the accumulated raw counts from an arbitrary origin, independent of
         * the cursor, its clipping and Control Panel speed; relative axes are
         * the same raw counts since the previous read. Neither is clamped. */
        if (kind == 1 && e->type == CIUKI_INPUT_MOTION) {
          LONG values[] = {e->value, e->value2};
          for (UINT i = 0; i < 2; i++)
            if (values[i]) {
              d->axes[i] = sum(d->axes[i], values[i]);
              data(d, i, d->mode == DIPROPAXISMODE_REL ? values[i] : d->axes[i],
                   time, serial);
            }
        } else if (!kind && e->type == CIUKI_INPUT_WHEEL) {
          int64_t wheel = (int64_t)e->value * 120;
          LONG value = wheel > 0x7fffffff          ? 0x7fffffff
                       : wheel < (-0x7fffffff - 1) ? (-0x7fffffff - 1)
                                                   : (LONG)wheel;
          d->axes[2] = sum(d->axes[2], value);
          data(d, 2, d->mode == DIPROPAXISMODE_REL ? value : d->axes[2], time,
               serial);
        } else if (!kind && e->type == CIUKI_INPUT_BUTTON && e->code >= 1 &&
                   e->code <= 8) {
          UINT id = e->code - 1;
          uint8_t value = e->value ? 128 : 0;
          if (d->buttons[id] != value) {
            d->buttons[id] = value;
            data(d, 3 + id, value, time, serial);
          }
        }
      }
    }
}
static HRESULT W32API iquery(IDirectInput *p, const GUID *iid, void **out) {
  GUARD;
  if (!out)
    return DIERR_INVALIDPARAM;
  *out = 0;
  struct input *o = iv(p)->owner;
  int i = unknown(iid) ? (o->family8 ? 6 : 0) : input_index(iid);
  if (i < 0 || (i >= 6) != !!o->family8)
    return DIERR_NOINTERFACE;
  *out = &o->views[i];
  o->refs++;
  return DI_OK;
}
static ULONG W32API iadd(IDirectInput *p) {
  GUARD;
  return ++iv(p)->owner->refs;
}
static ULONG W32API irelease(IDirectInput *p) {
  GUARD;
  struct input *o = iv(p)->owner;
  ULONG refs = --o->refs;
  if (!refs) {
    drop(o);
    live--;
    release_subscription();
  }
  return refs;
}
static HRESULT W32API dquery(IDirectInputDevice *p, const GUID *iid,
                             void **out) {
  GUARD;
  if (!out)
    return DIERR_INVALIDPARAM;
  *out = 0;
  struct device *o = dv(p)->owner;
  int i = unknown(iid) ? 0 : device_index(iid);
  if (i < 0 || (i >= 6 && o->version < 0x800))
    return DIERR_NOINTERFACE;
  *out = &o->views[i];
  o->refs++;
  return DI_OK;
}
static ULONG W32API dadd(IDirectInputDevice *p) {
  GUARD;
  return ++dv(p)->owner->refs;
}
static ULONG W32API drelease(IDirectInputDevice *p) {
  GUARD;
  struct device *d = dv(p)->owner;
  ULONG refs = --d->refs;
  if (!refs) {
    force_release(d);
    clear(d);
    struct device **link = &devices;
    while (*link && *link != d)
      link = &(*link)->next;
    if (*link)
      *link = d->next;
    drop(d->buffer);
    drop(d);
    live--;
    pointer();
    release_subscription();
  }
  return refs;
}
static HRESULT create_device(IDirectInput *p, const GUID *guid,
                             const GUID *iid, void **out, void *outer) {
  GUARD;
  if (!out)
    return DIERR_INVALIDPARAM;
  *out = 0;
  if (outer)
    return DIERR_NOAGGREGATION;
  int index = device_index(iid);
  struct input *o = iv(p)->owner;
  if (!o->version)
    return DIERR_NOTINITIALIZED;
  if (!guid)
    return E_POINTER;
  if (index < 0 || (index >= 6 && o->version < 0x800))
    return DIERR_NOINTERFACE;
  BOOL keyboard = same(guid, &GUID_SysKeyboard);
  BOOL joystick = !keyboard && !same(guid, &GUID_SysMouse);
  struct ciuki_joystick_control locator;
  struct ciuki_hid_caps caps;
  if (joystick && !joy_find(guid, &locator, &caps))
    return DIERR_NOTFOUND;
  struct device *d = allocate(sizeof(*d));
  if (!d)
    return DIERR_OUTOFMEMORY;
  /* One identity for every COM view of this device, without pointer reuse.
   * Exhaustion disables its observations rather than aliasing an old device. */
  if (play_device_id!=0xffffffffu) d->play_id=++play_device_id;
  d->force_gain=10000;
  d->refs = 1;
  d->version = o->version;
  d->keyboard = keyboard;
  d->joystick = joystick;
  if (joystick) {
    d->guid = *guid;
    d->locator = locator;
    d->caps = caps;
    joy_objects(d);
  }
  d->mode = joystick ? DIPROPAXISMODE_ABS : DIPROPAXISMODE_REL;
  for (UINT i = 0; i < 8; i++)
    d->views[i] = (struct device_view){{&device_vtable}, d, i};
  for (UINT i = 0; i < MAX_OBJECTS; i++)
    d->offsets[i] = DI_INFINITE;
  for (UINT i = 0; i < 8; i++) {
    d->minimum[i] = joystick ? 0 : (-0x7fffffff - 1);
    d->maximum[i] = joystick ? 65535 : 0x7fffffff;
  }
  d->next = devices;
  devices = d;
  live++;
  *out = &d->views[index];
  return DI_OK;
}
/* fx-gtamenu: CreateDevice's record (di_record): the kind its GUID names,
 * the factory's version, the answer. */
static HRESULT W32API create_ex(IDirectInput *p, const GUID *guid,
                                const GUID *iid, void **out, void *outer) {
  HRESULT hr = create_device(p, guid, iid, out, outer);
  DWORD kind = !guid ? 0 : same(guid, &GUID_SysKeyboard) ? 2 : same(guid, &GUID_SysMouse) ? 1 : 3;
  if (hr == DI_OK && out && *out) {
    GUARD;
    di_record(((struct device_view *)*out)->owner, DI_CREATE, iv(p)->owner->version, hr, 0);
  } else {
    static UINT failures;
    if (failures++ < 4)
      di_send(DI_CREATE, kind, iv(p)->owner->version, hr, failures, 0);
  }
  return hr;
}
static HRESULT W32API create(IDirectInput *p, const GUID *guid,
                             IDirectInputDevice **out, void *outer) {
  const GUID *iid = iv(p)->index >= 6
                        ? (iv(p)->index & 1 ? &IID_IDirectInputDevice8W
                                            : &IID_IDirectInputDevice8A)
                        : (iv(p)->index & 1 ? &IID_IDirectInputDeviceW
                                            : &IID_IDirectInputDeviceA);
  return create_ex(p, guid, iid, (void **)out, outer);
}
/* Build A/W structures by byte offset, never by a host-sized pointer layout. */
static void text(void *out, UINT offset, const char *name, BOOL wide) {
  uint8_t *b = out;
  for (UINT i = 0; name[i] && i < 259; i++) {
    if (wide)
      w32_put16(b + offset + i * 2, (uint8_t)name[i]);
    else
      b[offset + i] = name[i];
  }
}
static HRESULT instance(struct device *d, void *out, BOOL wide) {
  if (!out)
    return DIERR_INVALIDPARAM;
  DWORD size = w32_u32(out), old = wide ? 1080 : 560, full = old + 20;
  if (size != old && size != full)
    return DIERR_INVALIDPARAM;
  w32_fill(out, 0, size);
  w32_put32(out, size);
  const GUID *g = d->joystick   ? &d->guid
                  : d->keyboard ? &GUID_SysKeyboard
                                : &GUID_SysMouse;
  w32_copy((uint8_t *)out + 4, g, 16);
  w32_copy((uint8_t *)out + 20, g, 16);
  w32_put32((uint8_t *)out + 36, device_type(d));
  const char *name = d->joystick   ? (d->locator.device >= CIUKI_GAMEPORT_FIRST
                                          ? "CiukiOS game-port joystick"
                                          : "CiukiOS USB joystick")
                     : d->keyboard ? "System Keyboard"
                                   : "System Mouse";
  text(out, 40, name, wide);
  text(out, 40 + 260 * (wide ? 2 : 1), name, wide);
  if (size == full) {
    w32_put16((uint8_t *)out + old + 16, 1);
    w32_put16((uint8_t *)out + old + 18, d->joystick ? 4 : d->keyboard ? 6 : 2);
  }
  return DI_OK;
}
static HRESULT W32API enumerate(IDirectInput *p, DWORD type, DIENUM callback,
                                void *context, DWORD flags) {
  GUARD;
  if (!callback || flags & ~0x70101u)
    return DIERR_INVALIDPARAM;
  if (!iv(p)->owner->version)
    return DIERR_NOTINITIALIZED;

  struct device d;
  w32_fill(&d, 0, sizeof(d));
  d.version = iv(p)->owner->version;
  BOOL wide = iv(p)->index & 1;
  for (UINT k = 0; !(flags&DIEDFL_FORCEFEEDBACK) && k < 2; k++) {
    d.keyboard = k == 1;
    if (type && type != (d.keyboard ? 3u : 2u) &&
        type != (d.keyboard ? 0x13u : 0x12u))
      continue;
    uint8_t record[1100];
    w32_put32(record,
              d.version < 0x500 ? (wide ? 1080 : 560) : (wide ? 1100 : 580));
    instance(&d, record, wide);
    if (!callback(record, context))
      return DI_OK;
  }
  d.keyboard = 0;
  d.joystick = 1;
  d.locator =
      (struct ciuki_joystick_control){.version = 1, .size = sizeof(d.locator)};
  BOOL match = !type || (d.version >= 0x800 ? type == DI8DEVCLASS_GAMECTRL ||
                                                  type == DI8DEVTYPE_JOYSTICK
                                            : type == DIDEVTYPE_JOYSTICK);
  for (unsigned i = 0; match && i < CIUKI_JOYSTICK_LAST; i++) {
    if (!joy_next(&d.locator, &d.caps))
      break;
    d.guid = joy_guid(&d.locator);
    if ((flags&DIEDFL_FORCEFEEDBACK) && !force_types(&d)) continue;
    uint8_t record[1100];
    w32_put32(record,
              d.version < 0x500 ? (wide ? 1080 : 560) : (wide ? 1100 : 580));
    instance(&d, record, wide);
    if (!callback(record, context))
      break;
  }
  return DI_OK;
}
static HRESULT W32API device_status(IDirectInput *p, const GUID *guid) {
  GUARD;
  if (!guid) return E_POINTER;
  if (!iv(p)->owner->version) return DIERR_NOTINITIALIZED;
  struct ciuki_joystick_control q;
  struct ciuki_hid_caps caps;
  return same(guid, &GUID_SysKeyboard) || same(guid, &GUID_SysMouse) ||
                 joy_find(guid, &q, &caps)
             ? DI_OK
             : DIERR_NOTFOUND;
}
static HRESULT W32API ipanel(IDirectInput *p, HWND h, DWORD flags) {
  GUARD;
  if (!iv(p)->owner->version) return DIERR_NOTINITIALIZED;
  (void)h;
  return flags ? DIERR_INVALIDPARAM : DI_OK;
}
static HRESULT W32API iinitialize(IDirectInput *p, HINSTANCE h, DWORD version) {
  GUARD;
  struct input *o=iv(p)->owner;
  if (!h) return DIERR_INVALIDPARAM;
  if (!version) return DIERR_NOTINITIALIZED;
  if (version>(o->family8 ? 0x800u : 0x700u)) return OLD_VERSION;
  if (o->family8 ? version!=0x800 :
      (version!=0x300 && version!=0x500 && version!=0x50a &&
       version!=0x5b2 && version!=0x602 && version!=0x61a && version!=0x700))
    return BETA_VERSION;
  if (!o->version) {
    if (!subscribe()) return DIERR_OUTOFMEMORY;
    o->version=version;
  }
  return DI_OK;
}
static HRESULT W32API find(IDirectInput *p, const GUID *guid, const void *name,
                           GUID *out) {
  GUARD;
  (void)name;
  if (!iv(p)->owner->version) return DIERR_NOTINITIALIZED;
  if (!out)
    return DIERR_INVALIDPARAM;
  if (!same(guid, &GUID_SysKeyboard) && !same(guid, &GUID_SysMouse))
    return DIERR_NOTFOUND;
  *out = *guid;
  return DI_OK;
}
static HRESULT W32API semantics(IDirectInput *p, const void *user, void *format,
                                void *callback, void *context, DWORD flags) {
  GUARD;
  if (!iv(p)->owner->version) return DIERR_NOTINITIALIZED;
  (void)user;
  (void)format;
  (void)callback;
  (void)context;
  (void)flags;
  return DI_OK;
}
static HRESULT W32API configure(IDirectInput *p, void *callback, void *params,
                                DWORD flags, void *context) {
  GUARD;
  if (!iv(p)->owner->version) return DIERR_NOTINITIALIZED;
  (void)callback;
  (void)params;
  (void)flags;
  (void)context;
  return DIERR_UNSUPPORTED;
}
static HRESULT W32API capabilities(IDirectInputDevice *p, DIDEVCAPS *caps) {
  GUARD;
  if (!caps || (caps->dwSize != 24 && caps->dwSize != 44))
    return DIERR_INVALIDPARAM;
  struct device *d = dv(p)->owner;
  DWORD size = caps->dwSize;
  w32_fill(caps, 0, size);
  caps->dwSize = size;
  caps->dwFlags = 1 | (d->joystick ? 2 | 8 : 4);
  if (force_types(d)) {
    caps->dwFlags|=DIDC_FORCEFEEDBACK;
    if (size==44) caps->dwFFDriverVersion=0x100;
  }
  caps->dwDevType = device_type(d);
  caps->dwAxes = d->joystick ? d->axis_count : d->keyboard ? 0 : 3;
  caps->dwButtons = d->joystick ? d->button_count : d->keyboard ? 256 : 8;
  caps->dwPOVs =
      d->joystick ? d->object_count - d->axis_count - d->button_count : 0;
  return DI_OK;
}
static HRESULT object_info(struct device_view *v, void *out, UINT id) {
  struct device *d = v->owner;
  BOOL wide = v->index & 1;
  if (!out)
    return DIERR_INVALIDPARAM;
  DWORD size = w32_u32(out), old = wide ? 552 : 292;
  if (size != old && size != old + 24)
    return DIERR_INVALIDPARAM;
  w32_fill(out, 0, size);
  w32_put32(out, size);
  w32_copy((uint8_t *)out + 4, object_guid(d, id), 16);
  w32_put32((uint8_t *)out + 20,
            d->formatted ? d->offsets[id] : default_offset(d, id));
  w32_put32((uint8_t *)out + 24, object_type(d, id));
  if (d->joystick && d->objects[id]<8 && force_axis(d,d->objects[id])) w32_put32((uint8_t *)out+28,DIDOI_FFACTUATOR);
  char name[32] = {0};
  if (d->joystick) {
    UINT obj = d->objects[id];
    if (obj < 8) {
      name[0] = "XYZxyzSS"[obj];
      w32_copy(name + 1, " Axis", 6);
    } else if (obj < 12) {
      w32_copy(name, "POV ", 4);
      name[4] = '0' + obj - 8;
    } else {
      w32_copy(name, "Button ", 7);
      name[7] = '0' + (obj - 12) / 10;
      name[8] = '0' + (obj - 12) % 10;
    }
  } else if (d->keyboard) {
    UINT code = id == 0xc5 ? 0x200 : id & 128 ? 0x100 | (id & 127) : id;
    DWORD lp = (code == 0x200 ? 0x45 : code & 255) << 16;
    if ((code & 0x100) || id == 0x45)
      lp |= 1u << 24;
    GetKeyNameTextA(lp, name, sizeof(name));
    if (!name[0]) {
      w32_copy(name, "Key ", 4);
      name[4] = "0123456789ABCDEF"[id >> 4];
      name[5] = "0123456789ABCDEF"[id & 15];
    }
  } else if (id < 3) {
    name[0] = "XYZ"[id];
    w32_copy(name + 1, " Axis", 6);
  } else {
    w32_copy(name, "Button ", 7);
    name[7] = '0' + id - 3;
  }
  text(out, 32, name, wide);
  return DI_OK;
}
static HRESULT W32API objects(IDirectInputDevice *p, DIENUM callback,
                              void *context, DWORD flags) {
  GUARD;
  if (!callback || flags & ~(0xffff1fu|DIDFT_FFACTUATOR))
    return DIERR_INVALIDPARAM;
  struct device_view *v = dv(p);
  struct device *d = v->owner;
  d->refs++;
  for (UINT i = 0; i < object_count(d); i++) {
    if ((flags&DIDFT_FFACTUATOR) && (!d->joystick || d->objects[i]>=8 || !force_axis(d,d->objects[i]))) continue;
    if ((flags&255) && !(flags & object_type(d, i) & 255))
      continue;
    if ((flags & DIDFT_ANYINSTANCE) &&
        (flags & DIDFT_ANYINSTANCE) != DIDFT_ANYINSTANCE &&
        (flags & DIDFT_ANYINSTANCE) != (object_type(d, i) & DIDFT_ANYINSTANCE))
      continue;
    uint8_t record[576];
    w32_put32(record, d->version < 0x500 ? (v->index & 1 ? 552 : 292)
                                         : (v->index & 1 ? 576 : 316));
    object_info(v, record, i);
    if (!callback(record, context))
      break;
  }
  drelease(p);
  return DI_OK;
}
static HRESULT W32API get_object(IDirectInputDevice *p, void *out, DWORD obj,
                                 DWORD how) {
  GUARD;
  int id = object_id(dv(p)->owner, obj, how);
  return id < 0 ? DIERR_NOTFOUND : object_info(dv(p), out, id);
}
static HRESULT W32API get_info(IDirectInputDevice *p, void *out) {
  GUARD;
  return instance(dv(p)->owner, out, dv(p)->index & 1);
}
static HRESULT format_call(IDirectInputDevice *p, const DIDATAFORMAT *f) {
  GUARD;
  struct device *d = dv(p)->owner;
  if (d->acquired)
    return DIERR_ACQUIRED;
  if (!f || f->dwSize != sizeof(*f) ||
      f->dwObjSize != sizeof(DIOBJECTDATAFORMAT) ||
      (f->dwFlags != DIDF_RELAXIS && f->dwFlags != DIDF_ABSAXIS) ||
      !f->dwDataSize || f->dwDataSize > 65536 || f->dwNumObjs > MAX_OBJECTS ||
      (f->dwNumObjs && !f->rgodf))
    return DIERR_INVALIDPARAM;
  DWORD offsets[MAX_OBJECTS];
  DWORD pov_defaults[4];
  UINT pov_count = 0;
  for (UINT i = 0; i < MAX_OBJECTS; i++)
    offsets[i] = DI_INFINITE;
  for (UINT i = 0; i < f->dwNumObjs; i++) {
    const DIOBJECTDATAFORMAT *o = &f->rgodf[i];
    if ((o->dwFlags & 255u) || o->dwFlags>DIDOI_ASPECTFORCE ||
        o->dwType & ~(DIDFT_OPTIONAL | DIDFT_ANYINSTANCE | 31u))
      return DIERR_INVALIDPARAM;
    int match = -1;
    for (UINT id = 0; id < object_count(d); id++) {
      /* Native drivers expose position only. Optional velocity/acceleration/
       * force fields in the standard 164-object DIJOYSTATE2 format stay zero. */
      if (o->dwFlags>DIDOI_ASPECTPOSITION) continue;
      if (offsets[id] != DI_INFINITE)
        continue;
      DWORD type = object_type(d, id),
            instance_mask = o->dwType & DIDFT_ANYINSTANCE;
      if ((object_type(d, id) & DIDFT_AXIS) ? !(o->dwType & DIDFT_AXIS)
                                            : !(o->dwType & type & 255))
        continue;
      if (instance_mask != DIDFT_ANYINSTANCE &&
          instance_mask != (type & DIDFT_ANYINSTANCE))
        continue;
      if (o->pguid && !same(o->pguid, object_guid(d, id)))
        continue;
      match = id;
      break;
    }
    DWORD width = (o->dwType & (DIDFT_AXIS | DIDFT_POV)) ? 4 : 1;
    if (match >= 0)
      width = object_size(d, match);
    if (o->dwOfs > f->dwDataSize || width > f->dwDataSize - o->dwOfs ||
        (width == 4 && o->dwOfs % 4))
      return DIERR_INVALIDPARAM;
    if ((o->dwType & DIDFT_POV) && pov_count < 4)
      pov_defaults[pov_count++] = o->dwOfs;
    for (UINT j = 0; j < i; j++) {
      const DIOBJECTDATAFORMAT *prev = &f->rgodf[j];
      DWORD w = (prev->dwType & (DIDFT_AXIS | DIDFT_POV)) ? 4 : 1;
      if (o->dwOfs < prev->dwOfs + w && prev->dwOfs < o->dwOfs + width)
        return DIERR_INVALIDPARAM;
    }
    if (match < 0) {
      if (o->dwType & DIDFT_OPTIONAL)
        continue;
      return DIERR_NOTFOUND;
    }
    offsets[match] = o->dwOfs;
  }
  w32_copy(d->offsets, offsets, sizeof(offsets));
  w32_copy(d->pov_defaults, pov_defaults, pov_count * sizeof(*pov_defaults));
  d->pov_count = pov_count;
  d->bytes = f->dwDataSize;
  d->formatted = 1;
  d->mode =
      f->dwFlags == DIDF_RELAXIS ? DIPROPAXISMODE_REL : DIPROPAXISMODE_ABS;
  clear(d);
  return DI_OK;
}
static HRESULT property(struct device *d, const GUID *prop, DIPROPHEADER *h,
                        BOOL set) {
  uintptr_t id = (uintptr_t)prop;
  if (id==7 || id==9) return force_gain_property(d,h,set,(UINT)id);
  UINT size = id == 4 ? 24 : 20;
  if (id < 1 || id > 5)
    return DIERR_UNSUPPORTED;
  if (!h || h->dwSize != size || h->dwHeaderSize != 16 || h->dwHow > 2)
    return DIERR_INVALIDPARAM;
  if (set && d->acquired)
    return DIERR_ACQUIRED;
  int object = -1;
  if (h->dwHow == DIPH_DEVICE) {
    if (h->dwObj)
      return DIERR_INVALIDPARAM;
  } else {
    object = object_id(d, h->dwObj, h->dwHow);
    if (object < 0)
      return DIERR_NOTFOUND;
  }
  DIPROPDWORD *value = (void *)h;
  if (id == 1 || id == 2) {
    if (h->dwHow != DIPH_DEVICE)
      return DIERR_INVALIDPARAM;
    if (id == 1) {
      if (set) {
        DWORD capacity =
            value->dwData > MAX_BUFFER ? MAX_BUFFER : value->dwData;
        DIDEVICEOBJECTDATA *b = capacity ? allocate(capacity * sizeof(*b)) : 0;
        if (capacity && !b)
          return DIERR_OUTOFMEMORY;
        drop(d->buffer);
        d->buffer = b;
        d->capacity = capacity;
        d->requested = value->dwData;
        clear(d);
      } else
        value->dwData = d->requested;
    } else {
      if (d->keyboard)
        return DIERR_UNSUPPORTED;
      if (set) {
        if (value->dwData > 1)
          return DIERR_INVALIDPARAM;
        d->mode = value->dwData;
        clear(d);
      } else
        value->dwData = d->mode;
    }
    return DI_OK;
  }
  if (d->keyboard || (object >= 0 && !(object_type(d, object) & DIDFT_AXIS)))
    return DIERR_UNSUPPORTED;
  if (id == 3) {
    if (set)
      return DIERR_UNSUPPORTED;
    value->dwData = 1;
    return DI_OK;
  }
  UINT first = object < 0 ? 0 : d->joystick ? d->objects[object] : (UINT)object;
  UINT last = object < 0 ? (d->joystick ? 8 : 3) : first + 1;
  if (id == 4) {
    DIPROPRANGE *r = (void *)h;
    if (set && r->lMin >= r->lMax)
      return DIERR_INVALIDPARAM;
    if (set)
      for (UINT i = first; i < last; i++) {
        d->minimum[i] = r->lMin;
        d->maximum[i] = r->lMax;
      }
    else {
      r->lMin = d->minimum[first];
      r->lMax = d->maximum[first];
    }
  } else {
    if (set && value->dwData > 10000)
      return DIERR_INVALIDPARAM;
    if (set)
      for (UINT i = first; i < last; i++)
        d->deadzone[i] = value->dwData;
    else
      value->dwData = d->deadzone[first];
  }
  return DI_OK;
}
static HRESULT W32API get_property(IDirectInputDevice *p, const GUID *prop,
                                   DIPROPHEADER *h) {
  GUARD;
  return property(dv(p)->owner, prop, h, 0);
}
static HRESULT W32API set_property(IDirectInputDevice *p, const GUID *prop,
                                   const DIPROPHEADER *h) {
  GUARD;
  if (!h)
    return DIERR_INVALIDPARAM;
  uint8_t copy[24];
  if (h->dwSize > 24 || h->dwSize < 16)
    return DIERR_INVALIDPARAM;
  w32_copy(copy, h, h->dwSize);
  return property(dv(p)->owner, prop, (void *)copy, 1);
}
static HRESULT cooperative_call(IDirectInputDevice *p, HWND window,
                                 DWORD flags) {
  GUARD;
  struct device *d = dv(p)->owner;
  if (d->acquired)
    return DIERR_ACQUIRED;
  if (flags & ~31u || ((flags & 3) != 1 && (flags & 3) != 2) ||
      ((flags & 12) != 4 && (flags & 12) != 8))
    return DIERR_INVALIDPARAM;
  if (!d->joystick && (flags & (DISCL_EXCLUSIVE | DISCL_BACKGROUND)) ==
                          (DISCL_EXCLUSIVE | DISCL_BACKGROUND))
    return DIERR_UNSUPPORTED;
  if (!window || !IsWindow(window) ||
      (GetWindowLongA(window, -16) & WS_CHILD) ||
      GetWindowThreadProcessId(window, 0) == 0)
    return DIERR_INVALIDPARAM;
  DWORD pid = 0;
  GetWindowThreadProcessId(window, &pid);
  if (pid != GetCurrentProcessId())
    return DIERR_INVALIDPARAM;
  d->window = window;
  d->coop = flags;
  return DI_OK;
}
static HRESULT acquire_call(IDirectInputDevice *p, DWORD *why) {
  GUARD;
  struct device *d = dv(p)->owner;
  if (!d->formatted || !d->coop)
    return DIERR_NOTINITIALIZED;
  if (d->acquired)
    return DI_NOEFFECT;
  struct w32_input_snapshot state;
  CiukiUserInputSnapshot(&state);
  /* fx-gtamenu: why an acquisition is refused, for its record: 1 the
   * window is gone, 2 the foreground is not the window, 3 another device
   * holds it exclusively, 4 USER refused the pointer mode. */
  if (!IsWindow(d->window))
    return *why = 1, DIERR_OTHERAPPHASPRIO;
  if ((d->coop & DISCL_FOREGROUND) && state.foreground != d->window)
    return *why = 2, DIERR_OTHERAPPHASPRIO;
  for (struct device *other = devices; other; other = other->next)
    if (other != d && other->acquired && other->keyboard == d->keyboard &&
        other->joystick == d->joystick &&
        (!d->joystick || same(&other->guid, &d->guid)) &&
        ((other->coop | d->coop) & DISCL_EXCLUSIVE))
      return *why = 3, DIERR_OTHERAPPHASPRIO;
  clear(d);
  w32_copy(d->keys, state.keys, 256);
  w32_copy(d->buttons, state.buttons, 8);
  d->lost = 0;
  d->acquired = 1;
  if (d->joystick && joy_refresh(d, 0))
    return DIERR_INPUTLOST;
  if (d->joystick && (d->coop&DISCL_EXCLUSIVE)) {
    HRESULT force_hr=force_claim(d);
    if (force_hr<0) { d->acquired=0; return force_hr; }
  }
  d->refs++;
  BOOL ok = pointer();
  if (!ok) {
    *why = 4;
    force_release(d);
    d->acquired = 0;
    clear(d);
  }
  HRESULT hr = !ok           ? DIERR_OTHERAPPHASPRIO
               : d->acquired ? DI_OK
                             : DIERR_INPUTLOST;
  drelease(p);
  return hr;
}
static HRESULT unacquire_call(IDirectInputDevice *p) {
  GUARD;
  struct device *d = dv(p)->owner;
  BOOL acquired = d->acquired;
  force_release(d);
  d->acquired = d->lost = 0;
  clear(d);
  pointer();
  return acquired ? DI_OK : DI_NOEFFECT;
}
static HRESULT get_state_call(IDirectInputDevice *p, DWORD bytes, void *out) {
  GUARD;
  struct device *d = dv(p)->owner;
  /* The pump may dispatch application callbacks; retain this interface. */
  d->refs++;
  CiukiUserInputPump();
  HRESULT hr = status(d);
  if (!hr && d->joystick)
    hr = joy_refresh(d, 1);
  if (!hr && (!out || bytes != d->bytes))
    hr = DIERR_INVALIDPARAM;
  if (!hr) {
    w32_fill(out, 0, bytes);
    for (UINT i = 0; i < d->pov_count; i++)
      w32_put32((uint8_t *)out + d->pov_defaults[i], DI_INFINITE);
    for (UINT id = 0; id < object_count(d); id++)
      if (d->offsets[id] != DI_INFINITE) {
        uint8_t *target = (uint8_t *)out + d->offsets[id];
        if (d->joystick) {
          if (object_size(d, id) == 4)
            w32_put32(target, d->values[id]);
          else
            *target = (uint8_t)d->values[id];
        } else if (d->keyboard)
          *target = d->keys[id];
        else if (id < 3)
          w32_put32(target, d->axes[id]);
        else
          *target = d->buttons[id - 3];
      }
    play_input_notify(d,"state",play_family(d),0,0);
    /* fx-gtamenu: the first state that carried input (1 axes, 2 buttons
     * or keys), once per device. */
    if (!(d->rec_seen & (1u << DI_INPUT)) && !d->joystick) {
      DWORD seen = 0;
      if (!d->keyboard && (d->axes[0] || d->axes[1] || d->axes[2]))
        seen |= 1;
      for (UINT i = 0; i < (d->keyboard ? 256u : 8u); i++)
        if ((d->keyboard ? d->keys[i] : d->buttons[i]) & 0x80)
          seen |= 2;
      if (seen)
        di_record(d, DI_INPUT, 1, DI_OK, seen);
    }
    if (!d->keyboard && d->mode == DIPROPAXISMODE_REL)
      w32_fill(d->axes, 0, sizeof(d->axes));
    if (d->joystick && d->mode == DIPROPAXISMODE_REL)
      for (UINT i = 0; i < d->axis_count; i++)
        d->values[i] = 0;
  }
  drelease(p);
  return hr;
}
static HRESULT get_data_call(IDirectInputDevice *p, DWORD size, void *out,
                              DWORD *count, DWORD flags) {
  GUARD;
  struct device *d = dv(p)->owner;
  if (!count || (size != 16 && (size != 20 || d->version < 0x800)) ||
      flags & ~DIGDD_PEEK)
    return DIERR_INVALIDPARAM;
  d->refs++;
  /* fx-q3mesa: a request the buffer already satisfies returns the oldest
   * records without a USER pump (several system calls). Quake III drains
   * the mouse one record per call (win_input.c IN_DIMouse), so a frame with
   * 16 buffered records pumped 17 times. Records stay in arrival order:
   * the next request the buffer cannot satisfy pumps first, as do size
   * queries and flushes (no output), which must count everything arrived. */
  if (!out || !*count || !d->capacity || d->count < *count)
    CiukiUserInputPump();
  HRESULT hr = status(d);
  if (!hr && d->joystick)
    hr = joy_refresh(d, 1);
  if (!hr && !d->capacity)
    hr = DIERR_NOTBUFFERED;
  if (!hr) {
    DWORD n = *count;
    if (n > d->count)
      n = d->count;
    if (out)
      for (UINT i = 0; i < n; i++)
        w32_copy((uint8_t *)out + i * size,
                 &d->buffer[(d->head + i) % d->capacity], size);
    *count = n;
    hr = d->overflow ? DI_BUFFEROVERFLOW : DI_OK;
    if (n && !(d->rec_seen & (1u << DI_INPUT)))   /* fx-gtamenu: the first buffered input */
      di_record(d, DI_INPUT, 2, DI_OK, n);
    if (!(flags & DIGDD_PEEK)) {
      if (out) for (UINT i=0; i<n; i++) {
        const DIDEVICEOBJECTDATA *receipt=&d->buffer[(d->head+i)%d->capacity];
        play_input_notify(d,"input",play_family(d)+(receipt->dwData!=0),receipt->dwOfs,receipt->dwTimeStamp);
      }
      d->head = (d->head + n) % d->capacity;
      d->count -= n;
      d->overflow = 0;
    }
  } else
    *count = 0;
  drelease(p);
  return hr;
}
/* fx-gtamenu: the device API entries with their records (di_record). The
 * entry holds a reference across the call (a pump may run the program's
 * callbacks, which may release the device) and takes the input lock only
 * around its own bookkeeping. */
static struct device *di_hold(IDirectInputDevice *p) {
  GUARD;
  struct device *d = dv(p)->owner;
  d->refs++;
  return d;
}
static HRESULT di_done(IDirectInputDevice *p, struct device *d, UINT api, DWORD arg, HRESULT hr, DWORD extra) {
  {
    GUARD;
    di_record(d, api, arg, hr, extra);
  }
  drelease(p);
  return hr;
}
static HRESULT W32API format(IDirectInputDevice *p, const DIDATAFORMAT *f) {
  struct device *d = di_hold(p);
  HRESULT hr = format_call(p, f);
  return di_done(p, d, DI_FORMAT, f && hr == DI_OK ? f->dwDataSize : 0, hr, 0);
}
static HRESULT W32API cooperative(IDirectInputDevice *p, HWND window, DWORD flags) {
  struct device *d = di_hold(p);
  HRESULT hr = cooperative_call(p, window, flags);
  return di_done(p, d, DI_COOP, flags, hr, 0);
}
static HRESULT W32API acquire(IDirectInputDevice *p) {
  DWORD why = 0;
  struct device *d = di_hold(p);
  HRESULT hr = acquire_call(p, &why);
  return di_done(p, d, DI_ACQUIRE, d->coop, hr, why);
}
static HRESULT W32API unacquire(IDirectInputDevice *p) {
  struct device *d = di_hold(p);
  HRESULT hr = unacquire_call(p);
  return di_done(p, d, DI_UNACQUIRE, 0, hr, 0);
}
static HRESULT W32API get_state(IDirectInputDevice *p, DWORD bytes, void *out) {
  struct device *d = di_hold(p);
  HRESULT hr = get_state_call(p, bytes, out);
  return di_done(p, d, DI_STATE, bytes, hr, 0);
}
static HRESULT W32API get_data(IDirectInputDevice *p, DWORD size, void *out, DWORD *count, DWORD flags) {
  struct device *d = di_hold(p);
  HRESULT hr = get_data_call(p, size, out, count, flags);
  return di_done(p, d, DI_DATA, size, hr, count ? *count : 0);
}
static HRESULT W32API notification(IDirectInputDevice *p, HANDLE event) {
  GUARD;
  struct device *d = dv(p)->owner;
  if (d->acquired)
    return DIERR_ACQUIRED;
  d->event = event;
  return DI_OK;
}
static HRESULT W32API poll(IDirectInputDevice *p) {
  GUARD;
  struct device *d = dv(p)->owner;
  if (!d->joystick)
    return DI_NOEFFECT;
  HRESULT hr = status(d);
  return hr ? hr : joy_refresh(d, 1);
}
static HRESULT W32API dpanel(IDirectInputDevice *p, HWND h, DWORD flags) {
  (void)p;
  (void)h;
  return flags ? DIERR_INVALIDPARAM : DI_OK;
}
static HRESULT W32API dinitialize(IDirectInputDevice *p, HINSTANCE h,
                                  DWORD version, const GUID *g) {
  (void)h;
  struct device *d = dv(p)->owner;
  return version >= 0x300 && version <= 0x800 &&
                 same(g, d->joystick   ? &d->guid
                         : d->keyboard ? &GUID_SysKeyboard
                                       : &GUID_SysMouse)
             ? DI_OK
             : DIERR_INVALIDPARAM;
}
#include "force.inc"

static HRESULT W32API escape(IDirectInputDevice *p, void *params) {
  (void)p;
  (void)params;
  return DIERR_UNSUPPORTED;
}
static HRESULT W32API send_data(IDirectInputDevice *p, DWORD size,
                                const void *data, DWORD *count, DWORD flags) {
  (void)p;
  (void)size;
  (void)data;
  (void)flags;
  if (count)
    *count = 0;
  return DIERR_UNSUPPORTED;
}
static HRESULT W32API effects_file(IDirectInputDevice *p, const void *name,
                                   DIENUM cb, void *ctx, DWORD flags) {
  (void)p;
  (void)name;
  (void)cb;
  (void)ctx;
  (void)flags;
  return DIERR_UNSUPPORTED;
}
static HRESULT W32API write_file(IDirectInputDevice *p, const void *name,
                                 DWORD n, const void *data, DWORD flags) {
  (void)p;
  (void)name;
  (void)n;
  (void)data;
  (void)flags;
  return DIERR_UNSUPPORTED;
}
static HRESULT W32API action(IDirectInputDevice *p, void *map, const void *user,
                             DWORD flags) {
  (void)p;
  (void)map;
  (void)user;
  (void)flags;
  return DIERR_UNSUPPORTED;
}
static const IDirectInputDeviceVtbl device_vtable = {
    dquery,       dadd,         drelease,     capabilities, objects,
    get_property, set_property, acquire,      unacquire,    get_state,
    get_data,     format,       notification, cooperative,  get_object,
    get_info,     dpanel,       dinitialize,  effect,       enum_effects,
    effect_info,  ffstate,      command,      enum_created, escape,
    poll,         send_data,    effects_file, write_file,   action,
    action,       escape};
static const IDirectInputVtbl input_vtable = {
    iquery,        iadd,   irelease,    create, enumerate,
    device_status, ipanel, iinitialize, find,   create_ex};
static const IDirectInput8Vtbl input8_vtable = {
    iquery, iadd,        irelease, create,    enumerate, device_status,
    ipanel, iinitialize, find,     semantics, configure};
static HRESULT input_new(BOOL family8, const GUID *iid, void **out) {
  int index=unknown(iid) ? (family8 ? 6 : 0) : input_index(iid);
  if (index<0 || (index>=6)!=!!family8) return DIERR_NOINTERFACE;
  struct input *o=allocate(sizeof(*o));
  if (!o) return DIERR_OUTOFMEMORY;
  o->refs=1; o->family8=family8;
  for (UINT i=0;i<8;i++)
    o->views[i]=(struct input_view){
        {i>=6 ? (const void *)&input8_vtable : &input_vtable},o,i};
  *out=&o->views[index]; live++;
  return DI_OK;
}
HRESULT W32API DirectInputCreateEx(HINSTANCE instance, DWORD version,
                                   const GUID *iid, void **out, void *outer) {
  GUARD;
  (void)instance;
  if (!out) return DIERR_INVALIDPARAM;
  *out=0;
  if (outer) return DIERR_NOAGGREGATION;
  int index=input_index(iid);
  if (version<0x300 || version>0x800) return DIERR_INVALIDPARAM;
  if (index<0 || (index>=6 && version<0x800)) return DIERR_NOINTERFACE;
  HRESULT hr=input_new(index>=6,iid,out);
  if (!hr) {
    if (!subscribe()) { irelease(*out); *out=0; return DIERR_OUTOFMEMORY; }
    iv(*out)->owner->version=version;
  }
  return hr;
}
HRESULT W32API DirectInputCreateA(HINSTANCE h, DWORD version,
                                  IDirectInput **out, void *outer) {
  return DirectInputCreateEx(h, version, &IID_IDirectInputA, (void **)out,
                             outer);
}
HRESULT W32API DirectInputCreateW(HINSTANCE h, DWORD version,
                                  IDirectInput **out, void *outer) {
  return DirectInputCreateEx(h, version, &IID_IDirectInputW, (void **)out,
                             outer);
}
HRESULT W32API DirectInput8Create(HINSTANCE h, DWORD version, const GUID *iid,
                                  void **out, void *outer) {
  if (version != 0x800 || input_index(iid) < 6) {
    if (out)
      *out = 0;
    return DIERR_INVALIDPARAM;
  }
  return DirectInputCreateEx(h, version, iid, out, outer);
}
HRESULT W32API DllCanUnloadNow(void) {
  GUARD;
  return live || server_locks ? 1 : 0;
}
/* Private COM ABI: no extra public SDK surface is needed. */
struct factory;
struct factory_vtable {
  HRESULT (W32API *query)(struct factory *,const GUID *,void **);
  ULONG (W32API *add)(struct factory *);
  ULONG (W32API *release)(struct factory *);
  HRESULT (W32API *create)(struct factory *,void *,const GUID *,void **);
  HRESULT (W32API *lock)(struct factory *,BOOL);
};
struct factory { const struct factory_vtable *vt; ULONG refs; BOOL family8; };
static ULONG W32API factory_add(struct factory *f) {
  GUARD; live++; return ++f->refs;
}
static ULONG W32API factory_release(struct factory *f) {
  GUARD;
  if (f->refs) { f->refs--; live--; release_subscription(); }
  return f->refs;
}
static HRESULT W32API factory_query(struct factory *f,const GUID *iid,void **out) {
  GUARD;
  if (!out) return E_POINTER;
  *out=0;
  if (!iid) return E_POINTER;
  if (!unknown(iid) && !same(iid,&iid_factory)) return DIERR_NOINTERFACE;
  *out=f; factory_add(f); return DI_OK;
}
static HRESULT W32API factory_create(struct factory *f,void *outer,const GUID *iid,void **out) {
  GUARD;
  if (!out) return E_POINTER;
  *out=0;
  if (outer) return DIERR_NOAGGREGATION;
  if (!iid) return E_POINTER;
  return input_new(f->family8,iid,out);
}
static HRESULT W32API factory_lock(struct factory *f,BOOL lock) {
  GUARD; (void)f;
  if (lock) server_locks++;
  else if (server_locks) server_locks--;
  return DI_OK;
}
static const struct factory_vtable factory_vt={factory_query,factory_add,
    factory_release,factory_create,factory_lock};
static struct factory factories[2]={{&factory_vt,0,0},{&factory_vt,0,1}};
HRESULT W32API DllGetClassObject(const GUID *cls,const GUID *iid,void **out) {
  GUARD;
  if (!out) return E_POINTER;
  *out=0;
  if (!cls || !iid) return E_POINTER;
  if (same(cls,&cls_input)) return factory_query(&factories[0],iid,out);
  if (same(cls,&cls_input8)) return factory_query(&factories[1],iid,out);
  return CLASS_NOT_AVAILABLE;
}
/* Registration uses ADVAPI32 only when explicitly requested. */
static HRESULT registration(BOOL remove) {
  HANDLE lib=LoadLibraryA("advapi32.dll");
  if (!lib) return (HRESULT)0x8007007eu;
  LONG (W32API *create_key)(DWORD,const char *,DWORD,char *,DWORD,DWORD,void *,DWORD *,DWORD *);
  LONG (W32API *set_value)(DWORD,const char *,DWORD,DWORD,const uint8_t *,DWORD);
  LONG (W32API *close_key)(DWORD);
  LONG (W32API *delete_key)(DWORD,const char *);
  *(void **)&create_key=GetProcAddress(lib,"RegCreateKeyExA");
  *(void **)&set_value=GetProcAddress(lib,"RegSetValueExA");
  *(void **)&close_key=GetProcAddress(lib,"RegCloseKey");
  *(void **)&delete_key=GetProcAddress(lib,"RegDeleteKeyA");
  LONG error=0;
  if (!create_key || !set_value || !close_key || !delete_key) error=127;
  static const char *const paths[]={
    "CLSID\\{25E609E0-B259-11CF-BFC7-444553540000}\\InprocServer32",
    "CLSID\\{25E609E4-B259-11CF-BFC7-444553540000}\\InprocServer32"};
  for (UINT i=0;!error && i<2;i++) {
    if (remove) {
      error=delete_key(0x80000000u,paths[i]);
      if (error==2) error=0;
    } else {
      DWORD key=0;
      error=create_key(0x80000000u,paths[i],0,0,0,0x20006,0,&key,0);
      if (!error) {
        const char *dll=i ? "dinput8.dll" : "dinput.dll";
        error=set_value(key,"",0,1,(const uint8_t *)dll,w32_strlen(dll)+1);
        if (!error) error=set_value(key,"ThreadingModel",0,1,(const uint8_t *)"Both",5);
        LONG closed=close_key(key); if (!error) error=closed;
      }
    }
  }
  FreeLibrary(lib);
  return error ? (HRESULT)(0x80070000u | (DWORD)error) : DI_OK;
}
HRESULT W32API DllRegisterServer(void) { return registration(0); }
HRESULT W32API DllUnregisterServer(void) { return registration(1); }
