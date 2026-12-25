/* R25: exercise the exported RTL translation, with literal Windows results. */
#include <w32/ntdll.h>
#include <assert.h>
#include <stdio.h>
int main(void){
  const uint32_t statuses[]={0xc000009cu,0xc000003fu,0xc0000185u,0xc0000206u};
  const uint32_t errors[]={23,23,1117,1784};
  for(unsigned i=0;i<sizeof(statuses)/sizeof(*statuses);i++)
    assert(RtlNtStatusToDosError((NTSTATUS)statuses[i])==errors[i]);
  puts("PASS R25 RtlNtStatusToDosError optical statuses");
}
