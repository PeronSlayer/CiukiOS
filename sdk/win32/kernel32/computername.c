/* The computer name: GetComputerName reads it, SetComputerName stores the new one.
 *
 * Windows 98 keeps one name, HKLM\System\CurrentControlSet\Control\ComputerName\
 * ComputerName (Windows 98 Resource Kit, chapters 18 and 21: the name is "up to
 * 15 characters long, with no blank spaces" and "can contain only alphanumeric
 * characters" and ! @ # $ % ^ & ( ) - _ ' { } . ~); Microsoft Learn
 * SetComputerName: the name "is established at system startup, when the system
 * reads it from the registry", so a change applies after a restart.
 *
 * Ported from Wine 10.0 dlls/kernelbase/registry.c (GetComputerNameExW reads
 * ...\ComputerName\ActiveComputerName\ComputerName; SetComputerNameExW writes
 * ...\ComputerName\ComputerName\ComputerName) and dlls/kernel32/computername.c
 * (GetComputerNameA/W buffer rules, ERROR_BUFFER_OVERFLOW). Wine's
 * DnsHostnameToComputerNameExW rewrites a bad name; Windows 98 refuses it
 * (ERROR_INVALID_PARAMETER), so the Windows 98 character set is a check here.
 * The registry is the CiukiOS Win32 registry service (apps/w32srv), reached the
 * way ADVAPI32 reaches it. LGPL-2.1-or-later. */
#include <w32/kernel32.h>
#include <w32/server.h>
#define CN_ACTIVE "System\\CurrentControlSet\\Control\\ComputerName\\ActiveComputerName"
#define CN_PENDING "System\\CurrentControlSet\\Control\\ComputerName\\ComputerName"
#define CN_VALUE "ComputerName"
#define CN_MAX 15u
#define CN_TRANSPORT 0x80000000u   /* the registry service did not answer */
/* One request; the reply tail (value bytes) is copied to `tail`. */
static DWORD cn_call(unsigned op, DWORD key, DWORD access, DWORD type, const char *path,
                     const char *name, const void *data, DWORD data_bytes,
                     struct w32r_reply *reply, uint8_t *tail, DWORD tail_cap) {
  uint8_t request[sizeof(struct w32r_request) + 160 + 2 * (CN_MAX + 1)];
  uint8_t response[sizeof(struct w32r_reply) + 2 * (CN_MAX + 1) + 8];
  DWORD path_bytes = 1, name_bytes = 1;
  while (path && path[path_bytes - 1]) path_bytes++;
  while (name && name[name_bytes - 1]) name_bytes++;
  if (path_bytes > 160 || name_bytes > 40 || data_bytes > 2 * (CN_MAX + 1)) return 87;
  struct w32r_request q = {W32R_VERSION, op, key, 0, type, access, 0, path_bytes, name_bytes, data_bytes};
  w32_copy(request, &q, sizeof(q));
  uint8_t *at = request + sizeof(q);
  at[0] = 0;
  if (path) w32_copy(at, path, path_bytes);
  at += path_bytes;
  at[0] = 0;
  if (name) w32_copy(at, name, name_bytes);
  at += name_bytes;
  if (data_bytes) w32_copy(at, data, data_bytes);
  DWORD used = 0;
  DWORD e = w32_server_exchange(request, (DWORD)(at + data_bytes - request), response, sizeof(response), &used);
  if (e || used < sizeof(*reply)) return CN_TRANSPORT;
  w32_copy(reply, response, sizeof(*reply));
  if (reply->version != W32R_VERSION) return CN_TRANSPORT;
  if (reply->error) return reply->error;
  DWORD names = reply->name_bytes ? reply->name_bytes + 1 : 0;
  if (reply->data_bytes > tail_cap || used != sizeof(*reply) + names + reply->data_bytes) return CN_TRANSPORT;
  if (reply->data_bytes) w32_copy(tail, response + sizeof(*reply) + names, reply->data_bytes);
  return 0;
}
/* The string value of `key`: 1 read (ASCII, at most 15), 0 absent or unreadable. */
static DWORD cn_read_key(const char *key, char *out) {
  struct w32r_reply r;
  uint8_t tail[2 * (CN_MAX + 1) + 8];
  DWORD e = cn_call(W32R_OPEN, W32R_HKLM, 0x20019u, 0, key, 0, 0, 0, &r, tail, sizeof(tail));
  if (e) return e;
  DWORD handle = r.key;
  e = cn_call(W32R_QUERY, handle, 0, 0, 0, CN_VALUE, 0, 0, &r, tail, sizeof(tail));
  struct w32r_reply ignored;
  cn_call(W32R_CLOSE, handle, 0, 0, 0, 0, 0, 0, &ignored, tail, sizeof(tail));
  if (e) return e;
  if (r.type != 1 || r.data_bytes < 4 || (r.data_bytes & 1)) return 13;   /* ERROR_INVALID_DATA */
  DWORD chars = r.data_bytes / 2 - 1;
  if (chars < 1 || chars > CN_MAX || tail[r.data_bytes - 1] || tail[r.data_bytes - 2]) return 13;
  for (DWORD i = 0; i < chars; i++) {
    if (tail[2 * i + 1] || tail[2 * i] < 33 || tail[2 * i] > 126) return 13;
    out[i] = (char)tail[2 * i];
  }
  out[chars] = 0;
  return 0;
}
/* The active name (read at start-up by the registry service), else the stored one. */
int k32_computer_name_read(char *out) {
  DWORD e = cn_read_key(CN_ACTIVE, out);
  if (e == 2 || e == 3) e = cn_read_key(CN_PENDING, out);   /* no ActiveComputerName key or value */
  return !e;
}
/* Windows 98 Resource Kit: alphanumerics and ! @ # $ % ^ & ( ) - _ ' { } . ~ ;
 * no blanks; 1 to MAX_COMPUTERNAME_LENGTH (15) characters. Stored in upper case
 * (Wine DnsHostnameToComputerNameExW, NT). Returns the length, 0 for a bad name. */
