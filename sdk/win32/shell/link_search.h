/* Windows 98 heuristic link resolution, over the public file API.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_SHELL_LINK_SEARCH_H
#define CIUKI_SHELL_LINK_SEARCH_H
extern HANDLE W32API CreateFileW(const WCHAR *,DWORD,DWORD,SECURITY_ATTRIBUTES *,DWORD,DWORD,HANDLE);
extern DWORD W32API GetFileAttributesW(const WCHAR *);
extern HANDLE W32API FindFirstFileW(const WCHAR *,WIN32_FIND_DATAW *);
extern BOOL W32API FindNextFileW(HANDLE,WIN32_FIND_DATAW *);
extern DWORD W32API GetDriveTypeA(const char *);
static uint64_t link_u64(const uint8_t *p){return w32_u32(p)|(uint64_t)w32_u32(p+4)<<32;}
static void link_put64(uint8_t *p,uint64_t n){w32_put32(p,(DWORD)n);w32_put32(p+4,(DWORD)(n>>32));}
static int link_information(const char *path,uint8_t out[32])
{
  WCHAR wide[260];if(!shell_utf8_decode(path,wide,260))return 0;
  HANDLE h=CreateFileW(wide,0,7,0,3,0x02000000u,0);if(h==K32_INVALID)return 0;
  BY_HANDLE_FILE_INFORMATION f;BOOL ok=GetFileInformationByHandle(h,&f);CloseHandle(h);if(!ok)return 0;
  link_put64(out,((uint64_t)f.index_high<<32)|f.index_low);
  link_put64(out+8,((uint64_t)f.size_high<<32)|f.size_low);
  uint64_t ticks=((uint64_t)f.write.high<<32)|f.write.low;
  link_put64(out+16,(uint64_t)((int64_t)(ticks/10000000u)-INT64_C(11644473600)));
  w32_put32(out+24,f.serial);w32_put32(out+28,f.attributes&16?2:1);return 1;
}
static int link_exists(const char *path)
{ WCHAR wide[260];return shell_utf8_decode(path,wide,260) && GetFileAttributesW(wide)!=~0u; }
struct link_search {
  char dirs[1024][260],found[260],old[260];
  unsigned next,count,score,matches,visited;
  DWORD begin,timeout;
  const struct link *link;
};
#include "link_dialog.h"
static DWORD link_choose(HANDLE owner,char found[260])
{
  HANDLE library=LoadLibraryExA("comdlg32.dll",0,0);if(!library)return 126;
  BOOL(W32API *choose)(struct link_openfile *)=(BOOL(W32API *)(struct link_openfile *))GetProcAddress(library,"GetOpenFileNameW");
  WCHAR file[260]={0},title[64];shell_utf8_decode("Find the shortcut target",title,64);
  struct link_openfile open={.size=sizeof(open),.owner=owner,.file=file,.max_file=260,.title=title,
    .flags=0x80000u|0x1000u|0x800u|8u}; /* Explorer, file/path must exist, no chdir */
  DWORD error=choose?(choose(&open)?0:1223):127;
  if(!error && !shell_utf8_encode(file,found,260))error=206;
  FreeLibrary(library);return error;
}
static const char *link_basename(const char *s)
{const char *base=s;for(;*s;s++)if(*s=='/' || *s=='\\')base=s+1;return base;}
static int link_enqueue(struct link_search *s,const char *dir)
{
  for(unsigned i=0;i<s->count;i++)if(!w32_stricmp(s->dirs[i],dir))return 1;
  if(s->count==1024)return 0;
  return shell_copy(s->dirs[s->count++],260,dir);
}
static unsigned link_score(struct link_search *s,const char *path,const WIN32_FIND_DATAW *f)
{
  const struct link *l=s->link;const char *a=link_basename(s->old),*b=link_basename(path);
  int name=!w32_stricmp(a,b);
  if(!l->has_identity)return name?1:0;
  uint64_t size=((uint64_t)f->size_high<<32)|f->size_low;
  int64_t modified=(int64_t)((((uint64_t)f->write.high<<32)|f->write.low)/10000000u)-INT64_C(11644473600);
  if((f->attributes&16?2u:1u)!=w32_u32(l->identity+28))return 0;
  if(size!=link_u64(l->identity+8) || (uint64_t)modified!=link_u64(l->identity+16))return name?1:0;
  uint8_t actual[32];
  if(link_information(path,actual) && link_u64(actual) && link_u64(actual)==link_u64(l->identity) &&
      w32_u32(actual+24)==w32_u32(l->identity+24))return 3;
  unsigned parent=(unsigned)(a-s->old);int same_parent=parent==(unsigned)(b-path);
  for(unsigned i=0;same_parent && i<parent;i++)if(s->old[i]!=path[i])same_parent=0;
  const char *ae=a,*be=b;for(const char *p=a;*p;p++)if(*p=='.')ae=p;
  for(const char *p=b;*p;p++)if(*p=='.')be=p;
  return name?2:same_parent && !w32_stricmp(ae,be)?1:0;
}
static DWORD link_find(struct link *l,DWORD flags,char found[260])
{
  struct link_search *s=shell_alloc(sizeof(*s));if(!s)return 8;
  s->link=l;shell_copy(s->old,260,l->target);s->begin=GetTickCount();
  s->timeout=(flags&1) && (flags>>16)?flags>>16:3000;
  char parent[260];shell_copy(parent,260,l->target);
  char *end=parent;for(char *p=parent;*p;p++)if(*p=='/' || *p=='\\')end=p;
  if(end!=parent){*end=0;link_enqueue(s,parent);}
  /* Search fixed local drives and the original drive/share; do not wake
   * unrelated removable media or recursively browse remote servers. */
  char root[4]="C:\\";
  if(l->target[1]==':'){root[0]=l->target[0];link_enqueue(s,root);}
  for(char drive='C';drive<='Z';drive++){root[0]=drive;if(GetDriveTypeA(root)==3)link_enqueue(s,root);}
  DWORD error=0;
  while(s->next<s->count && !error){
    if((DWORD)(GetTickCount()-s->begin)>=s->timeout){error=1460;break;}
    const char *dir=s->dirs[s->next++];char pattern[260];
    if(!shell_join(pattern,dir,"*")){error=206;break;}
    WCHAR wide[260];if(!shell_utf8_decode(pattern,wide,260)){error=123;break;}
    WIN32_FIND_DATAW f;HANDLE h=FindFirstFileW(wide,&f);
    if(h==K32_INVALID){DWORD e=GetLastError();if(e!=2 && e!=3 && e!=5 && e!=18 && e!=21)error=e;continue;}
    do {
      if(++s->visited>65536 || (DWORD)(GetTickCount()-s->begin)>=s->timeout){error=1460;break;}
      char name[780],path[260];if(!shell_utf8_encode(f.name,name,sizeof(name))){error=123;break;}
      if(!w32_strcmp(name,".") || !w32_strcmp(name,"..") || !w32_stricmp(name,"RECYCLED") || !w32_stricmp(name,"$Recycle.Bin"))continue;
      if(!shell_join(path,dir,name))continue; /* outside MAX_PATH */
      if((f.attributes&16) && !(f.attributes&0x400) && !link_enqueue(s,path)){error=1460;break;}
      unsigned score=link_score(s,path,&f);
      if(score && score>=s->score){
        if(score>s->score){s->score=score;s->matches=0;}
        if(!s->matches || w32_stricmp(s->found,path))s->matches++;
        shell_copy(s->found,260,path);
      }
    }while(FindNextFileW(h,&f));
    DWORD e=GetLastError();FindClose(h);if(!error && e!=18)error=e;
  }
  if(!error)error=s->matches>1?183:!s->matches?2:0;
  if(!error)shell_copy(found,260,s->found);
  shell_free(s);return error;
}
static HRESULT W32API resolve(struct interface *i,HANDLE owner,DWORD flags)
{
  struct link *l=i->owner;
  if(link_exists(l->target)){if(!l->has_identity && !(flags&8)){l->has_identity=link_information(l->target,l->identity);if(l->has_identity)l->dirty=1;}return 0;}
  DWORD error=GetLastError();if(error!=2 && error!=3){SetLastError(error?error:2);return failure();}
  char found[260];error=flags&0x10?2:link_find(l,flags,found);
  if(error){
    if(!(flags&1))error=link_choose(owner,found);
    if(error){SetLastError(error);return failure();}
  }
  if(!link_exists(found)){SetLastError(2);return failure();}
  if(!(flags&8)){
    shell_copy(l->target,260,found);l->has_identity=link_information(found,l->identity);l->dirty=1;
    /* IPersistFile-loaded links repaired with UPDATE are written back by
     * Resolve itself. A client need not issue a separate Save. */
    if((flags&4) && l->loaded)return save(&l->p,0,1);
  }
  return 0;
}
#endif
