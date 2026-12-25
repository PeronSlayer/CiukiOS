/* Literal x86 XP optical records. No production layout/helper dependencies. */
static unsigned r22_direction, r22_opcode, r22_audio;
static unsigned r22_mode_bad, r22_dvd_cd;
static uint8_t r22_volume[4]={11,22,33,44};
static int r22_packet(struct ciuki_media_cd_scsi *r,void *buffer){
  const uint8_t *c=r->cdb;uint8_t *b=buffer;
  r22_opcode=c[0];r22_direction=r->direction;
  switch(c[0]){
  case 0x42:
    CHECK(c[2]==0x40 && c[3]>=1 && c[3]<=3 && c[8]==r->buffer_bytes);
    CHECK(c[1]==(c[3]==1?2:0));memset(b,0,r->buffer_bytes);
    b[1]=0x12;b[3]=(uint8_t)(r->buffer_bytes-4);b[4]=c[3];b[5]=0x14;b[6]=c[6];
    b[r->buffer_bytes-1]=0x79;r->done=r->buffer_bytes;return 1;
  case 0x5a:
    CHECK(c[2]==0x0e && c[8]==64);memset(b,0,64);b[1]=22;
    b[8]=r22_mode_bad?0x2a:0x0e;b[9]=14;b[13]=3;b[14]=1;b[15]=44;
    for(unsigned i=0;i<4;i++){b[16+2*i]=(uint8_t)(i+1);b[17+2*i]=r22_volume[i];}
    r->done=24;return 1;
  case 0x55:
    if(!model.admin)return -EPERM;
    CHECK(r->direction==1 && c[1]==0x10 && c[8]==24 && r->buffer_bytes==24);
    CHECK(!b[0]&&!b[1]&&!b[2]&&!b[3] && b[8]==0x0e && b[9]==14);
    for(unsigned i=0;i<4;i++){CHECK(b[16+2*i]==i+1);r22_volume[i]=b[17+2*i];}
    r->done=24;return 1;
  case 0x2b: CHECK(!r->buffer_bytes);return 1;
  case 0x16: case 0x17:
    if(!model.admin)return -EPERM;
    CHECK(!r->buffer_bytes);return 1;
  case 0xad: case 0xa4: case 0xa3: case 0xa7:
    if(r22_dvd_cd)return check_condition(r,5,0x24,0,0),1;
    if(c[0]==0xa3 && !model.admin)return -EPERM;
    if(c[0]==0xa3||c[0]==0xa7){r->done=r->buffer_bytes;return 1;}
    if(!r->buffer_bytes)return 1;
    memset(b,0,r->buffer_bytes);b[1]=(uint8_t)(r->buffer_bytes-2);
    if(c[0]==0xa4){b[7]=0x80;b[4]=0x96;b[5]=0xfd;b[6]=(uint8_t)r26_rpc_scheme;}
    else {b[4]=1;b[5]=0xfe;}
    r->done=r->buffer_bytes;return 1;
  case 0xbb: CHECK(!r->buffer_bytes);return 1;
  case 0xb6: CHECK(r->direction==1&&r->buffer_bytes==28&&c[10]==28);return 1;
  default:return 0;
  }
}
int32_t k32_cdrom_audio_fake(uint32_t op,void *record){
  r22_audio=op;
  if(op==MEDIA_CD_PLAY){struct ciuki_media_cd_play *r=record;CHECK(r->start_lba==0&&r->end_lba==75);}
  else if(op==MEDIA_CD_PAUSE){struct ciuki_media_cd_pause *r=record;CHECK(r->action<=2);}
  else if(op==MEDIA_CD_TRAY){struct ciuki_media_cd_tray *r=record;CHECK(r->action==1||r->action==2);}
  else CHECK(0);
  return 0;
}
static void r22_case(const char *name){
  unsigned code=(unsigned)strtoul(name,0,16);process(5,1);
  cd=open_name("\\\\.\\CdRom0",GENERIC_RW);CHECK(cd!=K32_INVALID);memset(q,0,sizeof(q));memset(out,0xa5,sizeof(out));
  unsigned size=0,is=0,error=0;void *input=0;model.admin=1;
  switch(code){
  case 0x2402c:size=24;input=q;is=2;q[0]=1;break;
  case 0x24034:case 0x24014:size=4;break;
  case 0x24028:input=q;is=4;q[0]=9;q[1]=8;q[2]=7;q[3]=6;break;
  case 0x24018:input=q;is=6;q[1]=2;q[4]=3;break;
  case 0x24004:input=q;is=3;q[1]=2;break;
  case 0x24008:case 0x2400c:case 0x24010:break;
  case 0x20040:size=4;break;
  case 0x7405c:size=8;break;
  case 0x74004:size=32;break;
  case 0x70048:size=144;break;
  case 0x7400c:size=40;break;
  case 0x70050:size=192;break;
  case 0x70024:error=19;break;
  case 0x74800:size=4;break;
  case 0x70c00:size=24;break;
  case 0x2d0c14:size=8;break;
  case 0x2d4808:case 0x2d480c:case 0x2d080c:case 0x24808:case 0x2480c:case 0x74808:case 0x7480c:break;
  case 0x2d4810:case 0x2d4814:case 0x24810:case 0x24814:case 0x74810:case 0x74814:break;
  case 0x74804:input=q;is=1;q[0]=1;break;
  case 0x2d0c10:error=1;break; /* USB-only serial request */
  case 0x4100c:size=1024;error=1;break;
  case 0x41010:size=24;error=1;break;
  case 0x4d008:input=q;is=8;error=122;break; /* undersized SRB_IO_CONTROL */
  case 0x4d0008:case 0x4d0000:size=80;break;
  case 0x335000:size=4;break;
  case 0x335004:input=q;is=24;wr32(q,28);wr32(q+8,8);size=28;break;
  case 0x335008:input=q;is=32;wr32(q,32);wr32(q+8,3);q[24]=0xfd;break;
  case 0x33d018:input=q;is=28;wr32(q,28);wr32(q+8,6);q[24]=0xfd;break;
  case 0x33500c:input=q;is=4;break;
  case 0x335010:input=q;is=16;wr32(q,2048);wr32(q+8,4096);break;
  case 0x335014:size=4;break;
  case 0x335140:input=q;is=24;wr32(q+8,1);size=8;break;
  case 0x24060:input=q;is=12;q[4]=0xff;q[5]=0xff;q[6]=0xff;q[7]=0xff;break;
  case 0x24064:size=36;break;
  default:CHECK(0);
  }
  if(error)expect_error(control(code,input,is,out,size),error);
  else CHECK(control(code,input,is,out,size));
  CHECK(device_traces==1&&traced_device_code==code);
  if(!error){
    if(code==0x2402c){CHECK(completed==16 && out[1]==0x12 && out[15]==0x79 && out[16]==0xa5);}
    if(code==0x24034)CHECK(completed==4&&out[0]==3&&out[1]==0&&out[2]==44&&out[3]==1);
    if(code==0x24014)CHECK(completed==4&&!memcmp(out,r22_volume,4));
    if(code==0x24028)CHECK(r22_direction==1&&!memcmp(r22_volume,q,4));
    if(code==0x20040)CHECK(completed==4&&rd32(out)==2);
    if(code==0x7405c)CHECK(completed==8&&rd32(out)==12000*2048);
    if(code==0x74004)CHECK(completed==32&&rd32(out+8)==12000*2048&&out[24]==0xb&&out[26]==1);
    if(code==0x70048)CHECK(completed==144&&rd32(out+16)==12000*2048&&out[32]==0xb&&out[34]==1);
    if(code==0x7400c)CHECK(completed==40&&rd32(out)==1&&rd32(out+16)==12000*2048);
    if(code==0x70050)CHECK(completed==192&&rd32(out+4)==1&&rd32(out+64)==12000*2048);
    if(code==0x74800)CHECK(completed==4&&rd32(out)==9);
    if(code==0x2d0c14)CHECK(completed==8&&rd32(out)==8&&out[4]==1&&!out[5]&&!out[6]);
    if(code==0x4d0008||code==0x4d0000)CHECK(completed>4&&out[0]&&out[2]=='\\'&&out[3]==0);
    if(code==0x335000)CHECK(completed==4&&rd32(out)==2);
    if(code==0x335004)CHECK(completed==28&&rd32(out)==28&&out[24]==0x96&&out[25]==0xfd);
    if(code==0x335014)CHECK(completed==4&&out[0]==1&&out[1]==0xfe&&out[2]==2&&out[3]==6);
    if(size){
      unsigned short_size=size==1024?1:size-1;
      if(code==0x4d0008||code==0x4d0000||code==0x335140)short_size=3;
      rejected(code,input,is,out,short_size,122);
    }
  }
  CHECK(CloseHandle(cd)&&!live);printf("PASS R22 %s\n",name);
}
static void r22_edges(void){
  process(5,1);cd=open_name("\\\\.\\CdRom0",GENERIC_RW);CHECK(cd!=K32_INVALID);
  for(unsigned format=1;format<=3;format++){
    q[0]=(uint8_t)format;q[1]=7;
    CHECK(control(0x2402c,q,2,out,24)&&completed==(format==1?16u:24u));
    CHECK(last_cdb[6]==(format==3?7:0));
  }
  q[0]=0;rejected(0x2402c,q,2,out,24,87);q[0]=4;rejected(0x2402c,q,2,out,24,87);
  rejected(0x2402c,noaccess_page,2,out,24,998);
  rejected(0x24014,0,0,noaccess_page,4,998);
  model.admin=0;CHECK(control(0x24014,0,0,out,4));
  memset(q,0,32);q[1]=2;q[4]=3;
  CHECK(control(0x24018,q,6,0,0)&&r22_audio==MEDIA_CD_PLAY);
  CHECK(control(0x2400c,0,0,0,0)&&r22_audio==MEDIA_CD_PAUSE);
  CHECK(control(0x24010,0,0,0,0)&&r22_audio==MEDIA_CD_PAUSE);
  CHECK(control(0x24008,0,0,0,0)&&r22_audio==MEDIA_CD_PAUSE);
  CHECK(control(0x24028,q,4,0,0));CHECK(!completed);
  r22_mode_bad=1;expect_error(control(0x24014,0,0,out,4),1);r22_mode_bad=0;
  short_reply=1;expect_error(control(0x2402c,q,2,out,24),87); /* q[0] is invalid: no I/O */
  expect_error(control(0x24014,0,0,out,4),1117);short_reply=0;
  memset(q,0,32);q[1]=60;rejected(0x24004,q,3,0,0,87);q[1]=0;rejected(0x24004,q,3,0,0,87);
  /* Mount records return a length header on STATUS_BUFFER_OVERFLOW. */
  OVERLAPPED ov={0};DWORD n;
  expect_error(DeviceIoControl(cd,0x4d0008,0,0,out,4,&n,&ov),234);
  CHECK(n==4&&out[0]>2&&ov.internal_high==4&&ov.internal);
  CHECK(control(0x4d0008,0,0,out,100));unsigned len=completed;uint8_t name[100];memcpy(name,out,len);
  empty_tray=1;CHECK(control(0x4d0008,0,0,out,100)&&completed==len&&!memcmp(name,out,len));
  rejected(0x41010,0,0,out,24,1);rejected(0x4100c,0,0,out,1024,1);empty_tray=0;
  memset(q,0,32);wr32(q,28);wr32(q+8,8);model.admin=1;r22_dvd_cd=1;
  memset(out,0xa5,100);expect_error(control(0x335004,q,24,out,28),87);CHECK(!completed&&out[0]==0xa5);
  expect_error(control(0x335000,0,0,out,4),87);CHECK(!completed&&out[0]==0xa5);
  expect_error(control(0x335014,0,0,out,4),87);CHECK(!completed&&out[0]==0xa5);
  wr32(q+8,1);expect_error(control(0x335140,q,24,out,8),87);CHECK(!completed&&out[0]==0xa5);r22_dvd_cd=0;
  memset(q,0,32);wr32(q,28);rejected(0x4d008,q,28,0,0,1);
  sense_key=3;sense_asc=0x11;expect_error(control(0x2402c,q,2,out,24),87);q[0]=1;
  expect_error(control(0x2402c,q,2,out,24),23);CHECK(!completed);sense_key=0;
  native_failure=-EBUSY;expect_error(control(0x24014,0,0,out,4),170);
  native_failure=-EROFS;expect_error(control(0x24014,0,0,out,4),19);
  native_failure=-ETIMEDOUT;expect_error(control(0x24014,0,0,out,4),121);native_failure=0;
  CHECK(CloseHandle(cd)&&!live);puts("PASS R22 edges");
}
