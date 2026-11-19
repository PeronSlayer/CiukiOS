/* Bounded shell tree operations through the Win32 VFS APIs.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/shell.h>
#include <w32/server.h>
enum { MOVE=1,COPY=2,DELETE=3,RENAME=4 };
static const char *base(const char *p){const char *b=p;for(;*p;p++)if(*p=='\\' || *p=='/')b=p+1;return b;}
/* fx-inst-engines: a double-NUL list of any length (Windows puts no count limit on SHFILEOPSTRUCT pFrom/pTo; Wine 10.0
 * dlls/shell32/shlfileop.c parse_file_list grows its FILE_LIST per entry). With paths==0 only the entries are
 * counted. The RollerCoaster Tycoon demo setup passes one FO_COPY/FOF_MULTIDESTFILES call for every file of its
 * Data, Scenarios and Tracks folders (more than 64 names), which this function used to refuse with DE_INVALIDFILES. */
static int list(const char *s,const char **paths,unsigned room,unsigned *count){
  *count=0;if(!s)return 0;
  unsigned at=0;
  while(at<32768 && s[at]){
    if(paths){if(*count==room)return 0;paths[*count]=s+at;}
    (*count)++;
    unsigned n=0;while(at+n<32768 && s[at+n])n++;
    if(!n || n>=260 || at+n+1>=32768)return 0;at+=n+1;
  }
  return at<32768 && *count;
}
/* fx-installers: Windows clears FILE_ATTRIBUTE_READONLY before deleting
 * or overwriting (Wine shlfileop.c SHNotifyDeleteFileW/RemoveDirectoryW/
 * CopyFileW); games installed from CD keep the read-only bit on every
 * file, and an uninstaller's tree delete must not stop at the first one. */
BOOL W32API SetFileAttributesA(const char *,DWORD);
static void writable(const char *path,DWORD attr){
  if(attr!=~0u && (attr&1))SetFileAttributesA(path,attr&~1u&~16u?attr&~1u&~16u:0x80);
}
static DWORD relation(const char *a,const char *b){
  char x[260],y[260];
  if(!GetFullPathNameA(a,260,x,0) || !GetFullPathNameA(b,260,y,0))return 0;
  DWORD n=w32_strlen(x),m=w32_strlen(y);
  while(n>3 && (x[n-1]=='\\' || x[n-1]=='/'))x[--n]=0;
  while(m>3 && (y[m-1]=='\\' || y[m-1]=='/'))y[--m]=0;
  if(n==m && !w32_stricmp(x,y))return 0x71;
  if(m>n && (y[n]=='\\' || y[n]=='/')){
    y[n]=0;if(!w32_stricmp(x,y))return 0x76;
  }
  return 0;
}
static DWORD tree(const char *src,const char *dst,unsigned op,unsigned flags,unsigned depth,struct shell_progress *progress){
  if(depth>32)return 0x79;
  if(!shell_progress_tick(progress,src))return 0x75;
  char checked[260];DWORD length=GetFullPathNameA(src,260,checked,0);
  if(!length)return GetLastError();if(length>=260)return 0x79;
  if(length==3 && checked[1]==':' && (checked[2]=='\\' || checked[2]=='/'))return 0x74;
  DWORD attr=GetFileAttributesA(src);if(attr==~0u)return GetLastError();
  if(attr&CIUKI_FILE_ATTRIBUTE_REPARSE_POINT)return 5;
  char renamed[260];
  if(dst && (flags&8) && GetFileAttributesA(dst)!=~0u){
    char parent[260];if(!shell_copy(parent,260,dst))return 0x79;
    char *leaf=parent;for(char *p=parent;*p;p++)if(*p=='/' || *p=='\\')leaf=p+1;
    if(leaf==parent)return 0x7c;char original[260];if(!shell_copy(original,260,leaf))return 0x79;*leaf=0;
    unsigned attempt;
    for(attempt=1;attempt<=99;attempt++){
      char name[260]="Copy (";unsigned at=6;if(attempt>=10)name[at++]=(char)('0'+attempt/10);
      name[at++]=(char)('0'+attempt%10);w32_copy(name+at,") of ",6);at+=5;
      if(w32_strlen(original)>=sizeof(name)-at)return 0x79;w32_copy(name+at,original,w32_strlen(original)+1);
      if(!shell_join(renamed,parent,name))return 0x79;
      if(GetFileAttributesA(renamed)==~0u)break;
    }
    if(attempt>99)return 80;dst=renamed;
  }
  if(dst){DWORD r=relation(src,dst);if(r)return r;
    DWORD target=GetFileAttributesA(dst);if(target!=~0u && (target&CIUKI_FILE_ATTRIBUTE_REPARSE_POINT))return 5;}
  if(op==MOVE && GetFileAttributesA(dst)==~0u){
    if(MoveFileA(src,dst))return 0;
    if(GetLastError()!=17)return GetLastError();
  }
  if(!(attr&16)){
    BOOL ok;
    if(op==DELETE){writable(src,attr);ok=DeleteFileA(src);}
    else if(op==RENAME)ok=MoveFileA(src,dst);
    else {
      writable(dst,GetFileAttributesA(dst));
      ok=CopyFileA(src,dst,0);
      if(ok && op==MOVE){writable(src,attr);ok=DeleteFileA(src);}
    }
    return ok?0:GetLastError();
  }
  if(op==RENAME){
    char a[260],b[260];
    if(!GetFullPathNameA(src,260,a,0) || !GetFullPathNameA(dst,260,b,0))return 0x7c;
    char *pa=a,*pb=b;for(char *p=a;*p;p++)if(*p=='\\' || *p=='/')pa=p;
    for(char *p=b;*p;p++)if(*p=='\\' || *p=='/')pb=p;
    *pa=*pb=0;if(w32_stricmp(a,b))return 0x73;
    return MoveFileA(src,dst)?0:GetLastError();
  }
  if(op!=DELETE && !CreateDirectoryA(dst,0)){
    DWORD e=GetLastError(),a=GetFileAttributesA(dst);
    if((e!=183 && e!=80) || a==~0u || !(a&16))return e;
  }
  char pattern[260];if(!shell_join(pattern,src,"*"))return 0x79;
  WIN32_FIND_DATAA data;HANDLE find=FindFirstFileA(pattern,&data);
  DWORD result=0;
  if(find==K32_INVALID){DWORD e=GetLastError();if(e!=2 && e!=18)return e;}
  else {
    do {
      if(!w32_strcmp(data.name,".") || !w32_strcmp(data.name,".."))continue;
      if(data.attributes&CIUKI_FILE_ATTRIBUTE_REPARSE_POINT)continue;
      if((flags&0x1000) && (data.attributes&16))continue;
      char from[260],to[260];
      if(!shell_join(from,src,data.name) || (dst && !shell_join(to,dst,data.name))){result=0x79;break;}
      result=tree(from,dst?to:0,op,flags,depth+1,progress);if(result)break;
    }while(FindNextFileA(find,&data));
    if(!result && GetLastError()!=18)result=GetLastError();
    FindClose(find);
  }
  if(!result && (op==DELETE || op==MOVE)){if(attr&1)SetFileAttributesA(src,attr&~1u);if(!RemoveDirectoryA(src))result=GetLastError();}
  return result;
}
/* ---- Recycle Bin (G2, docs/design/recycle-bin.md) ----
 * FOF_ALLOWUNDO on FO_DELETE moves an item on a managed fixed drive into
 * RECYCLER/u<uid> (ownerless FAT uses RECYCLED), with D<drive><n>[.ext]
 * and the native service's INFO2 format and per-user policy. Items on other
 * drives, with a relative path, inside a bin, or when "do not move files" is set
 * are deleted at once as before. An item larger than the bin's limit fails with
 * ERROR_DISK_FULL instead of being lost. Both paths trim oldest deletion time,
 * then record index, against the actual volume capacity before returning. */
