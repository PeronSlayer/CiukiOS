/* Review regressions: literal XP records and observable API effects. */
BOOL W32API GetOverlappedResult(HANDLE,OVERLAPPED *,DWORD *,BOOL);
static unsigned class_packets;
static unsigned hotplug_saved,hotplug_flushes;
int32_t k32_cdrom_policy_fake(struct ciuki_media_cd_policy *r){
  CHECK(r->version==1&&r->size==20&&r->slot==1&&r->operation<=1&&r->flags<=1);
  if(r->operation){hotplug_saved=r->flags;hotplug_flushes++;}else r->flags=hotplug_saved;
  return 0;
}
static unsigned r23_file_controls,r23_file_op,r23_file_action;
int32_t k32_cdrom_file_fake(uint32_t op,struct ciuki_media_cd_tray *r){
  CHECK(op==0x4d2c||op==0x4d2d);CHECK(r->slot==1&&r->version==1&&r->size==20&&r->action<=1);
  r23_file_controls++;r23_file_op=op;r23_file_action=r->action;return 0;
}
int32_t k32_ntdev_host_class_packet(int fd,struct ciuki_media_cd_scsi *r,void *buffer){
  unsigned admin=model.admin;model.admin=1;class_packets++;
  int32_t e=k32_ntdev_host_packet(fd,r,buffer);model.admin=admin;return e;
}
static void r23_key(unsigned code,unsigned type,unsigned payload){
  memset(out,0,4096);wr32(out,24+payload);wr32(out+4,2);wr32(out+8,type);
  CHECK(control(code,out,24+payload,0,0));
  CHECK(last_cdb[0]==0xa3&&last_cdb[10]==(0x80|type));
}
static void r23_case(const char *name){
  process(5,1);model.admin=1;cd=open_name("\\\\.\\CdRom0",GENERIC_RW);CHECK(cd!=K32_INVALID);
  if(!strcmp(name,"dvd-types")){
    memset(out,0,4096);wr32(out,28);wr32(out+8,6);
    rejected(0x335008,out,28,0,0,87); /* SEND_KEY may not set RPC. */
    rejected(0x335008,out,23,0,0,87);rejected(0x33d018,out,23,0,0,87);
    r23_key(0x335008,0x3f,0);r23_key(0x335008,1,12);r23_key(0x335008,3,8);
    const unsigned types[]={1,2,3,4,5,6,8,0x80,0x3f},sizes[]={12,8,8,8,4,4,4,2048,0};
    for(unsigned i=0;i<9;i++)r23_key(0x33d018,types[i],sizes[i]);
    memset(out,0,4096);wr32(out,29);wr32(out+8,6);rejected(0x33d018,out,28,0,0,87);
    wr32(out,28);rejected(0x33d018,out,29,0,0,87);
    HANDLE read=open_name("\\\\.\\CdRom0",GENERIC_R),saved=cd;cd=read;
    rejected(0x33d018,out,28,0,0,5);CHECK(CloseHandle(read));cd=saved;
  }else if(!strcmp(name,"class-access")){
    CHECK(CloseHandle(cd));cd=open_name("\\\\.\\CdRom0",GENERIC_R);model.admin=0;
    CHECK(control(0x335000,0,0,out,4)&&rd32(out)==2);
    memset(q,0,sizeof(q));wr32(q,28);wr32(q+8,8);CHECK(control(0x335004,q,24,out,28));
    r23_key(0x335008,1,12);r23_key(0x335008,3,8);r23_key(0x335008,0x3f,0);
    wr32(q,0);CHECK(control(0x33500c,q,4,0,0));
    CHECK(control(0x24028,q,4,0,0));CHECK(control(0x2d4810,0,0,0,0));CHECK(control(0x2d4814,0,0,0,0));
    CHECK(class_packets>=8&&!model.admin);
  }else if(!strcmp(name,"dvd-structure")){
    static uint8_t packed[17];wr32(packed+8,1);packed[16]=1;
    CHECK(control(0x335140,packed,sizeof(packed),out,8)&&completed==8&&last_cdb[6]==1);
    rejected(0x335140,packed,16,out,8,122);
  }else if(!strcmp(name,"buffered-input")){
    /* Four readable prefix bytes followed by a declared inaccessible tail. */
    uint8_t *prefix=buffered_pages+4092;memset(prefix,0,4);
    rejected(0x24028,prefix,8,0,0,998);
    rejected(0x24014,noaccess_page,1,out,4,998); /* Even an ignored input is captured. */
  }else if(!strcmp(name,"ejection")){
    model.admin=0;q[0]=1;CHECK(control(0x2d0940,q,1,0,0)&&r23_file_op==0x4d2c&&r23_file_action==1);
    q[0]=0;CHECK(control(0x2d0940,q,1,0,0)&&r23_file_controls==2&&!r23_file_action);
    rejected(0x2d0940,q,0,0,0,24);
    HANDLE saved=cd;cd=open_name("\\\\.\\CdRom0",0);rejected(0x2d0940,q,1,0,0,5);CHECK(CloseHandle(cd));cd=saved;
    cd=open_name("\\\\.\\CdRom0",0x40000000u);rejected(0x2d0940,q,1,0,0,5);CHECK(CloseHandle(cd));
    cd=open_name("\\\\.\\CdRom0",0x80u);CHECK(control(0x2d0940,q,1,0,0));CHECK(CloseHandle(cd));
    cd=open_name("\\\\.\\CdRom0",0x20000000u);CHECK(control(0x2d0940,q,1,0,0));CHECK(CloseHandle(cd));cd=saved;
  }else if(!strcmp(name,"mcn")){
    rejected(0x2d0944,q,1,0,0,87);CHECK(CloseHandle(cd));cd=open_name("\\\\.\\CdRom0",0x80);
    q[0]=1;CHECK(control(0x2d0944,q,1,0,0)&&r23_file_op==0x4d2d&&r23_file_action==1);
    q[0]=0;CHECK(control(0x2d0944,q,1,0,0)&&!r23_file_action);
  }else if(!strcmp(name,"streaming")){
    memset(out,0,36);wr32(out,1);wr32(out+4,4096);wr32(out+8,100);wr32(out+12,2048);wr32(out+16,100);
    wr32(out+20,10);wr32(out+24,20);out[33]=1;model.admin=0;
    CHECK(control(0x24060,out,36,0,0)&&last_cdb[0]==0xb6);
    rejected(0x24060,out,35,0,0,24);
  }else if(!strcmp(name,"device-ids")){
    memset(q,0,sizeof(q));wr32(q,2);vpd_ids=1;
    CHECK(control(0x2d1400,q,12,out,64)&&completed==32&&rd32(out)==16&&rd32(out+8)==1&&out[28]==0xde);
    expect_error(control(0x2d1400,q,12,buffered_pages+4080,32),998);
    wr32(q+4,1);CHECK(control(0x2d1400,q,12,0,0)&&!completed);
  }else if(!strcmp(name,"read-ahead")){
    memset(q,0,sizeof(q));wr32(q,2048);wr32(q+8,4096);model.admin=0;
    CHECK(control(0x2d4400,q,16,0,0)&&last_cdb[0]==0xa7);
  }else if(!strcmp(name,"rescan")){
    CHECK(control(0x2d4818,0,0,0,0));CHECK(control(0x24818,0,0,0,0));CHECK(control(0x74818,0,0,0,0));
  }else if(!strcmp(name,"hotplug")){
    CHECK(control(0x2d0c14,0,0,out,8)&&!out[6]);
    memset(q,0,sizeof(q));wr32(q,8);q[4]=q[6]=1;
    CHECK(control(0x2dcc18,q,8,0,0)&&hotplug_saved==1&&hotplug_flushes==1);
    CHECK(CloseHandle(cd));cd=open_name("\\\\.\\CdRom0",GENERIC_RW);
    CHECK(control(0x2d0c14,0,0,out,8)&&out[6]==1);
    q[6]=0;CHECK(control(0x2dcc18,q,8,0,0)&&hotplug_saved==0&&hotplug_flushes==2);
    q[4]=0;expect_error(control(0x2dcc18,q,8,0,0),87);
  }else if(!strcmp(name,"mount-completion")){
    OVERLAPPED ov={.event=EVENT_HANDLE};DWORD n;completion_observer=&ov;
    expect_error(DeviceIoControl(cd,0x4d0008,0,0,out,4,&n,&ov),234);
    CHECK(observed_status==0x80000005u&&observed_bytes==4&&n==4&&ov.internal==0x80000005u);
    expect_error(DeviceIoControl(cd,0x4d0000,0,0,out,4,&n,&ov),234);
    CHECK(observed_status==0x80000005u&&observed_bytes==4);completion_observer=0;
    n=0;expect_error(GetOverlappedResult(cd,&ov,&n,0),234);CHECK(n==4);
  }else CHECK(0);
  CHECK(CloseHandle(cd)&&!live);printf("PASS R23 %s\n",name);
}
