/* Literal XP completion/descriptor records, independent of production helpers. */
static void r24_failure(unsigned code,void *input,unsigned is,void *output,unsigned os,
                        unsigned error,unsigned status){
  OVERLAPPED ov={.internal=0x103,.internal_high=0xbad,.event=EVENT_HANDLE};
  DWORD n=0xbad;unsigned events=events_set;completion_observer=&ov;
  expect_error(DeviceIoControl(cd,code,input,is,output,os,&n,&ov),error);
  CHECK(!n&&!ov.internal_high&&ov.internal==status&&events_set==events+1);
  CHECK(observed_status==status&&!observed_bytes);completion_observer=0;
  n=0;expect_error(GetOverlappedResult(cd,&ov,&n,0),error);CHECK(!n);
}
static void r24_case(const char *name){
  process(5,1);cd=open_name("\\\\.\\CdRom0",GENERIC_R);CHECK(cd!=K32_INVALID);
  memset(q,0,sizeof(q));
  if(!strcmp(name,"dvd-invalidate")){
    wr32(q,24);wr32(q+4,3);wr32(q+8,0x3f);
    CHECK(control(0x335004,q,24,out,24)&&!completed);
    CHECK(last_cdb[0]==0xa4&&last_cdb[10]==0xff&&!last_cdb[8]&&!last_cdb[9]);
  }else if(!strcmp(name,"physical")){
    r24_physical=1;
    CHECK(control(0x335140,q,17,out,21)&&completed==21);
    CHECK(rd32(out+8)==0x30000&&rd32(out+12)==0x123456&&rd32(out+16)==0xabcde);
    CHECK(out[0]==19&&!out[1]&&out[4]==0x21&&out[7]==0x87&&out[20]==0x80);
  }else if(!strcmp(name,"physical-partial")){
    r24_physical=1;
    const uint8_t wire[12]={0,3,0,0,0,0x12,0x34,0x56,0,0x0a,0xbc,0xde};
    const uint8_t host[12]={0,0,3,0,0x56,0x34,0x12,0,0xde,0xbc,0x0a,0};
    for(unsigned size=4;size<=24;size++){
      memset(out,0xcc,32);CHECK(control(0x335140,q,17,out,size));
      unsigned n=size<21?size:21;CHECK(completed==n&&out[n]==0xcc);
      for(unsigned at=8;at<n&&at<20;at++){
        unsigned end=(at/4+1)*4;CHECK(out[at]==(n>=end?host[at-8]:wire[at-8]));
      }
    }
  }else if(!strcmp(name,"speed-short")){
    unsigned packets=cd_packets;
    for(unsigned size=0;size<12;size++)expect_error(control(0x24060,q,size,0,0),24);
    CHECK(packets==cd_packets);
  }else if(!strcmp(name,"class-status")){
    r24_failure(0x2d0940,q,0,0,0,24,0xc0000004u);
    r24_failure(0x24060,q,11,0,0,24,0xc0000004u);
    r24_failure(0x24000,0,0,out,1,122,0xc0000023u);
    q[0]=4;r24_failure(0x2402c,q,2,out,24,87,0xc000000du);
    r24_failure(0x41010,0,0,0,0,1,0xc0000010u);
    HANDLE saved=cd;cd=open_name("\\\\.\\CdRom0",0);
    r24_failure(0x335000,0,0,out,4,5,0xc0000022u);CHECK(CloseHandle(cd));cd=saved;
    r24_failure(0x24014,noaccess_page,1,out,4,998,0xc0000005u);
    const unsigned keys[]={2,3,5,6,7},asc[]={0x3a,0x11,0x21,0x28,0x27};
    const unsigned errors[]={1112,23,27,1110,19};
    const unsigned statuses[]={0xc0000013u,0xc000003fu,0xc0000015u,0x8000001cu,0xc00000a2u};
    for(unsigned i=0;i<5;i++){
      sense_key=keys[i];sense_asc=asc[i];r24_failure(0x24800,0,0,out,4,errors[i],statuses[i]);
    }
    sense_key=0;native_failure=-EIO;r24_failure(0x24800,0,0,out,4,1117,0xc0000185u);
    native_failure=0;
  }else CHECK(0);
  CHECK(CloseHandle(cd)&&!live);printf("PASS R24 %s\n",name);
}
