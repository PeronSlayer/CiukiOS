/* Win32 communications on retained native COM descriptions.
 * Microsoft communications APIs / CiukiOS COM v1. LGPL-2.1-or-later. */
#include <w32/kernel32.h>
static BOOL control(HANDLE h,DWORD op,void *p,DWORD n,DWORD *outputs) {
  struct ciuki_w32_file_args a={.action=W32_F_COMM,.handle=K32_PTR(h),
      .flags=op,.buffer=K32_PTR(p),.bytes=n};
  if(!k32_file(&a)) return 0;
  if(outputs) *outputs=a.high;
  return 1;
}
static BOOL parameter(void) {SetLastError(87);return 0;}
BOOL W32API GetCommState(HANDLE h,void *dcb) {
  if(!dcb) return parameter();
  struct ciuki_com_line l={.version=1,.size=sizeof(l)};DWORD outputs;
  if(!control(h,COM_GET_LINE,&l,sizeof(l),&outputs)) return 0;
  uint8_t *p=dcb;
  if(k32_u32(p)!=28) return parameter();
  w32_fill(p,0,28);w32_put32(p,28);w32_put32(p+4,l.baud);
  w32_put32(p+8,1u | (l.parity ? 2u : 0) |
      ((outputs&CIUKI_COM_DTR) ? 0x10u : 0) | ((outputs&CIUKI_COM_RTS) ? 0x1000u : 0));
  p[18]=(uint8_t)l.data_bits;p[19]=(uint8_t)l.parity;p[20]=l.stop_bits==2 ? 2 : 0;
  /* XonChar, XoffChar and EvtChar are the driver's (COM_GET_CHARS); ErrorChar and EofChar are zero. */
  struct ciuki_com_chars c={.version=CIUKI_COM_VERSION,.size=sizeof(c)};
  if(!control(h,COM_GET_CHARS,&c,sizeof(c),0)) return 0;
  p[21]=(uint8_t)c.xon_char;p[22]=(uint8_t)c.xoff_char;p[25]=(uint8_t)c.event_char;return 1;
}
BOOL W32API SetCommState(HANDLE h,const void *dcb) {
  if(!dcb) return parameter();
  const uint8_t *p=dcb;DWORD f=k32_u32(p+8);
  if(k32_u32(p)!=28 || p[18]<5 || p[18]>8 || p[19]>4 || p[20]>2 || p[21]==p[22] || !(f&1)) return parameter();
  /* UART ABI v1 cannot express handshaking, 1.5 stop bits or XON/XOFF flow control
   * (the XonChar/XoffChar/EvtChar values are stored by COM_SET_CHARS; only EvtChar acts,
   * as EV_RXFLAG). Refuse these settings instead of silently claiming to have applied them. */
  if((f&~0x1013u) || ((f>>4)&3)>1 || ((f>>12)&3)>1 || p[20]==1) {SetLastError(50);return 0;}
  struct ciuki_com_line l={.version=1,.size=sizeof(l)};
  if(!control(h,COM_GET_LINE,&l,sizeof(l),0)) return 0;
  l.baud=k32_u32(p+4);l.data_bits=p[18];l.parity=(f&2) ? p[19] : 0;l.stop_bits=p[20]==2 ? 2 : 1;
  if(!control(h,COM_SET_LINE,&l,sizeof(l),0)) return 0;
  struct ciuki_com_chars c={.version=CIUKI_COM_VERSION,.size=sizeof(c),
      .event_char=p[25],.xon_char=p[21],.xoff_char=p[22]};
  if(!control(h,COM_SET_CHARS,&c,sizeof(c),0)) return 0;
  struct ciuki_com_modem m={.version=1,.size=sizeof(m),
      .outputs=((f&0x10) ? CIUKI_COM_DTR : 0)|((f&0x1000) ? CIUKI_COM_RTS : 0)};
  return control(h,COM_SET_MODEM,&m,sizeof(m),0);
}
BOOL W32API GetCommTimeouts(HANDLE h,void *timeouts) {
  return timeouts ? control(h,1,timeouts,20,0) : parameter();
}
/* fx-gap61 w32r4: every COMMTIMEOUTS combination is accepted (Microsoft
 * Learn COMMTIMEOUTS; serial.sys refuses only MAXDWORD for the interval,
 * multiplier and constant together). KERNEL32 applies them to the COM handles
 * it opened (ReadFile/WriteFile below); the driver's line timeouts, which the
 * synchronous file service uses for a duplicated or inherited handle, get
 * the nearest bounded value, and a port with queued bytes keeps its old
 * ones rather than failing the call. */
