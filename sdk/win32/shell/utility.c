/* Small filesystem shell helpers. SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/shell.h>
#include <w32/user32.h>
extern UINT W32API PrivateExtractIconExA(const char *,int,HICON *,HICON *,UINT);
extern UINT W32API PrivateExtractIconsA(const char *,int,int,int,HICON *,UINT *,UINT,UINT);
extern void *W32API GlobalLock(HANDLE);
extern BOOL W32API GlobalUnlock(HANDLE);
extern DWORD W32API GlobalSize(HANDLE);
extern HANDLE W32API GlobalFree(HANDLE);
UINT W32API ExtractIconExA(const char *file,int index,HICON *large,HICON *small,UINT count){
  return PrivateExtractIconExA(file,index,large,small,count);
}
UINT W32API ExtractIconExW(const WCHAR *file,int index,HICON *large,HICON *small,UINT count){char a[260];return shell_ansi(file,a,260)?ExtractIconExA(a,index,large,small,count):0;}
/* ExtractIconA/W and SHGetFileInfoA: icons.c (fx-exeicons). */
void W32API DragAcceptFiles(HWND window,BOOL accept){
  LONG style=GetWindowLongA(window,-20);
  SetWindowLongA(window,-20,accept?style|0x10:style&~0x10);
}
static UINT drag_query(HANDLE drop,UINT index,void *out,UINT cap,int want_wide){
  DWORD n=GlobalSize(drop);const uint8_t *p=GlobalLock(drop);UINT result=0;
  if(!p || n<20)goto done;
  DWORD at=w32_u32(p),wide=w32_u32(p+16),step=wide?2:1;
  if(at<20 || at>n || n-at<step*2 || (wide && at%2))goto done;
  UINT count=0;DWORD selected=0,chars=0;
  /* Validate the entire MULTI_SZ before exposing any item. A malformed tail
   * must not make item zero appear to be a valid drop. */
  for(;;){
    DWORD begin=at,length=0;
    while(n-at>=step && (wide?w32_u16(p+at):p[at])){length++;at+=step;}
    if(n-at<step)goto done;
    if(!length){
      if(!count && (n-at<step*2 || (wide?w32_u16(p+at+step):p[at+step])))goto done;
      break;
    }
    if(count==index){selected=begin;chars=length;}
    count++;at+=step;
  }
  if(index==~0u){result=count;goto done;}
  if(index>=count)goto done;
  const void *text=p+selected;void *converted=0;
  if(!!wide!=want_wide){
    if(chars>0x3fffffffu)goto done;
    int units=want_wide?MultiByteToWideChar(1252,0,text,(int)chars,0,0):
      WideCharToMultiByte(1252,0,text,(int)chars,0,0,0,0);
    if(units<=0 || (unsigned)units>0x3fffffffu)goto done;
    converted=shell_alloc((DWORD)units*(want_wide?2u:1u));if(!converted)goto done;
    int got=want_wide?MultiByteToWideChar(1252,0,text,(int)chars,converted,units):
      WideCharToMultiByte(1252,0,text,(int)chars,converted,units,0,0);
    if(got!=units){shell_free(converted);goto done;}
    text=converted;chars=(DWORD)units;
  }
  result=chars;
  if(out && !cap)result=0;
  if(out && cap){
    result=chars<cap?chars:cap-1;
    w32_copy(out,text,result*(want_wide?2u:1u));
    if(want_wide)((WCHAR *)out)[result]=0;else ((char *)out)[result]=0;
  }
  shell_free(converted);
done:if(p)GlobalUnlock(drop);return result;
}
UINT W32API DragQueryFileA(HANDLE drop,UINT index,char *out,UINT cap){return drag_query(drop,index,out,cap,0);}
UINT W32API DragQueryFileW(HANDLE drop,UINT index,WCHAR *out,UINT cap){return drag_query(drop,index,out,cap,1);}
BOOL W32API DragQueryPoint(HANDLE drop,POINT *out){
  DWORD n=GlobalSize(drop);const uint8_t *p=GlobalLock(drop);BOOL client=0;
  if(p && n>=20 && out){out->x=(LONG)w32_u32(p+4);out->y=(LONG)w32_u32(p+8);client=!w32_u32(p+12);}
  if(p)GlobalUnlock(drop);return client;
}
void W32API DragFinish(HANDLE drop){GlobalFree(drop);}

struct allocator {const void *const *vt;};
static ULONG W32API ma_ref(struct allocator *a){(void)a;return 1;}
static HRESULT W32API ma_query(struct allocator *a,const SHELL_GUID *id,void **out){if(!out)return (HRESULT)0x80070057u;*out=0;if(!shell_guid(id,0) && !shell_guid(id,2))return (HRESULT)0x80004002u;*out=a;return 0;}
static void *W32API ma_alloc(struct allocator *a,DWORD n){(void)a;return shell_alloc(n);}
static void *W32API ma_realloc(struct allocator *a,void *p,DWORD n){(void)a;return p?HeapReAlloc(GetProcessHeap(),0,p,n):shell_alloc(n);}
static void W32API ma_free(struct allocator *a,void *p){(void)a;shell_free(p);}
static DWORD W32API ma_size(struct allocator *a,void *p){(void)a;return HeapSize(GetProcessHeap(),0,p);}
static int W32API ma_did(struct allocator *a,void *p){(void)a;(void)p;return -1;}
static void W32API ma_minimize(struct allocator *a){(void)a;}
static const void *const ma_vt[]={ma_query,ma_ref,ma_ref,ma_alloc,ma_realloc,ma_free,ma_size,ma_did,ma_minimize};
static struct allocator allocator={ma_vt};
HRESULT W32API SHGetMalloc(void **out){if(!out)return (HRESULT)0x80070057u;*out=&allocator;return 0;}
