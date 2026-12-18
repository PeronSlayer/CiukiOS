/* Interactive session console client. Original CiukiOS implementation.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../apps/w32srv/console_protocol.h"
#include <w32/kernel32.h>
static struct w32_process_parameters *parameters(void) {
  return NtCurrentTeb()->ProcessEnvironmentBlock->ProcessParameters;
}
extern W32_NORETURN void W32API ExitProcess(DWORD);
extern DWORD W32API GetCurrentProcessId(void);
static DWORD handler_lock, worker_started, worker_tid, ignore_ctrl_c, thread_exit_code;
/* Registration must outlive a stack discarded by TerminateThread. */
struct console_reader { HANDLE event; DWORD tid; };
static struct console_reader readers[W32_WAIT_MAX];
extern HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *, BOOL, BOOL, const char *);
extern BOOL W32API SetEvent(HANDLE);
extern DWORD W32API ResumeThread(HANDLE);
extern DWORD W32API GetCurrentThreadId(void);
static BOOL(W32API *handlers[64])(DWORD);
static DWORD handler_count;
static void lock_handlers(void) {
  while (__atomic_exchange_n(&handler_lock, 1, __ATOMIC_ACQUIRE)) {
    if (w32_exit_takeover()) /* fx-exitproc: the holder was terminated */
      break;
    Sleep(0);
  }
}
static void unlock_handlers(void) {
  __atomic_store_n(&handler_lock, 0, __ATOMIC_RELEASE);
}
static void wake_readers(void) {
  lock_handlers();
  for (unsigned i=0;i<W32_WAIT_MAX;i++)
    if (readers[i].event) SetEvent(readers[i].event);
  unlock_handlers();
}
static BOOL reader_open(struct console_reader *r) {
  r->event = CreateEventA(0, 0, 0, 0);
  if (!r->event) return 0;
  r->tid=GetCurrentThreadId();
  lock_handlers();
  for (unsigned i=0;i<W32_WAIT_MAX;i++) if (!readers[i].event) {
    readers[i]=*r;
    unlock_handlers();
    return 1;
  }
  unlock_handlers();
  CloseHandle(r->event);SetLastError(8);return 0;
}
static void reader_close(struct console_reader *r) {
  lock_handlers();
  for (unsigned i=0;i<W32_WAIT_MAX;i++) if (readers[i].event==r->event) {
    readers[i]=(struct console_reader){0};
    CloseHandle(r->event);
    break;
  }
  unlock_handlers();
}
void k32_console_thread_cleanup(DWORD tid) {
  lock_handlers();
  for (unsigned i=0;i<W32_WAIT_MAX;i++) if (readers[i].event && readers[i].tid==tid) {
    CloseHandle(readers[i].event);
    readers[i]=(struct console_reader){0};
  }
  unlock_handlers();
}
static DWORD call(DWORD action, DWORD key, DWORD type, DWORD flags,
                  DWORD access, const char *title, const void *data,
                  DWORD bytes, void *output, DWORD cap,
                  struct w32r_reply *reply) {
  DWORD length = title ? w32_strlen(title) : 0;
  if (length >= 778 || bytes > W32R_DATA)
    return 87;
  DWORD size = sizeof(struct w32r_request) + length + 2 + bytes;
  uint8_t *request = k32_alloc(size),
          *response = k32_alloc(sizeof(*reply) + cap);
  if (!request || !response) {
    if (request)
      k32_free(request, size);
    if (response)
      k32_free(response, sizeof(*reply) + cap);
    return 8;
  }
  struct w32r_request a = {.version = 1,
                           .op = W32C_OP,
                           .index = action,
                           .key = key,
                           .type = type,
                           .flags = flags,
                           .access = access,
                           .path_bytes = length + 1,
                           .name_bytes = 1,
                           .data_bytes = bytes};
  w32_copy(request, &a, sizeof(a));
  if (length)
    w32_copy(request + sizeof(a), title, length);
  request[sizeof(a) + length] = request[sizeof(a) + length + 1] = 0;
  if (bytes)
    w32_copy(request + sizeof(a) + length + 2, data, bytes);
  DWORD used = 0, error = w32_server_exchange(request, size, response,
                                              sizeof(*reply) + cap, &used);
  if (!error) {
    if (used < sizeof(*reply))
      error = 13;
    else {
      w32_copy(reply, response, sizeof(*reply));
      if (reply->version != 1 || reply->data_bytes > cap ||
          used != sizeof(*reply) + reply->data_bytes)
        error = 13;
      else if (reply->error)
        error = reply->error;
      else if (reply->data_bytes)
        w32_copy(output, response + sizeof(*reply), reply->data_bytes);
    }
  }
  k32_free(request, size);
  k32_free(response, sizeof(*reply) + cap);
  return error;
}
static BOOL result(DWORD e) {
  if (e)
    SetLastError(e);
  return !e;
}
static DWORD handle_value(HANDLE h) { return (DWORD)(uintptr_t)h; }
BOOL k32_console_active(void) { return parameters()->ConsoleHandle != 0; }
int k32_console_handle(HANDLE h) {
  return handle_value(h) == W32C_INPUT_HANDLE ||
         handle_value(h) == W32C_OUTPUT_HANDLE ||
         W32C_IS_BUFFER_HANDLE(handle_value(h));
}
HANDLE W32API GetStdHandle(DWORD which) {
  struct w32_process_parameters *p = parameters();
  if (which == STD_INPUT_HANDLE)
    return p->StandardInput;
  if (which == STD_OUTPUT_HANDLE)
    return p->StandardOutput;
  if (which == STD_ERROR_HANDLE)
    return p->StandardError;
  SetLastError(87);
  return K32_INVALID;
}
BOOL W32API SetStdHandle(DWORD which, HANDLE h) {
  struct w32_process_parameters *p = parameters();
  if (which == STD_INPUT_HANDLE)
    p->StandardInput = h;
  else if (which == STD_OUTPUT_HANDLE)
    p->StandardOutput = h;
  else if (which == STD_ERROR_HANDLE)
    p->StandardError = h;
  else {
    SetLastError(87);
    return 0;
  }
  return 1;
}
/* Invoked on the private control thread. Copy registration under the lock,
 * then invoke user code outside both the handler lock and the RPC lock. */
