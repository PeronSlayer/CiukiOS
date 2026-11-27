/* Native transport fixture; compile the real facade without pointer narrowing.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L   /* clock_gettime, nanosleep (fx-gap61 w32r4) */
#include <w32/kernel32.h>
#include <assert.h>
#include <stdio.h>
#include <pthread.h>
static const void *pointers[1024];static unsigned np;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static DWORD pointer(const void *p) {pthread_mutex_lock(&lock);assert(np<1023);pointers[++np]=p;DWORD n=np;pthread_mutex_unlock(&lock);return n;}
#undef K32_PTR
#define K32_PTR(p) pointer(p)
#include "../../../../sdk/win32/kernel32/comm.c"
static DWORD error,outputs=3,mask,timeout[5];
static struct ciuki_com_chars chars={.version=1,.size=24,.event_char=0,.xon_char=17,.xoff_char=19};
static struct ciuki_com_line line={.version=1,.size=40,.baud=9600,.data_bits=8,.stop_bits=1};
static int fail;
void W32API SetLastError(DWORD e) {error=e;}
DWORD W32API GetLastError(void) {return error;}
/* fx-gap61 w32r2: the driver side of PurgeComm, TransmitCommChar and
 * WaitCommEvent (COM_WAIT_EVENT blocks until the test posts events). */
static pthread_cond_t posted=PTHREAD_COND_INITIALIZER;
static uint32_t purge_seen,immediate_char,pending_events,wait_error;
static int immediate_pending,waiting,slice_timeouts;
static uint32_t epoch_seen;
static int wait_event(struct ciuki_com_event *e) {
  pthread_mutex_lock(&lock);
  if(e->timeout_ms==1000) {   /* KERNEL32 waits in one-second slices */
    if(slice_timeouts) {      /* this slice times out and returns its epoch */
      slice_timeouts--;e->epoch=42;error=121;pthread_mutex_unlock(&lock);return 0;
    }
    epoch_seen=e->epoch;
    waiting=1;pthread_cond_broadcast(&posted);
    while(!pending_events && !wait_error) pthread_cond_wait(&posted,&lock);
    waiting=0;
  } else assert(!e->timeout_ms);
  int ok=pending_events!=0;
  if(ok) {e->events=pending_events;pending_events=0;}
  else if(wait_error) {error=wait_error;wait_error=0;}
  else error=33;   /* -EAGAIN: nothing recorded */
  pthread_mutex_unlock(&lock);
  return ok;
}
int k32_file(struct ciuki_w32_file_args *a) {
  assert(a->action==W32_F_COMM);assert(pointers[a->handle]==(void *)0x1234);
  if(fail) {error=170;return 0;}
  void *p=(void *)pointers[a->buffer];
  if(a->flags==COM_PURGE) {
    struct ciuki_com_purge *q=p;assert(a->bytes==16 && q->version==1 && q->size==16 && !q->reserved);
    purge_seen=q->flags;a->high=outputs;return 1;
  }
  if(a->flags==COM_IMMEDIATE) {
    struct ciuki_com_immediate *q=p;assert(a->bytes==16 && q->size==16 && q->character<256);
    if(immediate_pending) {error=170;return 0;}
    immediate_pending=1;immediate_char=q->character;a->high=outputs;return 1;
  }
  if(a->flags==COM_GET_CHARS || a->flags==COM_SET_CHARS) {
    struct ciuki_com_chars *q=p;assert(a->bytes==24 && q->version==1 && q->size==24 && !q->reserved);
    if(a->flags==COM_GET_CHARS) *q=chars;else chars=*q;
    a->high=outputs;return 1;
  }
  if(a->flags==COM_WAIT_EVENT) {
    struct ciuki_com_event *q=p;assert(a->bytes==24 && q->size==24 && !q->mask);
    if(!wait_event(q)) return 0;
    a->high=outputs;return 1;
  }
  switch(a->flags) {
  case COM_GET_LINE:assert(a->bytes==40);w32_copy(p,&line,40);break;
  case COM_SET_LINE:assert(a->bytes==40);w32_copy(&line,p,40);break;
  case COM_SET_MODEM:outputs=((struct ciuki_com_modem *)p)->outputs;break;
  case COM_GET_STATUS: case COM_CLEAR_ERRORS: {
    struct ciuki_com_status *s=p;assert(a->bytes==sizeof(*s));
    s->rx_queued=7;s->tx_queued=9;s->errors=14;s->modem=0xb0;break;
  }
  case 1:w32_copy(p,timeout,20);break;
  case 2:w32_copy(timeout,p,20);break;
  case 3:w32_put32(p,mask);break;
  case 4:mask=w32_u32(p);break;
  case 5:assert(!a->bytes);break;
  default:assert(0);
  }
  a->high=outputs;return 1;
}
/* fx-gap61 G1: the SERIALUI provider and the kernel32 helpers the device
 * control string paths use; ASCII conversion is enough for these strings. */