DWORD W32API GetDriveTypeA(const char *);
#define RB_REC 280
#define RB_HDR 20
BOOL W32API GetDiskFreeSpaceExA(const char *,uint64_t *,uint64_t *,uint64_t *);
/* Platform-owned DLL: query the existing native stat/security transports.
 * No environment string or synthetic SID supplies the uid or volume class.
 * Host replays replace only this syscall boundary. */
#ifdef W32_HOST_MODEL
extern int shell_recycle_host_context(char,uint32_t *) __attribute__((weak));
static int rb_context(char drive,uint32_t *uid)
{ *uid=0; return shell_recycle_host_context?shell_recycle_host_context(drive,uid):0; }
#else
static int32_t rb_native(uint32_t op,uintptr_t b,uintptr_t c,uint32_t d)
{
  int32_t result;
  __asm__ volatile("pushl %%ebp; xorl %%ebp,%%ebp; int $0x80; popl %%ebp"
    : "=a"(result) : "a"(op),"b"(b),"c"(c),"d"(d),"S"(0),"D"(0) : "memory","cc");
  return result;
}
static int rb_context(char drive,uint32_t *uid)
{
  char root[8]="/";
  if(drive!='C'){w32_copy(root,"/mnt/x",7);root[5]=(char)(drive+32);}
  struct ciuki_stat st;
  int32_t e=rb_native(CIUKI_SYS_STAT,(uintptr_t)root,(uintptr_t)&st,0);if(e<0)return e;
  struct ciuki_credential c;
  struct ciuki_security_args a={.version=CIUKI_SECURITY_VERSION,.size=sizeof(a),
    .operation=CIUKI_SECURITY_QUERY_SELF,.output_address=(uint32_t)(uintptr_t)&c,.output_bytes=sizeof(c)};
  e=rb_native(CIUKI_SYS_SECURITY,(uintptr_t)&a,sizeof(a),0);if(e<0)return e;
  if(c.version!=CIUKI_SECURITY_VERSION || c.size!=sizeof(c) || c.uid==~0u)return -5;
  *uid=c.uid;return st.st_uid!=~0u;
}
#endif
static int rb_bin_directory(char drive,char dir[48])
{
  uint32_t uid;int managed=rb_context(drive,&uid);if(managed<0)return managed;
  if(!managed){char old[12]={drive,':','\\','R','E','C','Y','C','L','E','D',0};w32_copy(dir,old,sizeof(old));return 0;}
  char prefix[14]={drive,':','\\','R','E','C','Y','C','L','E','R','\\','u',0};
  w32_copy(dir,prefix,13);static const char hex[]="0123456789abcdef";
  for(unsigned i=0;i<8;i++)dir[13+i]=hex[(uid>>(28-i*4))&15];dir[21]=0;
  return 1;
}
struct rb_policy {int independent,nuke,dnuke[26];DWORD percent,dpercent[26];};
static int rb_key(const char *a,const char *end,const char *b){
  while(a<end && *b && *a==*b){a++;b++;}return a==end && !*b;
}
static DWORD rb_number(const char *v){DWORD n=0;while(*v>='0' && *v<='9' && n<1000)n=n*10+(DWORD)(*v++-'0');return n<1?1:n>100?100:n;}
static void rb_policy_read(struct rb_policy *p){
  w32_fill(p,0,sizeof(*p));p->percent=10;for(unsigned i=0;i<26;i++)p->dpercent[i]=10;
  char policy[260]="C:\\system\\settings\\recycle.cfg",profile[200];
  DWORD pn=GetEnvironmentVariableA("USERPROFILE",profile,sizeof(profile));
  if(pn && pn<sizeof(profile)) {
    if(!shell_join(policy,profile,"Settings\\recycle.cfg")) return;
  }
  HANDLE h=CreateFileA(policy,0x80000000u,1,0,3,0,0);
  if(h==K32_INVALID)return;
  char buf[2049];DWORD got=0;if(!ReadFile(h,buf,2048,&got,0))got=0;CloseHandle(h);buf[got]=0;
  for(char *line=buf;*line;){
    char *end=line;while(*end && *end!='\n' && *end!='\r')end++;
    char *eq=line;while(eq<end && *eq!='=')eq++;
    if(eq<end && line[0]!='#'){
      const char *v=eq+1;
      if(rb_key(line,eq,"independent"))p->independent=*v!='0';
      else if(rb_key(line,eq,"nuke"))p->nuke=*v!='0';
      else if(rb_key(line,eq,"percent"))p->percent=rb_number(v);
      else if(eq-line==12 && line[0]=='d' && line[1]=='r' && line[2]=='i' && line[3]=='v' && line[4]=='e' && line[5]=='.' && line[7]=='.'){
        char l=line[6]>='a' && line[6]<='z'?(char)(line[6]-32):line[6];
        if(l>='A' && l<='Z' && rb_key(line+8,eq,"nuke"))p->dnuke[l-'A']=*v!='0';
      }else if(eq-line==15 && line[0]=='d' && line[5]=='.' && line[7]=='.'){
        char l=line[6]>='a' && line[6]<='z'?(char)(line[6]-32):line[6];
        if(l>='A' && l<='Z' && rb_key(line+8,eq,"percent"))p->dpercent[l-'A']=rb_number(v);
      }
    }
    if(!*end)break;line=end+1;
  }
}
static DWORD rb_tree_bytes(const char *dir,unsigned depth,uint64_t *total){
  if(depth>32)return 0x79;
  char pattern[260];if(!shell_join(pattern,dir,"*"))return 0x79;
  WIN32_FIND_DATAA data;HANDLE find=FindFirstFileA(pattern,&data);
  if(find==K32_INVALID){DWORD e=GetLastError();return e==2 || e==18?0:e;}
  DWORD result=0;
  do{
    if(!w32_strcmp(data.name,".") || !w32_strcmp(data.name,".."))continue;
    if(data.attributes&CIUKI_FILE_ATTRIBUTE_REPARSE_POINT)continue;
    if(data.attributes&16){char child[260];
      if(!shell_join(child,dir,data.name)){result=0x79;break;}
      result=rb_tree_bytes(child,depth+1,total);if(result)break;
    }else *total+=((uint64_t)data.size_high<<32)|data.size_low;
  }while(FindNextFileA(find,&data));
  if(!result && GetLastError()!=18)result=GetLastError();
  FindClose(find);return result;
}
static int rb_stored(const uint8_t *rec,char drive,char out[48]){
  unsigned at=0;out[at++]='D';out[at++]=(char)(drive+32);
  char digits[12];unsigned n=0;DWORD v=w32_u32(rec+260);
  do{digits[n++]=(char)('0'+v%10);v/=10;}while(v);while(n)out[at++]=digits[--n];
  const char *leaf=base((const char *)rec),*dot=0;
  for(const char *p=leaf;*p;p++)if(*p=='.')dot=p;
  if(dot && dot!=leaf && dot[1] && w32_strlen(dot)<=17)while(*dot)out[at++]=*dot++;
  out[at]=0;return 1;
}
/* Objects left by an interrupted writer consume quota too. As in the
 * native loader they remain unrestorable, but participate in oldest-first
 * trimming and reserve their stored record numbers. */
