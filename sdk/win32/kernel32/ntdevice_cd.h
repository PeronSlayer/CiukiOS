/* Private XP optical class encoders; included only by ntdevice.c.
 * Interface facts: ntddcdrm/stor/disk/scsi/cdvd.h, mountdev.h, Microsoft
 * DDI, ReactOS classpnp/cdrom and Wine 10.0. No upstream code is vendored.
 * See docs/validation/fx-safedisc.md, Rounds 22-24. LGPL-2.1-or-later. */
#ifndef K32_NTDEVICE_CD_H
#define K32_NTDEVICE_CD_H
/* A native descriptor write grant authorizes this one persistent setting;
 * the caller's separate HKLM permissions do not authorize a class IOCTL. */
static DWORD cd_hotplug_policy(struct nd_operation *op,int set,uint8_t *hotplug){
  struct ciuki_media_cd_policy r={.version=CIUKI_MEDIA_CD_VERSION,.size=sizeof(r),.slot=op->cursor->slot,
    .operation=(uint32_t)set,.flags=set?*hotplug:0};
  int e=media_ctl(op->fd,MEDIA_CD_POLICY,&r,sizeof(r));
  if(e)return cd_error(e);
  *hotplug=(uint8_t)r.flags;return 0;
}
static BOOL cd_device_ids(struct nd_operation *op,DWORD query,void *out,DWORD out_size,DWORD *done,OVERLAPPED *ov){
  uint8_t cdb[12]={0x12,1,0x83,0,255},vpd[255],data[1024]={0};uint32_t n=0;
  DWORD e=cd_packet(op,cdb,vpd,sizeof(vpd),&n,0);
  if(e)return cd_finish(op,ov,done,e==1||e==87?50:e,0);
  if(n<4||vpd[1]!=0x83||be16(vpd+2)>n-4)return cd_finish(op,ov,done,1117,0);
  unsigned end=4+be16(vpd+2),at=4,used=12,count=0,previous=0;
  while(at<end){
    if(end-at<4||vpd[at+3]>end-at-4)return cd_finish(op,ov,done,1117,0);
    unsigned bytes=vpd[at+3],record=(16+bytes+3)&~3u;
    if(record>sizeof(data)-used)return cd_finish(op,ov,done,1117,0);
    if(previous){data[previous+10]=(uint8_t)(used-previous);data[previous+11]=(uint8_t)((used-previous)>>8);}
    wr32(data+used,vpd[at]&15);wr32(data+used+4,vpd[at+1]&15);
    data[used+8]=(uint8_t)bytes;wr32(data+used+12,(vpd[at+1]>>4)&3);
    nd_copy(data+used+16,vpd+at+4,bytes);previous=used;used+=record;count++;at+=4+bytes;
  }
  if(query==1)return cd_finish(op,ov,done,0,0);
  e=output_bytes(out,out_size,8);if(e)return cd_finish(op,ov,done,e,0);
  wr32(data,16);wr32(data+4,used);wr32(data+8,count);
  if(used>out_size)used=out_size;
  e=output_bytes(out,out_size,used);if(e)return cd_finish(op,ov,done,e,0);
  nd_copy(out,data,used);return cd_finish(op,ov,done,0,used);
}
static DWORD cd_state_query(struct nd_operation *op,struct ciuki_media_cd_state *s){
  *s=(struct ciuki_media_cd_state){.version=CIUKI_MEDIA_CD_VERSION,.size=sizeof(*s),.slot=op->cursor->slot};
  int e=media_ctl(op->fd,MEDIA_CD_STATE,s,sizeof(*s));return e?cd_error(e):0;
}
static DWORD cd_number(struct nd_operation *op,unsigned *number){
  *number=0;
  for(unsigned slot=0;slot<op->cursor->slot;slot++){
    struct ciuki_media_cd_state s={.version=CIUKI_MEDIA_CD_VERSION,.size=sizeof(s),.slot=slot};
    int e=media_ctl(op->fd,MEDIA_CD_STATE,&s,sizeof(s));if(e)return cd_error(e);
    if(s.present)(*number)++;
  }
  return 0;
}
/* MODE SENSE(10), honoring block descriptors and all preceding pages.
 * A missing/truncated page cannot become a successful all-zero answer. */