static DWORD comm_line_timeout(DWORD constant) { return !constant || constant > 60000 ? 60000 : constant; }
BOOL W32API SetCommTimeouts(HANDLE h,const void *timeouts) {
  if(!timeouts) return parameter();
  const uint8_t *p=timeouts;
  DWORD interval=k32_u32(p),multiplier=k32_u32(p+4),read=k32_u32(p+8),write=k32_u32(p+16);
  if(interval==~0u && multiplier==~0u && read==~0u) return parameter();
  if(!control(h,2,(void *)timeouts,20,0)) return 0;
  struct ciuki_com_line l={.version=1,.size=sizeof(l)};
  DWORD saved=GetLastError();
  if(control(h,COM_GET_LINE,&l,sizeof(l),0)) {
    l.read_timeout_ms=interval==~0u && !multiplier && !read ? 0 : comm_line_timeout(read);
    l.write_timeout_ms=comm_line_timeout(write);
    control(h,COM_SET_LINE,&l,sizeof(l),0);
  }
  SetLastError(saved);
  return 1;
}
BOOL W32API SetupComm(HANDLE h,DWORD in,DWORD out) {
  (void)in;(void)out;return control(h,5,0,0,0);
}
BOOL W32API ClearCommError(HANDLE h,DWORD *errors,void *stat) {
  struct ciuki_com_status s={.version=1,.size=sizeof(s)};
  if(!control(h,COM_CLEAR_ERRORS,&s,sizeof(s),0)) return 0;
  if(errors) *errors=((s.errors&2) ? 2u : 0)|((s.errors&4) ? 4u : 0)|
      ((s.errors&8) ? 8u : 0)|((s.errors&16) ? 16u : 0);
  if(stat) {
    w32_put32(stat,0);w32_put32((uint8_t *)stat+4,s.rx_queued);w32_put32((uint8_t *)stat+8,s.tx_queued);
  }
  return 1;
}
BOOL W32API GetCommMask(HANDLE h,DWORD *mask) {
  return mask ? control(h,3,mask,4,0) : parameter();
}
BOOL W32API SetCommMask(HANDLE h,DWORD mask) {
  if(mask&~0x1fffu) return parameter();
  return control(h,4,&mask,4,0);
}
BOOL W32API GetCommModemStatus(HANDLE h,DWORD *status) {
  if(!status) return parameter();
  struct ciuki_com_status s={.version=1,.size=sizeof(s)};
  if(!control(h,COM_GET_STATUS,&s,sizeof(s),0)) return 0;
  *status=s.modem&0xf0u;return 1;
}
BOOL W32API EscapeCommFunction(HANDLE h,DWORD action) {
  struct ciuki_com_line l={.version=1,.size=sizeof(l)};DWORD outputs;
  if(action<1 || action>9 || action==7) return parameter();
  if(action==1 || action==2) {SetLastError(50);return 0;}
  if(!control(h,COM_GET_LINE,&l,sizeof(l),&outputs)) return 0;
  DWORD bit=action==3 || action==4 ? CIUKI_COM_RTS : action==5 || action==6 ? CIUKI_COM_DTR : CIUKI_COM_BREAK;
  struct ciuki_com_modem m={.version=1,.size=sizeof(m),.outputs=outputs};
  if(action==3 || action==5 || action==8) m.outputs|=bit;else m.outputs&=~bit;
  return control(h,COM_SET_MODEM,&m,sizeof(m),0);
}
BOOL W32API SetCommBreak(HANDLE h) {return EscapeCommFunction(h,8);}
BOOL W32API ClearCommBreak(HANDLE h) {return EscapeCommFunction(h,9);}
/* fx-gap61 G1: device control strings, COMMCONFIG and the SERIALUI provider
 * entry points, ported from Wine 10.0 dlls/kernel32/comm.c (COMM_Parse*,
 * COMM_BuildOldCommDCB, COMM_BuildNewCommDCB, BuildCommDCBAndTimeoutsW,
 * CommConfigDialogW, Get/SetDefaultCommConfigW; LGPL-2.1-or-later, Erik Bos,
 * Marcus Meissner) and dlls/kernelbase/file.c (GetCommConfig, SetCommConfig).
 * Where Wine records that Windows 9x differs from NT, the Windows 9x
 * behaviour is kept: an old-style string leaves the flow-control members
 * alone and "idsr=" sets fOutxDsrFlow. Microsoft Learn BuildCommDCB: "COMx[:]
 * [baud=b][parity=p][data=d][stop=s][to={on|off}][xon=..][odsr=..][octs=..]
 * [dtr=..][rts=..][idsr=..]" or the MODE form "96,n,8,1". */
