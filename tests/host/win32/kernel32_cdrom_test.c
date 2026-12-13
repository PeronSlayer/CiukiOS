/* Round 18: production device dispatch and file wrappers, only the native
 * packet boundary is faked. Independent literal XP x86 records; no media. */
#define main prior_round_main
#include "kernel32_ntdevice_test.c"
#undef main
#include <pthread.h>
#include <sched.h>
BOOL W32API SetFilePointerEx(HANDLE, int64_t, int64_t *, DWORD);
extern int k32_native_inheritable(HANDLE);
static int r22_packet(struct ciuki_media_cd_scsi *, void *);
static unsigned cd_packets, cd_reads, cd_raw, cd_toc, cd_config;
static unsigned sense_key, sense_asc, sense_ascq, sense_opcode, short_reply, overrun_reply, wrong_block;
static int native_failure;
static unsigned adapter_dma, legacy_drive, writable_medium, empty_tray;
static unsigned close_on_packet, close_opcode, operation_was_pinned;
static HANDLE closing_handle, reopened_handle;
static unsigned info_queries;
static unsigned capacity_refused, toc_missing, toc_bad, feature_failure, feature_ua;
static uint8_t last_cdb[12];
static unsigned last_lba, first_lba, mode_flags;
static unsigned vpd_ids;
static unsigned r24_physical;
static unsigned r26_rpc_scheme=1, r26_send_key;
static unsigned r27_delay;
int32_t k32_ntdev_host_packet(int fd, struct ciuki_media_cd_scsi *r, void *buffer) {
  CHECK(fd_index(fd)>=0 && (r->slot==1 || r->slot==2) && r->version==1 && r->size==84 && r->cdb_length==12);
  CHECK(r->buffer_bytes<=65536 && !r->timeout_seconds);
  CHECK(r->reserved<=1 && r->buffer==(uint32_t)(uintptr_t)buffer);
  memcpy(last_cdb,r->cdb,12);cd_packets++;
  if(close_on_packet && r->cdb[0]==close_opcode) {
    close_on_packet=0;
    CHECK(CloseHandle(closing_handle));
    reopened_handle=open_name("\\\\.\\E:",GENERIC_R);
    CHECK(reopened_handle==closing_handle);
    /* The admitted operation must hold a different live native file object. */
    operation_was_pinned=fd_index(fd)>=0 && fd != k32_native_std(reopened_handle);
  }
  if(native_failure)return native_failure;
  if(empty_tray && (r->cdb[0]==0 || r->cdb[0]==0x25))return check_condition(r,2,0x3a,0,0);
  if(sense_key && (!sense_opcode || sense_opcode==r->cdb[0]))
    return check_condition(r,(uint8_t)sense_key,(uint8_t)sense_asc,(uint8_t)sense_ascq,0);
  r->generation=9;r->done=0;r->status=0;r->overrun=overrun_reply;
  uint8_t *o=buffer;const uint8_t *c=r->cdb;
  if(c[0]==0xa3&&r26_send_key){
    CHECK(r->direction==1&&r->buffer_bytes==2052&&c[8]==8&&c[9]==4);
    CHECK(o[0]==8&&o[1]==2&&!o[2]&&!o[3]);
    for(unsigned i=0;i<2048;i++)CHECK(o[4+i]==(uint8_t)(i*13+7));
  }
  switch(c[0]){
  case 0xad:
    if(r24_physical){
      const uint8_t physical[21]={0,19,0,0,0x21,0x43,0x65,0x87,
        0,3,0,0, 0,0x12,0x34,0x56, 0,0x0a,0xbc,0xde, 0x80};
      CHECK(!c[7]);unsigned n=r->buffer_bytes<sizeof(physical)?r->buffer_bytes:sizeof(physical);
      memcpy(o,physical,n);r->done=n;break;
    }
    CHECK(r22_packet(r,buffer));break;
  case 0: CHECK(!r->buffer_bytes);break;
  case 0x25:
    if(capacity_refused)return check_condition(r,5,0x20,0,0);
    CHECK(r->buffer_bytes==8);o[0]=0;o[1]=0;o[2]=0x2e;o[3]=0xdf; /* 12000 sectors */
    o[4]=o[5]=o[7]=0;o[6]=wrong_block?2:8;r->done=8;break;
  case 0x43: {
    CHECK(c[1]==0 || c[1]==2);cd_toc++;
    CHECK(((unsigned)c[7]<<8|c[8])==r->buffer_bytes);
    uint8_t toc[20]={0,18,1,1,0,0x14,1,0,0,0,2,0,0,0x14,0xaa,0,0,2,42,0};
    if(!c[1]){memset(toc+8,0,4);toc[16]=0;toc[17]=0;toc[18]=0x2e;toc[19]=0xe0;}
    if(toc_missing)toc[14]=2;
    if(toc_bad)toc[1]=19;
    if(c[2]==1){toc[1]=10;toc[8]=toc[9]=toc[10]=toc[11]=0;}
    unsigned n=r->buffer_bytes<(unsigned)toc[1]+2?r->buffer_bytes:(unsigned)toc[1]+2;
    if(n>sizeof(toc))n=sizeof(toc);
    memcpy(o,toc,n);r->done=n;break;
  }
  case 0x46: {
    cd_config++;CHECK(((unsigned)c[7]<<8|c[8])==r->buffer_bytes);
    if(feature_ua){feature_ua--;return check_condition(r,6,0x28,0,0);}
    if(feature_failure && c[3]==feature_failure)return check_condition(r,6,0x28,0,0);
    if(legacy_drive)return check_condition(r,5,0x20,0,0);
    CHECK(r->buffer_bytes==8 || r->buffer_bytes==16);
    memset(o,0,r->buffer_bytes);o[3]=4;o[7]=8;r->done=8;
    if(c[1]==2) {
      CHECK(!c[2]);
      if(c[3]==0x20 && writable_medium){o[3]=12;o[9]=0x20;o[10]=1;o[11]=4;r->done=16;}
      else CHECK(c[3]==0 || c[3]==0x20 || c[3]==0x21 || c[3]==0x26);
    } else CHECK(c[1]==1 && c[2]==0 && c[3]==0x1e);
    break;
  }
  case 0x12: {
    if(c[1]==1&&c[2]==0x83){
      if(!vpd_ids)return check_condition(r,5,0x20,0,0);
      const uint8_t vpd[]={5,0x83,0,8,1,3,0,4,0xde,0xad,0xbe,0xef};
      CHECK(r->buffer_bytes==255);memcpy(o,vpd,sizeof(vpd));r->done=sizeof(vpd);break;
    }
    uint8_t q[36]={5,0x80,5,0x32,31};memcpy(q+8,"REALFAKE",8);memcpy(q+16,"ACTUAL DRIVE    ",16);memcpy(q+32,"2.34",4);
    CHECK(c[4]==36 && r->buffer_bytes==36);memcpy(o,q,36);r->done=36;break;
  }
  case 0x28: case 0xbe: {
    unsigned lba=(unsigned)c[2]<<24|(unsigned)c[3]<<16|(unsigned)c[4]<<8|c[5];
    unsigned count=(unsigned)c[7]<<8|c[8],per=c[0]==0x28?2048:2352;
    if(c[0]==0xbe){count|=(unsigned)c[6]<<16;cd_raw++;mode_flags=c[1]<<8|c[9];}
    else cd_reads++;
    if(!first_lba)first_lba=lba;last_lba=lba;
    CHECK(r->buffer_bytes==count*per);
    if(lba>=DISC_SECTORS || count>DISC_SECTORS-lba)return check_condition(r,5,0x21,0,lba);
    for(unsigned i=0;i<r->buffer_bytes;i++)o[i]=(uint8_t)(lba+i/ per+3*i);
    r->done=r->buffer_bytes;break;
  }
  case 0x1e: CHECK(c[4]<=1 && !r->buffer_bytes);if(!model.admin)return -EPERM;break;
  default:{int e=r22_packet(r,buffer);CHECK(e);if(e<0)return e;break;}
  }
  if(short_reply && r->done)r->done--;
  tick+=r27_delay;
  return 0;
}
/* Adapter mode is a kernel fact, not a result of INQUIRY. */
int32_t k32_cdrom_info_fake(struct ciuki_media_cd_info *r) {
  CHECK(r->version==1 && r->size==76 && r->slot==1);
  info_queries++;r->capabilities=adapter_dma?64u:0;return 0;
}
static uint8_t q[32],out[150000];
static DWORD completed;
static HANDLE cd;
static BOOL control(unsigned code,void *input,unsigned in_size,void *output,unsigned out_size){
  completed=0xdead;return DeviceIoControl(cd,code,input,in_size,output,out_size,&completed,0);
}
static void rejected(unsigned code,void *in,unsigned is,void *o,unsigned os,unsigned error){
  unsigned before=cd_packets;expect_error(control(code,in,is,o,os),error);CHECK(!completed && before==cd_packets);
}
static void boot171_prefix(void){
  process(5,1);HANDLE h=open_name("\\\\.\\Secdrv",GENERIC_RW);CHECK(h!=K32_INVALID);DWORD done;
  CHECK(secdrv_call(h,0x3e,0,0,0xc18,&done));expect_answer(0xc18,done,1,0x5278d11b);
  for(unsigned n=0;n<5;n++){
    CHECK(secdrv_call(h,0x3c,0,0,0xc18,&done));expect_answer(0xc18,done,1,0x400);
    CHECK(secdrv_call(h,0x3d,0,0,0xc18,&done));expect_answer(0xc18,done,1,0x2c8);
  }
  for(unsigned n=0;n<42;n++){CHECK(secdrv_call(h,0x3f,n,0,0xc18,&done));expect_answer(0xc18,done,1,0);}
  CHECK(CloseHandle(h)&&!cd_packets);
  /* The following class sequence is a synthetic XP inventory, not an
   * assertion that boot 171 logged codes it did not record. */
}
static void all_ioctls(void){
  process(5,1);cd=open_name("\\\\.\\CdRom0",GENERIC_R);CHECK(cd!=K32_INVALID);
  protect_log[0]=0;
  const unsigned verify[]={0x2d4800,0x2d0800,0x24800};
  for(unsigned i=0;i<3;i++){
    CHECK(control(verify[i],0,0,out,4)&&completed==4&&rd32(out)==9);
    CHECK(control(verify[i],0,0,0,0)&&!completed);
    rejected(verify[i],0,0,out,3,122);
  }
  unsigned before=cd_packets;CHECK(control(0x2d4800,0,0,out,4)&&cd_packets==before+1);
  CHECK(strstr(protect_log,"nt-cdrom-ioctl:code-2d4800:in-0:out-4:result-0:h-"));
  char *log=strstr(protect_log,"nt-cdrom-ioctl:code-2d4800:");CHECK(log&&strstr(log+1,"nt-cdrom-ioctl:code-2d4800:")); /* kernel deduplicates; every operation updates its tail */
  CHECK(control(0x24000,0,0,out,804)&&completed==20&&out[9]==0&&out[10]==2&&last_cdb[1]==2);
  rejected(0x24000,0,0,out,803,122);
  CHECK(control(0x24038,0,0,out,12)&&completed==12&&last_cdb[2]==1&&!last_cdb[1]);
  rejected(0x24038,0,0,out,11,122);
  memset(q,0,sizeof(q));
  for(unsigned format=0;format<=5;format++){
    q[0]=(uint8_t)(0x80|format);q[1]=(format==0||format==2||format==5)?7:0;
    CHECK(control(0x24054,q,4,out,32));CHECK(last_cdb[2]==format&&last_cdb[6]==q[1]&&last_cdb[1]==2);
  }
  memset(q,0,sizeof(q));CHECK(control(0x24054,q,4,out,2)&&completed==2&&!last_cdb[1]);
  rejected(0x24054,q,3,out,32,24);rejected(0x24054,q,4,out,1,122);rejected(0x24054,q,4,out,65536,87);
  q[0]=6;rejected(0x24054,q,4,out,32,87);q[0]=0x10;rejected(0x24054,q,4,out,32,87);
  q[0]=0;q[2]=1;rejected(0x24054,q,4,out,32,87);q[2]=0;q[0]=1;q[1]=1;rejected(0x24054,q,4,out,32,87);
  memset(q,0,sizeof(q));wr32(q,0x1e);wr32(q+4,1);
  CHECK(control(0x24058,q,16,out,8)&&completed==8&&out[7]==8);
  rejected(0x24058,q,15,out,8,24);rejected(0x24058,q,16,out,7,122);
  wr32(q+8,1);rejected(0x24058,q,16,out,8,87);wr32(q+8,0);wr32(q+4,3);rejected(0x24058,q,16,out,8,87);
  const unsigned geometry[]={0x2404c,0x70000,0x24050,0x700a0,0x2d0c00};
  for(unsigned i=0;i<5;i++){
    unsigned n=(i==2||i==3)?32:24;
    CHECK(control(geometry[i],0,0,out,n)&&completed==n);
    CHECK(rd32(out)==5&&rd32(out+8)==11&&rd32(out+12)==64&&rd32(out+16)==32&&rd32(out+20)==2048);
    if(n==32)CHECK(rd32(out+24)==12000*2048);
    rejected(geometry[i],0,0,out,n-1,122);
  }
  CHECK(control(0x2d0c04,0,0,out,72)&&completed==72&&rd32(out)==2&&rd32(out+4)==2);
  CHECK(rd32(out+16)==0x33&&rd32(out+28)==2048&&rd32(out+36)==0x80000004);
  rejected(0x2d0c04,0,0,out,39,122);
  CHECK(control(0x2d1080,0,0,out,12)&&completed==12&&rd32(out)==2&&!rd32(out+4)&&rd32(out+8)==0xffffffff);
  rejected(0x2d1080,0,0,out,11,122);
  memset(q,0,sizeof(q));
  CHECK(control(0x2d1400,q,12,out,8)&&completed==8&&rd32(out)==40&&rd32(out+4)>40);
  CHECK(control(0x2d1400,q,12,out,160)&&completed==99&&rd32(out+28)==2);
  CHECK(!strcmp((char *)out+rd32(out+12),"REALFAKE")&&!strcmp((char *)out+rd32(out+16),"ACTUAL DRIVE"));
  CHECK(!rd32(out+24)&&rd32(out+32)==36&&out[36]==5); /* no invented serial */
  rejected(0x2d1400,q,11,out,160,87);rejected(0x2d1400,q,12,out,7,122);
  wr32(q,1);CHECK(control(0x2d1400,q,12,out,32)&&completed==32&&rd32(out)==32&&rd32(out+8)==65536&&out[20]&&out[24]==2);
  wr32(q+4,1);CHECK(control(0x2d1400,q,12,0,0)&&!completed);
  wr32(q,2);expect_error(control(0x2d1400,q,12,out,32),50);CHECK(!completed); /* Real VPD refusal. */
  q[0]=1;model.admin=0;CHECK(control(0x2d4804,q,1,0,0));q[0]=0;CHECK(control(0x2d4804,q,1,0,0));
  model.admin=1;CHECK(control(0x2d4804,q,1,0,0)&&!completed);q[0]=0;CHECK(control(0x2d4804,q,1,0,0));
  rejected(0x2d4804,q,0,0,0,24);model.admin=0;
  rejected(0x12345678,0,0,0,0,1);CHECK(strstr(protect_log,"nt-cdrom-ioctl:code-12345678:in-0:out-0:result-1:h-"));
  rejected(0x24000,0,0,noaccess_page,804,998);rejected(0x24054,noaccess_page,4,out,32,998);
  CHECK(CloseHandle(cd));
  puts("PASS R18 XP CD IOCTLs: all requested class/storage codes, exact CDBs and wire layouts, sizes/reserved fields, real inquiry, adapter, per-code numeric logs, policy and buffers");
}
static void reads_and_errors(void){
  cd=open_name("\\\\.\\E:",GENERIC_R);CHECK(cd!=K32_INVALID);
  memset(q,0,16);wr32(q,16*2048);wr32(q+8,60);
  for(unsigned mode=0;mode<3;mode++){
    wr32(q+12,mode);unsigned before=cd_raw;first_lba=0;
    CHECK(control(0x2403e,q,16,out,60*2352)&&completed==60*2352&&cd_raw==before+3&&first_lba==16&&last_lba==70);
    CHECK(mode_flags==(mode==0?0x0cf8:mode==1?0x14f8:0x04f0));
    CHECK(out[0]==16&&out[27*2352]==43&&out[54*2352]==70);
  }
  rejected(0x2403e,q,15,out,sizeof(out),122);rejected(0x2403e,q,16,out,60*2352-1,87);
  wr32(q+12,3);rejected(0x2403e,q,16,out,sizeof(out),87);wr32(q+12,0);
  wr32(q,1);rejected(0x2403e,q,16,out,sizeof(out),87);wr32(q,0);wr32(q+8,0xffffffff);rejected(0x2403e,q,16,out,sizeof(out),87);
  wr32(q+8,1);wr32(q+4,0xffffffff);rejected(0x2403e,q,16,out,sizeof(out),87);wr32(q+4,0);
  DWORD n;int64_t pos;
  CHECK(SetFilePointer(cd,16*2048,0,0)==16*2048);
  CHECK(ReadFile(cd,out,65536+2048,&n,0)&&n==65536+2048&&out[0]==16&&out[65536]==48);
  HANDLE copy;CHECK(k32_native_duplicate(cd,&copy,0,0));
  CHECK(ReadFile(copy,out,2048,&n,0)&&n==2048&&out[0]==49);
  CHECK(SetFilePointerEx(copy,0,&pos,1)&&pos==50*2048);
  OVERLAPPED ov={.offset=16*2048};CHECK(ReadFile(cd,out,2048,&n,&ov)&&n==2048&&ov.internal_high==2048);
  CHECK(SetFilePointerEx(cd,0,&pos,1)&&pos==17*2048);
  expect_error(ReadFile(cd,out,2047,&n,0),87);CHECK(!n);
  expect_error(ReadFile(cd,readonly_page,2048,&n,0),998);
  expect_error(SetFilePointerEx(cd,1,&pos,0),87);expect_error(SetFilePointerEx(cd,-2048,&pos,0),87);
  CHECK(SetFilePointerEx(cd,-2048,&pos,2)&&pos==11999*2048);
  expect_error(WriteFile(cd,out,2048,&n,0),1);
  HANDLE none=open_name("\\\\.\\E:",0);CHECK(none!=K32_INVALID);
  expect_error(ReadFile(none,out,2048,&n,0),5);
  expect_error(DeviceIoControl(none,0x24000,0,0,out,804,&n,0),5);
  CHECK(DeviceIoControl(none,0x2d0800,0,0,0,0,&n,0));CHECK(CloseHandle(none));
  const struct {unsigned key,asc,error;} failures[]={{2,0x3a,1112},{2,4,21},{3,0x11,23},{5,0x21,27},{5,0x20,1},{5,0x24,87},{6,0x28,1110},{7,0x27,19}};
  for(unsigned i=0;i<sizeof(failures)/sizeof(*failures);i++){
    sense_key=failures[i].key;sense_asc=failures[i].asc;
    expect_error(control(0x2d4800,0,0,out,4),failures[i].error);CHECK(!completed);
    expect_error(ReadFile(cd,out,2048,&n,0),failures[i].error);CHECK(!n);
  }
  sense_key=0;native_failure=-EIO;expect_error(control(0x24000,0,0,out,804),1117);native_failure=0;
  short_reply=1;expect_error(control(0x70000,0,0,out,24),1117);expect_error(ReadFile(cd,out,2048,&n,0),1117);short_reply=0;
  overrun_reply=1;expect_error(control(0x2d0800,0,0,0,0),1117);overrun_reply=0;
  wrong_block=1;expect_error(control(0x70000,0,0,out,24),1117);wrong_block=0;
  CHECK(CloseHandle(cd)&&CloseHandle(copy)&&!live);
  puts("PASS R18 XP CD reads: 2352 raw modes, 64KiB chunks, aligned cooked ReadFile/seek/overlapped/duplicate cursor, no-media/CRC/sense/short/overrun/transport failures preserved");
}
extern void k32_ntdev_volume(struct ciuki_w32_disk_info *) __attribute__((weak));
static void volume_identity(void){
  CHECK(k32_ntdev_volume);
  struct ciuki_w32_disk_info v={.type=5,.serial=0x12345678,.max_component=255,.filesystem_flags=0x80004};
  process(0,0);k32_ntdev_volume(&v);CHECK(v.serial==0x12345678&&v.max_component==255&&v.filesystem_flags==0x80004);
  process(5,1);k32_ntdev_volume(&v);CHECK(v.serial==0x78563412&&v.max_component==110&&v.filesystem_flags==0x80005);
  v=(struct ciuki_w32_disk_info){.type=5,.serial=0x10203040,.max_component=255,.filesystem_flags=0x80000};
  k32_ntdev_volume(&v);CHECK(v.serial==0x40302010&&v.max_component==221&&v.filesystem_flags==0x80001);
  v=(struct ciuki_w32_disk_info){.type=3,.serial=0x12345678,.max_component=255};
  k32_ntdev_volume(&v);CHECK(v.serial==0x12345678&&v.max_component==255);
}
static void r19_case(const char *name) {
  process(5,1);cd=open_name("\\\\.\\E:",GENERIC_R);CHECK(cd!=K32_INVALID);
  DWORD n;int64_t pos;
  if(!strcmp(name,"lifetime-read") || !strcmp(name,"lifetime-seek")) {
    closing_handle=cd;close_on_packet=1;
    close_opcode=!strcmp(name,"lifetime-read")?0x28:0x25;
    if(close_opcode==0x28)CHECK(ReadFile(cd,out,65536+2048,&n,0)&&n==65536+2048);
    else CHECK(SetFilePointerEx(cd,-2048,&pos,2)&&pos==11999*2048);
    CHECK(!close_on_packet && reopened_handle==cd && operation_was_pinned);
    CHECK(SetFilePointerEx(reopened_handle,0,&pos,1)&&pos==0);
    CHECK(CloseHandle(reopened_handle));
  } else if(!strcmp(name,"offset")) {
    CHECK(SetFilePointerEx(cd,50*2048,&pos,0));
    HANDLE copy;CHECK(k32_native_duplicate(cd,&copy,0,0));
    OVERLAPPED ov={.offset=16*2048,.event=EVENT_HANDLE};
    CHECK(ReadFile(copy,out,2048,&n,&ov)&&n==2048&&ov.internal_high==2048);
    CHECK(ov.offset==16*2048&&!ov.offset_high&&ov.event==EVENT_HANDLE);
    CHECK(SetFilePointerEx(cd,0,&pos,1)&&pos==17*2048);
    CHECK(ReadFile(cd,out,2048,&n,0)&&last_lba==17);
    CHECK(CloseHandle(cd)&&CloseHandle(copy));
    cd=CreateFileA("\\\\.\\E:",GENERIC_R,3,0,3,0x40000000u,0);CHECK(cd!=K32_INVALID);
    CHECK(SetFilePointerEx(cd,50*2048,&pos,0));
    ov=(OVERLAPPED){.offset=16*2048};CHECK(ReadFile(cd,out,2048,&n,&ov)&&last_lba==16);
    CHECK(SetFilePointerEx(cd,0,&pos,1)&&pos==50*2048);
    expect_error(ReadFile(cd,out,2048,&n,0),87);CHECK(!n);
    CHECK(CloseHandle(cd));
  } else if(!strcmp(name,"raw-bounds")) {
    memset(q,0,16);wr32(q,12000*2048);wr32(q+8,1);
    unsigned before=cd_raw;expect_error(control(0x2403e,q,16,out,2352),87);CHECK(!completed&&cd_raw==before);
    wr32(q,11999*2048);wr32(q+8,2);expect_error(control(0x2403e,q,16,out,4704),87);CHECK(cd_raw==before);
    wr32(q+8,1);CHECK(control(0x2403e,q,16,out,2352)&&completed==2352&&last_lba==11999);
    CHECK(CloseHandle(cd));
  } else if(!strcmp(name,"media-types")) {
    empty_tray=1;
    CHECK(control(0x2d0c04,0,0,out,72)&&completed==72&&rd32(out+4)==2);
    CHECK(rd32(out+16)==0x33&&rd32(out+48)==11);
    CHECK(rd32(out+36)==4&&rd32(out+68)==8&&!rd32(out+8)&&!rd32(out+28));
    empty_tray=0;
    CHECK(control(0x2d0c04,0,0,out,72)&&rd32(out+36)==0x80000004&&rd32(out+68)==8);
    writable_medium=1;
    CHECK(control(0x2d0c04,0,0,out,72)&&rd32(out+36)==4&&rd32(out+68)==0x80000008);
    writable_medium=0;legacy_drive=1;empty_tray=1;
    CHECK(CloseHandle(cd));cd=open_name("\\\\.\\CdRom1",GENERIC_R);CHECK(cd!=K32_INVALID);
    CHECK(control(0x2d0c04,0,0,out,40)&&completed==40&&rd32(out+4)==1&&rd32(out+36)==4);
    CHECK(CloseHandle(cd));
  } else if(!strcmp(name,"adapter")) {
    memset(q,0,12);wr32(q,1);
    for(adapter_dma=0;adapter_dma<2;adapter_dma++) {
      CHECK(control(0x2d1400,q,12,out,32)&&completed==32&&out[20]==!adapter_dma);
      CHECK(rd32(out+8)==65536&&out[24]==2);
    }
    CHECK(info_queries==2&&CloseHandle(cd));
  } else if(!strcmp(name,"configuration")) {
    memset(q,0,16);wr32(q,0x1e);wr32(q+4,1);
    rejected(0x24058,q,16,out,65536,1784);
    CHECK(control(0x24058,q,16,out,8)&&completed==8&&CloseHandle(cd));
  } else CHECK(0);
  CHECK(!live);printf("PASS R19 %s\n",name);
}
/* Pause immediately after native dup, exactly where the review interleaves
 * close/reuse. A contending close either finishes (old code) or yields on
 * the table lock (fixed code); no timing or production-private fields. */
