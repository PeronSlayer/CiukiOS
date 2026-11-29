/* fx-ndis round 31 (lead decision 4): kernel32's \\.\ handles of NDIS
 * control devices (sdk/win32/kernel32/ndisdev.c) over a scripted call 108.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "sdk/win32/kernel32/ndisdev.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static DWORD last_error;
void W32API SetLastError(DWORD e) { last_error = e; }
DWORD W32API GetLastError(void) { return last_error; }
ULONG W32API RtlNtStatusToDosError(NTSTATUS s)
{ return (uint32_t)s == 0xc0000010u ? 1u : (uint32_t)s == 0x80000005u ? 234u : (uint32_t)s == 0xc0000022u ? 5u : 317u; }
static unsigned events;
BOOL W32API SetEvent(HANDLE h) { assert(h == (HANDLE)(uintptr_t)0x44); events++; return 1; }
/* The scripted kernel: one device "ANSCTL"; handles 7, 8, ... */
static struct { int32_t result; uint32_t status, written, next, opened, closed, last_code, last_in, last_out; char name[64]; } k = {.next = 7};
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
    if (strcmp(r->name, "ANSCTL")) return -2;
    if (!(k.status & 0x80000000u)) { r->handle = k.next++; k.opened++; }
  } else if (r->operation == CIUKI_NDIS_DEVICE_IOCTL) {
    k.last_code = r->code; k.last_in = r->input_bytes; k.last_out = r->output_bytes;
    if (r->output_bytes) { memset((void *)(uintptr_t)r->output, 0x5a, k.written); r->output_written = k.written; }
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
  HANDLE h = k32_ndisdev_open("\\\\.\\ANSCTL", 0xc0000000u, 0);
  assert(h != K32_INVALID && ((uint32_t)(uintptr_t)h & 3u) == 3u && k32_ndisdev_handle(h) && k.opened == 1 && !strcmp(k.name, "ANSCTL"));
  assert(k32_ndisdev_open("\\\\.\\OTHER", 0, 0) == K32_INVALID && last_error == 2);
  k.status = 0xc0000022u; assert(k32_ndisdev_open("\\\\.\\ANSCTL", 0, 0) == K32_INVALID && last_error == 5); k.status = 0;
  k.result = -1; assert(k32_ndisdev_open("\\\\.\\ANSCTL", 0, 0) == K32_INVALID && last_error == 5); k.result = 0;   /* EPERM */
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
  for (unsigned i = 0; i < 64; i++) { many[i] = k32_ndisdev_open("\\\\.\\ANSCTL", 0, 0); assert(many[i] != K32_INVALID); }
  assert(k32_ndisdev_open("\\\\.\\ANSCTL", 0, 0) == K32_INVALID && last_error == 4);
  assert(k32_ndisdev_close(many[10]) && k32_ndisdev_open("\\\\.\\ANSCTL", 0, 0) == many[10]);
  for (unsigned i = 0; i < 64; i++) assert(k32_ndisdev_close(many[i])); checks++;
  printf("PASS fx-ndis round 31 kernel32 NDIS control devices (%u checks)\n", checks);
  return 0;
}
