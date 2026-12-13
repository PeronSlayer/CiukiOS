/* DDK/port-PDO oracle, not Wine's one-device fabricated HBA. */
static void r27_case(const char *name){
  process(5,1);cd=open_name("\\\\.\\E:",0xc0000000u);CHECK(cd!=K32_INVALID);
  if(!strcmp(name,"port")){
    const DWORD codes[]={0x4100c,0x41010,0x4101c,0x41020,0x41024};
    const DWORD sizes[]={0,1,11,48,4096};
    const char *names[]={"\\\\.\\E:","\\\\.\\CdRom0"};
    for(unsigned path=0;path<2;path++){
      CHECK(CloseHandle(cd));cd=open_name(names[path],GENERIC_R);CHECK(cd!=K32_INVALID);
      for(unsigned empty=0;empty<2;empty++)for(unsigned c=0;c<5;c++)for(unsigned n=0;n<5;n++){
        empty_tray=empty;memset(out,0xa5,4096);unsigned packets=cd_packets;
        OVERLAPPED ov={.event=EVENT_HANDLE};completion_observer=&ov;
        completed=99;events_set=0;
        expect_error(DeviceIoControl(cd,codes[c],0,0,out,sizes[n],&completed,&ov),1);
        CHECK(!completed && ov.internal==0xc0000010u && !ov.internal_high && events_set==1);
        CHECK(observed_status==0xc0000010u && !observed_bytes && cd_packets==packets);
        for(unsigned i=0;i<4096;i++)CHECK(out[i]==0xa5);
        completion_observer=0;
      }
    }
    empty_tray=0;
  }else if(!strcmp(name,"miniport")){
    memset(q,0,sizeof(q));wr32(q,28);wr32(q+24,16);
    /* A valid output-only payload reaches the unsupported miniport, rather
     * than being rejected as a malformed input buffer. */
    rejected(0x4d008,q,28,out,44,1);
    rejected(0x4d008,q,28,out,43,122);
    wr32(q+24,0xffffffffu);rejected(0x4d008,q,28,out,44,122);
    wr32(q,27);wr32(q+24,0);rejected(0x4d008,q,28,out,44,87);
  }else if(!strcmp(name,"history")){
    int64_t pos;DWORD n;char want[128];
    diag_changes_error=1;
    CHECK(SetFilePointerEx(cd,16*2048,&pos,0));
    protect_log[0]=0;r27_delay=2787;SetLastError(0x4321);
    CHECK(ReadFile(cd,out,65536,&n,0)&&n==65536&&GetLastError()==0x4321);
    snprintf(want,sizeof(want),"nt-cdrom-file:a-2:h-%x:l-8000:u-0:n-10000:r-10000:e-0:ms-ae3",(unsigned)(uintptr_t)cd);
    CHECK(strstr(protect_log,want));r27_delay=0;
    protect_log[0]=0;CHECK(SetFilePointerEx(cd,0x100000000ll,&pos,0));
    snprintf(want,sizeof(want),"nt-cdrom-file:a-4:h-%x:l-0:u-1:n-0:r-0:e-0:ms-0",(unsigned)(uintptr_t)cd);
    CHECK(strstr(protect_log,want));
    protect_log[0]=0;sense_key=3;sense_asc=0x11;
    expect_error(ReadFile(cd,out,2048,&n,0),23);CHECK(!n);
    snprintf(want,sizeof(want),"nt-cdrom-file:a-2:h-%x:l-0:u-1:n-800:r-0:e-17:ms-0",(unsigned)(uintptr_t)cd);
    CHECK(strstr(protect_log,want));sense_key=0;
    protect_log[0]=0;r27_delay=7;SetLastError(0x4321);
    CHECK(control(0x24000,0,0,out,804)&&completed==20&&GetLastError()==0x4321);
    snprintf(want,sizeof(want),"code-24000:in-0:out-324:result-0:h-%x:n-14:ms-7",(unsigned)(uintptr_t)cd);
    CHECK(strstr(protect_log,want));r27_delay=0;
    /* Non-secdrv NT programs retain device functionality without per-read
     * observation. */
    test_shims.mask&=~W32_SHIM_BIT(W32_SH_SECDRV);protect_log[0]=0;
    CHECK(SetFilePointerEx(cd,0,&pos,0)&&ReadFile(cd,out,2048,&n,0));
    CHECK(!strstr(protect_log,"nt-cdrom-file"));
  }else if(!strcmp(name,"properties")){
    memset(q,0,sizeof(q));unsigned before=cd_packets;
    CHECK(control(0x2d1400,q,12,out,4096)&&completed>72&&cd_packets==before+1);
    CHECK(out[8]==5&&out[10]==1&&rd32(out+32)==36&&!memcmp(out+44,"REALFAKE",8));
    wr32(q,1);
    for(adapter_dma=0;adapter_dma<2;adapter_dma++){
      CHECK(control(0x2d1400,q,12,out,32)&&completed==32);
      CHECK(rd32(out+8)==65536&&out[20]==!adapter_dma&&out[24]==2);
      CHECK(control(0x2d1400,q,12,out,8)&&completed==8&&rd32(out+4)==32);
    }
  }else CHECK(0);
  CHECK(CloseHandle(cd)&&!live);printf("PASS R27 %s\n",name);
}
