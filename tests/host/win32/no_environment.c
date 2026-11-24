/* No profile in host harnesses that do not link production kernel32.
 * Printing consequently uses the machine queue (CP_ROOT).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/gdi32.h>

void W32API SetLastError(DWORD);
const char *w32_host_environment(const char *) __attribute__((weak));

DWORD W32API GetEnvironmentVariableA(const char *name, char *out, DWORD bytes) {
  const char *value=w32_host_environment ? w32_host_environment(name):0;
  if(value) {
    DWORD n=0;while(value[n])n++;
    if(bytes<=n)return n+1;
    for(DWORD i=0;i<=n;i++)out[i]=value[i];return n;
  }
  SetLastError(203); /* ERROR_ENVVAR_NOT_FOUND */
  return 0;
}
