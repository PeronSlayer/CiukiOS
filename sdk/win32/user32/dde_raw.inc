/* Raw WM_DDE peers translated into the same DDEML transaction/callback queue. */
static struct {
  DWORD serial, transaction, type, format, flags;
  HWND local, peer;
  ATOM atom;
  HANDLE block;
} rm_pending[64], rm_data[64];
static DWORD rm_serial;
static struct {HWND local,peer;char item[256];UINT format,type;} rm_links[64];
static struct {HWND client,peer,answer;ATOM service,topic;} rm_connect;
static UINT rm_name(ATOM atom,char text[256]) {
  struct w32r_reply r;char utf8[W32R_NAME];
  if(!atom){text[0]=0;return 0;}
  if(!u32_directory(W32R_ATOM_NAME,(HWND)(uintptr_t)atom,0,0,0,"",0,0,&r,utf8,sizeof(utf8)) || !r.data_bytes)return 0;
  u32_progman_ansi(utf8);u32_strcpy(text,256,utf8);return w32_strlen(text);
}
static UINT rm_slot(BOOL data) {
  for(UINT i=0;i<64;i++)if(!(data ? rm_data[i].serial : rm_pending[i].serial))return i;
  return 64;
}
static BOOL rm_post(HWND to,HWND from,UINT message,uintptr_t lo,uintptr_t hi) {
  LPARAM packed=PackDDElParam(message,lo,hi);
  /* TERMINATE and UNADVISE carry two words; (0,0) is a valid lParam (fx-w32user). */
  if(!packed && message!=0x3e1 && message!=0x3e3)return 0;
  BOOL ok=PostMessageA(to,message,(WPARAM)from,packed);
  if(!ok)FreeDDElParam(message,packed);
  return ok;
}
static BOOL raw_initiate(HWND server,HWND client,const char *service,const char *topic,DWORD *id) {
  if(rm_connect.client)return 0;
  ATOM a=raw_atom(service),b=raw_atom(topic);if(!a || !b){raw_atom_drop(a);raw_atom_drop(b);return 0;}
  rm_connect.client=client;rm_connect.peer=server;rm_connect.service=a;rm_connect.topic=b;rm_connect.answer=0;
  uintptr_t result=0;
  SendMessageTimeoutA(server,0x3e0,(WPARAM)client,(LPARAM)((DWORD)a|((DWORD)b<<16)),0,1000,&result);
  BOOL ok=rm_connect.answer==server;
  w32_fill(&rm_connect,0,sizeof(rm_connect));raw_atom_drop(a);raw_atom_drop(b);
  if(ok){if(!++rm_serial)++rm_serial;*id=0x80000000u|rm_serial;}
  return ok;
}
static void raw_ml_cleanup(HWND local,HWND peer) {
  for(UINT i=0;i<64;i++) {
    if(rm_pending[i].serial && rm_pending[i].local==local && rm_pending[i].peer==peer) {
      if(rm_pending[i].block && rm_pending[i].flags)GlobalFree(rm_pending[i].block);
      raw_atom_drop(rm_pending[i].atom);w32_fill(&rm_pending[i],0,sizeof(rm_pending[i]));
    }
    if(rm_links[i].local==local && rm_links[i].peer==peer)w32_fill(&rm_links[i],0,sizeof(rm_links[i]));
    if(rm_data[i].serial && rm_data[i].local==local && rm_data[i].peer==peer) {
      /* DATA records own only copied metadata. The raw sender or wire
       * marshaller owns blocks until their acknowledgement. */
      w32_fill(&rm_data[i],0,sizeof(rm_data[i]));
    }
  }
}
static BOOL rm_deliver(HWND to,HWND from,BOOL server,struct dq_wire *wire,const void *payload) {
  uint8_t *p=u32_alloc(sizeof(*wire)+wire->bytes);if(!p)return 0;
  w32_copy(p,wire,sizeof(*wire));if(wire->bytes)w32_copy(p+sizeof(*wire),payload,wire->bytes);
  COPYDATASTRUCT copy={DQ_WIRE,sizeof(*wire)+wire->bytes,p};LRESULT result=0;
  if(server)queue_server(to,(WPARAM)from,(LPARAM)&copy,&result);
  else result=queue_client(to,WM_COPYDATA,(WPARAM)from,(LPARAM)&copy);
  u32_free(p);return result!=0;
}
static int raw_dq_send(HWND to,HWND from,const struct dq_wire *w,const void *payload) {
  UINT c=0;while(c<32 && (!conversations[c].handle || conversations[c].raw!=2 ||
      conversations[c].server!=to || conversations[c].id!=w->conversation ||
      instances[instance_of(conversations[c].instance)].client!=from))c++;
  UINT s=0;while(s<32 && (!incoming[s].id || !incoming[s].raw || incoming[s].window!=from ||
      incoming[s].client!=to || incoming[s].id!=w->conversation))s++;
  if(c==32 && s==32)return 0;
  if(w->action==DQ_CANCEL)return 1; /* late raw replies are retired by serial */
  if(w->action==DQ_TERMINATED)return rm_post(to,from,0x3e1,0,0) ? 1 : -1;
  if(c<32 && w->action==DQ_ADVACK) {
    UINT k=0;while(k<64 && (rm_data[k].serial!=w->transaction || rm_data[k].local!=from || rm_data[k].peer!=to))k++;
    if(k==64)return -1;
    ATOM atom=rm_data[k].atom;HANDLE block=rm_data[k].block;DWORD flags=rm_data[k].flags;
    BOOL ok=rm_post(to,from,0x3e4,w->status,atom);
    if(ok) {
      if(block && (flags&0x2000) && (w->status&0x8000))GlobalFree(block);
      /* On a negative reply the wire marshaller retires its copy; a local
       * raw sender retains its original block. */
      w32_fill(&rm_data[k],0,sizeof(rm_data[k]));
    }
    return ok ? 1 : -1;
  }
  if(c<32 && w->action==DQ_REQUEST) {
    UINT k=rm_slot(0);if(k==64)return -1;
    UINT base=w->type&~0xcu;ATOM atom=w->item[0] ? raw_atom(w->item) : 0;
    HANDLE block=0;UINT message=0;uintptr_t lo=0,hi=atom;
    if(base==0x20b0){message=0x3e6;lo=w->format;}
    else if(base==0x8040){message=0x3e3;lo=w->format;}
    else if(base==0x1030) {
      message=0x3e2;block=GlobalAlloc(0x2002,4);uint8_t *p=block ? GlobalLock(block) : 0;
      if(p){w32_put16(p,(w->type&4 ? 0x4000 : 0)|(w->type&8 ? 0x8000 : 0));w32_put16(p+2,w->format);GlobalUnlock(block);}lo=(uintptr_t)block;
    } else if(base==0x4050) {
      message=0x3e8;BOOL wide=IsWindowUnicode(to);
      DWORD size=w->unicode==(DWORD)wide ? w->bytes : wide ? w->bytes*2 : w->bytes/2+1;
      block=GlobalAlloc(0x2002,size);void *p=block ? GlobalLock(block) : 0;
      if(p) {
        if(w->unicode==(DWORD)wide)w32_copy(p,payload,w->bytes);
        else if(wide)u32_to_wide(p,size/2,payload,-1);
        else u32_to_ansi(p,size,payload,-1);
        GlobalUnlock(block);
      }
      hi=(uintptr_t)block;
    }
    if(!message || ((base==0x4050 || base==0x1030) && !block) || (base!=0x4050 && w->item[0] && !atom)) {
      if(block)GlobalFree(block);raw_atom_drop(atom);return -1;
    }
    if(!++rm_serial)++rm_serial;
    rm_pending[k].serial=rm_serial;rm_pending[k].transaction=w->transaction;rm_pending[k].type=w->type;
    rm_pending[k].format=w->format;rm_pending[k].local=from;rm_pending[k].peer=to;rm_pending[k].atom=atom;rm_pending[k].block=block;
    rm_pending[k].flags=1; /* outgoing request owns its original block */
    if(!rm_post(to,from,message,lo,hi)) {
      if(block)GlobalFree(block);raw_atom_drop(atom);w32_fill(&rm_pending[k],0,sizeof(rm_pending[k]));return -1;
    }
    return 1;
  }
  if(s<32 && (w->action==DQ_REPLY || w->action==DQ_ADVISE)) {
    UINT k=64;ATOM atom=0;
    if(w->action==DQ_REPLY) {
      for(k=0;k<64;k++)if(rm_pending[k].serial==w->transaction && rm_pending[k].local==from && rm_pending[k].peer==to)break;
      if(k==64)return -1;atom=rm_pending[k].atom;
    } else atom=raw_atom(w->item);
    if((w->action==DQ_REPLY && w->has_data) || w->action==DQ_ADVISE) {
      HANDLE block=0;
      if(w->has_data) {
        block=GlobalAlloc(0x2002,w->bytes+4);uint8_t *p=block ? GlobalLock(block) : 0;
        if(!p){if(block)GlobalFree(block);return -1;}
        w32_put16(p,0x2000|(w->action==DQ_REPLY ? 0x1000 : w->type&8 ? 0x8000 : 0));
        w32_put16(p+2,w->format);if(w->bytes)w32_copy(p+4,payload,w->bytes);GlobalUnlock(block);
      }
      BOOL ok=rm_post(to,from,0x3e5,(uintptr_t)block,atom);
      if(!ok){if(block)GlobalFree(block);if(k==64)raw_atom_drop(atom);return -1;}
      if(w->action==DQ_ADVISE && (w->type&8)) {
        UINT d=rm_slot(1);if(d<64) {
          rm_data[d].serial=++rm_serial;rm_data[d].local=from;rm_data[d].peer=to;
          rm_data[d].atom=atom;rm_data[d].block=block;rm_data[d].format=w->format;rm_data[d].type=DQ_ADVISE;
        }
      }
      if(k<64)w32_fill(&rm_pending[k],0,sizeof(rm_pending[k]));
      return 1;
    }
    if(rm_pending[k].type==0x4050)atom=(ATOM)0;
    uintptr_t high=(rm_pending[k].type&~0xcu)==0x4050 ? (uintptr_t)rm_pending[k].block : atom;
    BOOL ok=rm_post(to,from,0x3e4,w->status,high);
    if(ok) {
      if((rm_pending[k].type&~0xcu)==0x1030 && (w->status&0x8000) && rm_pending[k].block)GlobalFree(rm_pending[k].block);
      w32_fill(&rm_pending[k],0,sizeof(rm_pending[k]));
    }
    return ok ? 1 : -1;
  }
  return -1;
}
static BOOL raw_ml_client(HWND h,UINT message,WPARAM wp,LPARAM lp,LRESULT *result) {
  if(message<0x3e0 || message>0x3e8)return 0;
  *result=0;
  if(message==0x3e4 && rm_connect.client==h && rm_connect.peer==(HWND)wp) {
    ATOM a=(ATOM)((uintptr_t)lp&65535),b=(ATOM)(((uintptr_t)lp>>16)&65535);
    if(a==rm_connect.service && b==rm_connect.topic)rm_connect.answer=(HWND)wp;
    raw_atom_drop(a);raw_atom_drop(b);return 1;
  }
  UINT c=0;while(c<32 && (!conversations[c].handle || conversations[c].raw!=2 || conversations[c].server!=(HWND)wp ||
      instances[instance_of(conversations[c].instance)].client!=h))c++;
  if(c==32)return 0;
  if(message==0x3e1) {
    if(!conversations[c].terminated) {
      struct dq_wire w={.action=DQ_TERMINATED,.conversation=conversations[c].id};
      rm_deliver(h,(HWND)wp,0,&w,0);
      if(!conversations[c].closing)PostMessageA((HWND)wp,0x3e1,(WPARAM)h,0);
      raw_ml_cleanup(h,(HWND)wp);
    }
    return 1;
  }
  uintptr_t lo=0,hi=0;if(!UnpackDDElParam(message,lp,&lo,&hi))return 1;
  if(message==0x3e4) {
    UINT k=0;while(k<64 && (!rm_pending[k].serial || rm_pending[k].local!=h || rm_pending[k].peer!=(HWND)wp ||
      ((rm_pending[k].type&~0xcu)==0x4050 ? rm_pending[k].block!=(HANDLE)hi : rm_pending[k].atom!=(ATOM)hi)))k++;
    if(k<64) {
      UINT base=rm_pending[k].type&~0xcu;
      if((lo&0x8000) && (base==0x1030 || base==0x8040)) {
        char item[256];rm_name((ATOM)hi,item);
        for(UINT j=0;j<64;j++)if(rm_links[j].local==h && rm_links[j].peer==(HWND)wp &&
            (!item[0] || !u32_stricmp(item,rm_links[j].item)) &&
            (!rm_pending[k].format || rm_links[j].format==rm_pending[k].format))
          w32_fill(&rm_links[j],0,sizeof(rm_links[j]));
        if(base==0x1030)for(UINT j=0;j<64;j++)if(!rm_links[j].local) {
          rm_links[j].local=h;rm_links[j].peer=(HWND)wp;rm_links[j].type=rm_pending[k].type;
          rm_links[j].format=rm_pending[k].format;u32_strcpy(rm_links[j].item,256,item);break;
        }
      }
      struct dq_wire w={.action=DQ_REPLY,.conversation=conversations[c].id,.transaction=rm_pending[k].transaction,
          .type=rm_pending[k].type,.format=rm_pending[k].format,.status=(DWORD)lo&0xc000};
      if(rm_pending[k].block && ((w.type&~0xcu)!=0x1030 || !(lo&0x8000)))GlobalFree(rm_pending[k].block);
      w32_fill(&rm_pending[k],0,sizeof(rm_pending[k]));
      if((w.type&~0xcu)!=0x4050)raw_atom_drop((ATOM)hi);
      rm_deliver(h,(HWND)wp,0,&w,0);
    }
  } else if(message==0x3e5) {
    HANDLE block=(HANDLE)lo;const uint8_t *p=block ? GlobalLock(block) : 0;
    DWORD size=block ? GlobalSize(block) : 0,flags=p && size>=4 ? w32_u16(p) : 0;
    struct dq_wire w={.conversation=conversations[c].id,.action=DQ_ADVISE,.type=flags&0x8000 ? 8 : 0,
        .format=p && size>=4 ? w32_u16(p+2) : 0,.bytes=size>=4 ? size-4 : 0,.has_data=p && size>=4};
    rm_name((ATOM)hi,w.item);
    if(!block)for(UINT j=0;j<64;j++)if(rm_links[j].local==h && rm_links[j].peer==(HWND)wp &&
        !u32_stricmp(rm_links[j].item,w.item)) {
      w.format=rm_links[j].format;w.type=rm_links[j].type&8;flags=w.type ? 0x8000 : 0;break;
    }
    UINT k=64;
    if(flags&0x1000) {
      for(k=0;k<64;k++)if(rm_pending[k].serial && rm_pending[k].local==h && rm_pending[k].peer==(HWND)wp &&
          rm_pending[k].atom==(ATOM)hi && (rm_pending[k].type&~0xcu)==0x20b0)break;
      if(k<64){w.action=DQ_REPLY;w.transaction=rm_pending[k].transaction;w.status=0x8000;w32_fill(&rm_pending[k],0,sizeof(rm_pending[k]));}
    }
    UINT d=64;
    if(w.action==DQ_ADVISE && (flags&0x8000)) {
      d=rm_slot(1);if(d<64){rm_data[d].serial=++rm_serial;rm_data[d].local=h;rm_data[d].peer=(HWND)wp;
        rm_data[d].block=block;rm_data[d].atom=(ATOM)hi;rm_data[d].flags=flags;w.transaction=rm_data[d].serial;}
    }
    BOOL ok=(!block || (p && size>=4)) && (w.action!=DQ_ADVISE || !(flags&0x8000) || d<64) && rm_deliver(h,(HWND)wp,0,&w,p ? p+4 : 0);
    if(p)GlobalUnlock(block);
    if(w.action==DQ_REPLY || !(flags&0x8000) || !ok) {
      if(flags&0x8000)rm_post((HWND)wp,h,0x3e4,ok ? 0x8000 : 0,hi);else raw_atom_drop((ATOM)hi);
      if(block && (flags&0x2000) && ok)GlobalFree(block);
      if(d<64)w32_fill(&rm_data[d],0,sizeof(rm_data[d]));
    }
  }
  FreeDDElParam(message,lp);return 1;
}
static BOOL raw_ml_server(HWND h,UINT message,WPARAM wp,LPARAM lp,LRESULT *result) {
  if(message<0x3e0 || message>0x3e8)return 0;
  *result=0;
  UINT i=0,n=0;for(;i<INSTANCES;i++){for(n=0;n<NAMES;n++)if(instances[i].windows[n]==h)break;if(n<NAMES)break;}
  if(i==INSTANCES || !wp || !IsWindow((HWND)wp))return 0;
  if(message==0x3e0) {
    ATOM app=(ATOM)((uintptr_t)lp&65535),topic=(ATOM)(((uintptr_t)lp>>16)&65535);char a[256],b[256];
    if((app && (!rm_name(app,a) || u32_stricmp(a,strings[instances[i].names[n]-0xc000u].text))) || !rm_name(topic,b))return 1;
    uintptr_t subject=create_string(instances[i].id,b);
    if(!subject)return 1;
    DWORD instance=instances[i].id;uintptr_t service_name=instances[i].names[n];
    if(dde_callback(i,0x1062,0,0,subject,service_name,0,0,0) && instances[i].id==instance &&
        instances[i].windows[n]==h && instances[i].names[n]==service_name) {
      UINT s=0;while(s<32 && incoming[s].id)s++;
      if(s<32) {
        incoming[s].id=++incoming_serial;incoming[s].instance=instances[i].id;incoming[s].window=h;
        incoming[s].client=(HWND)wp;incoming[s].topic=subject;incoming[s].service=instances[i].names[n];incoming[s].raw=1;
        DWORD serial=incoming[s].id;
        strings[subject-0xc000u].refs++;strings[service_name-0xc000u].refs++;
        ATOM service=raw_atom(strings[incoming[s].service-0xc000u].text),t=raw_atom(b);
        SendMessageA((HWND)wp,0x3e4,(WPARAM)h,(LPARAM)((DWORD)service|((DWORD)t<<16)));
        if(instances[i].id==instance && incoming[s].id==serial)
          dde_callback(i,0x8072,0,(void *)(uintptr_t)(0x60000000u+serial),subject,service_name,0,0,0);
        if(valid_string(subject))strings[subject-0xc000u].refs--;
        if(valid_string(service_name))strings[service_name-0xc000u].refs--;
        return 1;
      }
    }
    if(valid_string(subject))strings[subject-0xc000u].refs--;return 1;
  }
  UINT s=0;while(s<32 && (!incoming[s].raw || incoming[s].window!=h || incoming[s].client!=(HWND)wp))s++;
  if(s==32)return 1;
  if(message==0x3e1) {incoming_close(s);raw_ml_cleanup(h,(HWND)wp);return 1;}
  uintptr_t lo=0,hi=0;if(!UnpackDDElParam(message,lp,&lo,&hi))return 1;
  struct dq_wire w={.action=DQ_REQUEST,.conversation=incoming[s].id,.format=(DWORD)lo,.unicode=IsWindowUnicode(h)};
  HANDLE block=0;const uint8_t *p=0;
  if(message==0x3e4) {
    for(UINT d=0;d<64;d++)if(rm_data[d].serial && rm_data[d].type==DQ_ADVISE && rm_data[d].local==h && rm_data[d].peer==(HWND)wp && rm_data[d].atom==(ATOM)hi) {
      w.action=DQ_ADVACK;w.status=(DWORD)lo&0xc000;w.format=rm_data[d].format;rm_name((ATOM)hi,w.item);
      if(!(lo&0x8000) && rm_data[d].block)GlobalFree(rm_data[d].block);
      raw_atom_drop((ATOM)hi);w32_fill(&rm_data[d],0,sizeof(rm_data[d]));rm_deliver(h,(HWND)wp,1,&w,0);break;
    }
  } else if(message==0x3e6 || message==0x3e2 || message==0x3e3 || message==0x3e8) {
    UINT k=rm_slot(0);if(k==64){rm_post((HWND)wp,h,0x3e4,0x4000,hi);FreeDDElParam(message,lp);return 1;}
    if(message==0x3e6)w.type=0x20b0;
    if(message==0x3e3)w.type=0x8040;
    if(message==0x3e2) {
      block=(HANDLE)lo;p=GlobalLock(block);
      if(!p || GlobalSize(block)<4){if(p)GlobalUnlock(block);rm_post((HWND)wp,h,0x3e4,0,hi);FreeDDElParam(message,lp);return 1;}
      UINT flags=w32_u16(p);w.type=0x1030|(flags&0x4000 ? 4 : 0)|(flags&0x8000 ? 8 : 0);w.format=w32_u16(p+2);
      GlobalUnlock(block);p=0;
    }
    if(message==0x3e8){block=(HANDLE)hi;p=GlobalLock(block);w.bytes=GlobalSize(block);w.format=0;w.type=0x4050;}
    else rm_name((ATOM)hi,w.item);
    rm_pending[k].serial=++rm_serial;rm_pending[k].transaction=rm_serial;rm_pending[k].local=h;rm_pending[k].peer=(HWND)wp;
    rm_pending[k].atom=message==0x3e8 ? 0 : (ATOM)hi;rm_pending[k].block=block;rm_pending[k].type=w.type;w.transaction=rm_serial;
    BOOL ok=(!w.bytes || p) && rm_deliver(h,(HWND)wp,1,&w,p);
    if(p)GlobalUnlock(block);
    if(!ok){rm_post((HWND)wp,h,0x3e4,0,hi);w32_fill(&rm_pending[k],0,sizeof(rm_pending[k]));}
  }
  FreeDDElParam(message,lp);return 1;
}
