/* fx-gap61 w32r3: GetComputerNameA/W and SetComputerNameA/W over a fake Win32 registry
 * service (the w32r_request wire of apps/w32srv). The registry is the only fake.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <w32/kernel32.h>
#include <w32/server.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"computer name %u: %s (error %u)\n",__LINE__,#c,last);exit(1); } } while (0)
static DWORD last;
DWORD W32API GetLastError(void){return last;}
void W32API SetLastError(DWORD n){last=n;}
void *w32_copy(void *a,const void *b,ULONG n){return memmove(a,b,n);}
void *w32_fill(void *a,uint8_t b,ULONG n){return memset(a,b,n);}
ULONG w32_strlen(const char *s){return s?(ULONG)strlen(s):0;}
int k32_status(int32_t s){return s==0;}
void w32_diag(const char *e,const char *m,const char *n){(void)e;(void)m;(void)n;}
int k32_computer_name_read(char *out);
BOOL W32API SetComputerNameA(const char *);
BOOL W32API SetComputerNameW(const WCHAR *);
BOOL W32API GetComputerNameA(char *, DWORD *);
BOOL W32API GetComputerNameW(WCHAR *, DWORD *);
/* The fake service: two keys, each with at most one string value. */
static struct { const char *path; int present; char value[40]; uint32_t bytes; } keys[2] = {
  {"System\\CurrentControlSet\\Control\\ComputerName\\ActiveComputerName",0,{0},0},
  {"System\\CurrentControlSet\\Control\\ComputerName\\ComputerName",0,{0},0}};