static DWORD cn_valid(const WCHAR *name, char *out) {
  if (!name) return 0;
  DWORD n = 0;
  for (; name[n]; n++) {
    WCHAR c = name[n];
    if (n >= CN_MAX) return 0;
    if (c >= 'a' && c <= 'z') c = (WCHAR)(c - 32);
    int ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    for (const char *p = "!@#$%^&()-_'{}.~"; !ok && *p; p++) ok = c == (WCHAR)*p;
    if (!ok) return 0;
    out[n] = (char)c;
  }
  out[n] = 0;
  return n;
}
BOOL W32API SetComputerNameW(const WCHAR *name) {
  char upper[CN_MAX + 1];
  DWORD n = cn_valid(name, upper);
  if (!n) { SetLastError(87); return 0; }
  uint8_t data[2 * (CN_MAX + 1)];
  for (DWORD i = 0; i <= n; i++) { data[2 * i] = (uint8_t)upper[i]; data[2 * i + 1] = 0; }
  struct w32r_reply r;
  uint8_t tail[8];
  DWORD e = cn_call(W32R_CREATE, W32R_HKLM, 0xf003fu, 0, CN_PENDING, 0, 0, 0, &r, tail, sizeof(tail));
  if (e) { SetLastError(e == CN_TRANSPORT ? 1062 : e); return 0; }   /* ERROR_SERVICE_NOT_ACTIVE */
  DWORD handle = r.key;
  e = cn_call(W32R_SET, handle, 0, 1, 0, CN_VALUE, data, 2 * (n + 1), &r, tail, sizeof(tail));
  cn_call(W32R_CLOSE, handle, 0, 0, 0, 0, 0, 0, &r, tail, sizeof(tail));
  if (e) { SetLastError(e == CN_TRANSPORT ? 1062 : e); return 0; }
  return 1;
}
BOOL W32API SetComputerNameA(const char *name) {
  WCHAR wide[CN_MAX + 2];
  if (!name) { SetLastError(87); return 0; }
  DWORD n = 0;
  for (; name[n]; n++) {
    if (n > CN_MAX || (uint8_t)name[n] > 126) { SetLastError(87); return 0; }
    wide[n] = (uint8_t)name[n];
  }
  wide[n] = 0;
  return SetComputerNameW(wide);
}