#include <stdlib.h>
#include <string.h>
static int serialui_present;
static unsigned provider_calls, libraries_open;
static DWORD W32API fake_dialog(const WCHAR *device, HANDLE window, void *config) {
  (void)window; (void)config; provider_calls++;
  return device && device[0] == 'C' ? 0 : 1168;
}
static DWORD W32API fake_get_default(const WCHAR *device, void *config, DWORD *size) {
  provider_calls++;
  if (!device || !size) return 87;
  if (*size < 52) { *size = 52; return 122; }
  w32_put32(config, 52); *size = 52; return 0;
}
static BOOL W32API fake_set_default(const WCHAR *device, void *config, DWORD size) {
  provider_calls++; return device && config && size >= 52;
}
HANDLE W32API LoadLibraryA(const char *name) {
  if (!serialui_present || strcmp(name, "serialui.dll")) { error = 126; return 0; }
  libraries_open++; return (HANDLE)0x5000;
}
BOOL W32API FreeLibrary(HANDLE h) { assert(h == (HANDLE)0x5000 && libraries_open); libraries_open--; return 1; }
void *W32API GetProcAddress(HANDLE h, const char *name) {
  assert(h == (HANDLE)0x5000);
  if (!strcmp(name, "drvCommConfigDialogW")) return (void *)fake_dialog;
  if (!strcmp(name, "drvGetDefaultCommConfigW")) return (void *)fake_get_default;
  if (!strcmp(name, "drvSetDefaultCommConfigW")) return (void *)fake_set_default;
  return 0;
}
int W32API MultiByteToWideChar(DWORD cp, DWORD flags, const char *s, int n, WCHAR *out, int cap) {
  (void)cp; (void)flags;
  int len = n < 0 ? (int)strlen(s) + 1 : n;
  if (!cap) return len;
  for (int i = 0; i < len && i < cap; i++) out[i] = (uint8_t)s[i];
  return len <= cap ? len : 0;
}
static long live_blocks;
void *k32_alloc(DWORD n) { live_blocks++; return calloc(1, n ? n : 1); }
void k32_free(void *p, DWORD n) { (void)n; if (p) live_blocks--; free(p); }
DWORD k32_wlen(const WCHAR *s) { DWORD n = 0; while (s[n]) n++; return n; }
static WCHAR *wide(const char *s) {
  static WCHAR buffer[128]; unsigned i = 0;
  for (; s[i] && i < 127; i++) buffer[i] = (uint8_t)s[i];
  buffer[i] = 0; return buffer;
}
static void build_tests(void) {
  uint8_t d[28];
  memset(d, 0xa5, sizeof(d));
  /* MODE form: baud abbreviations, parity, size, stop; Windows 9x leaves the
   * flow-control members alone (Wine COMM_BuildOldCommDCB). */
  assert(BuildCommDCBA("COM1:96,e,7,2", d) && w32_u32(d) == 28 && w32_u32(d + 4) == 9600 &&
         d[18] == 7 && d[19] == 2 && d[20] == 2 && w32_u32(d + 8) == 0xa5a5a5a5u);
  assert(BuildCommDCBA("19,n,8,1,x", d) && w32_u32(d + 4) == 19200 && d[19] == 0 && d[20] == 0 &&
         w32_u32(d + 8) == 0xa5a5a5a5u);
  assert(BuildCommDCBA("COM12 : 11 , m , 5 , 1.5", d) && w32_u32(d + 4) == 110 && d[19] == 3 &&
         d[18] == 5 && d[20] == 1);
  /* Keyword form; 110 baud without stop= gets two stop bits. */
  memset(d, 0, sizeof(d));
  assert(BuildCommDCBW(wide("baud=110 parity=o data=6"), d) && w32_u32(d + 4) == 110 &&
         d[19] == 1 && d[18] == 6 && d[20] == 2);
  assert(BuildCommDCBW(wide("COM2: baud=19200 parity=S data=8 stop=1 xon=on odsr=off octs=on "
                            "dtr=on rts=off idsr=on"), d));
  assert(w32_u32(d + 4) == 19200 && d[19] == 4 && d[20] == 0 &&
         w32_u32(d + 8) == (DCB_OUTX | DCB_INX | DCB_OUTX_CTS | DCB_OUTX_DSR | 0x10u));
  uint32_t t[5] = {1, 2, 3, 4, 5};
  assert(BuildCommDCBAndTimeoutsA("baud=1200 to=on", d, t) && w32_u32(d + 4) == 1200 &&
         d[20] == 0 && !t[0] && !t[1] && !t[2] && !t[3] && t[4] == 60000);
  assert(BuildCommDCBAndTimeoutsA("to=off", d, t) && t[4] == 0);
  /* Malformed strings fail with ERROR_INVALID_PARAMETER and change nothing
   * but DCBlength. */
  static const char *const bad[] = {"COM0:9600,n,8,1", " 9600,n,8,1", "9600,n,9,1",
                                    "9600,q,8,1", "9600,n,8,3", "9600,n,8,1,z", "9600,n,8,1 junk",
                                    "baud=9600,parity=n", "speed=9600", "baud=9600parity=n",
                                    "xon=maybe", "COM1"};
  for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
    memset(d, 0x3c, sizeof(d)); t[4] = 77; error = 0;
    assert(!BuildCommDCBAndTimeoutsA(bad[i], d, t) && error == 87);
    assert(w32_u32(d) == 28 && d[4] == 0x3c && d[18] == 0x3c && d[27] == 0x3c && t[4] == 77);
  }
  error = 0; assert(!BuildCommDCBA(NULL, d) && error == 87);
  assert(!live_blocks);
  puts("PASS BuildCommDCB/BuildCommDCBAndTimeouts A/W: MODE and keyword strings, Windows 9x members, refusals");
}
static unsigned events_set,threads;
static pthread_t worker;
BOOL W32API SetEvent(HANDLE e) {assert(e==(HANDLE)0x78);events_set++;return 1;}
BOOL W32API ResetEvent(HANDLE e) {assert(e==(HANDLE)0x78);return 1;}
BOOL W32API CloseHandle(HANDLE h) {assert(h==(HANDLE)0x99);return 1;}
struct start { DWORD(W32API *fn)(void *); void *arg; };
static void *thread_main(void *p) {struct start s=*(struct start *)p;free(p);s.fn(s.arg);return 0;}
HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *sa,DWORD stack,DWORD(W32API *fn)(void *),void *arg,DWORD flags,DWORD *tid) {
  (void)sa;(void)stack;assert(!flags && tid);
  struct start *s=malloc(sizeof(*s));s->fn=fn;s->arg=arg;
  assert(!pthread_create(&worker,0,thread_main,s));threads++;*tid=1;return (HANDLE)0x99;
}
/* fx-gap61 w32r4: the operation table's clock, yield and thread identity;
 * ReadFileEx/WriteFileEx are covered by kernel32_comm_io_test.c. */
