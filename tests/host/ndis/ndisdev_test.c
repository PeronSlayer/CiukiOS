/* fx-ndis round 31 (lead decision 4): kernel32's \\.\ handles of NDIS
 * control devices (sdk/win32/kernel32/ndisdev.c) over a scripted call 110.
 * Round 32: overlapped handles (ERROR_IO_PENDING, the worker's WAIT
 * completing the OVERLAPPED), CancelIo/CancelIoEx, the NTSTATUS mapping of
 * GetOverlappedResult.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "sdk/win32/kernel32/ndisdev.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static DWORD last_error;
void W32API SetLastError(DWORD e) { last_error = e; }
DWORD W32API GetLastError(void) { return last_error; }
ULONG W32API RtlNtStatusToDosError(NTSTATUS s)
{ return (uint32_t)s == 0xc0000010u ? 1u : (uint32_t)s == 0x80000005u ? 234u : (uint32_t)s == 0xc0000022u ? 5u :
         (uint32_t)s == 0xc0000120u ? 995u : 317u; }
static unsigned events, resets;
BOOL W32API SetEvent(HANDLE h) { assert(h == (HANDLE)(uintptr_t)0x44); events++; return 1; }
BOOL W32API ResetEvent(HANDLE h) { assert(h == (HANDLE)(uintptr_t)0x44); resets++; return 1; }
DWORD W32API GetCurrentThreadId(void) { return 5; }
/* Round 32: worker threads run when the test says (the I/O completes later). */
static struct { DWORD (W32API *fn)(void *); void *arg; } workers[8];
static unsigned worker_count;
static int no_threads;
HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *sa, DWORD stack, DWORD (W32API *fn)(void *), void *arg, DWORD flags, DWORD *id)
{
  (void)sa; (void)stack; (void)flags; (void)id;
  if (no_threads) return 0;
  assert(worker_count < 8); workers[worker_count].fn = fn; workers[worker_count].arg = arg; worker_count++;
  return (HANDLE)(uintptr_t)0x99;
}
BOOL W32API CloseHandle(HANDLE h) { assert(h == (HANDLE)(uintptr_t)0x99); return 1; }
static void run_workers(void) { for (unsigned i = 0; i < worker_count; i++) workers[i].fn(workers[i].arg); worker_count = 0; }
/* The scripted kernel: one device "ANSCTL"; handles 7, 8, ... */
static struct { int32_t result; uint32_t status, written, next, opened, closed, last_code, last_in, last_out, last_flags; char name[64];
                uint32_t pend, wait_status, wait_info, waits, last_wait, cancels, cancel_status, cancel_request, cancel_flags, cancel_handle;
                int32_t wait_result; } k = {.next = 7};