static DWORD cd_audio_page(struct nd_operation *op,uint8_t page[16]){
  uint8_t cdb[12]={0x5a,0,0x0e},data[64];uint32_t n;
  put_be16(cdb+7,sizeof(data));DWORD e=cd_packet(op,cdb,data,sizeof(data),&n,0);
  if(e)return e;
  if(n<8)return 1117;
  unsigned end=be16(data)+2;if(end>n)end=n;
  unsigned at=8+be16(data+6);
  while(at+2<=end){
    unsigned len=data[at+1]+2;
    if(len>end-at || data[at]&0x40)return 1117;
    if((data[at]&0x3f)==0x0e){if(len<16)return 1;nd_copy(page,data+at,16);return 0;}
    at+=len;
  }
  return 1;
}
static int cd_msf(const uint8_t *msf,uint32_t *lba){
  if(msf[1]>=60||msf[2]>=75)return 0;
  uint32_t frames=((uint32_t)msf[0]*60+msf[1])*75+msf[2];
  if(frames<150)return 0;
  *lba=frames-150;return 1;
}
/* Windows' fabricated whole-disc partition framing is class metadata,
 * not a partition sector on the disc. Capacity always comes from the drive. */
static DWORD cd_partition(struct nd_operation *op,DWORD code,uint8_t data[192],uint32_t *bytes){
  uint64_t size;uint8_t geometry[32];DWORD e=cd_capacity(op,&size,geometry);if(e)return e;
  unsigned offset=0,extended=code==0x70048u||code==0x70050u;
  if(code==0x7400cu){wr32(data,1);wr32(data+4,1);offset=8;}
  if(code==0x70050u){wr32(data+4,1);wr32(data+8,1);offset=48;}
  uint8_t *p=data+offset;
  unsigned length=extended?16:8,flags=extended?32:24;
  wr32(p+length,(uint32_t)size);wr32(p+length+4,(uint32_t)(size>>32));
  p[flags]=0x0b;p[flags+2]=1;
  *bytes=offset+(extended?144:32);return 0;
}
static BOOL cd_dvd_ioctl(struct nd_operation *op,DWORD code,void *in,DWORD in_size,void *out,DWORD out_size,DWORD *done,OVERLAPPED *ov){
  uint8_t cdb[12]={0},q[24]={0},data[2052]={0};uint32_t n=0,need=0;DWORD e=0;
  if(code==0x335000u){ /* REPORT KEY: allocate AGID */
    e=output_bytes(out,out_size,4);if(e)return cd_finish(op,ov,done,e,0);
    cdb[0]=0xa4;cdb[9]=8;e=cd_packet(op,cdb,data,8,&n,0);
    if(!e&&n<8)e=1117;
    if(!e)wr32(out,data[7]>>6);
    return cd_finish(op,ov,done,e,4);
  }
  if(code==0x33500cu){ /* invalidate AGID; all sessions = FFFFFFFF */
    e=input_bytes(in,in_size,4);if(e)return cd_finish(op,ov,done,in_size<4?122:e,0);
    uint32_t id=rd32(in);if(id>3&&id!=UINT32_MAX)return cd_finish(op,ov,done,87,0);
    for(unsigned i=0;i<4;i++)if(id==UINT32_MAX||id==i){cdb[0]=0xa3;cdb[10]=(uint8_t)(i<<6|0x3f);e=cd_packet(op,cdb,0,0,0,0);if(e)break;}
    return cd_finish(op,ov,done,e,0);
  }
  if(code==0x335010u||code==0x2d4400u){ /* SET READ AHEAD: DVD/storage aliases */
    e=input_bytes(in,in_size,16);if(e)return cd_finish(op,ov,done,in_size<16?122:e,0);
    nd_copy(q,in,16);
    uint64_t a=(uint64_t)rd32(q+4)<<32|rd32(q),b=(uint64_t)rd32(q+12)<<32|rd32(q+8);
    if((a|b)&2047 || a/2048>UINT32_MAX || b/2048>UINT32_MAX)return cd_finish(op,ov,done,87,0);
    cdb[0]=0xa7;put_be32(cdb+2,(uint32_t)(a/2048));put_be32(cdb+6,(uint32_t)(b/2048));
    return cd_finish(op,ov,done,cd_packet(op,cdb,0,0,0,0),0);
  }
  if(code==0x335014u){ /* Copyright descriptor then drive RPC state */
    e=output_bytes(out,out_size,4);if(e)return cd_finish(op,ov,done,e,0);
    cdb[0]=0xad;cdb[7]=1;cdb[9]=8;e=cd_packet(op,cdb,data,8,&n,0);
    if(e)return cd_finish(op,ov,done,e,0);if(n<8)return cd_finish(op,ov,done,1117,0);
    uint8_t region[4]={data[4],data[5],0,0};
    cdb[0]=0xa4;cdb[7]=0;cdb[10]=8;e=cd_packet(op,cdb,data,8,&n,0);
    if(!e&&n<8)e=1117;
    if(!e&&data[6]!=1)e=1;
    if(!e){region[2]=(uint8_t)~data[5];region[3]=data[4]&7;nd_copy(out,region,4);}
    return cd_finish(op,ov,done,e,4);
  }
  if(code==0x335140u){ /* READ DVD STRUCTURE */
    e=input_bytes(in,in_size,17);if(e)return cd_finish(op,ov,done,in_size<17?122:e,0);nd_copy(q,in,17);
    uint64_t offset=(uint64_t)rd32(q+4)<<32|rd32(q);unsigned format=rd32(q+8),id=rd32(q+12);
    if(format>4||id>3||offset/2048>UINT32_MAX)return cd_finish(op,ov,done,87,0);
    e=output_bytes(out,out_size,4);if(e)return cd_finish(op,ov,done,e,0);
    need=out_size>sizeof(data)?sizeof(data):out_size;
    cdb[0]=0xad;put_be32(cdb+2,(uint32_t)(offset/2048));cdb[6]=q[16];cdb[7]=(uint8_t)format;
    put_be16(cdb+8,need);cdb[10]=(uint8_t)(id<<6);
    e=cd_packet(op,cdb,data,need,&n,0);
    if(!e&&n<4)e=1117;
    if(!e){if(n>be16(data)+2)n=be16(data)+2;
      /* XP also converts each complete sector field of a physical layer
       * descriptor. Truncated fields and other formats remain wire bytes. */
      if(!format)for(unsigned at=8;at<=16;at+=4)if(n>=at+4)wr32(data+at,be32(data+at));
      uint32_t len=be16(data);data[0]=(uint8_t)len;data[1]=(uint8_t)(len>>8);nd_copy(out,data,n);}
    return cd_finish(op,ov,done,e,n);
  }
  /* DVD_COPY_PROTECT_KEY: 24-byte fixed x86 header, bounded payload. */
  e=input_bytes(in,in_size,24);
  if(e)return cd_finish(op,ov,done,in_size<24?(code==0x335008u||code==0x33d018u?87:122):e,0);
  nd_copy(q,in,24);
  unsigned id=rd32(q+4),type=rd32(q+8),keylen=rd32(q);
  if(id>3)return cd_finish(op,ov,done,87,0);
  if(code==0x335008u||code==0x33d018u){
    if(code==0x335008u&&type!=1&&type!=3&&type!=0x3f)return cd_finish(op,ov,done,87,0);
    switch(type){case 1:need=12;break;case 2:case 3:case 4:need=8;break;case 5:case 6:case 8:need=4;break;case 0x80:need=2048;break;case 0x3f:need=0;break;default:return cd_finish(op,ov,done,87,0);}
    if(keylen!=24+need||in_size!=keylen)return cd_finish(op,ov,done,87,0);
    e=input_bytes(in,in_size,keylen);if(e)return cd_finish(op,ov,done,e,0);
    put_be16(data,need+2);nd_copy(data+4,(uint8_t*)in+24,need);
    cdb[0]=0xa3;put_be16(cdb+8,need+4);cdb[10]=(uint8_t)(id<<6|(type&0x3f));
    return cd_finish(op,ov,done,cd_packet_direction(op,cdb,data,need+4,0,0,CIUKI_CD_SCSI_DATA_OUT),0);
  }
  switch(type){case 1:need=12;break;case 2:case 4:need=8;break;case 5:case 8:need=4;break;case 0x80:need=2048;break;case 0x3f:need=0;break;default:return cd_finish(op,ov,done,87,0);}
  e=output_bytes(out,out_size,24+need);if(e)return cd_finish(op,ov,done,e,0);
  cdb[0]=type==0x80?0xad:0xa4;cdb[7]=type==0x80?2:0;
  put_be16(cdb+8,need?need+4:0);cdb[10]=(uint8_t)(id<<6|(type==0x80?0:type));
  if(type==4){uint64_t off=(uint64_t)rd32(q+20)<<32|rd32(q+16);if(off/2048>UINT32_MAX)return cd_finish(op,ov,done,87,0);put_be32(cdb+2,(uint32_t)(off/2048));}
  e=cd_packet(op,cdb,data,need?need+4:0,&n,0);if(e)return cd_finish(op,ov,done,e,0);
  if(!need)return cd_finish(op,ov,done,0,0);
  if(n<need+4||be16(data)<need+2)return cd_finish(op,ov,done,1117,0);
  wr32(q,24+need);if(type==4)wr32(q+12,data[4]);
  nd_copy(out,q,24);nd_copy((uint8_t*)out+24,data+4+(type==4),need-(type==4));
  if(type==4)((uint8_t*)out)[24+need-1]=0;
  return cd_finish(op,ov,done,0,24+need);
}
static BOOL cd_extended_ioctl(struct nd_operation *op,DWORD code,void *in,DWORD in_size,void *out,DWORD out_size,DWORD *done,OVERLAPPED *ov,BOOL *handled){
  uint8_t cdb[12]={0},data[1024]={0};uint32_t n=0,need=0;DWORD e=0;*handled=1;
  switch(code){
  case 0x2d0940u:case 0x2d0944u: {
    if(!op->cursor->attributes)return cd_finish(op,ov,done,5,0);
    if(code==0x2d0944u&&(op->cursor->readable||op->cursor->writable))return cd_finish(op,ov,done,87,0);
    e=input_bytes(in,in_size,1);if(e)return cd_finish(op,ov,done,in_size<1?24:e,0);
    struct ciuki_media_cd_tray r={.version=CIUKI_MEDIA_CD_VERSION,.size=sizeof(r),.slot=op->cursor->slot,.action=*(uint8_t*)in!=0};
    int rc=media_ctl(op->fd,code==0x2d0940u?MEDIA_CD_EJECTION:MEDIA_CD_MCN,&r,sizeof(r));
    return cd_finish(op,ov,done,rc?cd_error(rc):0,0);
  }
  case 0x2d4818u:case 0x24818u:case 0x74818u: {
    /* PnP re-enumeration: query the actual optical inventory. */
    struct ciuki_media_cd_state s;e=cd_state_query(op,&s);return cd_finish(op,ov,done,e,0);
  }
  case 0x2d5000u:case 0x2d5004u:case 0x2dd000u:case 0x2dd004u:
  case 0x4101cu:case 0x2d1100u:
    /* No HBA rescan/reset or SMART prediction service on the ATAPI LUN.
     * The port may return INVALID_DEVICE_REQUEST; never fabricate success. */
    return cd_finish(op,ov,done,1,0);
  case 0x2402cu: { /* READ SUB-CHANNEL: MSF only for CURRENT_POSITION. */
    e=input_bytes(in,in_size,2);if(e)return cd_finish(op,ov,done,in_size<2?122:e,0);
    uint8_t query[2];nd_copy(query,in,2);
    if(query[0]<1||query[0]>3)return cd_finish(op,ov,done,87,0);
    e=output_bytes(out,out_size,24);if(e)return cd_finish(op,ov,done,e,0);
    need=query[0]==1?16:24;cdb[0]=0x42;cdb[1]=query[0]==1?2:0;cdb[2]=0x40;cdb[3]=query[0];
    cdb[6]=query[0]==3?query[1]:0;put_be16(cdb+7,need);
    e=cd_packet(op,cdb,data,need,&n,0);if(!e&&n<need)e=1117;
    if(!e)nd_copy(out,data,need);return cd_finish(op,ov,done,e,need);
  }
  case 0x24034u:case 0x24014u:case 0x24028u: {
    if(code==0x24028u)e=input_bytes(in,in_size,4);else e=output_bytes(out,out_size,4);
    if(e)return cd_finish(op,ov,done,code==0x24028u&&in_size<4?122:e,0);
    uint8_t volume[4],page[16];if(code==0x24028u)nd_copy(volume,in,4);
    e=cd_audio_page(op,page);if(e)return cd_finish(op,ov,done,e,0);
    if(code==0x24034u){data[0]=page[5]&15;data[2]=page[7];data[3]=page[6];}
    else for(unsigned i=0;i<4;i++)data[i]=page[9+2*i];
    if(code!=0x24028u){nd_copy(out,data,4);return cd_finish(op,ov,done,0,4);}
    for(unsigned i=0;i<8;i++)data[i]=0;
    nd_copy(data+8,page,16);data[8]&=0x7f;
    for(unsigned i=0;i<4;i++)data[17+2*i]=volume[i];
    cdb[0]=0x55;cdb[1]=0x10;cdb[8]=24;
    return cd_finish(op,ov,done,cd_packet_direction(op,cdb,data,24,0,0,CIUKI_CD_SCSI_DATA_OUT),0);
  }
  case 0x24004u:case 0x24018u:case 0x24008u:case 0x2400cu:case 0x24010u: {
    if(code==0x24004u||code==0x24018u){
      need=code==0x24018u?6:3;e=input_bytes(in,in_size,need);if(e)return cd_finish(op,ov,done,in_size<need?122:e,0);
      uint8_t msf[6];nd_copy(msf,in,need);uint32_t start,end=0;
      if(!cd_msf(msf,&start)||(need==6&&(!cd_msf(msf+3,&end)||end<=start)))return cd_finish(op,ov,done,87,0);
      if(need==3){cdb[0]=0x2b;put_be32(cdb+2,start);return cd_finish(op,ov,done,cd_packet(op,cdb,0,0,0,0),0);}
      struct ciuki_media_cd_state s;e=cd_state_query(op,&s);if(e)return cd_finish(op,ov,done,e,0);
      struct ciuki_media_cd_play r={CIUKI_MEDIA_CD_VERSION,sizeof(r),op->cursor->slot,s.generation,start,end};
      int rc=media_ctl(op->fd,MEDIA_CD_PLAY,&r,sizeof(r));return cd_finish(op,ov,done,rc?cd_error(rc):0,0);
    }
    struct ciuki_media_cd_state s;e=cd_state_query(op,&s);if(e)return cd_finish(op,ov,done,e,0);
    struct ciuki_media_cd_pause r={.version=CIUKI_MEDIA_CD_VERSION,.size=sizeof(r),.slot=op->cursor->slot,.generation=s.generation,
      .action=code==0x24008u?CIUKI_CD_ACTION_STOP:code==0x24010u?CIUKI_CD_ACTION_RESUME:CIUKI_CD_ACTION_PAUSE};
    int rc=media_ctl(op->fd,MEDIA_CD_PAUSE,&r,sizeof(r));return cd_finish(op,ov,done,rc?cd_error(rc):0,0);
  }
  case 0x20040u: {
    e=output_bytes(out,out_size,4);if(e)return cd_finish(op,ov,done,e,0);
    cdb[0]=0x43;put_be16(cdb+7,804);e=cd_packet(op,cdb,data,804,&n,0);if(e)return cd_finish(op,ov,done,e,0);
    if(n<12||be16(data)+2>n||(be16(data)-2)%8)return cd_finish(op,ov,done,1117,0);
    uint32_t types=0;for(unsigned i=4;i+8<=be16(data)+2;i+=8)if(data[i+2]!=0xaa)types|=data[i+1]&4?2:1;
    wr32(out,types);return cd_finish(op,ov,done,0,4);
  }
  case 0x7405cu:case 0x74004u:case 0x70048u:case 0x7400cu:case 0x70050u: {
    need=code==0x7405cu?8:code==0x74004u?32:code==0x70048u?144:code==0x7400cu?40:192;
    e=output_bytes(out,out_size,need);if(e)return cd_finish(op,ov,done,e,0);
    if(need==8){uint64_t size;uint8_t geometry[32];e=cd_capacity(op,&size,geometry);if(!e){wr32(data,(uint32_t)size);wr32(data+4,(uint32_t)(size>>32));}}
    else e=cd_partition(op,code,data,&need);
    if(!e)nd_copy(out,data,need);return cd_finish(op,ov,done,e,need);
  }
  case 0x70024u: {
    uint8_t tur[12]={0};e=cd_packet(op,tur,0,0,0,0);if(e)return cd_finish(op,ov,done,e,0);
    const uint16_t features[]={0x20,0x21,0x26};int writable=0;
    for(unsigned i=0;i<3;i++){e=cd_feature(op,features[i],data,&n);if(e==1||e==87)continue;if(e)return cd_finish(op,ov,done,e,0);if(n>=12&&(data[10]&1))writable=1;}
    return cd_finish(op,ov,done,writable?0:19,0);
  }
  case 0x2d0c14u:case 0x2dcc18u: { /* fixed ATAPI bus, removable medium, media lock supported */
    if(code==0x2d0c14u)e=output_bytes(out,out_size,8);
    else e=input_bytes(in,in_size,8);
    if(e)return cd_finish(op,ov,done,code==0x2dcc18u&&in_size<8?24:e,0);
    cdb[0]=0x12;cdb[4]=36;e=cd_packet(op,cdb,data,36,&n,0);if(e)return cd_finish(op,ov,done,e,0);if(n<36)return cd_finish(op,ov,done,1117,0);
    uint8_t hot[8]={8,0,0,0,(uint8_t)(data[1]>>7),0,0,0};
    if(code==0x2dcc18u){
      const uint8_t *q=in;
      if(rd32(q)!=8||q[4]!=hot[4]||q[5]||q[6]>1||q[7])return cd_finish(op,ov,done,87,0);
      hot[6]=q[6];e=cd_hotplug_policy(op,1,hot+6);return cd_finish(op,ov,done,e,0);
    }
    e=cd_hotplug_policy(op,0,hot+6);if(e)return cd_finish(op,ov,done,e,0);
    nd_copy(out,hot,8);return cd_finish(op,ov,done,0,8);
  }
  case 0x2d4808u:case 0x2d480cu:case 0x2d080cu:case 0x24808u:case 0x2480cu:case 0x74808u:case 0x7480cu: {
    struct ciuki_media_cd_state s;e=cd_state_query(op,&s);if(e)return cd_finish(op,ov,done,e,0);
    struct ciuki_media_cd_tray r={CIUKI_MEDIA_CD_VERSION,sizeof(r),op->cursor->slot,s.generation,
      (code&0xff)==8?CIUKI_CD_TRAY_OPEN:CIUKI_CD_TRAY_CLOSE};
    int rc=media_ctl(op->fd,MEDIA_CD_TRAY,&r,sizeof(r));return cd_finish(op,ov,done,rc?cd_error(rc):0,0);
  }
  case 0x2d4810u:case 0x2d4814u:case 0x24810u:case 0x24814u:case 0x74810u:case 0x74814u:
    cdb[0]=(code&0xff)==0x10?0x16:0x17;return cd_finish(op,ov,done,cd_packet(op,cdb,0,0,0,0),0);
  case 0x41010u:case 0x4100cu:
    /* HBA-only requests fail on the port-created CD LUN (Microsoft DDI;
     * ReactOS scsiport). STORAGE_QUERY_PROPERTY is the PDO interface. */
    return cd_finish(op,ov,done,1,0);
  case 0x41020u:case 0x41024u:
    /* Crash-dump port pointers have no user-mode implementation here.
     * Never fabricate a kernel address or a successful dump registration. */
    return cd_finish(op,ov,done,1,0);
  case 0x4d008u: /* No HBA miniport service. Validate the SRB before refusal. */
    e=input_bytes(in,in_size,28);if(e)return cd_finish(op,ov,done,in_size<28?122:e,0);
    if(rd32(in)!=28)return cd_finish(op,ov,done,87,0);
    /* METHOD_BUFFERED allocates max(input, output): miniports may return
     * a data payload larger than their input header (DDK ntddscsi). */
    if(rd32((uint8_t*)in+24)>(in_size>out_size?in_size:out_size)-28)return cd_finish(op,ov,done,122,0);
    return cd_finish(op,ov,done,1,0);
  case 0x4d0008u:case 0x4d0000u: {
    e=output_bytes(out,out_size,4);if(e)return cd_finish(op,ov,done,e,0);
    unsigned number;e=cd_number(op,&number);if(e)return cd_finish(op,ov,done,e,0);
    const char prefix[]="\\Device\\CdRom";unsigned at=2;
    for(unsigned i=0;prefix[i];i++){data[at]=(uint8_t)prefix[i];at+=2;}
    if(number>=10){data[at]=(uint8_t)('0'+number/10);at+=2;}data[at]=(uint8_t)('0'+number%10);at+=2;
    data[0]=(uint8_t)(at-2); /* identifier is opaque; stable physical slot, independent of media */
    if(out_size<at){
      nd_copy(out,data,4);op->completed=4;return finish_status(ov,done,234,0x80000005u,4);
    }
    nd_copy(out,data,at);return cd_finish(op,ov,done,0,at);
  }
  case 0x335000u:case 0x335004u:case 0x335008u:case 0x33d018u:case 0x33500cu:case 0x335010u:case 0x335014u:case 0x335140u:case 0x2d4400u:
    return cd_dvd_ioctl(op,code,in,in_size,out,out_size,done,ov);
  case 0x24060u: { /* XP CDROM_SET_SPEED (CdromSetSpeed). */
    e=input_bytes(in,in_size,12);if(e)return cd_finish(op,ov,done,in_size<12?24:e,0);
    uint8_t q[12];nd_copy(q,in,12);
    if(rd32(q)==1){
      e=input_bytes(in,in_size,36);if(e)return cd_finish(op,ov,done,in_size<36?24:e,0);
      uint8_t stream[36];nd_copy(stream,in,36);
      if(rd32(stream+28)>1||stream[32]>1||stream[33]>1||stream[34]>1||stream[35]>1||rd32(stream+20)>rd32(stream+24))return cd_finish(op,ov,done,87,0);
      /* SET STREAMING uses one big-endian performance descriptor. */
      data[0]=(uint8_t)((stream[33]?2:0)|(stream[32]?4:0)|(stream[34]?1:0)|(rd32(stream+28)<<3));
      for(unsigned i=0;i<6;i++)put_be32(data+4+4*i,rd32(stream+(i<2?20+4*i:4+4*(i-2))));
      cdb[0]=0xb6;cdb[10]=28;
      return cd_finish(op,ov,done,cd_packet_policy(op,cdb,data,28,0,0,CIUKI_CD_SCSI_DATA_OUT,stream[35]?CIUKI_CD_CLASS_SPEED_PERSIST:0),0);
    }
    if(rd32(q)||rd32(q+8)>1)return cd_finish(op,ov,done,87,0);
    cdb[0]=0xbb;cdb[1]=(uint8_t)rd32(q+8);
    cdb[2]=q[5];cdb[3]=q[4];cdb[4]=q[7];cdb[5]=q[6];
    return cd_finish(op,ov,done,cd_packet(op,cdb,0,0,0,0),0);
  }
  case 0x24064u:
    e=output_bytes(out,out_size,36);if(e)return cd_finish(op,ov,done,e,0);
    cdb[0]=0x12;cdb[4]=36;e=cd_packet(op,cdb,data,36,&n,0);if(!e&&n<36)e=1117;
    if(!e)nd_copy(out,data,n);return cd_finish(op,ov,done,e,n);
  case 0x2d0c10u: /* USB-only serial IOCTL, not MMC READ DISC INFORMATION. */
    return cd_finish(op,ov,done,1,0);
  default:*handled=0;return 0;
  }
}
#endif
