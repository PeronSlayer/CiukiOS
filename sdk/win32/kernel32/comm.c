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
BOOL W32API SetCommTimeouts(HANDLE h,const void *timeouts) {
  if(!timeouts) return parameter();
  const uint8_t *p=timeouts;
  DWORD interval=k32_u32(p),read=k32_u32(p+8),write=k32_u32(p+16);
  if(interval==~0u && k32_u32(p+4)==~0u && read==~0u) return parameter();
  if(k32_u32(p+4) || k32_u32(p+12) || (interval && interval!=UINT32_MAX) ||
      (!interval && !read) || read>60000 || write>60000) {SetLastError(50);return 0;}
  struct ciuki_com_line l={.version=1,.size=sizeof(l)};
  if(!control(h,COM_GET_LINE,&l,sizeof(l),0)) return 0;
  l.read_timeout_ms=interval==~0u && !read ? 0 : read;
  l.write_timeout_ms=write;
  if(!control(h,COM_SET_LINE,&l,sizeof(l),0)) return 0;
  return control(h,2,(void *)timeouts,20,0);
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
BOOL W32API PurgeComm(HANDLE h, DWORD flags) {
  if (flags & ~15u) return parameter();
  struct ciuki_com_purge q = {.version = CIUKI_COM_VERSION, .size = sizeof(q), .flags = flags};
  return control(h, COM_PURGE, &q, sizeof(q), 0);
}
BOOL W32API TransmitCommChar(HANDLE h, char c) {
  struct ciuki_com_immediate q = {.version = CIUKI_COM_VERSION, .size = sizeof(q), .character = (uint8_t)c};
  return control(h, COM_IMMEDIATE, &q, sizeof(q), 0);
}
/* One WaitCommEvent as bounded driver waits of a second each that carry the
 * mask epoch (a SetCommMask between them still ends the call with no
 * events). A handle closed meanwhile fails the next wait, so a pending
 * overlapped wait ends within a second, as Windows ends I/O on a closed
 * handle (ERROR_OPERATION_ABORTED), and the port lease is released. */
#define K32_COMM_SLICE_MS 1000u
static BOOL comm_wait(HANDLE h, int block, DWORD *events) {
  struct ciuki_com_event q = {.version = CIUKI_COM_VERSION, .size = sizeof(q),
                              .timeout_ms = block ? K32_COMM_SLICE_MS : 0};
  for (;;) {
    if (control(h, COM_WAIT_EVENT, &q, sizeof(q), 0)) {
      *events = q.events;
      return 1;
    }
    if (!block || GetLastError() != 121) return 0;   /* 121: this slice timed out */
    q.events = 0;
  }
}
struct comm_wait_job { HANDLE handle; DWORD *events; OVERLAPPED *ov; };
static void comm_complete(OVERLAPPED *ov, BOOL ok, DWORD error) {
  HANDLE event = (HANDLE)((uintptr_t)ov->event & ~(uintptr_t)1);
  ov->internal_high = ok ? sizeof(DWORD) : 0;
  __atomic_store_n(&ov->internal, ok ? 0u : K32_COMM_STATUS_ERROR(error), __ATOMIC_RELEASE);
  if (event) SetEvent(event);
}
static DWORD W32API comm_wait_worker(void *p) {
  struct comm_wait_job j = *(struct comm_wait_job *)p;
  k32_free(p, sizeof(j));
  DWORD events = 0;
  BOOL ok = comm_wait(j.handle, 1, &events);
  DWORD error = ok ? 0 : GetLastError();
  if (error == 6) error = 995;   /* the handle was closed: ERROR_OPERATION_ABORTED */
  if (ok) *j.events = events;   /* lpEvtMask is written when the operation completes */
  comm_complete(j.ov, ok, error);
  return 0;
}
/* fx-gap61 w32r3: only a handle opened with FILE_FLAG_OVERLAPPED runs
 * WaitCommEvent asynchronously; on any other handle lpOverlapped is ignored
 * and the call blocks until an event occurs (Microsoft Learn WaitCommEvent
 * and "Synchronous and Asynchronous I/O"). CreateFile reports every
 * overlapped open of a COM port here; CloseHandle forgets it. A duplicate
 * made by DuplicateHandle or inherited by a child is not tracked and
 * therefore waits synchronously. */
#define K32_FILE_FLAG_OVERLAPPED 0x40000000u
#define K32_COMM_OVL_MAX 64u
static HANDLE comm_ovl[K32_COMM_OVL_MAX];
static volatile uint32_t comm_ovl_busy;
static void comm_ovl_lock(void) { while (__atomic_exchange_n(&comm_ovl_busy, 1, __ATOMIC_ACQUIRE)) {} }
static void comm_ovl_unlock(void) { __atomic_store_n(&comm_ovl_busy, 0, __ATOMIC_RELEASE); }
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
void k32_comm_opened(const char *name, HANDLE h, DWORD flags) {
  if (!(flags & K32_FILE_FLAG_OVERLAPPED) || !comm_device_name(name)) return;
  DWORD saved = GetLastError();
  struct ciuki_com_status probe = {.version = CIUKI_COM_VERSION, .size = sizeof(probe)};
  if (control(h, COM_GET_STATUS, &probe, sizeof(probe), 0)) {   /* the kernel says this is a COM port */
    comm_ovl_lock();
    for (unsigned i = 0; i < K32_COMM_OVL_MAX; i++)
      if (comm_ovl[i] == h) break;
      else if (!comm_ovl[i]) { comm_ovl[i] = h; break; }
    comm_ovl_unlock();
  }
  SetLastError(saved);
}
void k32_comm_forget(HANDLE h) {
  comm_ovl_lock();
  for (unsigned i = 0; i < K32_COMM_OVL_MAX; i++) if (comm_ovl[i] == h) comm_ovl[i] = 0;
  comm_ovl_unlock();
}
static int comm_overlapped(HANDLE h) {
  int found = 0;
  comm_ovl_lock();
  for (unsigned i = 0; i < K32_COMM_OVL_MAX; i++) if (comm_ovl[i] == h) found = 1;
  comm_ovl_unlock();
  return found;
}
/* Without an OVERLAPPED the call returns when an event occurs. With one, a
 * recorded event completes it at once; otherwise a worker thread waits and
 * completes the OVERLAPPED (ERROR_IO_PENDING), as for overlapped pipe I/O. */
BOOL W32API WaitCommEvent(HANDLE h, DWORD *events, OVERLAPPED *ov) {
  if (!events) return parameter();
  if (!ov || !comm_overlapped(h)) return comm_wait(h, 1, events);
  HANDLE event = (HANDLE)((uintptr_t)ov->event & ~(uintptr_t)1);
  DWORD got = 0;
  if (comm_wait(h, 0, &got)) {
    *events = got;
    comm_complete(ov, 1, 0);
    return 1;
  }
  if (GetLastError() != 33) return 0;   /* -EAGAIN: nothing recorded yet */
  ov->internal = K32_COMM_PENDING;
  ov->internal_high = 0;
  if (event) ResetEvent(event);
  struct comm_wait_job *j = k32_alloc(sizeof(*j));
  if (!j) { SetLastError(8); return 0; }
  *j = (struct comm_wait_job){h, events, ov};
  DWORD tid;
  HANDLE thread = CreateThread(0, 0, comm_wait_worker, j, 0, &tid);
  if (!thread) { k32_free(j, sizeof(*j)); SetLastError(8); return 0; }
  CloseHandle(thread);
  SetLastError(997);   /* ERROR_IO_PENDING */
  return 0;
}