static pthread_mutex_t duplicate_mutex=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t duplicate_cond=PTHREAD_COND_INITIALIZER;
static unsigned duplicate_active, duplicate_ready, close_finished, close_blocked, reuse_source;
void cdrom_duplicate_checkpoint(void) {
  pthread_mutex_lock(&duplicate_mutex);
  if(duplicate_active){
    duplicate_ready=1;pthread_cond_broadcast(&duplicate_cond);
    while(!close_finished&&!close_blocked)pthread_cond_wait(&duplicate_cond,&duplicate_mutex);
  }
  pthread_mutex_unlock(&duplicate_mutex);
}
void cdrom_table_wait(void) {
  pthread_mutex_lock(&duplicate_mutex);
  if(duplicate_active){close_blocked=1;pthread_cond_broadcast(&duplicate_cond);}
  pthread_mutex_unlock(&duplicate_mutex);sched_yield();
}
static void *close_during_duplicate(void *unused) {
  (void)unused;pthread_mutex_lock(&duplicate_mutex);
  while(!duplicate_ready)pthread_cond_wait(&duplicate_cond,&duplicate_mutex);
  pthread_mutex_unlock(&duplicate_mutex);
  CHECK(CloseHandle(cd));
  if(reuse_source){reopened_handle=open_name("\\\\.\\E:",0);CHECK(reopened_handle==cd);}
  pthread_mutex_lock(&duplicate_mutex);close_finished=1;pthread_cond_broadcast(&duplicate_cond);
  pthread_mutex_unlock(&duplicate_mutex);return 0;
}
static void r20_case(const char *name) {
  process(5,1);cd=open_name("\\\\.\\E:",GENERIC_R);CHECK(cd!=K32_INVALID);
  memset(q,0,16);wr32(q,11999*2048);wr32(q+8,1);
  if(!strcmp(name,"raw-cdda")||!strcmp(name,"raw-modes")){
    capacity_refused=1;
    for(unsigned mode=!strcmp(name,"raw-cdda")?2:0;mode<3;mode++){
      wr32(q+12,mode);unsigned before=cd_raw;
      CHECK(control(0x2403e,q,16,out,2352)&&completed==2352&&cd_raw==before+1&&last_lba==11999);
      wr32(q+8,2);before=cd_raw;
      expect_error(control(0x2403e,q,16,out,4704),87);CHECK(!completed&&cd_raw==before);
      wr32(q+8,1);wr32(q,12000*2048);
      expect_error(control(0x2403e,q,16,out,2352),87);CHECK(!completed&&cd_raw==before);
      wr32(q,11999*2048);
    }
  }else if(!strcmp(name,"raw-failures")){
    unsigned before=cd_raw;toc_missing=1;
    expect_error(control(0x2403e,q,16,out,2352),1117);CHECK(!completed&&cd_raw==before);
    toc_missing=0;toc_bad=1;
    expect_error(control(0x2403e,q,16,out,2352),1117);CHECK(!completed&&cd_raw==before);
    toc_bad=0;sense_key=2;sense_asc=0x3a;
    expect_error(control(0x2403e,q,16,out,2352),1112);CHECK(!completed&&cd_raw==before);
    sense_key=0;native_failure=-EIO;
    expect_error(control(0x2403e,q,16,out,2352),1117);CHECK(!completed&&cd_raw==before);
  }else if(!strcmp(name,"media-ua")){
    feature_ua=1;
    CHECK(control(0x2d0c04,0,0,out,72)&&completed==72&&rd32(out+4)==2);
    CHECK(!feature_ua&&rd32(out+16)==0x33&&rd32(out+48)==11);
  }else if(!strcmp(name,"media-feature-error")){
    feature_failure=0x21;writable_medium=1;
    CHECK(control(0x2d0c04,0,0,out,72)&&completed==72&&rd32(out+4)==2);
    CHECK(rd32(out+36)==4&&rd32(out+68)==8); /* uncertain mounted information */
  }else if(!strcmp(name,"media-cache")){
    CHECK(control(0x2d0c04,0,0,out,72)&&completed==72);
    CHECK(CloseHandle(cd));cd=open_name("\\\\.\\E:",GENERIC_R);CHECK(cd!=K32_INVALID);
    sense_key=6;sense_asc=0x28;
    CHECK(control(0x2d0c04,0,0,out,72)&&completed==72&&rd32(out+4)==2);
    CHECK(rd32(out+36)==4&&rd32(out+68)==8);
    sense_key=0;empty_tray=1;
    CHECK(control(0x2d0c04,0,0,out,72)&&completed==72&&rd32(out+4)==2);
  }else if(!strcmp(name,"duplicate-close")||!strcmp(name,"duplicate-reuse")){
    int64_t pos;CHECK(SetFilePointerEx(cd,16*2048,&pos,0));
    reuse_source=!strcmp(name,"duplicate-reuse");duplicate_active=1;
    pthread_t closer;CHECK(!pthread_create(&closer,0,close_during_duplicate,0));
    HANDLE copy;CHECK(k32_native_duplicate(cd,&copy,1,0));CHECK(!pthread_join(closer,0));
    duplicate_active=0;CHECK(k32_ntdev_is(copy)&&k32_native_inheritable(copy)==1);
    DWORD n;CHECK(ReadFile(copy,out,2048,&n,0)&&n==2048&&last_lba==16);
    CHECK(SetFilePointerEx(copy,0,&pos,1)&&pos==17*2048);
    if(reuse_source){CHECK(SetFilePointerEx(reopened_handle,0,&pos,1)&&!pos);CHECK(CloseHandle(reopened_handle));}
    CHECK(CloseHandle(copy));CHECK(!live);printf("PASS R20 %s\n",name);return;
  }else if(!strcmp(name,"duplicate-flags")){
    HANDLE copy;CHECK(k32_native_duplicate(cd,&copy,0,1)&&k32_ntdev_is(copy));
    CHECK(!k32_native_inheritable(copy));DWORD n;CHECK(ReadFile(copy,out,2048,&n,0)&&n==2048);
    CHECK(CloseHandle(copy));
    cd=CreateFileA("\\\\.\\E:",GENERIC_R,3,0,3,0x40000000u,0);CHECK(cd!=K32_INVALID);
    CHECK(k32_native_duplicate(cd,&copy,0,0));CHECK(CloseHandle(cd));
    expect_error(ReadFile(copy,out,2048,&n,0),87);OVERLAPPED ov={.offset=16*2048};
    CHECK(ReadFile(copy,out,2048,&n,&ov)&&last_lba==16);
    int64_t pos;CHECK(SetFilePointerEx(copy,0,&pos,1)&&!pos);
    CHECK(CloseHandle(copy));CHECK(!live);printf("PASS R20 %s\n",name);return;
  }else CHECK(0);
  CHECK(CloseHandle(cd)&&!live);printf("PASS R20 %s\n",name);
}
static void r21_case(const char *name) {
  process(5,1);cd=open_name("\\\\.\\E:",GENERIC_R);CHECK(cd!=K32_INVALID);
  empty_tray=1; /* Supported types do not depend on TEST UNIT READY. */
  if(!strcmp(name,"media-ua")||!strcmp(name,"media-last-retry")){
    feature_ua=!strcmp(name,"media-ua")?2:4;
    unsigned attempts=feature_ua+1;
    CHECK(control(0x2d0c04,0,0,out,72)&&completed==72&&rd32(out+4)==2);
    CHECK(!feature_ua&&cd_config==attempts);
    CHECK(rd32(out+16)==0x33&&rd32(out+48)==11&&rd32(out+36)==4&&rd32(out+68)==8);
    CHECK(control(0x2d0c04,0,0,out,72)&&completed==72&&rd32(out+4)==2);
    CHECK(cd_config==attempts); /* Conclusive classification is cached. */
  }else if(!strcmp(name,"media-unresolved")||!strcmp(name,"media-error")){
    unsigned attempts=!strcmp(name,"media-unresolved")?5:1;
    DWORD error=attempts==5?1110:1117;
    if(attempts==5)feature_ua=6;else native_failure=-EIO;
    memset(out,0xa5,72);
    unsigned before=cd_packets;
    expect_error(control(0x2d0c04,0,0,out,72),error);
    CHECK(!completed&&cd_packets==before+attempts);
    for(unsigned i=0;i<72;i++)CHECK(out[i]==0xa5);
    if(attempts==5)CHECK(feature_ua==1&&cd_config==5);
    native_failure=0;feature_ua=2;before=cd_config;
    CHECK(control(0x2d0c04,0,0,out,72)&&completed==72&&rd32(out+4)==2);
    CHECK(!feature_ua&&cd_config==before+3); /* Failure never caches pre-MMC. */
  }else CHECK(0);
  CHECK(CloseHandle(cd)&&!live);printf("PASS R21 %s\n",name);
}
#include "kernel32_cdrom_r22_test.inc"
#include "kernel32_cdrom_r23_test.inc"
#include "kernel32_cdrom_r24_test.inc"
#include "kernel32_cdrom_r25_test.inc"
#include "kernel32_cdrom_r26_test.inc"
#include "kernel32_cdrom_r27_test.inc"
#include "kernel32_cdrom_r28_test.inc"
int main(int argc,char **argv){
  if(argc==3&&!strcmp(argv[1],"r28")){r28_case(argv[2]);return 0;}
  if(argc==3&&!strcmp(argv[1],"r27")){r27_case(argv[2]);return 0;}
  if(argc==3&&!strcmp(argv[1],"r26")){r26_case(argv[2]);return 0;}
  if(argc==3&&!strcmp(argv[1],"r25")){r25_case(argv[2]);return 0;}
  if(argc==3&&!strcmp(argv[1],"r24")){r24_case(argv[2]);return 0;}
  if(argc==3&&!strcmp(argv[1],"r23")){r23_case(argv[2]);return 0;}
  if(argc==3&&!strcmp(argv[1],"r22")){if(!strcmp(argv[2],"edges"))r22_edges();else r22_case(argv[2]);return 0;}
  if(argc==2){r19_case(argv[1]);return 0;}
  if(argc==3&&!strcmp(argv[1],"r20")){r20_case(argv[2]);return 0;}
  if(argc==3&&!strcmp(argv[1],"r21")){r21_case(argv[2]);return 0;}
  volume_identity();boot171_prefix();all_ioctls();reads_and_errors();CHECK(cd_toc&&cd_config&&cd_reads&&cd_raw);return 0;
}