struct rb_orphan { char name[64]; uint64_t bytes,date; DWORD index; int removed; };
static int rb_reserved(const char *name){
  if(!w32_stricmp(name,"INFO2") || !w32_stricmp(name,"INFO2.tmp") || !w32_stricmp(name,"INFO2.bak") ||
     !w32_stricmp(name,"INFO2.lck") || !w32_stricmp(name,"desktop.ini"))return 1;
  /* Native rb_publish can leave INFO2.tmp.1 through .31 after interruption.
   * Match apps/files/recycle.inc, including case and exact suffix bounds. */
  const char *prefix="info2.tmp.";
  for(;*prefix;prefix++,name++){
    char c=*name;if(c>='A' && c<='Z')c=(char)(c+32);
    if(c!=*prefix)return 0;
  }
  if(name[0]>='1' && name[0]<='9' && !name[1])return 1;
  return name[0]>='1' && name[0]<='3' && name[1]>='0' && name[1]<='9' && !name[2] && (name[0]<'3' || name[1]<='1');
}
static DWORD rb_orphans(const char *dir,char drive,const uint8_t *buf,DWORD count,
                        struct rb_orphan **out,DWORD *used,DWORD *next){
  char pattern[260];shell_join(pattern,dir,"*");WIN32_FIND_DATAA data;
  HANDLE find=FindFirstFileA(pattern,&data);if(find==K32_INVALID){DWORD e=GetLastError();return e==2 || e==18?0:e;}
  DWORD error=0;
  do{
    if(!w32_strcmp(data.name,".") || !w32_strcmp(data.name,"..") || w32_strlen(data.name)>=64 || rb_reserved(data.name))continue;
    if(data.attributes&CIUKI_FILE_ATTRIBUTE_REPARSE_POINT)continue;
    int known=0;
    for(DWORD i=0;i<count;i++){
      const uint8_t *rec=buf+RB_HDR+i*RB_REC;char name[48];if(!rec[0])continue;rb_stored(rec,drive,name);
      if(!w32_stricmp(name,data.name)){known=1;break;}
    }
    if(known)continue;
    if(*used==4096){error=8;break;}
    if(!*out){*out=shell_alloc(4096*(DWORD)sizeof(**out));if(!*out){error=8;break;}}
    struct rb_orphan *o=&(*out)[(*used)++];w32_fill(o,0,sizeof(*o));shell_copy(o->name,64,data.name);
    o->date=((uint64_t)data.write.high<<32)|data.write.low;
    /* Native fm_meta exposes filesystem modification time in seconds.
     * INFO2 records retain full FILETIME precision on both paths. */
    o->date=o->date/10000000ull*10000000ull;
    o->bytes=((uint64_t)data.size_high<<32)|data.size_low;
    if(data.attributes&16){char path[260];shell_join(path,dir,data.name);o->bytes=0;error=rb_tree_bytes(path,0,&o->bytes);if(error)break;}
    o->index=~0u;
    const char *p=data.name+2;uint64_t index=0;
    if((data.name[0]=='D' || data.name[0]=='d') && (data.name[1]==drive || data.name[1]==drive+32) && *p>='0' && *p<='9'){
      while(*p>='0' && *p<='9' && index<0xffffffffull)index=index*10+(unsigned)(*p++-'0');
      if((!*p || *p=='.') && index<0xffffffffull){o->index=(DWORD)index;if(o->index>=*next)*next=o->index+1;}
    }
  }while(FindNextFileA(find,&data));
  if(!error && GetLastError()!=18)error=GetLastError();FindClose(find);
  /* Match the native loader's case-insensitive directory ordering. */
  for(DWORD i=1;i<*used;i++)for(DWORD k=i;k && w32_stricmp((*out)[k-1].name,(*out)[k].name)>0;k--){
    struct rb_orphan swap=(*out)[k];(*out)[k]=(*out)[k-1];(*out)[k-1]=swap;
  }
  for(DWORD i=0;i<*used;i++)if((*out)[i].index==~0u)(*out)[i].index=0xffff0000u+i;
  return error;
}
/* Temp data is durable before touching the previous INFO2. The shared bin
 * lock protects the short backup/publication sequence (MoveFileA cannot
 * replace). On failure restore the previous metadata, then the source. */