#define DCB_OUTX_CTS 0x4u
#define DCB_OUTX_DSR 0x8u
#define DCB_DSR_SENSITIVITY 0x40u
#define DCB_OUTX 0x100u
#define DCB_INX 0x200u
struct k32_dcb_fields {
  DWORD baud, flags;
  uint8_t byte_size, parity, stop_bits;
};
static int comm_prefix(const WCHAR *p, const char *text) {
  for (; *text; text++, p++) {
    WCHAR c = *p >= 'A' && *p <= 'Z' ? (WCHAR)(*p + 32) : *p;
    if (c != (WCHAR)*text)
      return 0;
  }
  return 1;
}
static const WCHAR *comm_start(const WCHAR *p) {
  if (comm_prefix(p, "com")) {
    p += 3;
    /* Any port above 0, as Windows 9x accepts. */
    if (*p < '1' || *p > '9')
      return 0;
    while (*p >= '0' && *p <= '9')
      p++;
    if (*p != ':' && *p != ' ')
      return 0;
    while (*p == ' ')
      p++;
    if (*p == ':') {
      p++;
      while (*p == ' ')
        p++;
    }
  } else if (*p == ' ')
    return 0;
  return p;
}
static const WCHAR *comm_number(const WCHAR *p, DWORD *n) {
  if (*p < '0' || *p > '9')
    return 0;
  DWORD v = 0;
  while (*p >= '0' && *p <= '9')
    v = v * 10 + (DWORD)(*p++ - '0');
  *n = v;
  return p;
}
static const WCHAR *comm_parity(const WCHAR *p, uint8_t *parity) {
  switch (*p++ | 32) {
  case 'e': *parity = 2; break;
  case 'm': *parity = 3; break;
  case 'n': *parity = 0; break;
  case 'o': *parity = 1; break;
  case 's': *parity = 4; break;
  default: return 0;
  }
  return p;
}
static const WCHAR *comm_byte_size(const WCHAR *p, uint8_t *size) {
  DWORD v;
  if (!(p = comm_number(p, &v)) || v < 5 || v > 8)
    return 0;
  *size = (uint8_t)v;
  return p;
}
static const WCHAR *comm_stop_bits(const WCHAR *p, uint8_t *stop) {
  DWORD v;
  if (p[0] == '1' && p[1] == '.' && p[2] == '5') {
    *stop = 1; /* ONE5STOPBITS */
    return p + 3;
  }
  if (!(p = comm_number(p, &v)) || (v != 1 && v != 2))
    return 0;
  *stop = v == 1 ? 0 : 2;
  return p;
}
static const WCHAR *comm_on_off(const WCHAR *p, DWORD *value) {
  if (comm_prefix(p, "on")) {
    *value = 1;
    return p + 2;
  }
  if (comm_prefix(p, "off")) {
    *value = 0;
    return p + 3;
  }
  return 0;
}
static BOOL comm_old(const WCHAR *p, struct k32_dcb_fields *d) {
  if (!(p = comm_number(p, &d->baud)))
    return 0;
  switch (d->baud) {
  case 11: case 30: case 60: d->baud *= 10; break;
  case 12: case 24: case 48: case 96: d->baud *= 100; break;
  case 19: d->baud = 19200; break;
  }
  while (*p == ' ') p++;
  if (*p++ != ',') return 0;
  while (*p == ' ') p++;
  if (!(p = comm_parity(p, &d->parity))) return 0;
  while (*p == ' ') p++;
  if (*p++ != ',') return 0;
  while (*p == ' ') p++;
  if (!(p = comm_byte_size(p, &d->byte_size))) return 0;
  while (*p == ' ') p++;
  if (*p++ != ',') return 0;
  while (*p == ' ') p++;
  if (!(p = comm_stop_bits(p, &d->stop_bits))) return 0;
  WCHAR last = 0;
  while (*p == ' ') p++;
  if (*p == ',') {
    p++;
    while (*p == ' ') p++;
    if (*p) last = *p++;
    while (*p == ' ') p++;
  }
  /* Windows 9x validates the flow-control letter without setting members. */
  if (last && (last | 32) != 'x' && (last | 32) != 'p')
    return 0;
  return !*p;
}
static BOOL comm_new(const WCHAR *p, struct k32_dcb_fields *d, DWORD *timeouts) {
  DWORD v;
  int baud = 0, stop = 0;
  while (*p) {
    while (*p == ' ') p++;
    if (comm_prefix(p, "baud=")) {
      baud = 1;
      if (!(p = comm_number(p + 5, &d->baud))) return 0;
    } else if (comm_prefix(p, "parity=")) {
      if (!(p = comm_parity(p + 7, &d->parity))) return 0;
    } else if (comm_prefix(p, "data=")) {
      if (!(p = comm_byte_size(p + 5, &d->byte_size))) return 0;
    } else if (comm_prefix(p, "stop=")) {
      stop = 1;
      if (!(p = comm_stop_bits(p + 5, &d->stop_bits))) return 0;
    } else if (comm_prefix(p, "to=")) {
      if (!(p = comm_on_off(p + 3, &v))) return 0;
      for (unsigned i = 0; i < 4; i++) timeouts[i] = 0;
      timeouts[4] = v ? 60000 : 0;
    } else if (comm_prefix(p, "xon=")) {
      if (!(p = comm_on_off(p + 4, &v))) return 0;
      d->flags = (d->flags & ~(DCB_OUTX | DCB_INX)) | (v ? DCB_OUTX | DCB_INX : 0);
    } else if (comm_prefix(p, "odsr=")) {
      if (!(p = comm_on_off(p + 5, &v))) return 0;
      d->flags = (d->flags & ~DCB_OUTX_DSR) | (v ? DCB_OUTX_DSR : 0);
    } else if (comm_prefix(p, "octs=")) {
      if (!(p = comm_on_off(p + 5, &v))) return 0;
      d->flags = (d->flags & ~DCB_OUTX_CTS) | (v ? DCB_OUTX_CTS : 0);
    } else if (comm_prefix(p, "dtr=")) {
      if (!(p = comm_on_off(p + 4, &v))) return 0;
      d->flags = (d->flags & ~0x30u) | (v << 4);
    } else if (comm_prefix(p, "rts=")) {
      if (!(p = comm_on_off(p + 4, &v))) return 0;
      d->flags = (d->flags & ~0x3000u) | (v << 12);
    } else if (comm_prefix(p, "idsr=")) {
      if (!(p = comm_on_off(p + 5, &v))) return 0;
      /* Windows 9x sets fOutxDsrFlow (NT: fDsrSensitivity). */
      d->flags = (d->flags & ~DCB_OUTX_DSR) | (v ? DCB_OUTX_DSR : 0);
    } else
      return 0;
    if (*p && *p != ' ')
      return 0;
  }
  if (!stop)
    d->stop_bits = baud && d->baud == 110 ? 2 : 0;
  return 1;
}
BOOL W32API BuildCommDCBAndTimeoutsW(const WCHAR *device, void *dcb, void *timeouts) {
  if (!device || !dcb)
    return parameter();
  uint8_t *p = dcb;
  w32_put32(p, 28); /* DCBlength: Windows 9x sets it (Wine) */
  struct k32_dcb_fields d = {k32_u32(p + 4), k32_u32(p + 8), p[18], p[19], p[20]};
  DWORD t[5] = {0};
  if (timeouts)
    for (unsigned i = 0; i < 5; i++)
      t[i] = k32_u32((uint8_t *)timeouts + 4 * i);
  const WCHAR *rest = comm_start(device);
  int comma = 0;
  for (const WCHAR *q = rest; q && *q && !comma; q++)
    comma = *q == ',';
  if (!rest || !(comma ? comm_old(rest, &d) : comm_new(rest, &d, t)))
    return parameter();
  w32_put32(p + 4, d.baud);
  w32_put32(p + 8, d.flags);
  p[18] = d.byte_size;
  p[19] = d.parity;
  p[20] = d.stop_bits;
  if (timeouts)
    for (unsigned i = 0; i < 5; i++)
      w32_put32((uint8_t *)timeouts + 4 * i, t[i]);
  return 1;
}
BOOL W32API BuildCommDCBW(const WCHAR *device, void *dcb) {
  return BuildCommDCBAndTimeoutsW(device, dcb, 0);
}
static WCHAR *comm_wide(const char *text) {
  if (!text)
    return 0;
  int n = MultiByteToWideChar(0, 0, text, -1, 0, 0);
  WCHAR *w = n > 0 ? k32_alloc((DWORD)n * 2) : 0;
  if (w && !MultiByteToWideChar(0, 0, text, -1, w, n)) {
    k32_free(w, (DWORD)n * 2);
    w = 0;
  }
  return w;
}
static void comm_free(WCHAR *w) {
  if (w)
    k32_free(w, (k32_wlen(w) + 1) * 2);
}
BOOL W32API BuildCommDCBAndTimeoutsA(const char *device, void *dcb, void *timeouts) {
  if (!device)
    return parameter();
  WCHAR *w = comm_wide(device);
  if (!w) {
    SetLastError(8);
    return 0;
  }
  BOOL ok = BuildCommDCBAndTimeoutsW(w, dcb, timeouts);
  comm_free(w);
  return ok;
}
BOOL W32API BuildCommDCBA(const char *device, void *dcb) {
  return BuildCommDCBAndTimeoutsA(device, dcb, 0);
}
/* COMMCONFIG: dwSize, wVersion, wReserved, the 28-byte DCB, provider subtype
 * PST_RS232 (1), provider offset and size, one WCHAR of provider data. */
#define K32_COMMCONFIG 52u
BOOL W32API GetCommConfig(HANDLE h, void *config, DWORD *size) {
  if (!config || !size)
    return 0;
  if (*size < K32_COMMCONFIG) {
    *size = K32_COMMCONFIG;
    return 0;
  }
  *size = K32_COMMCONFIG;
  uint8_t *p = config;
  w32_put32(p, K32_COMMCONFIG);
  p[4] = 1;
  p[5] = p[6] = p[7] = 0;
  w32_put32(p + 8, 28);
  w32_put32(p + 36, 1);
  w32_put32(p + 40, 0);
  w32_put32(p + 44, 0);
  return GetCommState(h, p + 8);
}
BOOL W32API SetCommConfig(HANDLE h, void *config, DWORD size) {
  (void)size;
  if (!config)
    return parameter();
  return SetCommState(h, (uint8_t *)config + 8);
}
/* The port's configuration provider (Windows 98: SERIALUI.DLL, from the
 * port's PortSubClass/ConfigDialog class entry; Wine names it directly). */
