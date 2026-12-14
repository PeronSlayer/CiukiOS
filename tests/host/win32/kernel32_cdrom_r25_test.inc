/* Literal native statuses, independent of production status conversion. */
static void r25_cooked_failure(unsigned error,unsigned status){
  OVERLAPPED ov={.internal=0x103,.internal_high=0xbad,.offset=16*2048,.event=EVENT_HANDLE};
  DWORD n=0xbad;unsigned events=events_set;completion_observer=&ov;
  expect_error(ReadFile(cd,out,2048,&n,&ov),error);
  CHECK(!n&&!ov.internal_high&&ov.internal==status&&events_set==events+1);
  CHECK(observed_status==status&&!observed_bytes&&ov.offset==16*2048);
  n=0;expect_error(GetOverlappedResult(cd,&ov,&n,0),error);CHECK(!n);
  CHECK(last_cdb[0]==0x28);
  /* The failed synchronous read must not advance the shared file cursor. */
  int64_t position;CHECK(SetFilePointerEx(cd,0,&position,1)&&!position);
  expect_error(ReadFile(cd,out,2048,&n,0),error);CHECK(!n);
  CHECK(SetFilePointerEx(cd,0,&position,1)&&!position);
  sense_key=0;
  CHECK(ReadFile(cd,out,2048,&n,&ov)&&n==2048&&!ov.internal&&ov.internal_high==2048);
  CHECK(!observed_status&&observed_bytes==2048);
  CHECK(GetOverlappedResult(cd,&ov,&n,0)&&n==2048);
  completion_observer=0;
}
static void r25_spti(unsigned opcode){
  CHECK(CloseHandle(cd));cd=open_name("\\\\.\\CdRom0",GENERIC_RW);CHECK(cd!=K32_INVALID);
  use_low_capture=1;
  const unsigned keys[]={3,3,11},asc[]={0x11,0x10,0x47},ascq[]={0,0,3};
  for(unsigned i=0;i<3;i++)for(unsigned direct=0;direct<2;direct++){
    uint8_t cdb[12]={0};cdb[0]=(uint8_t)opcode;cdb[5]=16;cdb[8]=1;cdb[9]=opcode==0xbe?0xf8:0;
    unsigned bytes=opcode==0xbe?2352:2048;
    model.read_sense_key=keys[i];model.read_sense_asc=asc[i];model.read_sense_ascq=ascq[i];
    spt_set(cdb,opcode==0xbe?12:10,1,bytes);
    if(direct)spt.data_buffer_offset=(uint32_t)(uintptr_t)spt.data;
    OVERLAPPED ov={.internal=0x103,.internal_high=0xbad,.event=EVENT_HANDLE};
    DWORD n=0xbad;unsigned events=events_set;completion_observer=&ov;
    CHECK(DeviceIoControl(cd,direct?0x4d014:0x4d004,&spt,sizeof(spt),&spt,sizeof(spt),&n,&ov));
    CHECK(!ov.internal&&ov.internal_high==62&&n==62&&events_set==events+1);
    CHECK(!observed_status&&observed_bytes==62);
    CHECK(spt.scsi_status==2&&!spt.data_transfer_length&&spt.sense_info_length==18);
    uint8_t expected[18]={0xf0,0,0,0,0,0,0,10};
    expected[2]=(uint8_t)keys[i];expected[12]=(uint8_t)asc[i];expected[13]=(uint8_t)ascq[i];
    CHECK(!memcmp(spt.sense,expected,18)&&spt.sense[18]==0xee);
    for(unsigned at=0;at<bytes;at++)CHECK(spt.data[at]==0xee);
    CHECK(GetOverlappedResult(cd,&ov,&n,0)&&n==62);
  }
  completion_observer=0;model.read_sense_key=0;use_low_capture=0;CHECK(!low_capture_busy);
}
static void r25_case(const char *name){
  process(5,1);cd=open_name("\\\\.\\CdRom0",GENERIC_R);CHECK(cd!=K32_INVALID);
  memset(q,0,sizeof(q));
  if(!strcmp(name,"configuration")){
    unsigned packets=cd_packets;
    r24_failure(0x24058,q,16,out,65536,1784,0xc0000206u);
    expect_error(control(0x24058,q,16,out,65536),1784);
    CHECK(!completed&&packets==cd_packets);
  }else if(!strcmp(name,"passthrough-read10")||!strcmp(name,"passthrough-readcd")){
    r25_spti(!strcmp(name,"passthrough-read10")?0x28:0xbe);
  }else{
    int raw=!strncmp(name,"raw-",4),aborted=!strcmp(name,"aborted-crc");
    CHECK(raw||aborted||!strcmp(name,"cooked-medium")||!strcmp(name,"cooked-crc"));
    sense_key=aborted?11:3;sense_asc=aborted?0x47:strstr(name,"crc")?0x10:0x11;sense_ascq=aborted?3:0;
    sense_opcode=raw||aborted?0xbe:0x28;
    unsigned error=aborted?1117:23,status=aborted?0xc0000185u:0xc000009cu;
    if(raw||aborted){
      wr32(q,16*2048);wr32(q+8,1);wr32(q+12,0);
      r24_failure(0x2403e,q,16,out,2352,error,status);
      CHECK(last_cdb[0]==0xbe); /* The failing command is READ CD, not the TOC probe. */
      expect_error(control(0x2403e,q,16,out,2352),error);CHECK(!completed);
      if(aborted){sense_opcode=0x28;r25_cooked_failure(error,status);}
      else{
        sense_key=0;OVERLAPPED ov={.internal=0x103,.event=EVENT_HANDLE};DWORD n;
        CHECK(DeviceIoControl(cd,0x2403e,q,16,out,2352,&n,&ov)&&n==2352&&!ov.internal);
      }
    }else r25_cooked_failure(error,status);
  }
  CHECK(CloseHandle(cd)&&!live);printf("PASS R25 %s\n",name);
}
