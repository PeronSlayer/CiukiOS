/* fx-ndis round 31 (lead decision 4): an NDIS driver's control device as a
 * Win32 program reaches it. A miniport or intermediate driver that calls
 * NdisMRegisterDevice creates \Device\<name> and the symbolic link
 * \DosDevices\<link>; user mode opens it as \\.\<link> with CreateFile,
 * sends DeviceIoControl requests and closes it with CloseHandle, which the
 * I/O manager turns into IRP_MJ_CREATE, IRP_MJ_DEVICE_CONTROL and
 * IRP_MJ_CLEANUP/IRP_MJ_CLOSE (Microsoft "NdisMRegisterDevice", "Introduction
 * to I/O Control Codes", "Buffer Descriptions for I/O Control Codes";
 * Wine 10.0 kernelbase DeviceIoControl -> NtDeviceIoControlFile). CiukiOS
 * serves the three through call 110 (CIUKI_SYS_NDIS_DEVICE, abi.h): the
 * kernel builds the IRPs in the driver's isolated host.
 *
 * Handles are kernel32-private values, 3 modulo 4 (never a kernel object
 * handle or a native standard handle, as the console's buffer handles),
 * mapped to the kernel's process-bound handle. CreateFile tries a \\.\ name
 * here first; a name no NDIS driver registered falls through to the file
 * system's \\.\ devices as before.
 *
 * fx-ndis round 32 (overlapped control-device I/O; docs/design/
 * ndis-user-host.md "Round 32: pended control IRPs, cancellation,
 * overlapped I/O"). A handle opened without FILE_FLAG_OVERLAPPED is
 * synchronous: DeviceIoControl waits for the driver, without a time bound,
 * and an OVERLAPPED it is given receives the result and its event is set
 * (NtDeviceIoControlFile on a synchronous file object). With
 * FILE_FLAG_OVERLAPPED a request the driver pended returns FALSE with
 * ERROR_IO_PENDING; OVERLAPPED.Internal holds STATUS_PENDING until a
 * worker thread, blocked in call 110's WAIT, stores the IoStatusBlock
 * (Internal = the NTSTATUS, InternalHigh = Information) and sets hEvent,
 * as the I/O manager completes it (Microsoft "Synchronous and Asynchronous
 * I/O", GetOverlappedResult; the worker is the pattern npipe.c and comm.c
 * use). Without an OVERLAPPED on such a handle the call waits, as
 * kernelbase waits on the file handle. CancelIo (the calling thread's
 * requests on the handle; it returns once they completed, NtCancelIoFile)
 * and CancelIoEx (every request on the handle, or the one with the given
 * OVERLAPPED; ERROR_NOT_FOUND when none) reach the kernel's IoCancelIrp;
 * GetOverlappedResult maps the stored NTSTATUS with RtlNtStatusToDosError
 * (k32_ndisdev_status_error). lpBytesReturned and InternalHigh are
 * IoStatus.Information, as NtDeviceIoControlFile reports them.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <w32/kernel32.h>
#include <ciuki/abi.h>
extern int32_t k32_native_call(uint32_t op, uintptr_t ebx, uintptr_t ecx, uint32_t edx);
extern BOOL W32API SetEvent(HANDLE);
extern BOOL W32API ResetEvent(HANDLE);
extern DWORD W32API GetCurrentThreadId(void);
#define K32_NDISDEV_MAX 64u
#define K32_NDISDEV_PENDING 64u
#define K32_NDISDEV_HANDLE(n) (0x7fffe003u + 4u * (uint32_t)(n))
#define K32_NDISDEV_STATUS_PENDING 0x103u
#define K32_NDISDEV_NOT_FOUND 0xc0000225u
#define K32_NDISDEV_FILE_FLAG_OVERLAPPED 0x40000000u
static volatile uint32_t ndisdev_kernel[K32_NDISDEV_MAX];   /* 0: free */
/* Overlapped requests the driver pended, until their worker completed them:
 * state 0 free, 1 being filled, 2 live. */