extern HANDLE W32API LoadLibraryA(const char *);
extern BOOL W32API FreeLibrary(HANDLE);
extern void *W32API GetProcAddress(HANDLE, const char *);
typedef DWORD(W32API *k32_comm_dialog)(const WCHAR *, HANDLE, void *);
typedef DWORD(W32API *k32_comm_get_default)(const WCHAR *, void *, DWORD *);
typedef BOOL(W32API *k32_comm_set_default)(const WCHAR *, void *, DWORD);
static void *comm_provider(const char *entry, HANDLE *module) {
  *module = LoadLibraryA("serialui.dll");
  void *proc = *module ? GetProcAddress(*module, entry) : 0;
  if (*module && !proc) {
    FreeLibrary(*module);
    *module = 0;
  }
  return proc;
}
BOOL W32API CommConfigDialogW(const WCHAR *device, HANDLE window, void *config) {
  HANDLE module;
  k32_comm_dialog proc = (k32_comm_dialog)comm_provider("drvCommConfigDialogW", &module);
  DWORD e = proc ? proc(device, window, config) : 87;
  if (module)
    FreeLibrary(module);
  if (e)
    SetLastError(e);
  return !e;
}
BOOL W32API CommConfigDialogA(const char *device, HANDLE window, void *config) {
  WCHAR *w = comm_wide(device);
  BOOL ok = CommConfigDialogW(w, window, config);
  comm_free(w);
  return ok;
}
BOOL W32API GetDefaultCommConfigW(const WCHAR *device, void *config, DWORD *size) {
  HANDLE module;
  k32_comm_get_default proc =
      (k32_comm_get_default)comm_provider("drvGetDefaultCommConfigW", &module);
  DWORD e = proc ? proc(device, config, size) : 87;
  if (module)
    FreeLibrary(module);
  if (e)
    SetLastError(e);
  return !e;
}
BOOL W32API GetDefaultCommConfigA(const char *device, void *config, DWORD *size) {
  WCHAR *w = comm_wide(device);
  BOOL ok = GetDefaultCommConfigW(w, config, size);
  comm_free(w);
  return ok;
}
BOOL W32API SetDefaultCommConfigW(const WCHAR *device, void *config, DWORD size) {
  HANDLE module;
  k32_comm_set_default proc =
      (k32_comm_set_default)comm_provider("drvSetDefaultCommConfigW", &module);
  if (!proc)
    return 0;
  BOOL ok = proc(device, config, size);
  FreeLibrary(module);
  return ok;
}
BOOL W32API SetDefaultCommConfigA(const char *device, void *config, DWORD size) {
  WCHAR *w = comm_wide(device);
  BOOL ok = SetDefaultCommConfigW(w, config, size);
  comm_free(w);
  return ok;
}
/* fx-gap61 w32r2: PurgeComm, TransmitCommChar and WaitCommEvent. Wine 10.0
 * dlls/kernelbase/file.c maps them to IOCTL_SERIAL_PURGE,
 * IOCTL_SERIAL_IMMEDIATE_CHAR and IOCTL_SERIAL_WAIT_ON_MASK; here the same
 * requests are the COM driver operations COM_PURGE, COM_IMMEDIATE and
 * COM_WAIT_EVENT, which keep the serial.sys event history (SetCommMask
 * clears it and ends a pending wait with no events). Microsoft Learn:
 * PurgeComm ("PURGE_TXABORT ... Terminates all outstanding overlapped write
 * operations"), TransmitCommChar ("transmits a specified character ahead of
 * any pending data in the output buffer"), WaitCommEvent. */
#define K32_COMM_PENDING 0x103u
#define K32_COMM_STATUS_ERROR(e) (0xc0070000u | ((e) & 0xffffu))
extern BOOL W32API SetEvent(HANDLE);
extern BOOL W32API ResetEvent(HANDLE);
extern BOOL W32API CloseHandle(HANDLE);
extern HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *, DWORD, DWORD(W32API *)(void *), void *, DWORD, DWORD *);
extern DWORD W32API GetCurrentThreadId(void);
extern BOOL W32API DuplicateHandle(HANDLE, HANDLE, HANDLE, HANDLE *, DWORD, BOOL, DWORD);
extern DWORD W32API QueueUserAPC(void(W32API *)(uintptr_t), HANDLE, uintptr_t);
BOOL W32API PurgeComm(HANDLE h, DWORD flags) {
  if (flags & ~15u) return parameter();
  struct ciuki_com_purge q = {.version = CIUKI_COM_VERSION, .size = sizeof(q), .flags = flags};
  return control(h, COM_PURGE, &q, sizeof(q), 0);
}
BOOL W32API TransmitCommChar(HANDLE h, char c) {
  struct ciuki_com_immediate q = {.version = CIUKI_COM_VERSION, .size = sizeof(q), .character = (uint8_t)c};
  return control(h, COM_IMMEDIATE, &q, sizeof(q), 0);
}
/* One WaitCommEvent on a handle KERNEL32 did not open: bounded driver waits
 * of a second each that carry the mask epoch (a SetCommMask between them
 * still ends the call with no events). */
#define K32_COMM_SLICE_MS 1000u
static BOOL comm_wait(HANDLE h, int block, DWORD *events) {
  struct ciuki_com_event q = {.version = CIUKI_COM_VERSION, .size = sizeof(q),
                              .timeout_ms = block ? K32_COMM_SLICE_MS : 0};
  for (;;) {
    if (control(h, COM_WAIT_EVENT, &q, sizeof(q), 0)) {
      *events = q.events;
      return 1;
    }
    if (!block || (GetLastError() != 121 && GetLastError() != 1223)) return 0;   /* 121: this slice timed out */
    q.events = 0;
  }
}
/* fx-gap61 w32r3/w32r4: KERNEL32 tracks every COM port it opened by name
 * (`COMn`, `\\.\COMn`, confirmed by the kernel) with the
 * FILE_FLAG_OVERLAPPED flag of the open. ReadFile, WriteFile and
 * WaitCommEvent on such a handle are operations of this table:
 *
 * - The COMMTIMEOUTS rules (Microsoft Learn COMMTIMEOUTS; Allen Denver,
 *   "Serial Communications in Win32", MSDN 1995) are kept here as in Wine
 *   10.0 dlls/ntdll/unix/file.c get_io_timeouts and get_next_io_timeout: a
 *   total timeout from the constant plus multiplier x bytes, an interval
 *   timeout counted from the last byte once one arrived, MAXDWORD/0/0
 *   returns at once, and (Microsoft Learn remarks, where Wine 10.0 waits the
 *   constant for the whole buffer) MAXDWORD/MAXDWORD/constant returns as
 *   soon as one byte is there. A timeout completes the call successfully
 *   with the bytes moved so far (Denver: "There is no error code").
 * - The driver moves bytes in bounded COM_TRANSFER steps (at most
 *   K32_COMM_SLICE_MS of waiting and CIUKI_COM_QUEUE bytes each) that carry
 *   the PurgeComm abort epoch of the call's issue and the COM_CANCEL epoch.
 * - On a handle opened with FILE_FLAG_OVERLAPPED a call with an OVERLAPPED
 *   completes at once when it can (TRUE, event set) or returns
 *   ERROR_IO_PENDING; one worker thread per handle and direction completes
 *   the reads (writes) in issue order, one more thread a WaitCommEvent
 *   (KB Q125717: Windows 95 supports overlapped I/O on serial ports).
 *   Otherwise the call blocks, as Windows does, and the OVERLAPPED is ignored.
 * - PurgeComm aborts, CancelIo (calling thread) and CloseHandle (every
 *   operation; it waits until they ended before the handle goes) end
 *   operations with ERROR_OPERATION_ABORTED and the bytes moved so far.
 *
 * Bounds: K32_COMM_OVL_MAX handles, K32_COMM_OPS_MAX outstanding operations
 * per handle (ERROR_NOT_ENOUGH_MEMORY beyond), three worker threads per
 * handle. A handle duplicated or inherited is not tracked: it uses the
 * synchronous file service and blocking waits. */
