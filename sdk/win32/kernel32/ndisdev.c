/* fx-ndis round 31 (lead decision 4): an NDIS driver's control device as a
 * Win32 program reaches it. A miniport or intermediate driver that calls
 * NdisMRegisterDevice creates \Device\<name> and the symbolic link
 * \DosDevices\<link>; user mode opens it as \\.\<link> with CreateFile,
 * sends DeviceIoControl requests and closes it with CloseHandle, which the
 * I/O manager turns into IRP_MJ_CREATE, IRP_MJ_DEVICE_CONTROL and
 * IRP_MJ_CLEANUP/IRP_MJ_CLOSE (Microsoft "NdisMRegisterDevice", "Introduction
 * to I/O Control Codes", "Buffer Descriptions for I/O Control Codes";
 * Wine 10.0 kernelbase DeviceIoControl -> NtDeviceIoControlFile). CiukiOS
 * serves the three through call 108 (CIUKI_SYS_NDIS_DEVICE, abi.h): the
 * kernel builds the IRPs in the driver's isolated host.
 *
 * Handles are kernel32-private values, 3 modulo 4 (never a kernel object
 * handle or a native standard handle, as the console's buffer handles),
 * mapped to the kernel's process-bound handle. CreateFile tries a \\.\ name
 * here first; a name no NDIS driver registered falls through to the file
 * system's \\.\ devices as before. Requests complete synchronously; with an
 * OVERLAPPED the result is also stored in it and its event signalled, as a
 * request that completed at once (ERROR_IO_PENDING is never returned).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <w32/kernel32.h>
#include <ciuki/abi.h>
extern int32_t k32_native_call(uint32_t op, uintptr_t ebx, uintptr_t ecx, uint32_t edx);
extern BOOL W32API SetEvent(HANDLE);
#define K32_NDISDEV_MAX 64u
#define K32_NDISDEV_HANDLE(n) (0x7fffe003u + 4u * (uint32_t)(n))
static volatile uint32_t ndisdev_kernel[K32_NDISDEV_MAX];   /* 0: free */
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
HANDLE k32_ndisdev_open(const char *name, DWORD access, DWORD share)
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
BOOL k32_ndisdev_ioctl(HANDLE h, DWORD code, void *in, DWORD in_size, void *out, DWORD out_size, DWORD *done, OVERLAPPED *ov)
{
  int n = slot_of(h);
  if (done) *done = 0;
  if (n < 0) { SetLastError(6); return 0; }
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
  if (e < 0) { SetLastError(error_of(e)); return 0; }
  /* NtDeviceIoControlFile's result: the bytes the driver reported in
   * IoStatus.Information (as written to the caller's buffer), an error
   * status as its Win32 error; STATUS_BUFFER_OVERFLOW (a warning) returns
   * FALSE with ERROR_MORE_DATA and the partial data (Wine kernelbase). */
  if (done) *done = r.output_written;
  if (ov) {
    ov->internal = r.status;
    ov->internal_high = r.output_written;
    if (ov->event) SetEvent(ov->event);
  }
  if (r.status & 0x80000000u) { SetLastError(RtlNtStatusToDosError(r.status)); return 0; }
  SetLastError(0);
  return 1;
}