static struct {
  volatile uint32_t state;
  uint32_t kernel, request;
  OVERLAPPED *ov;
} ndisdev_pending[K32_NDISDEV_PENDING];
static uint32_t length_of(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static int same(const char *a, const char *b, uint32_t n)
{ for (uint32_t i = 0; i < n; i++) if (upper((unsigned char)a[i]) != upper((unsigned char)b[i])) return 0; return 1; }
static void wipe(void *p, uint32_t n) { for (uint32_t i = 0; i < n; i++) ((volatile uint8_t *)p)[i] = 0; }
/* "\\.\X" or "//./X" where X is one name: not a drive (A:), a DOS device
 * (CON, NUL, AUX, PRN, COMn, LPTn), PhysicalDriveN, PIPE\ or MAILSLOT\
 * (their own modules), and shorter than CIUKI_NDIS_DEVICE_NAME. */
int k32_ndisdev_name(const char *name)
{
  if (!name || !((name[0] == '\\' && name[1] == '\\' && name[2] == '.' && name[3] == '\\') ||
                 (name[0] == '/' && name[1] == '/' && name[2] == '.' && name[3] == '/'))) return 0;
  const char *x = name + 4;
  uint32_t n = length_of(x);
  if (!n || n >= CIUKI_NDIS_DEVICE_NAME) return 0;
  for (uint32_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)x[i];
    if (c < 0x21 || c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') return 0;
  }
  static const char *const reserved[] = {"CON", "NUL", "AUX", "PRN"};
  for (unsigned i = 0; i < 4; i++) if (n == 3 && same(x, reserved[i], 3)) return 0;
  if (n == 4 && (same(x, "COM", 3) || same(x, "LPT", 3)) && x[3] >= '1' && x[3] <= '9') return 0;
  if (n > 13 && same(x, "PhysicalDrive", 13)) return 0;
  return 1;
}
static int slot_of(HANDLE h)
{
  uint32_t v = (uint32_t)(uintptr_t)h;
  if (v < K32_NDISDEV_HANDLE(0) || v > K32_NDISDEV_HANDLE(K32_NDISDEV_MAX - 1) || (v & 3u) != 3u) return -1;
  uint32_t n = (v - K32_NDISDEV_HANDLE(0)) / 4u;
  return ndisdev_kernel[n] ? (int)n : -1;
}
int k32_ndisdev_handle(HANDLE h) { return slot_of(h) >= 0; }
static int call(struct ciuki_ndis_device *r)
{
  r->version = CIUKI_NDIS_DEVICE_VERSION;
  r->size = sizeof(*r);
  return k32_native_call(CIUKI_SYS_NDIS_DEVICE, (uintptr_t)r, sizeof(*r), 0);
}
/* errno of a refused call: ENOENT no such device (ERROR_FILE_NOT_FOUND),
 * EPERM/EACCES not an administrator (ERROR_ACCESS_DENIED), EBADF
 * (ERROR_INVALID_HANDLE), E2BIG (ERROR_INVALID_PARAMETER: a buffer over the
 * maximum), EFAULT (ERROR_NOACCESS), EBUSY (ERROR_BUSY), EIO and the rest
 * (ERROR_GEN_FAILURE: the driver's host failed). */
static DWORD error_of(int32_t e)
{
  switch (-e) {
  case 2: return 2;          /* ENOENT */
  case 1: case 13: return 5; /* EPERM, EACCES */
  case 9: return 6;          /* EBADF */
  case 7: case 22: return 87;/* E2BIG, EINVAL */
  case 14: return 998;       /* EFAULT */
  case 16: return 170;       /* EBUSY */
  default: return 31;        /* ERROR_GEN_FAILURE */
  }
}
/* GetOverlappedResult (npipe.c k32_overlapped_result) for an Internal that
 * is an NTSTATUS rather than kernel32's 0xc007xxxx encoding. */
DWORD k32_ndisdev_status_error(uintptr_t status) { return RtlNtStatusToDosError((NTSTATUS)status); }
HANDLE k32_ndisdev_open(const char *name, DWORD access, DWORD share, DWORD flags)
{
  unsigned n = 0;
  while (n < K32_NDISDEV_MAX && ndisdev_kernel[n]) n++;
  if (n == K32_NDISDEV_MAX) { SetLastError(4); return K32_INVALID; }   /* ERROR_TOO_MANY_OPEN_FILES */
  struct ciuki_ndis_device r;
  wipe(&r, sizeof(r));
  r.operation = CIUKI_NDIS_DEVICE_OPEN;
  const char *x = name + 4;
  uint32_t len = length_of(x);
  for (uint32_t i = 0; i < len; i++) r.name[i] = x[i];
  r.access = access;
  r.share = share;
  r.flags = (flags & K32_NDISDEV_FILE_FLAG_OVERLAPPED) ? CIUKI_NDIS_DEVICE_OVERLAPPED : 0;
  int32_t e = call(&r);
  if (e < 0) { SetLastError(error_of(e)); return K32_INVALID; }
  if (r.status & 0x80000000u) {
    /* The driver failed IRP_MJ_CREATE (the kernel closed the handle). */
    SetLastError(RtlNtStatusToDosError(r.status));
    return K32_INVALID;
  }
  if (!r.handle) { SetLastError(31); return K32_INVALID; }
  ndisdev_kernel[n] = r.handle;
  SetLastError(0);
  return (HANDLE)(uintptr_t)K32_NDISDEV_HANDLE(n);
}
BOOL k32_ndisdev_close(HANDLE h)
{
  int n = slot_of(h);
  if (n < 0) { SetLastError(6); return 0; }
  struct ciuki_ndis_device r;
  wipe(&r, sizeof(r));
  r.operation = CIUKI_NDIS_DEVICE_CLOSE;
  r.handle = ndisdev_kernel[n];
  ndisdev_kernel[n] = 0;                    /* the handle goes even when the driver fails its close */
  int32_t e = call(&r);
  if (e < 0) { SetLastError(error_of(e)); return 0; }
  return 1;
}
/* WAIT for a pended request: its IoStatusBlock, the output in the buffer
 * its DeviceIoControl named. A refused WAIT (the host failed) is ERROR_GEN_
 * FAILURE in kernel32's encoding. */
static uint32_t collect(uint32_t request, uint32_t *information)
{
  struct ciuki_ndis_device r;
  wipe(&r, sizeof(r));
  r.operation = CIUKI_NDIS_DEVICE_WAIT;
  r.request = request;
  int32_t e = call(&r);
  *information = e < 0 ? 0 : r.information;
  return e < 0 ? 0xc0070000u | error_of(e) : r.status;
}
static void complete(OVERLAPPED *ov, uint32_t status, uint32_t information)
{
  ov->internal_high = information;
  __atomic_store_n(&ov->internal, (uintptr_t)status, __ATOMIC_RELEASE);
  HANDLE event = (HANDLE)((uintptr_t)ov->event & ~(uintptr_t)1);
  if (event) SetEvent(event);
}
static DWORD W32API worker(void *arg)
{
  unsigned i = (unsigned)(uintptr_t)arg;
  uint32_t information = 0, status = collect(ndisdev_pending[i].request, &information);
  OVERLAPPED *ov = ndisdev_pending[i].ov;
  __atomic_store_n(&ndisdev_pending[i].state, 0u, __ATOMIC_RELEASE);
  complete(ov, status, information);
  return 0;
}
static BOOL result(uint32_t status, uint32_t information, DWORD *done)
{
  if (done) *done = information;
  if (status & 0x80000000u) {
    SetLastError((status & 0xffff0000u) == 0xc0070000u ? status & 0xffffu : RtlNtStatusToDosError(status));
    return 0;
  }
  SetLastError(0);
  return 1;
}
BOOL k32_ndisdev_ioctl(HANDLE h, DWORD code, void *in, DWORD in_size, void *out, DWORD out_size, DWORD *done, OVERLAPPED *ov)
{
  int n = slot_of(h);
  if (done) *done = 0;
  if (n < 0) { SetLastError(6); return 0; }
  if (ov) {
    /* kernelbase marks the OVERLAPPED pending; NtDeviceIoControlFile
     * clears its event before the request (ReactOS 0.4.15 iofunc.c). */
    ov->internal = K32_NDISDEV_STATUS_PENDING; ov->internal_high = 0;
    HANDLE event = (HANDLE)((uintptr_t)ov->event & ~(uintptr_t)1);
    if (event) ResetEvent(event);
  }
  struct ciuki_ndis_device r;
  wipe(&r, sizeof(r));
  r.operation = CIUKI_NDIS_DEVICE_IOCTL;
  r.handle = ndisdev_kernel[n];
  r.code = code;
  r.input = (uint32_t)(uintptr_t)in;
  r.input_bytes = in ? in_size : 0;
  r.output = (uint32_t)(uintptr_t)out;
  r.output_bytes = out ? out_size : 0;
  int32_t e = call(&r);
  if (e < 0) {
    if (ov) complete(ov, 0xc0070000u | error_of(e), 0);
    SetLastError(error_of(e)); return 0;
  }
  /* Only an overlapped handle's request comes back STATUS_PENDING (the
   * kernel waits for a synchronous one). */
  uint32_t status = r.status, information = r.information;
  if (status == K32_NDISDEV_STATUS_PENDING && r.request) {
    if (ov) {
      /* A worker waits for the IRP and completes the OVERLAPPED. */
      for (unsigned i = 0; i < K32_NDISDEV_PENDING; i++) {
        uint32_t expected = 0;
        if (!__atomic_compare_exchange_n(&ndisdev_pending[i].state, &expected, 1u, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) continue;
        ndisdev_pending[i].kernel = r.handle; ndisdev_pending[i].request = r.request; ndisdev_pending[i].ov = ov;
        __atomic_store_n(&ndisdev_pending[i].state, 2u, __ATOMIC_RELEASE);
        HANDLE thread = CreateThread(0, 0, worker, (void *)(uintptr_t)i, 0, 0);
        if (thread) { CloseHandle(thread); SetLastError(997); return 0; }   /* ERROR_IO_PENDING */
        __atomic_store_n(&ndisdev_pending[i].state, 0u, __ATOMIC_RELEASE);
        break;
      }
    }
    /* No OVERLAPPED (kernelbase waits on the file handle), or no worker
     * could be had: the result is waited for here. */
    status = collect(r.request, &information);
    if (ov) complete(ov, status, information);
    return result(status, information, done);
  }
  /* NtDeviceIoControlFile's result: IoStatus.Information as the bytes
   * returned, an error status as its Win32 error; STATUS_BUFFER_OVERFLOW (a
   * warning) returns FALSE with ERROR_MORE_DATA and the partial data (Wine
   * kernelbase). */
  if (ov) complete(ov, status, information);
  return result(status, information, done);
}
/* CancelIo (any_thread 0: the calling thread's requests on h, waiting for
 * their completion) and CancelIoEx (any_thread 1: every request on h, or
 * those with the OVERLAPPED ov). Returns 0 when h is not ours. */
int k32_ndisdev_cancel(HANDLE h, OVERLAPPED *ov, int any_thread, BOOL *ok)
{
  int n = slot_of(h);
  if (n < 0) return 0;
  struct ciuki_ndis_device r;
  if (!any_thread || !ov) {
    wipe(&r, sizeof(r));
    r.operation = CIUKI_NDIS_DEVICE_CANCEL;
    r.handle = ndisdev_kernel[n];
    r.flags = any_thread ? 0 : CIUKI_NDIS_DEVICE_CANCEL_THREAD;
    int32_t e = call(&r);
    if (e < 0) { SetLastError(error_of(e)); *ok = 0; return 1; }
    if (r.status == K32_NDISDEV_NOT_FOUND) { SetLastError(1168); *ok = 0; return 1; }   /* ERROR_NOT_FOUND */
    *ok = 1; return 1;
  }
  unsigned found = 0;
  for (unsigned i = 0; i < K32_NDISDEV_PENDING; i++) {
    if (__atomic_load_n(&ndisdev_pending[i].state, __ATOMIC_ACQUIRE) != 2u ||
        ndisdev_pending[i].kernel != ndisdev_kernel[n] || ndisdev_pending[i].ov != ov) continue;
    wipe(&r, sizeof(r));
    r.operation = CIUKI_NDIS_DEVICE_CANCEL;
    r.handle = ndisdev_kernel[n];
    r.request = ndisdev_pending[i].request;
    if (call(&r) == 0 && r.status != K32_NDISDEV_NOT_FOUND) found++;
  }
  if (!found) { SetLastError(1168); *ok = 0; return 1; }
  *ok = 1; return 1;
}