#define K32_FILE_FLAG_OVERLAPPED 0x40000000u
#define K32_COMM_OVL_MAX 64u
#define K32_COMM_OPS_MAX 16u
#define K32_COMM_NONE 0xffffffffu
#define K32_COMM_CLOSE_WAIT_MS (3u * K32_COMM_SLICE_MS)
enum { COMM_READ, COMM_WRITE, COMM_EVENT };
struct comm_apc {
  void(W32API *routine)(DWORD, DWORD, OVERLAPPED *);
  HANDLE thread;
  DWORD error, bytes;
  OVERLAPPED *ov;
};
struct comm_op {
  HANDLE handle;
  int kind, async, queued, tried, finished;
  volatile uint32_t cancelled;
  uint32_t seq, thread, abort, cancel;
  uint8_t *data;
  DWORD bytes, done;
  DWORD *events;
  OVERLAPPED *ov;
  struct comm_apc *apc;
  DWORD timeouts[5];
  DWORD start, last, total, interval;
  int any;
};
struct comm_slot {
  HANDLE handle;
  uint8_t overlapped, worker[2];
  uint32_t seq;
  struct comm_op *ops[K32_COMM_OPS_MAX];
};
static struct comm_slot comm_slots[K32_COMM_OVL_MAX];
static volatile uint32_t comm_busy, comm_tracked;
/* comm_busy holds its owner's thread ID: k32_comm_thread_cleanup releases a
 * lock its stopped victim held (termination takes effect at the victim's next
 * user return, also after a preemption inside these short sections). */