int k32_console_poll(void) {
  struct w32r_reply r = {0};
  DWORD e = call(W32C_CONTROL, 0, worker_tid, 0, 0, 0, 0, 0, 0, 0, &r);
  if (e || !r.count)
    return 0;
  BOOL(W32API * copy[64])(DWORD);
  DWORD count;
  lock_handlers();
  count = handler_count;
  w32_copy(copy, handlers, count * sizeof(*copy));
  DWORD ignored = ignore_ctrl_c;
  unlock_handlers();
  if (r.type == CTRL_C_EVENT && ignored)
    return 1;
  while (count)
    if (copy[--count](r.type)) {
      if (r.type == CTRL_CLOSE_EVENT)
        ExitProcess(0xc000013au);
      return 1;
    }
  ExitProcess(0xc000013au);
}
void k32_console_note_thread_exit(DWORD code) {
  k32_console_thread_cleanup(GetCurrentThreadId());
  __atomic_store_n(&thread_exit_code, code, __ATOMIC_RELEASE);
}
/* Retain one application thread object. New threads need no notification:
 * while this thread lives the application is live; after its exit rescan the
 * immutable snapshot. This also observes TerminateThread, without a timer. */
static HANDLE application_thread(void) {
retry:
  ;
  struct ciuki_w32_snapshot_args s = {.header=K32_HEADER(W32_SNAPSHOT,s),.action=1,.flags=4};
  if (w32_ciuki_call(&s,sizeof(s)) || s.error) return K32_INVALID;
  HANDLE snapshot=(HANDLE)(uintptr_t)s.result, found=0;
  BOOL raced=0;
  struct ciuki_w32_snapshot_entry row;
  for (DWORD action=2;;action=3) {
    s=(struct ciuki_w32_snapshot_args){.header=K32_HEADER(W32_SNAPSHOT,s),
        .action=action,.flags=1,.handle=(DWORD)(uintptr_t)snapshot,
        .buffer=K32_PTR(&row),.bytes=sizeof(row)};
    if (w32_ciuki_call(&s,sizeof(s))) {found=K32_INVALID;break;}
    if (s.error) {if(s.error!=18)found=K32_INVALID;break;}
    if (row.owner!=GetCurrentProcessId() || row.id==worker_tid) continue;
    struct ciuki_w32_object_args a={.header=K32_HEADER(W32_OBJECT,a),
        .action=W32_OBJ_OPEN,.type=W32_OBJ_THREAD,.value=row.id,.access=0x100000};
    if (!w32_ciuki_call(&a,sizeof(a)) && !a.error) {
      found=(HANDLE)(uintptr_t)a.result; break;
    }
    if (a.error!=6) { found=K32_INVALID; break; }
    raced=1;
  }
  CloseHandle(snapshot);
  if (!found && raced) goto retry;
  return found;
}
/* One infinite, race-free fx-w32idle wait. Only this private thread consumes
 * its latch; GUI input readers wait on their own event objects instead. */