static DWORD rb_publish(const char *dir,const char *info,const uint8_t *buf,DWORD total){
  char temp[80],backup[80];shell_join(temp,dir,"INFO2.tmp");shell_join(backup,dir,"INFO2.bak");
  DeleteFileA(temp);
  HANDLE h=CreateFileA(temp,0x40000000u,0,0,1,0,0);if(h==K32_INVALID)return GetLastError();
  DWORD put=0,error=0;
  if(!WriteFile(h,buf,total,&put,0) || put!=total)error=GetLastError()?GetLastError():29;
  if(!error && !FlushFileBuffers(h))error=GetLastError()?GetLastError():29;
  if(!CloseHandle(h) && !error)error=GetLastError()?GetLastError():29;
  if(error){DeleteFileA(temp);return error;}
  int previous=GetFileAttributesA(info)!=~0u;
  if(previous && GetFileAttributesA(backup)!=~0u && !DeleteFileA(backup)){error=GetLastError();DeleteFileA(temp);return error;}
  if(previous && !MoveFileA(info,backup)){error=GetLastError();DeleteFileA(temp);return error;}
  if(!MoveFileA(temp,info)){
    error=GetLastError();if(previous)MoveFileA(backup,info);DeleteFileA(temp);return error;
  }
  if(previous)DeleteFileA(backup);
  return 0;
}
static DWORD rb_desktop_ini(const char *dir)
{
  static const char text[]="[.ShellClassInfo]\r\nCLSID={645FF040-5081-101B-9F08-00AA002F954E}\r\n";
  char path[260];if(!shell_join(path,dir,"desktop.ini"))return 206;
  HANDLE h=CreateFileA(path,0x40000000u,0,0,1,6,0);
  if(h==K32_INVALID){DWORD e=GetLastError();return e==80 || e==183?0:e;}
  DWORD n=0,e=0;if(!WriteFile(h,text,sizeof(text)-1,&n,0) || n!=sizeof(text)-1)e=29;
  if(!e && !FlushFileBuffers(h))e=GetLastError();
  if(!CloseHandle(h) && !e)e=GetLastError();
  if(e)DeleteFileA(path);return e;
}
static DWORD rb_owner_rpc(DWORD op,DWORD pid,struct w32r_reply *out){
  struct {struct w32r_request h;char empty[2];} in={
    .h={.version=W32R_VERSION,.op=op,.index=pid,.path_bytes=1,.name_bytes=1}};
  DWORD used=0,e=w32_server_exchange(&in,sizeof(in.h)+2,out,sizeof(*out),&used);
  if(e)return e;
  if(used!=sizeof(*out) || out->version!=W32R_VERSION)return 13;
  if(!out->error && op==W32R_PROCESS_OWNER && (!out->key || (pid && out->key!=pid)))return 13;
  return out->error;
}
static DWORD rb_try_lock(const char *path){
  struct w32r_reply reply;
  DWORD e=rb_owner_rpc(W32R_PROFILE_ACQUIRE,0,&reply);
  if(e)return e;
  HANDLE h=CreateFileA(path,0x80000000u,1,0,3,0,0);
  if(h!=K32_INVALID){
    uint8_t saved[25];DWORD got=0,n=0;
    while(n<sizeof(saved)){
      if(!ReadFile(h,saved+n,sizeof(saved)-n,&got,0)){e=GetLastError();break;}
      if(!got)break;n+=got;
    }
    if(!CloseHandle(h) && !e)e=GetLastError();
    /* Little-endian "CIUK" and "RBL1"; saved is not NUL-terminated. */
    if(!e && n==24 && w32_u32(saved)==0x4b554943u && w32_u32(saved+4)==0x314c4252u &&
       w32_u32(saved+8) && !w32_u32(saved+12)){
      e=rb_owner_rpc(W32R_PROCESS_OWNER,w32_u32(saved+8),&reply);
      if(e==1168)e=0;
      else if(!e && reply.key==w32_u32(saved+8) && reply.type==w32_u32(saved+16) &&
              reply.count==w32_u32(saved+20))e=170;
    }
    if(!e && !DeleteFileA(path))e=GetLastError();
  }else{e=GetLastError();if(e==2 || e==3)e=0;}
  if(!e)e=rb_owner_rpc(W32R_PROCESS_OWNER,0,&reply);
  if(!e && !reply.key)e=13;
  if(!e){
    uint8_t record[24]={0};w32_copy(record,"CIUKRBL1",8);
    w32_put32(record+8,reply.key);w32_put32(record+16,reply.type);w32_put32(record+20,reply.count);
    h=CreateFileA(path,0x40000000u,0,0,1,0,0);
    if(h==K32_INVALID)e=GetLastError();
    else{
      DWORD put=0;
      if(!WriteFile(h,record,sizeof(record),&put,0))e=GetLastError();
      else if(put!=sizeof(record))e=29;
      if(!e && !FlushFileBuffers(h))e=GetLastError();
      if(!CloseHandle(h) && !e)e=GetLastError();
      if(e)DeleteFileA(path);
    }
  }
  (void)rb_owner_rpc(W32R_PROFILE_RELEASE,0,&reply);return e;
}
static DWORD rb_lock(const char *path){
  for(unsigned attempt=0;attempt<60;attempt++){
    DWORD e=rb_try_lock(path);
    if(e!=170 && e!=80 && e!=183)return e;
    Sleep(25);
  }
  return 170;
}
/* 0: not recycled (the caller deletes it); 1: recycled; else a Win32 error. */
static DWORD rb_recycle(const char *src,int *moved){
  *moved=0;
  char full[260];DWORD n=GetFullPathNameA(src,260,full,0);
  if(!n || n>=260 || full[1]!=':' || full[2]!='\\')return 0;
  char drive=full[0]>='a' && full[0]<='z'?(char)(full[0]-32):full[0];
  if(drive<'C' || drive>'Z')return 0;
  char root[4]={drive,':','\\',0};
  if(GetDriveTypeA(root)!=3)return 0;                        /* DRIVE_FIXED only: removable media delete at once */
  struct rb_policy p;rb_policy_read(&p);
  int di=drive-'A';
  if(p.independent?p.dnuke[di]:p.nuke)return 0;
  DWORD percent=p.independent?p.dpercent[di]:p.percent;
  char dir[48],info[80],lock[80],stored[48];
  int context=rb_bin_directory(drive,dir);if(context<0)return context==-13?5:1117;
  {unsigned k=0;while(dir[k] && full[k]){char a=dir[k],b=full[k];
    if(a>='a' && a<='z')a=(char)(a-32);if(b>='a' && b<='z')b=(char)(b-32);if(a!=b)break;k++;}
   if(!dir[k] && (!full[k] || full[k]=='\\'))return 0;}        /* inside a bin: delete for good */
  if(context){const char *legacy="RECYCLED";unsigned k=0;
    while(k<8){char c=full[3+k];if(c>='a' && c<='z')c=(char)(c-32);if(c!=legacy[k])break;k++;}
    if(k==8 && (!full[11] || full[11]=='\\'))return 0;}
  DWORD attr=GetFileAttributesA(full);if(attr==~0u)return GetLastError();
  if(attr&CIUKI_FILE_ATTRIBUTE_REPARSE_POINT)return 5;
  uint64_t capacity=0,size=0;
  if(!GetDiskFreeSpaceExA(root,0,&capacity,0))return GetLastError();
  if(!capacity)return 21;
  uint64_t limit=capacity/100*percent+capacity%100*percent/100;
  if(attr&16){DWORD e=rb_tree_bytes(full,0,&size);if(e)return e;}
  else{HANDLE h=CreateFileA(full,0x80000000u,1,0,3,0,0);if(h==K32_INVALID)return GetLastError();
    DWORD high=0;DWORD low=GetFileSize(h,&high);size=((uint64_t)high<<32)|low;CloseHandle(h);}
  if(size>limit)return 112; /* oversized items remain at the original path */
  if(!shell_mkdirs(dir))return GetLastError();
  if(!shell_join(info,dir,"INFO2") || !shell_join(lock,dir,"INFO2.lck"))return 0x7c;
  DWORD locked=rb_lock(lock);if(locked)return locked;
  DWORD result=0;uint8_t *buf=0,*removed=0;uint64_t *sizes=0;DWORD have=0,norphans=0;
  struct rb_orphan *orphans=0;
  if(context){result=rb_desktop_ini(dir);if(result)goto done;}
  char backup[80];shell_join(backup,dir,"INFO2.bak");
  if(GetFileAttributesA(info)==~0u && GetFileAttributesA(backup)!=~0u && !MoveFileA(backup,info)){
    result=GetLastError();goto done;
  }
  HANDLE h=CreateFileA(info,0x80000000u,1,0,3,0,0);
  if(h!=K32_INVALID){have=GetFileSize(h,0);if(have<RB_HDR || have>RB_HDR+RB_REC*4200u || (have-RB_HDR)%RB_REC){CloseHandle(h);result=13;goto done;}}
  else if(GetLastError()!=2 && GetLastError()!=3){result=GetLastError();goto done;}
  buf=shell_alloc(have+RB_HDR+RB_REC);
  if(!buf){if(h!=K32_INVALID)CloseHandle(h);result=8;goto done;}
  w32_fill(buf,0,have+RB_HDR+RB_REC);
  if(h!=K32_INVALID){DWORD got=0;BOOL ok=ReadFile(h,buf,have,&got,0);CloseHandle(h);
    if(!ok || got!=have){result=30;goto done;}
    if(w32_u32(buf+12)!=RB_REC){result=13;goto done;}}
  if(!have)have=RB_HDR;
  DWORD count=(have-RB_HDR)/RB_REC,next=w32_u32(buf+4);
  for(DWORD i=0;i<count;i++){
    uint8_t *rec=buf+RB_HDR+i*RB_REC;
    if(rec[259]){result=13;goto done;}
  }
  for(DWORD i=0;i<count;i++){DWORD index=w32_u32(buf+RB_HDR+i*RB_REC+260);if(index>=next)next=index+1;}
  result=rb_orphans(dir,drive,buf,count,&orphans,&norphans,&next);if(result)goto done;
  if(!next)next=1;
  /* D<drive><n>[.ext] */
  {unsigned at=0;stored[at++]='D';stored[at++]=(char)(drive+32);char digits[12];unsigned d=0;DWORD v=next;
   do{digits[d++]=(char)('0'+v%10);v/=10;}while(v);while(d)stored[at++]=digits[--d];
   const char *leaf=full,*dot=0;for(const char *q=full;*q;q++){if(*q=='\\')leaf=q+1;}
   for(const char *q=leaf;*q;q++)if(*q=='.')dot=q;
   if(dot && dot!=leaf && dot[1] && w32_strlen(dot)<=17){while(*dot)stored[at++]=*dot++;}
   stored[at]=0;}
  char target[260];
  if(!shell_join(target,dir,stored)){result=0x7c;goto done;}
  if(!MoveFileA(full,target)){result=GetLastError();goto done;}
  {uint8_t *rec=buf+have;SYSTEMTIME st;FILETIME ft;GetSystemTime(&st);SystemTimeToFileTime(&st,&ft);
   w32_copy(rec,full,n);                                     /* at most 259 bytes, the rest stays zero */
   w32_put32(rec+260,next);w32_put32(rec+264,(DWORD)di);w32_put32(rec+268,ft.low);w32_put32(rec+272,ft.high);w32_put32(rec+276,size>0xffffffffull?0xffffffffu:(DWORD)size);
   w32_put32(buf,4);w32_put32(buf+4,next+1);w32_put32(buf+8,count+1);w32_put32(buf+12,RB_REC);}
  /* Reconcile stale entries and select victims before publishing. All
   * arithmetic stays 64-bit, including files beyond INFO2's size field. */
  sizes=shell_alloc((count+1)*(DWORD)sizeof(*sizes));
  removed=shell_alloc(count+1);if(!removed || !sizes){result=8;goto rollback;}
  w32_fill(removed,0,count+1);
  uint64_t total=0;
  for(DWORD i=0;i<norphans;i++)total+=orphans[i].bytes;
  for(DWORD i=0;i<=count;i++){
    char name[48],path[260];uint8_t *rec=buf+RB_HDR+i*RB_REC;
    if(!rec[0]){removed[i]=1;continue;}
    rb_stored(rec,drive,name);shell_join(path,dir,name);
    DWORD a=GetFileAttributesA(path);
    if(a==~0u){DWORD e=GetLastError();if(e!=2 && e!=3){result=e;goto rollback;}removed[i]=1;continue;}
    uint64_t bytes=0;
    if(a&16){DWORD e=rb_tree_bytes(path,0,&bytes);if(e){result=e;goto rollback;}}
    else{HANDLE file=CreateFileA(path,0x80000000u,1,0,3,0,0);if(file==K32_INVALID){result=GetLastError();goto rollback;}
      DWORD high=0,low=GetFileSize(file,&high);bytes=((uint64_t)high<<32)|low;CloseHandle(file);}
    total+=bytes;
    /* Preserve full sizes separately from INFO2's saturated DWORD. */
    sizes[i]=bytes;
  }
  while(total>limit){
    DWORD best=~0u;uint64_t oldest=~(uint64_t)0;
    for(DWORD i=0;i<=count;i++)if(!removed[i]){
      uint8_t *rec=buf+RB_HDR+i*RB_REC;
      uint64_t date=((uint64_t)w32_u32(rec+272)<<32)|w32_u32(rec+268);
      if(best==~0u || date<oldest || (date==oldest && w32_u32(rec+260)<w32_u32(buf+RB_HDR+best*RB_REC+260))){best=i;oldest=date;}
    }
    DWORD orphan=~0u,index=best==~0u?~0u:w32_u32(buf+RB_HDR+best*RB_REC+260);
    for(DWORD i=0;i<norphans;i++)if(!orphans[i].removed &&
        (orphans[i].date<oldest || (orphans[i].date==oldest && orphans[i].index<index))){
      orphan=i;oldest=orphans[i].date;index=orphans[i].index;
    }
    if(orphan!=~0u){orphans[orphan].removed=1;total-=orphans[orphan].bytes;}
    else if(best!=~0u){removed[best]=2;total-=sizes[best];}
    else break;
  }
  /* Keep the original buffer for victim paths; compact into a second buffer. */
  {uint8_t *publish=shell_alloc(have+RB_REC);if(!publish){result=8;goto rollback;}
   w32_copy(publish,buf,RB_HDR);DWORD used=RB_HDR,live=0;
   for(DWORD i=0;i<=count;i++)if(!removed[i]){w32_copy(publish+used,buf+RB_HDR+i*RB_REC,RB_REC);used+=RB_REC;live++;}
   w32_put32(publish+8,live);result=rb_publish(dir,info,publish,used);shell_free(publish);}
  if(result)goto rollback;
  for(DWORD i=0;i<=count;i++)if(removed[i]==2){
    char name[48],path[260];rb_stored(buf+RB_HDR+i*RB_REC,drive,name);shell_join(path,dir,name);
    DWORD e=tree(path,0,DELETE,0,0,0);if(e && !result)result=e;
  }
  for(DWORD i=0;i<norphans;i++)if(orphans[i].removed){
    char path[260];shell_join(path,dir,orphans[i].name);DWORD e=tree(path,0,DELETE,0,0,0);if(e && !result)result=e;
  }
  *moved=1;goto done;
rollback:
  /* A failed INFO2 update must preserve both the old journal and source. */
  if(GetFileAttributesA(full)==~0u)MoveFileA(target,full);
done:
  shell_free(orphans);shell_free(sizes);shell_free(removed);shell_free(buf);DeleteFileA(lock);return result;
}

