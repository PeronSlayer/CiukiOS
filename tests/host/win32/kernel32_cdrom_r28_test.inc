/* Diagnostics from the actual dispatch snapshots; no game/disc bytes. */
static void r28_case(const char *name){
  process(5,1);cd=open_name("\\\\.\\CdRom0",GENERIC_RW);CHECK(cd!=K32_INVALID);
  char want[192];diag_changes_error=1;
  if(!strcmp(name,"raw-history")){
    for(unsigned i=0;i<2;i++){
      memset(q,0,sizeof(q));wr32(q,(16+i)*2048);wr32(q+8,i+1);
      protect_log[0]=0;SetLastError(0x4321);
      CHECK(control(0x2403e,q,16,out,(i+1)*2352)&&completed==(i+1)*2352&&GetLastError()==0x4321);
      snprintf(want,sizeof(want),"nt-cdrom-ioctl:v2-2403e:10:%x:0:%x:%x:0:%x:0:%x:ffffffff:0:0:ffffffff:0",
        (i+1)*2352,(unsigned)(uintptr_t)cd,(i+1)*2352,(16+i)*2048,i+1);
      CHECK(strstr(protect_log,want));
    }
    /* Preserve all 64 bits even when the class rejects the address. */
    wr32(q,0x89abc800);wr32(q+4,0x12345678);protect_log[0]=0;
    expect_error(control(0x2403e,q,16,out,4704),87);
    CHECK(strstr(protect_log,":89abc800:12345678:2:ffffffff:0:0:ffffffff:0"));
  }else if(!strcmp(name,"spti-history")){
    use_low_capture=1;
    for(unsigned direct=0;direct<2;direct++)for(unsigned failed=0;failed<2;failed++)for(unsigned short_sense=0;short_sense<2;short_sense++){
      uint8_t cdb[12]={0x28,0,0,0,0,16,0,0,1};spt_set(cdb,10,1,2048);
      if(direct)spt.data_buffer_offset=(uint32_t)(uintptr_t)spt.data;
      if(short_sense)spt.sense_info_length=0;
      model.read_sense_key=failed?3:0;model.read_sense_asc=0x11;model.read_sense_ascq=5;
      protect_log[0]=0;SetLastError(0x4321);DWORD n;
      CHECK(DeviceIoControl(cd,direct?0x4d014:0x4d004,&spt,sizeof(spt),&spt,sizeof(spt),&n,0));
      CHECK(GetLastError()==0x4321&&spt.scsi_status==(failed?2:0));
      snprintf(want,sizeof(want),"nt-cdrom-ioctl:v2-%x:%x:%x:0:%x:%x:0:ffffffff:ffffffff:0:28:800:%x:%x:%x",
        direct?0x4d014:0x4d004,(unsigned)sizeof(spt),(unsigned)sizeof(spt),(unsigned)(uintptr_t)cd,n,
        failed?0:2048,failed?2:0,failed?0x12031105:0);
      CHECK(strstr(protect_log,want));
    }
    model.read_sense_key=0;use_low_capture=0;CHECK(!low_capture_busy);
  }else CHECK(0);
  CHECK(CloseHandle(cd)&&!live);printf("PASS R28 %s\n",name);
}