#include <time.h>
#include <sched.h>
DWORD W32API GetTickCount(void) {struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (DWORD)(t.tv_sec*1000u+t.tv_nsec/1000000);}
void W32API Sleep(DWORD ms) {struct timespec t={ms/1000,(long)(ms%1000)*1000000L};if(!ms) sched_yield();else nanosleep(&t,0);}
DWORD W32API GetCurrentThreadId(void) {return 1;}
BOOL W32API DuplicateHandle(HANDLE a,HANDLE b,HANDLE c,HANDLE *d,DWORD e,BOOL f,DWORD g) {(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;assert(0);return 0;}
DWORD W32API QueueUserAPC(void(W32API *fn)(uintptr_t),HANDLE t,uintptr_t arg) {(void)fn;(void)t;(void)arg;assert(0);return 0;}
static void await_waiter(void) {
  pthread_mutex_lock(&lock);while(!waiting) pthread_cond_wait(&posted,&lock);pthread_mutex_unlock(&lock);
}
static void post(uint32_t events,uint32_t failure) {
  pthread_mutex_lock(&lock);pending_events=events;wait_error=failure;pthread_cond_broadcast(&posted);pthread_mutex_unlock(&lock);
}
static void event_tests(HANDLE h) {
  error=0;assert(!PurgeComm(h,16) && error==87 && !purge_seen);
  assert(PurgeComm(h,1|8) && purge_seen==9);   /* PURGE_TXABORT|PURGE_RXCLEAR */
  assert(TransmitCommChar(h,(char)0xe9) && immediate_char==0xe9);
  assert(!TransmitCommChar(h,'x') && error==170 && immediate_char==0xe9);
  DWORD ev=0;error=0;
  assert(!WaitCommEvent(h,NULL,NULL) && error==87);
  post(1,0);assert(WaitCommEvent(h,&ev,NULL) && ev==1);           /* EV_RXCHAR, synchronous */
  slice_timeouts=2;post(0x10,0);assert(WaitCommEvent(h,&ev,NULL) && ev==0x10 && epoch_seen==42);  /* epoch carried */
  /* A handle not opened with FILE_FLAG_OVERLAPPED ignores the OVERLAPPED: the call blocks until an
   * event occurs, returns TRUE, creates no worker and leaves the structure alone. */
  OVERLAPPED ov={0};ov.event=(HANDLE)0x78;ev=0;ov.internal=0x5a5a;
  post(2,0);assert(WaitCommEvent(h,&ev,&ov) && ev==2 && ov.internal==0x5a5a && !events_set && !threads);
  ov.internal=0;
  /* Not tracked by name: a regular file or a name that is no COM port. fx-gap61 w32r4: an open
   * without the flag is tracked (COMMTIMEOUTS) and still waits synchronously. */
  k32_comm_opened("C:\\DATA\\COM1.TXT",h,K32_FILE_FLAG_OVERLAPPED);k32_comm_opened("COM1",h,0);
  k32_comm_opened("LPT1",h,K32_FILE_FLAG_OVERLAPPED);
  post(2,0);assert(WaitCommEvent(h,&ev,&ov) && ev==2 && !events_set && !threads);
  /* A kernel that says the handle is no COM port is not tracked either. */
  fail=1;k32_comm_opened("COM1",h,K32_FILE_FLAG_OVERLAPPED);fail=0;
  post(2,0);assert(WaitCommEvent(h,&ev,&ov) && !threads);
  /* Opened with FILE_FLAG_OVERLAPPED ("\\.\\COM12:" included) the wait is asynchronous. */
  k32_comm_opened("\\\\.\\COM12:",h,K32_FILE_FLAG_OVERLAPPED);ev=0;post(4,0);
  assert(WaitCommEvent(h,&ev,&ov) && ev==4 && !ov.internal && events_set==1);   /* recorded: at once */
  ev=0xdead;error=0;
  assert(!WaitCommEvent(h,&ev,&ov) && error==997 && ov.internal==0x103 && threads==1);
  await_waiter();assert(ev==0xdead);              /* lpEvtMask is written on completion */
  post(8,0);pthread_join(worker,0);
  assert(ev==8 && !ov.internal && ov.internal_high==4 && events_set==2);
  ev=0xbeef;assert(!WaitCommEvent(h,&ev,&ov) && error==997);
  await_waiter();post(0,6);pthread_join(worker,0);   /* the handle closed during the wait */
  assert(ev==0xbeef && ov.internal==0xc00703e3u && events_set==3 && threads==2);  /* ERROR_OPERATION_ABORTED */
  /* CloseHandle forgets the flag: a reused handle value starts synchronous. */
  k32_comm_forget(h);ov.internal=0x5a5a;post(2,0);
  assert(WaitCommEvent(h,&ev,&ov) && ev==2 && ov.internal==0x5a5a && threads==2);
  assert(!live_blocks);
  puts("PASS PurgeComm, TransmitCommChar and WaitCommEvent (synchronous, overlapped completion and failure)");
}
static void config_tests(HANDLE h) {
  uint8_t c[52]; DWORD size = 10;
  assert(!GetCommConfig(h, c, &size) && size == 52);
  memset(c, 0, sizeof(c)); size = 52;
  assert(GetCommConfig(h, c, &size) && size == 52 && w32_u32(c) == 52 && c[4] == 1 &&
         w32_u32(c + 8) == 28 && w32_u32(c + 12) == line.baud && w32_u32(c + 36) == 1);
  w32_put32(c + 12, 38400);
  assert(SetCommConfig(h, c, 52) && line.baud == 38400);
  /* Without the port's configuration provider (SERIALUI.DLL) the default
   * configuration calls fail as Wine's: ERROR_INVALID_PARAMETER. */
  size = 52; error = 0;
  assert(!GetDefaultCommConfigA("COM1", c, &size) && error == 87);
  assert(!CommConfigDialogA("COM1", 0, c) && error == 87);
  assert(!SetDefaultCommConfigA("COM1", c, 52));
  serialui_present = 1;
  size = 8;
  assert(!GetDefaultCommConfigA("COM1", c, &size) && error == 122 && size == 52);
  assert(GetDefaultCommConfigW(wide("COM1"), c, &size) && w32_u32(c) == 52);
  assert(CommConfigDialogW(wide("COM1"), 0, c));
  assert(!CommConfigDialogA("LPT1", 0, c) && error == 1168);
  assert(SetDefaultCommConfigA("COM1", c, 52) && !SetDefaultCommConfigW(wide("COM1"), c, 4));
  assert(provider_calls == 6 && !libraries_open && !live_blocks);
  serialui_present = 0;
  puts("PASS GetCommConfig/SetCommConfig and the SERIALUI provider entry points (Get/SetDefaultCommConfig, CommConfigDialog)");
}
int main(void) {
  build_tests();
  HANDLE h=(void *)0x1234;uint8_t dcb[28]={0};w32_put32(dcb,28);
  assert(GetCommState(h,dcb) && w32_u32(dcb+4)==9600 && dcb[18]==8 && dcb[21]==17 && dcb[22]==19 && !dcb[25]);
  w32_put32(dcb+4,19200);dcb[19]=2;w32_put32(dcb+8,0x1013);
  assert(SetCommState(h,dcb) && line.baud==19200 && line.parity==2);
  dcb[22]=dcb[21];assert(!SetCommState(h,dcb) && error==87);dcb[22]=19;
  /* DCB.EvtChar, XonChar and XoffChar reach the driver (EV_RXFLAG, serial.sys SET_CHARS) and read back. */
  dcb[25]='\r';dcb[21]=0x21;dcb[22]=0x23;assert(SetCommState(h,dcb) && chars.event_char=='\r' && chars.xon_char==0x21 && chars.xoff_char==0x23);
  memset(dcb+21,0,5);assert(GetCommState(h,dcb) && dcb[21]==0x21 && dcb[22]==0x23 && dcb[25]=='\r' && !dcb[23] && !dcb[24]);
  dcb[21]=17;dcb[22]=19;dcb[25]=0;assert(SetCommState(h,dcb) && !chars.event_char);
  w32_put32(dcb+8,0x1113);assert(!SetCommState(h,dcb) && error==50);w32_put32(dcb+8,0x1013);
  assert(EscapeCommFunction(h,4) && outputs==1);
  assert(SetCommBreak(h) && outputs==5 && ClearCommBreak(h) && outputs==1);
  uint32_t t[5]={~0u,0,25,0,50};assert(SetCommTimeouts(h,t));
  uint32_t got[5]={0};assert(GetCommTimeouts(h,got) && got[2]==25 && got[4]==50);
  assert(line.read_timeout_ms==25 && line.write_timeout_ms==50);
  assert(SetCommMask(h,0x19) && GetCommMask(h,&mask) && mask==0x19);
  assert(SetupComm(h,4096,4096));uint32_t errors,stat[3];
  assert(ClearCommError(h,&errors,stat) && errors==14 && stat[1]==7 && stat[2]==9);
  uint32_t modem;assert(GetCommModemStatus(h,&modem) && modem==0xb0);
  config_tests(h);
  event_tests(h);
  fail=1;assert(!GetCommState(h,dcb) && error==170);
  puts("PASS UART state, framing, modem, timeouts, masks, queues, invalid and busy paths");
}