static int service_up = 1;
static uint32_t force_error;   /* the next registry request fails with this code */
static unsigned open_handles, requests;
uint32_t w32_server_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used) {
  requests++;
  if (!service_up) return 1;
  struct w32r_request q; memcpy(&q,in,sizeof(q));
  CHECK(q.version==W32R_VERSION && n==sizeof(q)+q.path_bytes+q.name_bytes+q.data_bytes);
  const char *path=(const char *)in+sizeof(q), *name=path+q.path_bytes, *data=name+q.name_bytes;
  struct w32r_reply r; memset(&r,0,sizeof(r)); r.version=W32R_VERSION;
  uint8_t reply[sizeof(r)+64]; uint32_t tail=0;
  int k = -1;
  if (force_error) { r.error=force_error; force_error=0; goto done; }
  if (q.op==W32R_OPEN || q.op==W32R_CREATE) {
    CHECK(q.key==W32R_HKLM);
    for (int i=0;i<2;i++) if (!strcmp(path,keys[i].path)) k=i;
    if (k<0) { r.error=2; goto done; }
    if (q.op==W32R_OPEN && !keys[k].present && k==0) { r.error=2; goto done; }   /* no ActiveComputerName yet */
    if (q.op==W32R_OPEN && !keys[k].present) { r.error=2; goto done; }
    if (q.op==W32R_CREATE) CHECK(q.access==0xf003fu);
    else CHECK(q.access==0x20019u);
    keys[k].present = keys[k].present ? keys[k].present : 1;
    r.key=0x100+(uint32_t)k; open_handles++;
  } else if (q.op==W32R_QUERY) {
    k=(int)q.key-0x100; CHECK(k>=0 && k<2 && !strcmp(name,"ComputerName"));
    if (!keys[k].bytes) { r.error=2; goto done; }
    r.type=1; r.data_bytes=keys[k].bytes; memcpy(reply+sizeof(r),keys[k].value,keys[k].bytes); tail=keys[k].bytes;
  } else if (q.op==W32R_SET) {
    k=(int)q.key-0x100; CHECK(k==1 && q.type==1 && !strcmp(name,"ComputerName") && q.data_bytes<=sizeof(keys[k].value));
    memcpy(keys[k].value,data,q.data_bytes); keys[k].bytes=q.data_bytes; keys[k].present=1;
  } else if (q.op==W32R_CLOSE) { CHECK(open_handles); open_handles--; }
  else CHECK(0);
done:
  memcpy(reply,&r,sizeof(r)); CHECK(cap>=sizeof(r)+tail); memcpy(out,reply,sizeof(r)+tail); *used=sizeof(r)+tail; return 0;
}
static void put(int k, const char *text) {   /* a UTF-16 value as the registry service stores it */
  uint32_t n=0; for (; text[n]; n++) { keys[k].value[2*n]=text[n]; keys[k].value[2*n+1]=0; }
  keys[k].value[2*n]=keys[k].value[2*n+1]=0; keys[k].bytes=2*(n+1); keys[k].present=1;
}
int main(void) {
  char a[40]; WCHAR w[40]; DWORD n;
  /* Service down, or no stored name: the image default. */
  service_up=0; n=sizeof(a); CHECK(GetComputerNameA(a,&n) && n==7 && !strcmp(a,"CIUKIOS"));
  service_up=1; n=sizeof(a); CHECK(GetComputerNameA(a,&n) && n==7 && !strcmp(a,"CIUKIOS"));
  /* The active name is the one read at start-up; the stored (pending) name is not visible until then. */
  put(0,"RETRO-PC"); put(1,"NEXTNAME");
  n=sizeof(a); CHECK(GetComputerNameA(a,&n) && n==8 && !strcmp(a,"RETRO-PC"));
  n=40; CHECK(GetComputerNameW(w,&n) && n==8 && w[0]=='R' && w[7]=='C' && !w[8]);
  /* Buffer rules (Wine kernel32 computername.c, Win9x): too small is ERROR_BUFFER_OVERFLOW with the size needed. */
  n=8; last=0; CHECK(!GetComputerNameA(a,&n) && last==111 && n==9);
  n=8; last=0; CHECK(!GetComputerNameW(w,&n) && last==111 && n==9);
  n=9; CHECK(GetComputerNameA(a,&n) && n==8);
  last=0; CHECK(!GetComputerNameA(0,&n) && last==87); CHECK(!GetComputerNameA(a,0) && last==87);
  /* Without ActiveComputerName the stored name answers. */
  keys[0].present=0; keys[0].bytes=0; n=sizeof(a); CHECK(GetComputerNameA(a,&n) && !strcmp(a,"NEXTNAME"));
  /* A damaged value (16 characters, blanks, wrong type) falls back to the default. */
  put(0,"ABCDEFGHIJKLMNOP"); n=sizeof(a); CHECK(GetComputerNameA(a,&n) && !strcmp(a,"CIUKIOS"));
  put(0,"HAS BLANK"); n=sizeof(a); CHECK(GetComputerNameA(a,&n) && !strcmp(a,"CIUKIOS"));
  put(0,"GOOD"); n=sizeof(a); CHECK(GetComputerNameA(a,&n) && !strcmp(a,"GOOD") && !open_handles);
  /* SetComputerName: Windows 98 character set, 1 to 15 characters, stored upper case in the pending value only. */
  CHECK(SetComputerNameA("my-pc_01") && keys[1].bytes==18 && keys[1].value[0]=='M' && keys[1].value[14]=='1');
  n=sizeof(a); CHECK(GetComputerNameA(a,&n) && !strcmp(a,"GOOD"));   /* applies after a restart */
  CHECK(!open_handles);
  static const WCHAR wide[]={'N','e','w','!','@','#','$','%','^','&','(',')','-','_','\'',0};   /* 15 allowed characters */
  CHECK(SetComputerNameW(wide) && keys[1].bytes==32);
  static const WCHAR braces[]={'{','}','.','~','a','Z','9',0};
  CHECK(SetComputerNameW(braces));
  static const WCHAR too_long[]={'A','B','C','D','E','F','G','H','I','J','K','L','M','N','O','P',0};
  const WCHAR *const bad[]={too_long,(const WCHAR[]){0},(const WCHAR[]){'A',' ','B',0},(const WCHAR[]){'A','\\','B',0},
      (const WCHAR[]){'A','/',0},(const WCHAR[]){'A',':',0},(const WCHAR[]){'A','*',0},(const WCHAR[]){'A','?',0},
      (const WCHAR[]){'A','"',0},(const WCHAR[]){'<','A',0},(const WCHAR[]){'A','>',0},(const WCHAR[]){'A','|',0},
      (const WCHAR[]){'A',',',0},(const WCHAR[]){'A','=',0},(const WCHAR[]){'A','+',0},(const WCHAR[]){';',0},
      (const WCHAR[]){'A','[',0},(const WCHAR[]){']',0},(const WCHAR[]){'A',0x00e9,0},(const WCHAR[]){'A',0x0100,0},
      (const WCHAR[]){'A',1,0},(const WCHAR[]){'A',0x7f,0}};
  unsigned before=requests; uint32_t kept=keys[1].bytes; char keep[40]; memcpy(keep,keys[1].value,sizeof(keep));
  for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) { last=0; CHECK(!SetComputerNameW(bad[i]) && last==87); }
  last=0; CHECK(!SetComputerNameW(0) && last==87);
  last=0; CHECK(!SetComputerNameA(0) && last==87);
  last=0; CHECK(!SetComputerNameA("caf\xe9") && last==87);
  last=0; CHECK(!SetComputerNameA("SIXTEENCHARSNAME") && last==87);
  CHECK(requests==before && keys[1].bytes==kept && !memcmp(keep,keys[1].value,sizeof(keep)));   /* a bad name touches nothing */
  /* A registry refusal reaches the caller (access denied for a standard user), as does a missing service. */
  force_error=5; last=0; CHECK(!SetComputerNameA("OKNAME") && last==5 && !open_handles);
  service_up=0; last=0; CHECK(!SetComputerNameA("OKNAME") && last==1062);
  service_up=1;
  /* The valid round trip: store, restart (the active value takes the stored one), read back. */
  CHECK(SetComputerNameA("round-trip") && keys[1].value[0]=='R');
  put(0,"ROUND-TRIP"); n=sizeof(a); CHECK(GetComputerNameA(a,&n) && n==10 && !strcmp(a,"ROUND-TRIP"));
  puts("PASS GetComputerName/SetComputerName: registry values, Windows 98 name rules, buffer rules, refusals");
  return 0;
}
