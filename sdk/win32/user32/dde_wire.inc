/* Raw DDE cross-process marshalling. Global atoms are system identities;
 * HGLOBALs and packed lParams are private and are copied/reconstructed. */
#define DW_MAGIC 0x43444448u
struct dw_wire { DWORD version,message,sync,lo,hi,bytes,token,reply; };
static struct dw_block {
  DWORD token, message, item, flags, tid;
  HWND local, peer;
  HANDLE block;
} dw_out[64], dw_in[64];
static DWORD dw_serial;
static UINT dw_slot(struct dw_block *table) {
  for(UINT i=0;i<64;i++)if(!table[i].token)return i;
  return 64;
}
static void dw_retire(HWND local,HWND peer) {
  for(UINT i=0;i<64;i++) {
    /* Original outbound blocks belong to the application's transaction.
     * Inbound copies still owned by the marshaller are reclaimed here. */
    if(dw_out[i].token && dw_out[i].local==local && dw_out[i].peer==peer)
      w32_fill(&dw_out[i],0,sizeof(dw_out[i]));
    if(dw_in[i].token && dw_in[i].local==local && dw_in[i].peer==peer) {
      if(dw_in[i].block)GlobalFree(dw_in[i].block);
      w32_fill(&dw_in[i],0,sizeof(dw_in[i]));
    }
  }
}
int u32_dde_wire_send(HWND target,UINT message,WPARAM wp,LPARAM lp,BOOL sync,UINT timeout,LRESULT *result) {
  if(message<0x3e0 || message>0x3e8 || !wp)return 0;
  DWORD pid=0;if(!GetWindowThreadProcessId(target,&pid) || pid==u32_pid())return 0;
  uintptr_t lo=0,hi=0;
  if(!UnpackDDElParam(message,lp,&lo,&hi))return -1;
  struct dw_wire w={.version=1,.message=message,.sync=sync,.lo=(DWORD)lo,.hi=(DWORD)hi};
  HANDLE block=message==0x3e8 ? (HANDLE)hi :
      message==0x3e2 || message==0x3e5 || message==0x3e7 ? (HANDLE)lo : 0;
  DWORD flags=0;UINT out=64,in=64;
  if(block) {
    w.bytes=GlobalSize(block);
    if(!w.bytes || w.bytes>65528-sizeof(w))return -1;
    const uint8_t *p=GlobalLock(block);if(!p)return -1;
    if(message!=0x3e8 && w.bytes>=2)flags=w32_u16(p);
    GlobalUnlock(block);
    out=dw_slot(dw_out);if(out==64)return -1;
    if(!++dw_serial)++dw_serial;w.token=dw_serial;
    dw_out[out]=(struct dw_block){w.token,message,(DWORD)hi,flags,u32_tid(),(HWND)wp,target,block};
    if(message==0x3e8)w.hi=0;else w.lo=0;
  }
  if(message==0x3e4 && !sync) {
    for(UINT i=0;i<64;i++)if(dw_in[i].token && dw_in[i].local==(HWND)wp && dw_in[i].peer==target &&
        (dw_in[i].message==0x3e8 ? dw_in[i].block==(HANDLE)hi : dw_in[i].item==(DWORD)hi)) {
      in=i;w.reply=dw_in[i].token;if(dw_in[i].message==0x3e8)w.hi=0;break;
    }
  }
  uint8_t *data=u32_alloc(sizeof(w)+w.bytes);
  if(!data){if(out<64)w32_fill(&dw_out[out],0,sizeof(dw_out[out]));return -1;}
  w32_copy(data,&w,sizeof(w));
  if(block){const void *p=GlobalLock(block);if(p)w32_copy(data+sizeof(w),p,w.bytes);GlobalUnlock(block);}
  COPYDATASTRUCT copy={DW_MAGIC,sizeof(w)+w.bytes,data};
  uintptr_t answer=0;
  BOOL ok=sync ? SendMessageTimeoutA(target,WM_COPYDATA,wp,(LPARAM)&copy,0,timeout,&answer) :
      u32_send_detached_from(target,&copy,(HWND)wp);
  u32_free(data);
  if(!ok){if(out<64)w32_fill(&dw_out[out],0,sizeof(dw_out[out]));return -1;}
  if(in<64) {
    struct dw_block saved=dw_in[in];w32_fill(&dw_in[in],0,sizeof(dw_in[in]));
    if(saved.message==0x3e8 || (saved.message==0x3e2 && !(lo&0x8000)) ||
       ((saved.message==0x3e5 || saved.message==0x3e7) && (!(saved.flags&0x2000) || !(lo&0x8000))))
      GlobalFree(saved.block);
  }
  if(out<64 && message==0x3e5 && !(flags&0x8000)) {
    if(flags&0x2000)GlobalFree(block);
    w32_fill(&dw_out[out],0,sizeof(dw_out[out]));
  }
  FreeDDElParam(message,lp);
  if(message==0x3e1)dw_retire((HWND)wp,target);
  if(result)*result=(LRESULT)answer;
  return 1;
}
BOOL u32_dde_wire_receive(HWND target,WPARAM wp,LPARAM lp,LRESULT *result) {
  const COPYDATASTRUCT *copy=(const void *)lp;
  if(!copy || copy->dwData!=DW_MAGIC)return 0;
  *result=0;
  if(!wp || !copy->lpData || copy->cbData<sizeof(struct dw_wire))return 1;
  struct dw_wire w;w32_copy(&w,copy->lpData,sizeof(w));
  if(w.version!=1 || w.message<0x3e0 || w.message>0x3e8 || w.sync>1 ||
      w.bytes!=copy->cbData-sizeof(w) || w.bytes>65528-sizeof(w))return 1;
  HANDLE block=0;UINT slot=64;
  if(w.bytes) {
    if(!w.token || (w.message!=0x3e2 && w.message!=0x3e5 && w.message!=0x3e7 && w.message!=0x3e8))return 1;
    block=GlobalAlloc(0x2002,w.bytes);void *p=block ? GlobalLock(block) : 0;
    if(!p){if(block)GlobalFree(block);return 1;}
    const uint8_t *bytes=(const uint8_t *)copy->lpData+sizeof(w);w32_copy(p,bytes,w.bytes);GlobalUnlock(block);
    DWORD flags=w.bytes>=2 ? w32_u16(bytes) : 0;
    if(w.message==0x3e8 || w.message==0x3e2 || (flags&0x8000)) {
      slot=dw_slot(dw_in);if(slot==64){GlobalFree(block);return 1;}
      dw_in[slot]=(struct dw_block){w.token,w.message,w.hi,flags,u32_tid(),target,(HWND)wp,block};
    }
    if(w.message==0x3e8)w.hi=U32_PTR(block);else w.lo=U32_PTR(block);
  }
  if(w.message==0x3e4 && w.reply) {
    for(UINT i=0;i<64;i++)if(dw_out[i].token==w.reply && dw_out[i].local==target && dw_out[i].peer==(HWND)wp) {
      struct dw_block saved=dw_out[i];w32_fill(&dw_out[i],0,sizeof(dw_out[i]));
      if(saved.message==0x3e8)w.hi=U32_PTR(saved.block);
      else if((w.lo&0x8000) && (saved.message==0x3e2 || (saved.flags&0x2000)))GlobalFree(saved.block);
      break;
    }
  }
  LPARAM packed=w.message==0x3e4 && w.sync ? (LPARAM)(w.lo|(w.hi<<16)) : PackDDElParam(w.message,w.lo,w.hi);
  if(w.message!=0x3e1 && w.message!=0x3e3 && !packed) {   /* UNADVISE (0,0): every link (fx-w32user) */
    if(block)GlobalFree(block);if(slot<64)w32_fill(&dw_in[slot],0,sizeof(dw_in[slot]));return 1;
  }
  if(w.sync)*result=u32_invoke(target,w.message,wp,packed);
  else {
    *result=u32_queue(u32_tid(),target,w.message,wp,packed,QS_POSTMESSAGE,u32_ticks(),u32_pointer);
    if(!*result){FreeDDElParam(w.message,packed);if(block)GlobalFree(block);if(slot<64)w32_fill(&dw_in[slot],0,sizeof(dw_in[slot]));}
  }
  return 1;
}