static int wildcard(const char *name){for(;*name;name++)if(*name=='*' || *name=='?')return 1;return 0;}
static DWORD fileop_item(SHELL_FILEOP *a,const char *src,const char *to,unsigned ns,struct shell_progress *progress){
  char target[260];
  if(a->operation!=DELETE){
    DWORD attr=GetFileAttributesA(to);
    if(a->operation!=RENAME && attr!=~0u && (attr&16)){
      if(!shell_join(target,to,base(src)))return 0x79;to=target;
    }else if(ns>1 && !(a->flags&1))return 0x72;
  }
  if(a->operation==DELETE && (a->flags&0x40)){
    int moved=0;DWORD result=rb_recycle(src,&moved);if(result || moved)return result;
  }
  if(a->operation==COPY || a->operation==MOVE){
    /* fx-inst-engines: FO_COPY and FO_MOVE create the destination's missing folders (Wine 10.0 shlfileop.c
     * create_dest_dirs, called per entry by copy_files and move_files; FOF_NOCONFIRMMKDIR only drops the question).
     * The RollerCoaster Tycoon demo setup copies Data\*, Scenarios\* and Tracks\* into a new product folder with a
     * single FOF_MULTIDESTFILES call and never creates those folders itself. */
    char full[260];DWORD n=GetFullPathNameA(to,260,full,0);
    if(!n || n>=260)return n?0x79:GetLastError();
    char *leaf=(char *)base(full);
    if(leaf>full+3){leaf[-1]=0;if(GetFileAttributesA(full)==~0u && !shell_mkdirs(full))return GetLastError();}
  }
  return tree(src,to,a->operation,a->flags,0,progress);
}
static int fileop_run(SHELL_FILEOP *a,const char **src,unsigned ns,const char **dst,unsigned nd){
  if(a->operation==RENAME && (ns!=1 || nd!=1))return 0x72;
  if(a->operation==RENAME){
    char from[260],to[260];
    DWORD n=GetFullPathNameA(src[0],260,from,0),m=GetFullPathNameA(dst[0],260,to,0);
    if(!n || !m || n>=260 || m>=260)return 0x7c;
    char *x=from,*y=to;for(char *p=from;*p;p++)if(*p=='\\' || *p=='/')x=p;
    for(char *p=to;*p;p++)if(*p=='\\' || *p=='/')y=p;
    *x=*y=0;if(w32_stricmp(from,to))return 0x73;
  }
  if(a->operation!=DELETE && ((a->flags&1)?ns!=nd:nd!=1))return 0x7a;
  if(!(a->flags&0x10)){
    int recycle=0;if(a->operation==DELETE && (a->flags&0x40)){
      char probe[260];DWORD pn=GetFullPathNameA(src[0],260,probe,0);
      if(pn && pn<260 && probe[1]==':'){char r[4]={probe[0],':','\\',0};recycle=GetDriveTypeA(r)==3;}
    }
    /* fx-installers: Windows asks before a delete, and before replacing an
     * existing file or folder; a plain copy, move or rename into free
     * names proceeds without a question (Microsoft Learn SHFILEOPSTRUCT,
     * FOF_NOCONFIRMATION: "Respond with Yes to All for any dialog box"). */
    int ask=a->operation==DELETE;
    for(unsigned i=0;i<ns && !ask && a->operation!=RENAME;i++){
      const char *to=dst[(a->flags&1)?i:0];DWORD attr=GetFileAttributesA(to);char joined[260];
      if(attr!=~0u && (attr&16) && !wildcard(base(src[i])) && shell_join(joined,to,base(src[i])))attr=GetFileAttributesA(joined);
      else if(attr!=~0u && (attr&16) && wildcard(base(src[i])))attr=~0u;
      ask=attr!=~0u;
    }
    if(a->operation==RENAME)ask=GetFileAttributesA(dst[0])!=~0u;
    const char *text=a->operation==DELETE?(recycle?"Send the selected files to the Recycle Bin?":"Permanently delete the selected files?"):"Replace the existing files?";
    if(ask && MessageBoxA(a->window,text,a->title?a->title:"File operation",0x21)!=1){a->aborted=1;return 0;}
  }
  struct shell_progress *progress=shell_progress_begin(a);DWORD result=0;
  for(unsigned i=0;i<ns && !result;i++){
    /* fx-installers: a wildcard in the file-name position (Microsoft Learn
     * SHFILEOPSTRUCT pFrom; Wine shlfileop.c parse_file_list) names every
     * match in its folder; FOF_FILESONLY (0x80) skips the folders. */
    if(wildcard(base(src[i])) && a->operation!=RENAME){
      char folder[260];if(!shell_copy(folder,260,src[i])){result=0x79;break;}
      char *leaf=(char *)base(folder);*leaf=0;
      WIN32_FIND_DATAA data;HANDLE find=FindFirstFileA(src[i],&data);
      if(find==K32_INVALID){DWORD e=GetLastError();if(e!=2 && e!=18)result=e;continue;}
      do{
        if(!w32_strcmp(data.name,".") || !w32_strcmp(data.name,".."))continue;
        if((a->flags&0x80) && (data.attributes&16))continue;
        char item[260];DWORD n=w32_strlen(folder),m=w32_strlen(data.name);
        if(n+m>=260){result=0x79;break;}
        w32_copy(item,folder,n);w32_copy(item+n,data.name,m+1);
        result=fileop_item(a,item,a->operation!=DELETE?dst[(a->flags&1)?i:0]:0,ns,progress); /* DELETE has no pTo list: dst is empty */
      }while(!result && FindNextFileA(find,&data));
      FindClose(find);continue;
    }
    result=fileop_item(a,src[i],a->operation!=DELETE?dst[(a->flags&1)?i:0]:0,ns,progress);
  }
  shell_progress_end(progress);if(result==0x75)a->aborted=1;return (int)result;
}
int W32API SHFileOperationA(SHELL_FILEOP *a){
  if(!a)return 87;
  a->aborted=0;a->mappings=0;
  if(a->operation<1 || a->operation>4)return 87;
  /* FOF_ALLOWUNDO: deletes go to the Recycle Bin (rb_recycle); the other
   * operations keep no undo information (G8). Name mappings are not allocated. */
  if(a->flags&0x20)return 120;
  unsigned ns=0,nd=0;
  if(!list(a->from,0,0,&ns) || (a->operation!=DELETE && !list(a->to,0,0,&nd)))return 0x7c;
  const char **table=shell_alloc((ns+nd)*(DWORD)sizeof(*table));
  if(!table)return 8;
  int result;
  if(!list(a->from,table,ns,&ns) || (a->operation!=DELETE && !list(a->to,table+ns,nd,&nd)))result=0x7c;
  else result=fileop_run(a,table,ns,table+ns,nd);
  shell_free(table);return result;
}
