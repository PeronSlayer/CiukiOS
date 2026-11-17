/* Private UTF-16 file/resource adapter over existing F5 endpoints.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
struct w32_resource_info {
  uintptr_t type, name, language;
};
HANDLE wa_file_open_mode(const void *name, int wide, uint32_t access, uint32_t disposition);
HANDLE wa_file_open(const void *name, int wide) {
  return wa_file_open_mode(name, wide, 0x80000000u, 3);
}
/* fx-w32exports: mmioOpen MMIO_WRITE/MMIO_READWRITE (with MMIO_CREATE) opens
 * for writing; reads keep sharing everything, writers share reading. */
HANDLE wa_file_open_mode(const void *name, int wide, uint32_t access, uint32_t disposition) {
  uint32_t share = (access & 0x40000000u) ? 1u : 7u;
  if (!wide)
    return CreateFileA(name, access, share, 0, disposition, 0, 0);
  if (!name)
    return K32_INVALID;
  const WCHAR *p = name;
  char path[778];
  uint32_t at = 0;
  for (unsigned i = 0;; i++) {
    uint32_t c = p[i];
    if (!c) {
      path[at] = 0;
      break;
    }
    if (i >= 259 || (c >= 0xd800 && c <= 0xdfff))
      return K32_INVALID;
    unsigned n = c < 0x80 ? 1 : c < 0x800 ? 2 : 3;
    if (at + n >= sizeof(path))
      return K32_INVALID;
    if (n == 1)
      path[at++] = (char)c;
    else {
      if (n == 3)
        path[at++] = (char)(0xe0 | (c >> 12));
      path[at++] =
          (char)((n == 3 ? 0x80 : 0xc0) | ((c >> 6) & (n == 3 ? 63 : 31)));
      path[at++] = (char)(0x80 | (c & 63));
    }
  }
  struct ciuki_w32_file_args a = {.action = W32_F_OPEN,
                                  .path = K32_PTR(path),
                                  .access = access,
                                  .share = share,
                                  .disposition = disposition};
  a.header = K32_HEADER(W32_FILE, a);
  return w32_ciuki_call(&a, sizeof(a)) || a.error ? K32_INVALID
                                                  : (HANDLE)(uintptr_t)a.result;
}
/* fx-l10n: FindResourceW, as Windows PlaySound/mmioOpen do: the language is
 * the user's UI language (formerly a fixed 0x409). */
extern void *W32API FindResourceW(void *, const WCHAR *, const WCHAR *);
void *wa_resource_w(void *module, const WCHAR *name) {
  static const WCHAR type[] = {'W', 'A', 'V', 'E', 0};
  if (!module)
    module = NtCurrentTeb()->ProcessEnvironmentBlock->ImageBaseAddress;
  return FindResourceW(module, name, type);
}
