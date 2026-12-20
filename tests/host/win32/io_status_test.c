/* Production named-pipe GetOverlappedResult path (also used for CD handles).
 * No scheduler or pointer-bearing x86 adapter is needed for completed I/O. */
#include <w32/kernel32.h>
#include <assert.h>
#include <stdio.h>
static DWORD error;
void W32API SetLastError(DWORD value){error=value;}
void W32API Sleep(DWORD ms){(void)ms;assert(0);}
DWORD W32API WaitForSingleObject(HANDLE h,DWORD ms){(void)h;(void)ms;assert(0);return 0;}
BOOL k32_overlapped_result(OVERLAPPED *,DWORD *,BOOL);
int main(void){
  const unsigned statuses[]={0xc0000004u,0xc0000023u,0xc0000010u,0xc0000022u,
    0xc000000du,0xc0000005u,0xc0000013u,0xc000003fu,0xc0000185u,0x80000005u,0xc007007au,
    0xc000009cu,0xc0000206u,
    0xc0000011u}; /* fx-gtatexconv round 2: END_OF_FILE, a positioned read at the end (kernel32 files.c io()) */
  const unsigned errors[]={24,122,1,5,87,998,1112,23,1117,234,122,23,1784,38};
  for(unsigned i=0;i<sizeof(statuses)/sizeof(*statuses);i++){
    OVERLAPPED ov={.internal=statuses[i],.internal_high=i};DWORD n=0;
    assert(!k32_overlapped_result(&ov,&n,0)&&error==errors[i]&&n==i);
  }
  OVERLAPPED ov={.internal_high=42};DWORD n;
  assert(k32_overlapped_result(&ov,&n,0)&&n==42);
  puts("PASS R24 production shared GetOverlappedResult NTSTATUS decoding");
}
