/* Exercise the exact private API-boundary encoder used by CreateProcess,
 * FreeLibrary and ExitProcess, independent of observer import resolution. */
#include <w32/kernel32.h>
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "../../../sdk/win32/kernel32/trace_checkpoint.h"
static struct ciuki_w32_compat compat;
static DWORD error=123;
static unsigned calls;
const struct ciuki_w32_compat *w32_shim_current(void){return &compat;}
DWORD W32API GetLastError(void){return error;}
void W32API SetLastError(DWORD value){error=value;}
int32_t w32_ciuki_call(void *record,uint32_t bytes){
  struct ciuki_w32_diagnostic *a=record;struct ciuki_w32_trace r;
  assert(bytes==sizeof(*a)&&a->header.size==sizeof(*a)&&a->kind==CIUKI_W32_DIAG_TRACE);
  memcpy(&r,a->payload,sizeof(r));assert(r.event==CIUKI_W32_TRACE_ENTER&&!r.id);
  assert(!strcmp(r.module,"kernel32.dll")&&r.value[4]==1&&r.value[9]==123&&r.value[13]==1);
  assert(!strcmp(r.symbol,calls==0?"FreeLibrary":calls==1?"CreateProcessA":"ExitProcess"));
  assert(r.value[0]==(calls==0?0x10000000u:calls==1?0x30u:0xfeedfaceu));
  calls++;error=999;return 0;
}
int main(void){
  k32_trace_before("FreeLibrary",0x10000000);assert(!calls&&error==123);
  compat.mask=W32_SHIM_BIT(W32_SH_VERSION);k32_trace_before("FreeLibrary",0x10000000);assert(!calls);
  compat.mask|=W32_SHIM_BIT(W32_SH_SECDRV);
  k32_trace_before("FreeLibrary",0x10000000);k32_trace_before("CreateProcessA",0x30);k32_trace_before("ExitProcess",0xfeedface);
  assert(calls==3&&error==123);
  puts("PASS R18 API boundary: independent of ordinal/dynamic imports, numeric arguments, no unshimmed call and LastError preserved");
}
