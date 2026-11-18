/* fx-installers: the Windows 98 SE version identity installers read.
 * GetVersion packs (platform ^ 2) << 14 into the high word and the build
 * only on NT (Wine dlls/kernelbase/version.c); Windows 9x answers only the
 * 148-byte OSVERSIONINFOA (Microsoft KB 189249) with dwBuildNumber =
 * major.minor in the high word, build in the low word (Wine ntdll
 * version.c: Windows 98 SE 0x040A08AE " A "). The NT shims keep the EX
 * record (shims_test.c covers Windows XP).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <w32/kernel32.h>
#include <w32/shims.h>
static DWORD last;
static unsigned shim; /* 0 none, 1 Windows 95, 2 Windows Me, 3 NT 4.0 */
static struct w32_teb teb;
_Thread_local struct w32_teb *w32_model_teb=&teb;
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"version identity %u: %s\n",__LINE__,#c);exit(1); } } while (0)
DWORD W32API GetLastError(void){return last;}
void W32API SetLastError(DWORD n){last=n;}
int k32_status(int32_t s){return s==0;}
void *w32_copy(void *a,const void *b,ULONG n){return memmove(a,b,n);}
void *w32_fill(void *a,uint8_t b,ULONG n){return memset(a,b,n);}
ULONG w32_strlen(const char *s){return s?(ULONG)strlen(s):0;}
void w32_diag(const char *e,const char *m,const char *n){(void)e;(void)m;(void)n;}
static struct ciuki_w32_compat compat;
const struct ciuki_w32_compat *w32_shim_current(void){return &compat;}
/* The kernel record of src/kernel/proc/win32/records.c w32_identity. */
int32_t w32_ciuki_call(void *record,uint32_t n) {
  CHECK(n==sizeof(struct ciuki_w32_identity));struct ciuki_w32_identity *a=record;
  CHECK(a->header.operation==W32_IDENTITY);
  memset((uint8_t *)a+16,0,sizeof(*a)-16);
  a->major=4;a->minor=10;a->build=2222;a->platform=1;a->get_version=0xC0000A04u;a->directx=0x0007000a;
  memcpy(a->csd," A ",4);return 0;
}
void w32_shim_version(struct ciuki_w32_identity *a){
  static const uint32_t v[3][4]={{4,0,950,1},{4,90,3000,1},{4,0,1381,2}};
  if(!shim)return;
  a->major=v[shim-1][0];a->minor=v[shim-1][1];a->build=v[shim-1][2];a->platform=v[shim-1][3];
}
extern DWORD W32API GetVersion(void);
extern BOOL W32API GetVersionExA(OSVERSIONINFOA *);
int main(void) {
  CHECK(GetVersion()==0xC0000A04u);          /* bit 31 Windows 9x, bit 30 not Win32s */
  CHECK(GetVersion()&0x40000000u);
  OSVERSIONINFOA v;memset(&v,0xa5,sizeof(v));v.size=sizeof(v);
  CHECK(GetVersionExA(&v)&&v.major==4&&v.minor==10&&v.platform==1&&v.build==0x040A08AEu&&(v.build&0xffff)==2222&&!strcmp(v.csd," A "));
  OSVERSIONINFOEXA x;memset(&x,0x5a,sizeof(x));x.base.size=sizeof(x);last=0;
  CHECK(!GetVersionExA(&x.base)&&last==87&&x.base.major==0x5a5a5a5au&&x.product==0x5a); /* untouched, as on Windows 98 */
  /* The MSDN sample's retry with the short record succeeds. */
  x.base.size=sizeof(OSVERSIONINFOA);CHECK(GetVersionExA(&x.base)&&x.base.build==0x040A08AEu);
  v.size=sizeof(v)+1;CHECK(!GetVersionExA(&v)&&last==87);
  shim=1;CHECK(GetVersion()==0xC0000004u);v.size=sizeof(v);
  CHECK(GetVersionExA(&v)&&v.build==0x040003B6u&&v.platform==1);
  shim=2;CHECK(GetVersion()==0xC0005A04u);CHECK(GetVersionExA(&v)&&v.build==0x045A0BB8u);
  shim=3;CHECK(GetVersion()==0x05650004u);                  /* NT 4.0: build 1381 in the high word */
  CHECK(GetVersionExA(&v)&&v.build==1381&&v.platform==2);
  x.base.size=sizeof(x);CHECK(GetVersionExA(&x.base)&&x.base.build==1381&&x.product==1);
  puts("PASS fx-installers version identity: GetVersion 0xC0000A04, 9x build 0x040A08AE, EX refused on 9x, shims 95/Me/NT4");
  return 0;
}