DWORD k32_console_wait_control(HANDLE watched) {
  DWORD handle=(DWORD)(uintptr_t)watched;
  struct ciuki_w32_wait_args a={.header=K32_HEADER(W32_WAIT,a),
      .handles=watched ? K32_PTR(&handle) : 0,.count=!!watched,
      .timeout=W32_INFINITE,.reserved=W32_WAIT_SESSION};
  if (w32_ciuki_call(&a,sizeof(a)) || a.error) return W32_WAIT_FAILED;
  if (a.result==W32_WAIT_SERVICE) {
    struct ciuki_w32_service_args wake={.header=K32_HEADER(W32_SERVICE,wake),
        .action=W32_SVC_SESSION,.service=W32_SERVICE_W32SRV};
    w32_ciuki_call(&wake,sizeof(wake));
    wake_readers();
    if (parameters()->ConsoleHandle)
      while (k32_console_poll()) {}
    /* As in USER's internal-wake path, ready service input must not hide
     * an application object that signalled during the same turn. */
    if (watched) {
      DWORD ready=WaitForSingleObject(watched,0);
      if (ready!=W32_WAIT_TIMEOUT) return ready;
    }
  }
  return a.result;
}
static DWORD W32API control_thread(void *unused) {
  (void)unused;
  if (parameters()->ConsoleHandle) while (k32_console_poll()) {}
  wake_readers();
  for (;;) {
    HANDLE watched=application_thread();
    if (watched==K32_INVALID) ExitProcess(8);
    if (!watched)
      ExitProcess(__atomic_load_n(&thread_exit_code,__ATOMIC_ACQUIRE));
    DWORD status;
    do { status=k32_console_wait_control(watched); }
    while (status==W32_WAIT_SERVICE);
    CloseHandle(watched);
    if (status==W32_WAIT_FAILED) ExitProcess(995);
  }
}
static BOOL attached(struct w32r_reply *r) {
  HANDLE worker=0;
  DWORD expected = 0;
  if (__atomic_compare_exchange_n(&worker_started, &expected, 1, 0,
                                  __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
    DWORD id;
    worker = CreateThread(0, 0, control_thread, 0, 4, &id);
    if (!worker) {
      struct w32r_reply ignored = {0};
      call(W32C_FREE, 0, 0, 0, 0, 0, 0, 0, 0, 0, &ignored);
      __atomic_store_n(&worker_started, 0, __ATOMIC_RELEASE);
      return 0;
    }
    worker_tid=id;
  }
  struct w32_process_parameters *p = parameters();
  HANDLE prior_input=p->StandardInput, prior_output=p->StandardOutput,
         prior_error=p->StandardError;
  p->ConsoleHandle = (HANDLE)(uintptr_t)r->key;
  if (!(p->WindowFlags & 0x100u)) {
    p->StandardInput = (HANDLE)(uintptr_t)W32C_INPUT_HANDLE;
    p->StandardOutput = p->StandardError =
        (HANDLE)(uintptr_t)W32C_OUTPUT_HANDLE;
  }
  lock_handlers();
  handler_count = 0;
  ignore_ctrl_c = r->disposition;
  unlock_handlers();
  /* Publish attachment and handler state before the worker can run. On a
   * reattachment the existing worker may already be blocked on its latch. */
  struct w32r_reply ignored={0};
  DWORD e=call(W32C_CONTROL,0,worker_tid,1,0,0,0,0,0,0,&ignored);
  if (!e && worker && ResumeThread(worker)==W32_WAIT_FAILED)
    e=GetLastError();
  if (e) {
    if (worker) {
      struct ciuki_w32_system_args stop={.header=K32_HEADER(W32_SYSTEM,stop),
          .action=W32_S_TERMINATE_THREAD,.handle=K32_PTR(worker),.value=e};
      w32_ciuki_call(&stop,sizeof(stop));
      CloseHandle(worker);
      __atomic_store_n(&worker_started,0,__ATOMIC_RELEASE);
      worker_tid=0;
    }
    FreeConsole();
    p->ConsoleHandle=0;
    p->StandardInput=prior_input;
    p->StandardOutput=prior_output;
    p->StandardError=prior_error;
    wake_readers();
    return result(e);
  }
  if (worker) CloseHandle(worker);
  wake_readers();
  return 1;
}
BOOL W32API AllocConsole(void) {
  char title[260], utf8[778];
  if (!GetModuleFileNameA(0, title, sizeof(title)))
    title[0] = 0;
  title[259] = 0;
  if (!k32_path(title, utf8))
    return 0;
  struct w32r_reply r = {0};
  /* fx-followups8: the console of a CREATE_NO_WINDOW child (start-up code leaves the bit in ConsoleFlags
   * for this one call) is made without a window. */
  DWORD hidden = (parameters()->ConsoleFlags & W32_CONSOLE_FLAG_NO_WINDOW) ? W32C_ALLOC_NO_WINDOW : 0;
  DWORD e = call(W32C_ALLOC, 0, 0, hidden, 0, utf8, 0, 0, 0, 0, &r);
  return e ? result(e) : attached(&r);
}
BOOL W32API AttachConsole(DWORD pid) {
  if (parameters()->ConsoleHandle)
    return result(5);
  struct w32r_reply r = {0};
  DWORD e = call(W32C_ATTACH, pid, 0, 0, 0, 0, 0, 0, 0, 0, &r);
  return e ? result(e) : attached(&r);
}
BOOL W32API FreeConsole(void) {
  struct w32r_reply r = {0};
  DWORD e = call(W32C_FREE, 0, 0, 0, 0, 0, 0, 0, 0, 0, &r);
  if (e)
    return result(e);
  struct w32_process_parameters *p = parameters();
  p->ConsoleHandle = 0;
  if (k32_console_handle(p->StandardInput))
    p->StandardInput = 0;
  if (k32_console_handle(p->StandardOutput))
    p->StandardOutput = 0;
  if (k32_console_handle(p->StandardError))
    p->StandardError = 0;
  lock_handlers();
  handler_count = ignore_ctrl_c = 0;
  unlock_handlers();
  return 1;
}
/* CreateProcess holds a new PE suspended until the service owns its inherited
 * attachment; the child can start even if the parent exits immediately. */
BOOL k32_console_child(DWORD pid) {
  if (!parameters()->ConsoleHandle)
    return 1;
  lock_handlers();
  DWORD ignored = ignore_ctrl_c;
  unlock_handlers();
  struct w32r_reply r = {0};
  return result(call(W32C_CHILD, pid, 0, ignored, 0, 0, 0, 0, 0, 0, &r));
}
BOOL W32API GetConsoleMode(HANDLE h, DWORD *mode) {
  if (!mode)
    return result(87);
  struct w32r_reply r = {0};
  DWORD e = call(W32C_GETMODE, handle_value(h), 0, 0, 0, 0, 0, 0, 0, 0, &r);
  if (!e)
    *mode = r.type;
  return result(e);
}
BOOL W32API SetConsoleMode(HANDLE h, DWORD mode) {
  struct w32r_reply r = {0};
  return result(
      call(W32C_SETMODE, handle_value(h), mode, 0, 0, 0, 0, 0, 0, 0, &r));
}
BOOL W32API VerifyConsoleIoHandle(HANDLE h) {
  DWORD mode;
  return GetConsoleMode(h, &mode);
}
BOOL W32API SetConsoleCtrlHandler(void *routine, BOOL add) {
  if (!routine) {
    struct w32r_reply r = {0};
    DWORD e = parameters()->ConsoleHandle
                  ? call(W32C_CONTROL, 0, !!add, 2, 0, 0, 0, 0, 0, 0, &r)
                  : 0;
    if (e)
      return result(e);
    lock_handlers();
    ignore_ctrl_c = !!add;
    unlock_handlers();
    return 1;
  }
  lock_handlers();
  if (add) {
    if (handler_count == 64) {
      unlock_handlers();
      return result(8);
    }
    handlers[handler_count++] = (BOOL(W32API *)(DWORD))routine;
    unlock_handlers();
    return 1;
  }
  for (DWORD n = handler_count; n; n--)
    if ((void *)handlers[n - 1] == routine) {
      w32_copy(handlers + n - 1, handlers + n,
               (handler_count - n) * sizeof(*handlers));
      handler_count--;
      unlock_handlers();
      return 1;
    }
  unlock_handlers();
  return result(87);
}
BOOL W32API WriteConsoleW(HANDLE h, const WCHAR *data, DWORD n, DWORD *done,
                          void *reserved) {
  if (done)
    *done = 0;
  if (reserved || (!data && n))
    return result(87);
  DWORD total = 0;
  do {
    DWORD count = n - total;
    if (count > W32R_DATA / 2)
      count = W32R_DATA / 2;
    struct w32r_reply r = {0};
    DWORD e = call(W32C_WRITE, handle_value(h), 0, 0, 0, 0,
                   count ? data + total : 0, count * 2, 0, 0, &r);
    if (e)
      return result(e);
    total += r.count;
    if (done)
      *done = total;
    if (r.count != count)
      return result(13);
  } while (total < n);
  return 1;
}
BOOL W32API WriteConsoleA(HANDLE h, const void *data, DWORD n, DWORD *done,
                          void *reserved) {
  if (done)
    *done = 0;
  if (reserved || (!data && n))
    return result(87);
  const char *text = data;
  DWORD total = 0;
  do {
    WCHAR wide[256];
    DWORD chunk = n - total;
    if (chunk > 256)
      chunk = 256;
    if (chunk &&
        !MultiByteToWideChar(437, 0, text + total, (int)chunk, wide, 256))
      return 0;
    DWORD wrote = 0;
    if (!WriteConsoleW(h, wide, chunk, &wrote, 0))
      return 0;
    total += wrote;
    if (done)
      *done = total;
  } while (total < n);
  return 1;
}
static BOOL input_records(HANDLE h, void *records, DWORD n, DWORD *done,
                          BOOL peek) {
  if (done)
    *done = 0;
  if (!done || (!records && n) || !n)
    return result(87);
  if (n > W32R_DATA / sizeof(INPUT_RECORD))
    n = W32R_DATA / sizeof(INPUT_RECORD);
  struct console_reader reader={0};
  if (!peek && !reader_open(&reader)) return 0;
  for (;;) {
    struct w32r_reply r = {0};
    DWORD e = call(peek ? W32C_PEEK : W32C_EVENTS, handle_value(h), n, 0, 0, 0,
                   0, 0, records, n * sizeof(INPUT_RECORD), &r);
    if (e != 232) {
      if (!e)
        *done = r.count;
      if (!peek) reader_close(&reader);
      return result(e);
    }
    if (WaitForSingleObject(reader.event,W32_INFINITE)==W32_WAIT_FAILED) {
      reader_close(&reader); return 0;
    }
  }
}
BOOL W32API ReadConsoleInputW(HANDLE h, void *records, DWORD n, DWORD *done) {
  return input_records(h, records, n, done, 0);
}
BOOL W32API PeekConsoleInputW(HANDLE h, void *records, DWORD n, DWORD *done) {
  return input_records(h, records, n, done, 1);
}
static BOOL ansi_records(HANDLE h, void *records, DWORD n, DWORD *done,
                         BOOL peek) {
  if (!input_records(h, records, n, done, peek))
    return 0;
  INPUT_RECORD *r = records;
  for (DWORD k = 0; k < *done; k++)
    if (r[k].EventType == KEY_EVENT) {
      WCHAR ch = r[k].Event.KeyEvent.uChar.UnicodeChar;
      char byte = 0;
      if (ch && !WideCharToMultiByte(437, 0, &ch, 1, &byte, 1, 0, 0))
        return 0;
      r[k].Event.KeyEvent.uChar.UnicodeChar = (uint8_t)byte;
    }
  return 1;
}
BOOL W32API ReadConsoleInputA(HANDLE h, void *records, DWORD n, DWORD *done) {
  return ansi_records(h, records, n, done, 0);
}
BOOL W32API PeekConsoleInputA(HANDLE h, void *records, DWORD n, DWORD *done) {
  return ansi_records(h, records, n, done, 1);
}
BOOL W32API ReadConsoleW(HANDLE h, void *buffer, DWORD n, DWORD *done,
                         void *control) {
  if (done)
    *done = 0;
  if (!done || (!buffer && n) || control)
    return result(87);
  if (n > W32R_DATA / 2)
    n = W32R_DATA / 2;
  struct console_reader reader={0};
  if (!reader_open(&reader)) return 0;
  for (;;) {
    struct w32r_reply r = {0};
    DWORD e =
        call(W32C_READ, handle_value(h), n, 0, 0, 0, 0, 0, buffer, n * 2, &r);
    if (e != 232) {
      if (!e)
        *done = r.count;
      reader_close(&reader);
      return result(e);
    }
    if (WaitForSingleObject(reader.event,W32_INFINITE)==W32_WAIT_FAILED) {
      reader_close(&reader); return 0;
    }
  }
}
BOOL W32API ReadConsoleA(HANDLE h, void *buffer, DWORD n, DWORD *done,
                         void *control) {
  if (done)
    *done = 0;
  if (!done || (!buffer && n) || control)
    return result(87);
  WCHAR wide[256];
  DWORD count = n > 256 ? 256 : n, read = 0;
  if (!ReadConsoleW(h, wide, count, &read, 0))
    return 0;
  if (!read)
    return 1;
  int bytes =
      WideCharToMultiByte(437, 0, wide, (int)read, buffer, (int)n, 0, 0);
  if (!bytes)
    return 0;
  *done = (DWORD)bytes;
  return 1;
}
BOOL W32API GetNumberOfConsoleInputEvents(HANDLE h, DWORD *count) {
  if (!count)
    return result(87);
  struct w32r_reply r = {0};
  DWORD e = call(W32C_INPUT, handle_value(h), 0, 0, 0, 0, 0, 0, 0, 0, &r);
  if (!e)
    *count = r.count;
  return result(e);
}
BOOL W32API FlushConsoleInputBuffer(HANDLE h) {
  struct w32r_reply r = {0};
  return result(call(W32C_FLUSH, handle_value(h), 0, 0, 0, 0, 0, 0, 0, 0, &r));
}
BOOL W32API GetConsoleScreenBufferInfo(HANDLE h,
                                       CONSOLE_SCREEN_BUFFER_INFO *out) {
  if (!out)
    return result(87);
  struct w32r_reply r = {0};
  return result(call(W32C_INFO, handle_value(h), 0, 0, 0, 0, 0, 0, out,
                     sizeof(*out), &r));
}
static DWORD coord(COORD v) {
  return (uint16_t)v.X | (DWORD)(uint16_t)v.Y << 16;
}
BOOL W32API SetConsoleCursorPosition(HANDLE h, COORD v) {
  struct w32r_reply r = {0};
  return result(
      call(W32C_CURSOR, handle_value(h), coord(v), 0, 0, 0, 0, 0, 0, 0, &r));
}
BOOL W32API SetConsoleTextAttribute(HANDLE h, uint16_t v) {
  struct w32r_reply r = {0};
  return result(call(W32C_ATTR, handle_value(h), v, 0, 0, 0, 0, 0, 0, 0, &r));
}
BOOL W32API GetConsoleCursorInfo(HANDLE h, CONSOLE_CURSOR_INFO *out) {
  if (!out)
    return result(87);
  struct w32r_reply r = {0};
  return result(call(W32C_CURSORINFO, handle_value(h), 0, 0, 0, 0, 0, 0, out,
                     sizeof(*out), &r));
}
BOOL W32API SetConsoleCursorInfo(HANDLE h, const CONSOLE_CURSOR_INFO *v) {
  if (!v)
    return result(87);
  struct w32r_reply r = {0};
  CONSOLE_CURSOR_INFO out;
  return result(call(W32C_CURSORINFO, handle_value(h), 0, 0, 0, 0, v,
                     sizeof(*v), &out, sizeof(out), &r));
}
BOOL W32API SetConsoleScreenBufferSize(HANDLE h, COORD v) {
  struct w32r_reply r = {0};
  return result(
      call(W32C_SIZE, handle_value(h), 0, 0, 0, 0, &v, sizeof(v), 0, 0, &r));
}
static BOOL fill(HANDLE h, DWORD ch, DWORD n, COORD v, DWORD *done, DWORD op) {
  if (done)
    *done = 0;
  if (!done)
    return result(87);
  struct w32r_reply r = {0};
  DWORD e = call(op, handle_value(h), coord(v), ch, n, 0, 0, 0, 0, 0, &r);
  if (!e)
    *done = r.count;
  return result(e);
}
BOOL W32API FillConsoleOutputCharacterW(HANDLE h, WCHAR ch, DWORD n, COORD v,
                                        DWORD *done) {
  return fill(h, ch, n, v, done, W32C_FILLCHAR);
}
BOOL W32API FillConsoleOutputCharacterA(HANDLE h, char ch, DWORD n, COORD v,
                                        DWORD *done) {
  WCHAR wide;
  if (!MultiByteToWideChar(437, 0, &ch, 1, &wide, 1))
    return 0;
  return fill(h, wide, n, v, done, W32C_FILLCHAR);
}
BOOL W32API FillConsoleOutputAttribute(HANDLE h, uint16_t attr, DWORD n,
                                       COORD v, DWORD *done) {
  return fill(h, attr, n, v, done, W32C_FILLATTR);
}
static BOOL linear(HANDLE h, const uint16_t *text, DWORD n, COORD at,
                   DWORD *done, DWORD attributes) {
  if (done)
    *done = 0;
  if (!done || (!text && n))
    return result(87);
  if (n > W32R_DATA / 2)
    n = W32R_DATA / 2;
  struct w32r_reply r = {0};
  DWORD e = call(W32C_LINEAR, handle_value(h), coord(at), attributes, 0, 0,
                 text, n * 2, 0, 0, &r);
  if (!e)
    *done = r.count;
  return result(e);
}
BOOL W32API WriteConsoleOutputCharacterW(HANDLE h, const WCHAR *text, DWORD n,
                                         COORD at, DWORD *done) {
  return linear(h, text, n, at, done, 0);
}
BOOL W32API WriteConsoleOutputAttribute(HANDLE h, const uint16_t *text, DWORD n,
                                        COORD at, DWORD *done) {
  return linear(h, text, n, at, done, 1);
}
BOOL W32API WriteConsoleOutputCharacterA(HANDLE h, const char *text, DWORD n,
                                         COORD at, DWORD *done) {
  if (done)
    *done = 0;
  if (!done || (!text && n))
    return result(87);
  if (n > W32R_DATA / 2)
    n = W32R_DATA / 2;
  WCHAR *wide = k32_alloc(n ? n * 2 : 2);
  if (!wide)
    return result(8);
  BOOL ok = (!n || MultiByteToWideChar(437, 0, text, (int)n, wide, (int)n)) &&
            linear(h, wide, n, at, done, 0);
  k32_free(wide, n ? n * 2 : 2);
  return ok;
}
static BOOL rectangle(HANDLE h, const CHAR_INFO *cells, COORD size,
                      COORD origin, SMALL_RECT *region, BOOL ansi) {
  if (!cells || !region || size.X <= 0 || size.Y <= 0 ||
      (DWORD)size.X * (DWORD)size.Y >
          (W32R_DATA - sizeof(struct w32c_rect)) / sizeof(CHAR_INFO))
    return result(87);
  DWORD bytes = (DWORD)size.X * (DWORD)size.Y * sizeof(CHAR_INFO),
        total = sizeof(struct w32c_rect) + bytes;
  uint8_t *buffer = k32_alloc(total);
  if (!buffer)
    return result(8);
  struct w32c_rect v = {size, origin, *region};
  w32_copy(buffer, &v, sizeof(v));
  w32_copy(buffer + sizeof(v), cells, bytes);
  if (ansi) {
    CHAR_INFO *c = (void *)(buffer + sizeof(v));
    for (DWORD n = 0; n < bytes / sizeof(*c); n++) {
      char ch = c[n].Char.AsciiChar;
      WCHAR wide = 0;
      MultiByteToWideChar(437, 0, &ch, 1, &wide, 1);
      c[n].Char.UnicodeChar = wide;
    }
  }
  struct w32r_reply r = {0};
  DWORD e = call(W32C_RECT, handle_value(h), 0, 0, 0, 0, buffer, total, region,
                 sizeof(*region), &r);
  k32_free(buffer, total);
  return result(e);
}
BOOL W32API WriteConsoleOutputW(HANDLE h, const CHAR_INFO *c, COORD size,
                                COORD origin, SMALL_RECT *region) {
  return rectangle(h, c, size, origin, region, 0);
}
BOOL W32API WriteConsoleOutputA(HANDLE h, const CHAR_INFO *c, COORD size,
                                COORD origin, SMALL_RECT *region) {
  return rectangle(h, c, size, origin, region, 1);
}
/* fx-gap61 G1: the Windows 98 console output readers, scrolling and extra
 * screen buffers, after Wine 10.0 dlls/kernelbase/console.c (ReadConsoleOutput*,
 * ScrollConsoleScreenBuffer*, CreateConsoleScreenBuffer,
 * SetConsoleActiveScreenBuffer) over the session console engine. */
#define ERROR_INVALID_ACCESS 12u
static BOOL read_linear(HANDLE h, uint16_t *out, DWORD n, COORD at, DWORD *done,
                        DWORD mode) {
  if (!done)
    return result(ERROR_INVALID_ACCESS);
  *done = 0;
  if (n && !out)
    return result(87);
  /* One reply carries at most W32R_DATA bytes; continue linearly. */
  while (n) {
    DWORD chunk = n < W32R_DATA / 2 ? n : W32R_DATA / 2, got = 0;
    struct w32r_reply r = {0};
    DWORD e = call(W32C_READOUT, handle_value(h), coord(at), mode, chunk, 0, 0, 0,
                   out + *done, chunk * 2, &r);
    if (e)
      return result(e);
    got = r.data_bytes / 2;
    *done += got;
    n -= got;
    if (got < chunk)
      break;
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (!GetConsoleScreenBufferInfo(h, &info) || info.dwSize.X <= 0)
      break;
    DWORD next = (DWORD)at.Y * (DWORD)info.dwSize.X + (DWORD)at.X + got;
    at = (COORD){(int16_t)(next % (DWORD)info.dwSize.X), (int16_t)(next / (DWORD)info.dwSize.X)};
  }
  return 1;
}
BOOL W32API ReadConsoleOutputCharacterW(HANDLE h, WCHAR *out, DWORD n, COORD at,
                                        DWORD *done) {
  return read_linear(h, out, n, at, done, W32C_READ_TEXT);
}
BOOL W32API ReadConsoleOutputAttribute(HANDLE h, uint16_t *out, DWORD n, COORD at,
                                       DWORD *done) {
  return read_linear(h, out, n, at, done, W32C_READ_ATTR);
}
BOOL W32API ReadConsoleOutputCharacterA(HANDLE h, char *out, DWORD n, COORD at,
                                        DWORD *done) {
  if (!done)
    return result(ERROR_INVALID_ACCESS);
  *done = 0;
  WCHAR *wide = k32_alloc(n ? n * 2 : 2);
  if (!wide)
    return result(8);
  DWORD read = 0;
  BOOL ok = read_linear(h, wide, n, at, &read, W32C_READ_TEXT);
  if (ok && read)
    *done = (DWORD)WideCharToMultiByte(437, 0, wide, (int)read, out, (int)n, 0, 0);
  k32_free(wide, n ? n * 2 : 2);
  return ok;
}
BOOL W32API ReadConsoleOutputW(HANDLE h, CHAR_INFO *buffer, COORD size,
                               COORD at, SMALL_RECT *region) {
  if (!region || !buffer)
    return result(87);
  if (region->Left > region->Right || region->Top > region->Bottom)
    return result(8); /* Wine: ERROR_NOT_ENOUGH_MEMORY */
  if (size.X <= at.X || size.Y <= at.Y || at.X < 0 || at.Y < 0) {
    region->Right = region->Left - 1;
    region->Bottom = region->Top - 1;
    return result(1); /* ERROR_INVALID_FUNCTION */
  }
  DWORD width = (DWORD)(region->Right - region->Left + 1),
        height = (DWORD)(region->Bottom - region->Top + 1);
  if (width > (DWORD)(size.X - at.X))
    width = (DWORD)(size.X - at.X);
  if (height > (DWORD)(size.Y - at.Y))
    height = (DWORD)(size.Y - at.Y);
  DWORD per = (W32R_DATA - sizeof(SMALL_RECT)) / (width * sizeof(CHAR_INFO));
  if (!per)
    return result(87);
  DWORD cap = sizeof(SMALL_RECT) + (per < height ? per : height) * width * sizeof(CHAR_INFO);
  uint8_t *reply = k32_alloc(cap);
  if (!reply)
    return result(8);
  SMALL_RECT total = {region->Left, region->Top, -1, -1};
  DWORD row = 0, e = 0;
  while (row < height) {
    DWORD rows = height - row < per ? height - row : per;
    struct w32r_reply r = {0};
    COORD from = {region->Left, (int16_t)(region->Top + row)};
    e = call(W32C_READOUT, handle_value(h), coord(from), W32C_READ_CELLS,
             width | rows << 16, 0, 0, 0, reply,
             (DWORD)(sizeof(SMALL_RECT) + rows * width * sizeof(CHAR_INFO)), &r);
    if (e || r.data_bytes < sizeof(SMALL_RECT))
      break;
    SMALL_RECT got;
    w32_copy(&got, reply, sizeof(got));
    DWORD gw = (DWORD)(got.Right - got.Left + 1), gh = (DWORD)(got.Bottom - got.Top + 1);
    for (DWORD y = 0; y < gh; y++)
      w32_copy(&buffer[(at.Y + row + y) * size.X + at.X],
               reply + sizeof(SMALL_RECT) + y * gw * sizeof(CHAR_INFO), gw * sizeof(CHAR_INFO));
    total.Right = got.Right;
    total.Bottom = got.Bottom;
    row += gh;
    if (gh < rows)
      break;
  }
  k32_free(reply, cap);
  if (e && row == 0)
    return result(e);
  *region = total;
  return 1;
}
BOOL W32API ReadConsoleOutputA(HANDLE h, CHAR_INFO *buffer, COORD size,
                               COORD at, SMALL_RECT *region) {
  BOOL ok = ReadConsoleOutputW(h, buffer, size, at, region);
  if (ok && region->Right >= region->Left)
    for (int y = 0; y <= region->Bottom - region->Top; y++)
      for (int x = 0; x <= region->Right - region->Left; x++) {
        CHAR_INFO *cell = &buffer[(at.Y + y) * size.X + at.X + x];
        char ch = 0;
        WCHAR wide = cell->Char.UnicodeChar;
        WideCharToMultiByte(437, 0, &wide, 1, &ch, 1, 0, 0);
        cell->Char.UnicodeChar = 0;
        cell->Char.AsciiChar = ch;
      }
  return ok;
}
BOOL W32API ScrollConsoleScreenBufferW(HANDLE h, const SMALL_RECT *scroll,
                                       const SMALL_RECT *clip, COORD origin,
                                       const CHAR_INFO *fill) {
  if (!scroll || !fill)
    return result(87);
  struct w32c_scroll v = {*scroll, clip ? *clip : (SMALL_RECT){0, 0, 0x7fff, 0x7fff},
                          origin, *fill};
  struct w32r_reply r = {0};
  return result(call(W32C_SCROLL, handle_value(h), 0, 0, 0, 0, &v, sizeof(v), 0, 0, &r));
}
BOOL W32API ScrollConsoleScreenBufferA(HANDLE h, const SMALL_RECT *scroll,
                                       const SMALL_RECT *clip, COORD origin,
                                       const CHAR_INFO *fill) {
  if (!fill)
    return result(87);
  CHAR_INFO wide = {.Attributes = fill->Attributes};
  char ch = fill->Char.AsciiChar;
  MultiByteToWideChar(437, 0, &ch, 1, &wide.Char.UnicodeChar, 1);
  return ScrollConsoleScreenBufferW(h, scroll, clip, origin, &wide);
}
#define CONSOLE_TEXTMODE_BUFFER 1u
HANDLE W32API CreateConsoleScreenBuffer(DWORD access, DWORD share,
                                        const SECURITY_ATTRIBUTES *sa, DWORD flags,
                                        void *data) {
  (void)access;
  (void)share;
  (void)sa;
  if (flags != CONSOLE_TEXTMODE_BUFFER || data) {
    SetLastError(87);
    return (HANDLE)(intptr_t)-1;
  }
  struct w32r_reply r = {0};
  DWORD e = call(W32C_NEWBUFFER, 0, 0, 0, 0, 0, 0, 0, 0, 0, &r);
  if (e) {
    SetLastError(e);
    return (HANDLE)(intptr_t)-1;
  }
  return (HANDLE)(uintptr_t)r.type;
}
BOOL W32API SetConsoleActiveScreenBuffer(HANDLE h) {
  struct w32r_reply r = {0};
  return result(call(W32C_ACTIVATE, handle_value(h), 0, 0, 0, 0, 0, 0, 0, 0, &r));
}
static BOOL title_utf8(const char *text) {
  struct w32r_reply r = {0};
  return result(call(W32C_TITLE, 0, 0, 0, 0, text, 0, 0, 0, 0, &r));
}
BOOL W32API SetConsoleTitleA(const char *title) {
  char text[778];
  return k32_path(title, text) && title_utf8(text);
}
BOOL W32API SetConsoleTitleW(const WCHAR *title) {
  if (!title)
    return result(87);
  char text[778];
  DWORD n = 0, at = 0;
  for (; title[n] && n < 259; n++) {
    DWORD ch = title[n];
    if (ch >= 0xd800 && ch <= 0xdfff)
      return result(1113);
    if (ch < 128)
      text[at++] = (char)ch;
    else if (ch < 2048) {
      text[at++] = (char)(0xc0 | (ch >> 6));
      text[at++] = (char)(0x80 | (ch & 63));
    } else {
      text[at++] = (char)(0xe0 | (ch >> 12));
      text[at++] = (char)(0x80 | ((ch >> 6) & 63));
      text[at++] = (char)(0x80 | (ch & 63));
    }
  }
  if (title[n])
    return result(87);
  text[at] = 0;
  return title_utf8(text);
}
DWORD W32API GetConsoleTitleW(WCHAR *title, DWORD capacity) {
  if (!title || !capacity) {
    SetLastError(87);
    return 0;
  }
  char text[778];
  struct w32r_reply r = {0};
  DWORD e = call(W32C_GETTITLE, 0, 0, 0, 0, 0, 0, 0, text, sizeof(text), &r);
  if (e) {
    SetLastError(e);
    return 0;
  }
  DWORD n = 0, at = 0;
  while (text[at] && n + 1 < capacity) {
    DWORD ch = (uint8_t)text[at++];
    if (ch >= 0xe0) {
      if (!text[at] || !text[at + 1]) {
        SetLastError(13);
        return 0;
      }
      ch = (ch & 15) << 12 | ((uint8_t)text[at] & 63) << 6 |
           ((uint8_t)text[at + 1] & 63);
      at += 2;
    } else if (ch >= 0xc0) {
      if (!text[at]) {
        SetLastError(13);
        return 0;
      }
      ch = (ch & 31) << 6 | ((uint8_t)text[at++] & 63);
    }
    title[n++] = (WCHAR)ch;
  }
  title[n] = 0;
  return n;
}
DWORD W32API GetConsoleTitleA(char *title, DWORD capacity) {
  if (!title || !capacity) {
    SetLastError(87);
    return 0;
  }
  WCHAR wide[260];
  DWORD count = GetConsoleTitleW(wide, 260);
  if (!count) {
    title[0] = 0;
    return 0;
  }
  if (count >= capacity)
    count = capacity - 1;
  if (count &&
      !WideCharToMultiByte(1252, 0, wide, (int)count, title, (int)count, 0, 0))
    return 0;
  title[count] = 0;
  return count;
}

/* fx-cfgloss round 2: CreateFile of CON, CONIN$ or CONOUT$ in a console
 * process opens its console (Microsoft Learn CreateFile, "Consoles"). The
 * process's console handles are KERNEL32's two pseudo-handles; each such
 * open is counted, so that closing it leaves the standard handles open. */
static uint32_t console_opens[2];
HANDLE k32_console_open(int output) {
  if (!k32_console_active()) {
    SetLastError(6); /* ERROR_INVALID_HANDLE: Wine 10.0 server/console.c */
    return K32_INVALID;
  }
  __atomic_fetch_add(&console_opens[!!output], 1, __ATOMIC_ACQ_REL);
  return (HANDLE)(uintptr_t)(output ? W32C_OUTPUT_HANDLE : W32C_INPUT_HANDLE);
}
BOOL k32_console_close(HANDLE h) {
  int slot = handle_value(h) == W32C_INPUT_HANDLE ? 0 : handle_value(h) == W32C_OUTPUT_HANDLE ? 1 : -1;
  if (slot >= 0) {
    uint32_t n = __atomic_load_n(&console_opens[slot], __ATOMIC_ACQUIRE);
    while (n && !__atomic_compare_exchange_n(&console_opens[slot], &n, n - 1, 0, __ATOMIC_ACQ_REL,
                                             __ATOMIC_ACQUIRE)) {
    }
    if (n)
      return 1;
  }
  struct w32r_reply r = {0};
  return result(
      call(W32C_HANDLE_CLOSE, handle_value(h), 0, 0, 0, 0, 0, 0, 0, 0, &r));
}