static void comm_lock(void) {
  uint32_t self = GetCurrentThreadId(), expected = 0;
  while (!__atomic_compare_exchange_n(&comm_busy, &expected, self, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
    expected = 0;
    Sleep(0);
  }
}
static void comm_unlock(void) { __atomic_store_n(&comm_busy, 0, __ATOMIC_RELEASE); }
static int comm_device_name(const char *name) {
  if (!name) return 0;
  const char *leaf = name;
  for (const char *p = name; *p; p++) if (*p == '\\' || *p == '/') leaf = p + 1;
  if ((leaf[0] | 32) != 'c' || (leaf[1] | 32) != 'o' || (leaf[2] | 32) != 'm') return 0;
  const char *d = leaf + 3;
  if (*d < '0' || *d > '9') return 0;
  while (*d >= '0' && *d <= '9') d++;
  if (*d == ':') d++;
  return !*d;
}
static int comm_slot_busy(const struct comm_slot *s) {
  if (s->worker[0] || s->worker[1]) return 1;
  for (unsigned i = 0; i < K32_COMM_OPS_MAX; i++) if (s->ops[i]) return 1;
  return 0;
}
static struct comm_slot *comm_find_locked(HANDLE h) {
  if (!h) return 0;
  for (unsigned i = 0; i < K32_COMM_OVL_MAX; i++) if (comm_slots[i].handle == h) return &comm_slots[i];
  return 0;
}
/* 0 untracked, 1 tracked, 2 tracked and opened with FILE_FLAG_OVERLAPPED. */
static int comm_kind(HANDLE h) {
  if (!__atomic_load_n(&comm_tracked, __ATOMIC_ACQUIRE)) return 0;
  comm_lock();
  struct comm_slot *s = comm_find_locked(h);
  int kind = s ? 1 + s->overlapped : 0;
  comm_unlock();
  return kind;
}
void k32_comm_opened(const char *name, HANDLE h, DWORD flags) {
  if (!comm_device_name(name)) return;
  DWORD saved = GetLastError();
  struct ciuki_com_status probe = {.version = CIUKI_COM_VERSION, .size = sizeof(probe)};
  if (control(h, COM_GET_STATUS, &probe, sizeof(probe), 0)) {   /* the kernel says this is a COM port */
    comm_lock();
    struct comm_slot *s = comm_find_locked(h);
    for (unsigned i = 0; !s && i < K32_COMM_OVL_MAX; i++)
      if (!comm_slots[i].handle && !comm_slot_busy(&comm_slots[i])) {
        s = &comm_slots[i];
        s->handle = h;
        __atomic_add_fetch(&comm_tracked, 1, __ATOMIC_RELEASE);
      }
    if (s) s->overlapped = !!(flags & K32_FILE_FLAG_OVERLAPPED);
    comm_unlock();
  }
  SetLastError(saved);
}
static void comm_wake(HANDLE h) {
  DWORD saved = GetLastError();
  struct ciuki_com_purge q = {.version = CIUKI_COM_VERSION, .size = sizeof(q)};
  control(h, COM_CANCEL, &q, sizeof(q), 0);
  SetLastError(saved);
}
/* CloseHandle: every operation of the handle ends (ERROR_OPERATION_ABORTED)
 * and its worker leaves before the kernel handle closes, so no step can
 * reach a later handle with the same value. */
void k32_comm_forget(HANDLE h) {
  if (!__atomic_load_n(&comm_tracked, __ATOMIC_ACQUIRE)) return;
  comm_lock();
  struct comm_slot *s = comm_find_locked(h);
  int pending = 0;
  if (s) {
    for (unsigned i = 0; i < K32_COMM_OPS_MAX; i++)
      if (s->ops[i]) { s->ops[i]->cancelled = 1; pending = 1; }
    pending |= s->worker[0] | s->worker[1];
  }
  comm_unlock();
  if (!s) return;
  if (pending) {
    comm_wake(h);
    DWORD start = GetTickCount();
    for (;;) {
      comm_lock();
      int busy = comm_slot_busy(s);
      comm_unlock();
      if (!busy || GetTickCount() - start >= K32_COMM_CLOSE_WAIT_MS) break;
      Sleep(1);
    }
  }
  comm_lock();
  s->handle = 0;
  s->overlapped = 0;
  __atomic_sub_fetch(&comm_tracked, 1, __ATOMIC_RELEASE);
  comm_unlock();
}
/* Registers op on its handle; the first read or write of its direction
 * (no other asynchronous one outstanding) may move data at issue. */
static DWORD comm_register(struct comm_op *op, int *head, int *overlapped) {
  comm_lock();
  struct comm_slot *s = comm_find_locked(op->handle);
  DWORD e = s ? 8 : 6;
  if (s) {
    *overlapped = s->overlapped;
    *head = 1;
    for (unsigned i = 0; i < K32_COMM_OPS_MAX; i++) {
      struct comm_op *o = s->ops[i];
      if (!o || o->finished || o->kind != op->kind) continue;
      if (op->kind == COMM_EVENT) { e = 87; break; }   /* serial.sys: one wait */
      if (o->async) *head = 0;
    }
    for (unsigned i = 0; e == 8 && i < K32_COMM_OPS_MAX; i++)
      if (!s->ops[i]) { s->ops[i] = op; op->seq = ++s->seq; e = 0; }
  }
  comm_unlock();
  return e;
}
static void comm_unregister(struct comm_op *op) {
  comm_lock();
  struct comm_slot *s = comm_find_locked(op->handle);
  for (unsigned k = 0; !s && k < K32_COMM_OVL_MAX; k++)   /* a closing handle has handle 0 */
    for (unsigned i = 0; i < K32_COMM_OPS_MAX; i++) if (comm_slots[k].ops[i] == op) s = &comm_slots[k];
  for (unsigned i = 0; s && i < K32_COMM_OPS_MAX; i++) if (s->ops[i] == op) s->ops[i] = 0;
  comm_unlock();
}
/* Synchronous operations belong to the waiting caller, and an asynchronous
 * one to its issuer until comm_queue hands it to a worker (queued); then the
 * worker owns it until completion (the API requires live buffers). Remove
 * the stopped thread's records without reading data, events, OVERLAPPED or
 * outputs. An unqueued asynchronous record would otherwise keep its
 * direction's worker waiting for an issue that never ends. Its completion
 * routine record is released only when comm_finish has not started (it
 * marks the operation finished before handing the routine on). */
static void comm_apc_free(struct comm_apc *apc);
void k32_comm_thread_cleanup(DWORD tid) {
  uint32_t held = tid;
  if (tid && tid != GetCurrentThreadId())
    __atomic_compare_exchange_n(&comm_busy, &held, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
  comm_lock();
  for (unsigned k = 0; k < K32_COMM_OVL_MAX; k++)
    for (unsigned i = 0; i < K32_COMM_OPS_MAX; i++) {
      struct comm_op *op = comm_slots[k].ops[i];
      if (op && op->thread == tid && (!op->async || !op->queued)) {
        comm_slots[k].ops[i] = 0;
        if (!op->finished) comm_apc_free(op->apc);
        k32_free(op, sizeof(*op));
      }
    }
  comm_unlock();
}
static DWORD comm_sum(DWORD constant, DWORD multiplier, DWORD bytes) {
  uint64_t total = (uint64_t)constant + (multiplier == K32_COMM_NONE ? 0 : (uint64_t)multiplier * bytes);
  return total >= K32_COMM_NONE ? K32_COMM_NONE - 1 : (DWORD)total;
}
static void comm_timing(struct comm_op *op) {
  const DWORD *t = op->timeouts;
  op->total = op->interval = K32_COMM_NONE;
  op->any = 0;
  if (op->kind == COMM_READ) {
    if (t[0] == K32_COMM_NONE && !t[1] && !t[2]) op->total = 0;
    else if (t[0] == K32_COMM_NONE && t[1] == K32_COMM_NONE && t[2] && t[2] != K32_COMM_NONE) {
      op->any = 1;
      op->total = t[2];
    } else {
      if (t[0]) op->interval = t[0];
      if (t[1] || t[2]) op->total = comm_sum(t[2], t[1], op->bytes);
    }
  } else if (t[3] || t[4])
    op->total = comm_sum(t[4], t[3], op->bytes);
}
static void comm_clock(struct comm_op *op) { op->start = op->last = GetTickCount(); }
static DWORD comm_next(const struct comm_op *op) {
  DWORD now = GetTickCount(), next = K32_COMM_NONE;
  if (op->total != K32_COMM_NONE) next = now - op->start >= op->total ? 0 : op->total - (now - op->start);
  if (op->done && op->interval != K32_COMM_NONE) {
    DWORD i = now - op->last >= op->interval ? 0 : op->interval - (now - op->last);
    if (i < next) next = i;
  }
  return next;
}
/* One COM_TRANSFER; epochs 0 captures them (the issue of the call). */
static BOOL comm_step(struct comm_op *op, DWORD bytes, DWORD timeout, int epochs) {
  struct ciuki_com_transfer t = {.version = CIUKI_COM_VERSION, .size = sizeof(t),
      .flags = (op->kind == COMM_WRITE ? CIUKI_COM_TRANSFER_WRITE : 0) | (epochs ? CIUKI_COM_TRANSFER_EPOCHS : 0),
      .buffer = K32_PTR(op->data + op->done), .bytes = bytes, .timeout_ms = timeout,
      .abort = op->abort, .cancel = op->cancel};
  BOOL ok = control(op->handle, COM_TRANSFER, &t, sizeof(t), 0);
  if (!epochs) op->abort = t.abort;
  if (ok || GetLastError() == 1223) op->cancel = t.cancel;   /* a cancel for other operations moves it */
  if (ok) {
    op->done += t.result;
    if (t.result) op->last = GetTickCount();
  }
  return ok;
}
/* The rest of one read or write; 0 or the Win32 error. */
static DWORD comm_run(struct comm_op *op) {
  for (;;) {
    if (op->cancelled) return 995;
    if (op->done == op->bytes) return 0;
    DWORD next = comm_next(op);
    if (op->tried && !next) return 0;                 /* timed out: success with the bytes so far */
    DWORD before = op->done;
    op->tried = 1;
    if (!comm_step(op, op->bytes - op->done, next > K32_COMM_SLICE_MS ? K32_COMM_SLICE_MS : next, 1)) {
      DWORD e = GetLastError();
      if (e == 1223 && !op->cancelled) continue;
      return e == 1223 || e == 6 ? 995 : e;           /* ERROR_OPERATION_ABORTED */
    }
    if (op->done != before && op->kind == COMM_READ && op->any) return 0;
  }
}
/* One WaitCommEvent in bounded driver waits; 0 or the Win32 error. */
static DWORD comm_event_run(struct comm_op *op) {
  struct ciuki_com_event q = {.version = CIUKI_COM_VERSION, .size = sizeof(q), .timeout_ms = K32_COMM_SLICE_MS};
  for (;;) {
    if (op->cancelled) return 995;
    if (control(op->handle, COM_WAIT_EVENT, &q, sizeof(q), 0)) {
      op->done = q.events;
      return 0;
    }
    DWORD e = GetLastError();
    if (e != 121 && e != 1223) return e == 6 ? 995 : e;   /* the handle closed: ERROR_OPERATION_ABORTED */
    q.events = 0;
  }
}
static void W32API comm_apc_call(uintptr_t arg) {
  struct comm_apc a = *(struct comm_apc *)arg;
  k32_free((void *)arg, sizeof(a));
  a.routine(a.error, a.bytes, a.ov);
}
static void comm_apc_free(struct comm_apc *apc) {
  if (!apc) return;
  if (apc->thread) CloseHandle(apc->thread);
  k32_free(apc, sizeof(*apc));
}
/* Completes an asynchronous operation: Internal/InternalHigh, then the
 * event (not for ReadFileEx/WriteFileEx, which ignore hEvent) or the
 * completion routine queued to the issuing thread. */
static void comm_finish(struct comm_op *op, DWORD e) {
  OVERLAPPED *ov = op->ov;
  comm_lock();
  op->finished = 1;   /* a call issued once the status is visible no longer waits behind it */
  comm_unlock();
  HANDLE event = op->apc ? 0 : (HANDLE)((uintptr_t)ov->event & ~(uintptr_t)1);
  if (op->kind == COMM_EVENT) {
    if (!e) *op->events = op->done;                    /* lpEvtMask is written on completion */
    ov->internal_high = e ? 0 : sizeof(DWORD);
  } else
    ov->internal_high = op->done;
  __atomic_store_n(&ov->internal, e ? K32_COMM_STATUS_ERROR(e) : 0u, __ATOMIC_RELEASE);
  if (event) SetEvent(event);
  struct comm_apc *apc = op->apc;
  if (apc) {
    HANDLE thread = apc->thread;
    apc->error = e;
    apc->bytes = op->kind == COMM_EVENT ? 0 : op->done;
    apc->ov = ov;
    if (QueueUserAPC(comm_apc_call, thread, (uintptr_t)apc)) CloseHandle(thread);
    else comm_apc_free(apc);
  }
  comm_unregister(op);
  k32_free(op, sizeof(*op));
}
static DWORD W32API comm_io_worker(void *arg) {
  unsigned index = (unsigned)((uintptr_t)arg >> 1), kind = (unsigned)((uintptr_t)arg & 1);
  struct comm_slot *s = &comm_slots[index];
  for (;;) {
    comm_lock();
    struct comm_op *op = 0;
    for (unsigned i = 0; i < K32_COMM_OPS_MAX; i++) {
      struct comm_op *o = s->ops[i];
      if (o && o->async && !o->finished && o->kind == (int)kind && (!op || o->seq < op->seq)) op = o;
    }
    if (!op) {
      s->worker[kind] = 0;
      comm_unlock();
      return 0;
    }
    int queued = op->queued;
    comm_unlock();
    if (!queued) { Sleep(1); continue; }   /* the oldest call is still being issued */
    if (!op->tried) comm_clock(op);         /* serial.sys starts the timeouts with the request */
    comm_finish(op, comm_run(op));
  }
}
static DWORD W32API comm_event_worker(void *p) {
  struct comm_op *op = p;
  comm_finish(op, comm_event_run(op));
  return 0;
}
/* Hands a pending operation to its worker; FALSE when no thread could start. */
static BOOL comm_queue(struct comm_op *op) {
  comm_lock();
  struct comm_slot *s = comm_find_locked(op->handle);
  int start = 0;
  unsigned index = s ? (unsigned)(s - comm_slots) : 0;
  op->queued = 1;
  if (s && op->kind != COMM_EVENT && !s->worker[op->kind]) s->worker[op->kind] = start = 1;
  comm_unlock();
  if (!s) return 0;
  if (op->kind != COMM_EVENT && !start) return 1;
  DWORD tid;
  HANDLE thread = op->kind == COMM_EVENT ? CreateThread(0, 0, comm_event_worker, op, 0, &tid)
      : CreateThread(0, 0, comm_io_worker, (void *)(uintptr_t)(index * 2u + (unsigned)op->kind), 0, &tid);
  if (thread) { CloseHandle(thread); return 1; }
  if (op->kind != COMM_EVENT) {
    /* Calls queued behind this one meanwhile moved nothing (only the first
     * of a direction moves data at issue): they fail too instead of
     * waiting for a worker that does not exist. */
    struct comm_op *behind[K32_COMM_OPS_MAX];
    unsigned n = 0;
    comm_lock();
    s->worker[op->kind] = 0;
    op->queued = 0;
    for (unsigned i = 0; i < K32_COMM_OPS_MAX; i++) {
      struct comm_op *o = s->ops[i];
      if (o && o != op && o->async && o->queued && !o->finished && o->kind == op->kind) { o->finished = 1; behind[n++] = o; }
    }
    comm_unlock();
    for (unsigned i = 0; i < n; i++) comm_finish(behind[i], 8);
  }
  return 0;
}
static BOOL comm_fail(struct comm_op *op, int allocated, DWORD e) {
  comm_unregister(op);
  if (allocated) k32_free(op, sizeof(*op));
  SetLastError(e);
  return 0;
}
/* ReadFile/WriteFile (apc 0) and ReadFileEx/WriteFileEx (apc set) on a tracked COM handle. */
static BOOL comm_rw(HANDLE h, void *data, DWORD n, DWORD *done, OVERLAPPED *ov, int write, struct comm_apc *apc) {
  if (done) *done = 0;
  if ((!data && n) || (!done && !ov)) return parameter();
  DWORD timeouts[5];
  if (!control(h, 1, timeouts, sizeof(timeouts), 0)) return 0;   /* GetCommTimeouts */
  struct comm_op *op = k32_alloc(sizeof(*op));
  int head = 1, overlapped = 0, async = ov && comm_kind(h) == 2;
  if (!op) { SetLastError(8); return 0; }
  w32_fill(op, 0, sizeof(*op));
  op->handle = h;
  op->kind = write ? COMM_WRITE : COMM_READ;
  op->thread = GetCurrentThreadId();
  op->async = async;   /* before registering: the head rule counts asynchronous operations */
  DWORD e = comm_register(op, &head, &overlapped);
  if (e) return comm_fail(op, 1, e);
  op->data = data;
  op->bytes = n;
  op->ov = async ? ov : 0;
  op->apc = async ? apc : 0;
  w32_copy(op->timeouts, timeouts, sizeof(timeouts));
  comm_timing(op);
  if (async) {
    ov->internal = K32_COMM_PENDING;
    ov->internal_high = 0;
    HANDLE event = (HANDLE)((uintptr_t)ov->event & ~(uintptr_t)1);
    if (event && !apc) ResetEvent(event);   /* the system resets hEvent when the operation begins */
  }
  /* The issue: the oldest operation of its direction moves what it can at
   * once; a later one only takes the abort epoch. */
  comm_clock(op);
  if (!comm_step(op, head && n ? n : 0, 0, 0)) {
    e = GetLastError();
    if (async) ov->internal = K32_COMM_STATUS_ERROR(e);
    return comm_fail(op, 1, e);
  }
  op->tried = head;
  if (head && (op->done == n || (op->any && op->done) || !comm_next(op))) {
    if (done) *done = op->done;
    if (async) comm_finish(op, 0);
    else { comm_unregister(op); k32_free(op, sizeof(*op)); }
    return 1;
  }
  if (!async) {
    e = comm_run(op);
    if (done) *done = op->done;
    comm_unregister(op);
    k32_free(op, sizeof(*op));
    if (e) { SetLastError(e); return 0; }
    return 1;
  }
  if (!comm_queue(op)) {
    /* No worker: what the issue moved is reported, nothing is lost. */
    if (op->done) {
      if (done) *done = op->done;
      comm_finish(op, 0);
      return 1;
    }
    ov->internal = K32_COMM_STATUS_ERROR(8);
    return comm_fail(op, 1, 8);
  }
  SetLastError(997);   /* ERROR_IO_PENDING */
  return 0;
}
/* files.c ReadFile/WriteFile: 0 when h is no COM handle KERNEL32 opened. */
int k32_comm_io(HANDLE h, void *data, DWORD n, DWORD *done, OVERLAPPED *ov, int write, BOOL *ok) {
  if (!comm_kind(h)) return 0;
  *ok = comm_rw(h, data, n, done, ov, write, 0);
  return 1;
}
/* apc.c ReadFileEx/WriteFileEx on a COM handle opened with
 * FILE_FLAG_OVERLAPPED. The Platform SDK (January 1999) restricts only
 * Windows 95 ("neither ReadFileEx nor WriteFileEx can be used by the comm
 * ports"); Windows 98 and NT accept a communications resource. The
 * completion routine is queued to the issuing thread, also when the
 * operation completes at once; hEvent is not used. */
int k32_comm_io_ex(HANDLE h, void *data, DWORD n, OVERLAPPED *ov,
                   void(W32API *routine)(DWORD, DWORD, OVERLAPPED *), int write, BOOL *ok) {
  if (comm_kind(h) != 2) return 0;
  if (!ov || !routine) { *ok = parameter(); return 1; }
  struct comm_apc *apc = k32_alloc(sizeof(*apc));
  if (!apc) { SetLastError(8); *ok = 0; return 1; }
  w32_fill(apc, 0, sizeof(*apc));
  apc->routine = routine;
  if (!DuplicateHandle((HANDLE)(intptr_t)-1, (HANDLE)(intptr_t)-2, (HANDLE)(intptr_t)-1, &apc->thread, 0, 0, 2)) {
    apc->thread = 0;
    comm_apc_free(apc);
    *ok = 0;
    return 1;
  }
  if (comm_rw(h, data, n, 0, ov, write, apc)) { *ok = 1; return 1; }   /* completed: routine queued */
  if (GetLastError() == 997) { SetLastError(0); *ok = 1; return 1; }   /* pending: queued on completion */
  DWORD e = GetLastError();
  comm_apc_free(apc);
  SetLastError(e);
  *ok = 0;
  return 1;
}
/* CancelIo (calling thread's operations) and CancelIoEx (any thread, or one
 * OVERLAPPED): ERROR_OPERATION_ABORTED. A handle opened without
 * FILE_FLAG_OVERLAPPED has nothing to cancel (Platform SDK CancelIo). */
int k32_comm_cancel(HANDLE h, OVERLAPPED *ov, int any_thread, BOOL *ok) {
  if (!comm_kind(h)) return 0;
  DWORD me = GetCurrentThreadId();
  int found = 0;
  comm_lock();
  struct comm_slot *s = comm_find_locked(h);
  for (unsigned i = 0; s && i < K32_COMM_OPS_MAX; i++) {
    struct comm_op *o = s->ops[i];
    if (o && o->async && (any_thread || o->thread == me) && (!ov || o->ov == ov)) { o->cancelled = 1; found = 1; }
  }
  comm_unlock();
  if (found) comm_wake(h);
  *ok = found || !any_thread;
  if (!*ok) SetLastError(1168);   /* ERROR_NOT_FOUND */
  return 1;
}
/* Without an OVERLAPPED (or on a handle opened without the flag) the call
 * returns when an event occurs. With one, a recorded event completes it at
 * once; otherwise a worker thread waits and completes the OVERLAPPED
 * (ERROR_IO_PENDING). One WaitCommEvent per handle may be outstanding
 * (serial.sys SerialStartMask: a second fails with ERROR_INVALID_PARAMETER). */
BOOL W32API WaitCommEvent(HANDLE h, DWORD *events, OVERLAPPED *ov) {
  if (!events) return parameter();
  if (!comm_kind(h)) return comm_wait(h, 1, events);
  struct comm_op *op = k32_alloc(sizeof(*op));
  if (!op) { SetLastError(8); return 0; }
  w32_fill(op, 0, sizeof(*op));
  op->handle = h;
  op->kind = COMM_EVENT;
  op->events = events;
  op->thread = GetCurrentThreadId();
  int head, overlapped;
  DWORD e = comm_register(op, &head, &overlapped);
  if (e) return comm_fail(op, 1, e);
  if (!ov || !overlapped) {
    e = comm_event_run(op);
    if (!e) *events = op->done;
    comm_fail(op, 1, e);
    return !e;
  }
  op->async = 1;
  op->ov = ov;
  DWORD got = 0;
  if (comm_wait(h, 0, &got)) {
    op->done = got;
    comm_finish(op, 0);
    return 1;
  }
  if (GetLastError() != 33) return comm_fail(op, 1, GetLastError());   /* -EAGAIN: nothing recorded yet */
  ov->internal = K32_COMM_PENDING;
  ov->internal_high = 0;
  HANDLE event = (HANDLE)((uintptr_t)ov->event & ~(uintptr_t)1);
  if (event) ResetEvent(event);
  if (!comm_queue(op)) return comm_fail(op, 1, 8);
  SetLastError(997);   /* ERROR_IO_PENDING */
  return 0;
}