int32_t k32_native_call(uint32_t op, uintptr_t ebx, uintptr_t ecx, uint32_t edx)
{
  (void)edx;
  assert(op == CIUKI_SYS_NDIS_DEVICE && ecx == sizeof(struct ciuki_ndis_device));
  struct ciuki_ndis_device *r = (struct ciuki_ndis_device *)ebx;
  assert(r->version == CIUKI_NDIS_DEVICE_VERSION && r->size == sizeof(*r));
  if (k.result) return k.result;
  r->status = k.status;
  if (r->operation == CIUKI_NDIS_DEVICE_OPEN) {
    snprintf(k.name, sizeof(k.name), "%s", r->name);
    k.last_flags = r->flags;
    if (strcmp(r->name, "ANSCTL")) return -2;
    if (!(k.status & 0x80000000u)) { r->handle = k.next++; k.opened++; }
  } else if (r->operation == CIUKI_NDIS_DEVICE_IOCTL) {
    k.last_code = r->code; k.last_in = r->input_bytes; k.last_out = r->output_bytes;
    if (k.pend) { r->status = 0x103u; r->request = k.pend; k.pend = 0; return 0; }   /* pended on an overlapped handle */
    if (r->output_bytes) { memset((void *)(uintptr_t)r->output, 0x5a, k.written); r->output_written = k.written; }
    r->information = k.written;
  } else if (r->operation == CIUKI_NDIS_DEVICE_WAIT) {
    k.waits++; k.last_wait = r->request;
    if (k.wait_result) return k.wait_result;
    r->status = k.wait_status; r->information = k.wait_info; r->output_written = k.wait_info;
  } else if (r->operation == CIUKI_NDIS_DEVICE_CANCEL) {
    k.cancels++; k.cancel_request = r->request; k.cancel_flags = r->flags; k.cancel_handle = r->handle;
    r->status = k.cancel_status;
  } else if (r->operation == CIUKI_NDIS_DEVICE_CLOSE) k.closed++;
  return 0;
}
int main(void)
{
  unsigned checks = 0;
  /* Names: \\.\X (or //./X), one component; drives, DOS devices, disks, pipes are not ours. */
  assert(k32_ndisdev_name("\\\\.\\ANSCTL") && k32_ndisdev_name("//./ansctl") && k32_ndisdev_name("\\\\.\\Packet_{1234}"));
  static const char *const not_ours[] = {"C:\\x", "\\\\.\\", "\\\\.\\A:", "\\\\.\\COM1", "\\\\.\\lpt2", "\\\\.\\NUL", "\\\\.\\con",
                                         "\\\\.\\PhysicalDrive0", "\\\\.\\PIPE\\x", "\\\\.\\MAILSLOT\\y", "\\\\server\\share", NULL};
  for (unsigned i = 0; not_ours[i]; i++) assert(!k32_ndisdev_name(not_ours[i]));
  char longer[80]; memset(longer, 'a', sizeof(longer)); memcpy(longer, "\\\\.\\", 4); longer[4 + 64] = 0;
  assert(!k32_ndisdev_name(longer)); assert(!k32_ndisdev_name(NULL)); checks++;
  /* Open, an unknown name (ERROR_FILE_NOT_FOUND, so CreateFile falls through), a driver refusing CREATE. */
  HANDLE h = k32_ndisdev_open("\\\\.\\ANSCTL", 0xc0000000u, 0, 0);
  assert(h != K32_INVALID && ((uint32_t)(uintptr_t)h & 3u) == 3u && k32_ndisdev_handle(h) && k.opened == 1 && !strcmp(k.name, "ANSCTL"));
  assert(k32_ndisdev_open("\\\\.\\OTHER", 0, 0, 0) == K32_INVALID && last_error == 2);
  k.status = 0xc0000022u; assert(k32_ndisdev_open("\\\\.\\ANSCTL", 0, 0, 0) == K32_INVALID && last_error == 5); k.status = 0;
  k.result = -1; assert(k32_ndisdev_open("\\\\.\\ANSCTL", 0, 0, 0) == K32_INVALID && last_error == 5); k.result = 0;   /* EPERM */
  assert(!k32_ndisdev_handle((HANDLE)(uintptr_t)0x7fffe007u) && !k32_ndisdev_handle((HANDLE)(uintptr_t)8)); checks++;
  /* DeviceIoControl: the bytes written, an error status, STATUS_BUFFER_OVERFLOW as ERROR_MORE_DATA, OVERLAPPED completed at once. */
  uint8_t in[16] = {1}, out[32]; DWORD done = 99;
  k.written = 20;
  assert(k32_ndisdev_ioctl(h, 0x00222000u, in, sizeof(in), out, sizeof(out), &done, NULL) && done == 20 && out[19] == 0x5a);
  assert(k.last_code == 0x00222000u && k.last_in == 16 && k.last_out == 32);
  k.status = 0xc0000010u; assert(!k32_ndisdev_ioctl(h, 1, NULL, 0, out, sizeof(out), &done, NULL) && last_error == 1);
  k.status = 0x80000005u; assert(!k32_ndisdev_ioctl(h, 1, NULL, 0, out, sizeof(out), &done, NULL) && last_error == 234 && done == 20);
  k.status = 0;
  OVERLAPPED ov; memset(&ov, 0, sizeof(ov)); ov.event = (HANDLE)(uintptr_t)0x44;
  assert(k32_ndisdev_ioctl(h, 2, NULL, 0, out, 8, &done, &ov) && ov.internal == 0 && ov.internal_high == 20 && events == 1);
  k.result = -7; assert(!k32_ndisdev_ioctl(h, 2, NULL, 0, out, 8, &done, NULL) && last_error == 87); k.result = 0;
  assert(!k32_ndisdev_ioctl((HANDLE)(uintptr_t)0x7fffe00bu, 2, NULL, 0, NULL, 0, &done, NULL) && last_error == 6); checks++;
  /* Close: the handle goes even when the driver fails; a second close is an invalid handle. */
  assert(k32_ndisdev_close(h) && k.closed == 1 && !k32_ndisdev_handle(h));
  assert(!k32_ndisdev_close(h) && last_error == 6); checks++;
  /* The table: 64 handles at most (ERROR_TOO_MANY_OPEN_FILES), slots reused. */
  HANDLE many[64];
  for (unsigned i = 0; i < 64; i++) { many[i] = k32_ndisdev_open("\\\\.\\ANSCTL", 0, 0, 0); assert(many[i] != K32_INVALID); }
  assert(k32_ndisdev_open("\\\\.\\ANSCTL", 0, 0, 0) == K32_INVALID && last_error == 4);
  assert(k32_ndisdev_close(many[10]) && k32_ndisdev_open("\\\\.\\ANSCTL", 0, 0, 0) == many[10]);
  for (unsigned i = 0; i < 64; i++) assert(k32_ndisdev_close(many[i])); checks++;
  /* Round 32: an overlapped handle (FILE_FLAG_OVERLAPPED). A pended request
   * returns ERROR_IO_PENDING with Internal STATUS_PENDING and the event
   * reset; CancelIoEx with its OVERLAPPED reaches IoCancelIrp of that
   * request; the worker's WAIT stores the NTSTATUS and sets the event;
   * GetOverlappedResult's mapping gives ERROR_OPERATION_ABORTED. */
  HANDLE o = k32_ndisdev_open("\\\\.\\ANSCTL", 0xc0000000u, 0, 0x40000000u);
  assert(o != K32_INVALID && k.last_flags == CIUKI_NDIS_DEVICE_OVERLAPPED);
  uint32_t kernel_o = k.next - 1;
  memset(&ov, 0, sizeof(ov)); ov.event = (HANDLE)(uintptr_t)0x44; events = resets = 0;
  k.pend = 41;
  assert(!k32_ndisdev_ioctl(o, 0x00222004u, in, 4, out, 8, &done, &ov) && last_error == 997 && done == 0);
  assert(ov.internal == 0x103u && resets == 1 && events == 0 && worker_count == 1 && k.waits == 0);
  BOOL ok = 0; OVERLAPPED other; memset(&other, 0, sizeof(other));
  assert(k32_ndisdev_cancel(o, &other, 1, &ok) && !ok && last_error == 1168 && k.cancels == 0);   /* not that OVERLAPPED */
  assert(k32_ndisdev_cancel(o, &ov, 1, &ok) && ok && k.cancels == 1 && k.cancel_request == 41 && k.cancel_handle == kernel_o);
  k.wait_status = 0xc0000120u; k.wait_info = 0;
  run_workers();
  assert(k.waits == 1 && k.last_wait == 41 && ov.internal == 0xc0000120u && ov.internal_high == 0 && events == 1);
  assert(k32_ndisdev_status_error(ov.internal) == 995);
  assert(k32_ndisdev_cancel(o, &ov, 1, &ok) && !ok && last_error == 1168 && k.cancels == 1);      /* completed: nothing left */
  /* Completed with data: Information as InternalHigh. */
  k.pend = 42; k.wait_status = 0; k.wait_info = 6;
  assert(!k32_ndisdev_ioctl(o, 0x00222004u, NULL, 0, out, 8, &done, &ov) && last_error == 997);
  run_workers(); assert(ov.internal == 0 && ov.internal_high == 6 && events == 2);
  /* A WAIT the kernel refuses (the host failed): ERROR_GEN_FAILURE in kernel32's encoding. */
  k.pend = 43; k.wait_result = -5;
  assert(!k32_ndisdev_ioctl(o, 0x00222004u, NULL, 0, out, 8, &done, &ov) && last_error == 997);
  run_workers(); assert(ov.internal == 0xc007001fu && events == 3); k.wait_result = 0;
  /* No OVERLAPPED on an overlapped handle: the call waits here (kernelbase waits on the handle). */
  k.pend = 44; k.wait_status = 0; k.wait_info = 3;
  assert(k32_ndisdev_ioctl(o, 0x00222004u, NULL, 0, out, 8, &done, NULL) && done == 3 && k.last_wait == 44 && worker_count == 0);
  /* No worker thread available: the same wait, then the OVERLAPPED completes. */
  no_threads = 1; k.pend = 45; k.wait_status = 0xc0000120u; k.wait_info = 0;
  assert(!k32_ndisdev_ioctl(o, 0x00222004u, NULL, 0, out, 8, &done, &ov) && last_error == 995 && ov.internal == 0xc0000120u);
  no_threads = 0;
  /* CancelIo: the calling thread's requests (CIUKI_NDIS_DEVICE_CANCEL_THREAD);
   * CancelIoEx(h, NULL): every request, ERROR_NOT_FOUND when none. */
  assert(k32_ndisdev_cancel(o, NULL, 0, &ok) && ok && k.cancel_flags == CIUKI_NDIS_DEVICE_CANCEL_THREAD && !k.cancel_request);
  k.cancel_status = 0xc0000225u;
  assert(k32_ndisdev_cancel(o, NULL, 1, &ok) && !ok && last_error == 1168 && !k.cancel_flags);
  k.cancel_status = 0;
  assert(!k32_ndisdev_cancel((HANDLE)(uintptr_t)0x123, NULL, 1, &ok));                           /* not ours */
  assert(k32_ndisdev_close(o)); checks++;
  printf("PASS fx-ndis round 31 kernel32 NDIS control devices (%u checks)\n", checks);
  printf("PASS fx-ndis round 32 kernel32 overlapped control I/O, CancelIo/CancelIoEx, NTSTATUS results\n");
  return 0;
}
