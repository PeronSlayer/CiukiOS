/* DVD review regressions: literal RPC bytes and independent MMC CDB oracle. */
static void r26_case(const char *name){
  process(5,1);cd=open_name("\\\\.\\CdRom0",GENERIC_RW);CHECK(cd!=K32_INVALID);
  if(!strncmp(name,"rpc-",4)){
    r26_rpc_scheme=(unsigned)strtoul(name+4,0,10);
    CHECK(r26_rpc_scheme==0||r26_rpc_scheme==1||r26_rpc_scheme==2||r26_rpc_scheme==255);
    memset(out,0xa5,8);unsigned packets=cd_packets;
    if(r26_rpc_scheme==1){
      OVERLAPPED ov={.internal=0x103};DWORD n=0xbad;
      CHECK(DeviceIoControl(cd,0x335014,0,0,out,4,&n,&ov));
      const uint8_t expected[4]={1,0xfe,2,6};
      CHECK(n==4&&!ov.internal&&ov.internal_high==4&&!memcmp(out,expected,4));
    }else{
      r24_failure(0x335014,0,0,out,4,1,0xc0000010u);
      for(unsigned i=0;i<8;i++)CHECK(out[i]==0xa5);
      expect_error(control(0x335014,0,0,out,4),1);CHECK(!completed);
      for(unsigned i=0;i<8;i++)CHECK(out[i]==0xa5);
    }
    CHECK(cd_packets==packets+(r26_rpc_scheme==1?2:4));
    CHECK(last_cdb[0]==0xa4&&last_cdb[10]==8&&out[4]==0xa5);
  }else if(!strncmp(name,"session-",8)){
    unsigned id=(unsigned)strtoul(name+8,0,10);CHECK(id<4);
    memset(out,0,2072);wr32(out,2072);wr32(out+4,id);wr32(out+8,0x80);
    for(unsigned i=0;i<2048;i++)out[24+i]=(uint8_t)(i*13+7);
    r26_send_key=1;unsigned packets=cd_packets;
    CHECK(control(0x33d018,out,2072,0,0)&&!completed&&cd_packets==packets+1);
    const uint8_t expected[4]={0x00,0x40,0x80,0xc0};
    CHECK(last_cdb[0]==0xa3&&last_cdb[10]==expected[id]);
    CHECK(rd32(out)==2072&&rd32(out+4)==id&&rd32(out+8)==0x80);
    for(unsigned i=0;i<2048;i++)CHECK(out[24+i]==(uint8_t)(i*13+7));
  }else CHECK(0);
  CHECK(CloseHandle(cd)&&!live);printf("PASS R26 %s\n",name);
}
