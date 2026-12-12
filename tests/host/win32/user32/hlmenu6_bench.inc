/* Authored resources; boot 167's 640x480 page and 196x26 owner-draw
 * controls. Timings are host CPU time, never claimed as T23 measurements. */
#include <w32/controls.h>
static uint8_t hm6_bitmap[40+640*480*3];
static uint8_t hm6_button_bitmap[40+196*26*3];
static uint8_t hm6_strings[64];
static UINT hm6_owner_calls,hm6_resource_calls;
static uint64_t hm6_resource_ns,hm6_blt_ns,hm6_erase_ns,hm6_owner_ns;
static uint8_t hm6_title_info[40+256*4],hm6_title_bits[640*100];
static uint64_t hm6_title_ns;
extern unsigned long hm6_visibility_visits __attribute__((weak));
static uint64_t hm6_clock(void) {
  struct timespec t;CHECK(!clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t));
  return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec;
}
static HANDLE hm6_find(HANDLE module,const void *name,const void *type) {
  (void)module;
  return (uintptr_t)type==2 ? (uintptr_t)name==2 ? (HANDLE)hm6_button_bitmap : (HANDLE)hm6_bitmap :
      (uintptr_t)type==6 ? (HANDLE)hm6_strings : 0;
}
static const void *hm6_bytes(HANDLE resource,DWORD *size) {
  if(resource!=(HANDLE)hm6_bitmap && resource!=(HANDLE)hm6_button_bitmap && resource!=(HANDLE)hm6_strings)return 0;
  if(size)*size=resource==(HANDLE)hm6_bitmap ? sizeof(hm6_bitmap) :
      resource==(HANDLE)hm6_button_bitmap ? sizeof(hm6_button_bitmap) : sizeof(hm6_strings);
  return resource;
}
static void hm6_bitmap_draw(HDC dest,RECT r,BOOL full) {
  char text[32];uint64_t start=hm6_clock();
  CHECK(LoadStringA((HINSTANCE)1,0,text,sizeof(text))==1);
  HANDLE bitmap=LoadBitmapA((HINSTANCE)1,(const char *)(uintptr_t)(full ? 1 : 2));CHECK(bitmap);
  hm6_resource_calls+=2;hm6_resource_ns+=hm6_clock()-start;start=hm6_clock();
  DWORD(W32API *compatible)(DWORD)=host_gdi_proc("CreateCompatibleDC");
  DWORD(W32API *select)(DWORD,DWORD)=host_gdi_proc("SelectObject");
  BOOL(W32API *stretch)(DWORD,int,int,int,int,DWORD,int,int,int,int,DWORD)=host_gdi_proc("StretchBlt");
  BOOL(W32API *blt)(DWORD,int,int,int,int,DWORD,int,int,DWORD)=host_gdi_proc("BitBlt");
  BOOL(W32API *delete_dc)(DWORD)=host_gdi_proc("DeleteDC");
  DWORD mem=compatible(U32_PTR(dest));CHECK(mem);DWORD old=select(mem,U32_PTR(bitmap));
  if(full)CHECK(stretch(U32_PTR(dest),r.left,r.top,r.right-r.left,r.bottom-r.top,mem,0,0,640,480,0xcc0020));
  else CHECK(blt(U32_PTR(dest),0,0,r.right,r.bottom,mem,0,0,0xcc0020));
  select(mem,old);CHECK(delete_dc(mem));CHECK(gm_delete(U32_PTR(bitmap)));
  hm6_blt_ns+=hm6_clock()-start;
}
static LRESULT W32API hm6_page_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m==WM_ERASEBKGND) {
    uint64_t start=hm6_clock();PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
    RECT r;GetClientRect(h,&r);hm6_bitmap_draw(dc,r,1);EndPaint(h,&ps);
    hm6_erase_ns+=hm6_clock()-start;return 1;
  }
  if(m==WM_DRAWITEM) {
    uint64_t start=hm6_clock();const DRAWITEMSTRUCT *item=(void *)lp;
    hm6_bitmap_draw(item->hDC,item->rcItem,0);hm6_owner_calls++;
    hm6_owner_ns+=hm6_clock()-start;return 1;
  }
  return DefWindowProcA(h,m,wp,lp);
}
static void hm6_title_frame(HWND title) {
  /* The decoded 8-bit SysAnimate32 frame's USER/GDI transfer. The Wine
   * control/codec itself belongs to the i386 H1 gate, not this host model. */
  uint64_t start=hm6_clock();HDC dc=GetDC(title);CHECK(dc);
  int(W32API *transfer)(DWORD,int,int,DWORD,DWORD,int,int,UINT,UINT,const void *,const void *,UINT)=
      host_gdi_proc("SetDIBitsToDevice");CHECK(transfer);
  CHECK(transfer(U32_PTR(dc),0,0,640,100,0,0,0,100,hm6_title_bits,hm6_title_info,0)==100);
  CHECK(ReleaseDC(title,dc));hm6_title_ns+=hm6_clock()-start;
}
static void hm6_benchmark(void) {
  w32_put32(hm6_bitmap,40);w32_put32(hm6_bitmap+4,640);w32_put32(hm6_bitmap+8,480);
  w32_put16(hm6_bitmap+12,1);w32_put16(hm6_bitmap+14,24);
  for(UINT i=40;i<sizeof(hm6_bitmap);i++)hm6_bitmap[i]=(uint8_t)(i*13u);
  w32_put32(hm6_button_bitmap,40);w32_put32(hm6_button_bitmap+4,196);w32_put32(hm6_button_bitmap+8,26);
  w32_put16(hm6_button_bitmap+12,1);w32_put16(hm6_button_bitmap+14,24);
  for(UINT i=40;i<sizeof(hm6_button_bitmap);i++)hm6_button_bitmap[i]=(uint8_t)(i*13u);
  w32_put16(hm6_strings,1);w32_put16(hm6_strings+2,'x');
  w32_put32(hm6_title_info,40);w32_put32(hm6_title_info+4,640);w32_put32(hm6_title_info+8,100);
  w32_put16(hm6_title_info+12,1);w32_put16(hm6_title_info+14,8);w32_put32(hm6_title_info+32,256);
  for(UINT k=0;k<256;k++)for(UINT c=0;c<3;c++)hm6_title_info[40+4*k+c]=(uint8_t)k;
  for(UINT k=0;k<sizeof(hm6_title_bits);k++)hm6_title_bits[k]=(uint8_t)(k*7);
  mbi_find=hm6_find;mbi_bytes=hm6_bytes;
  resident_model_enabled=1;resident_model_reset();resident_model_bpp=16;
  WNDCLASSA wc={0};wc.lpfnWndProc=hm6_page_proc;wc.lpszClassName="hlmenu6 page";CHECK(RegisterClassA(&wc));
  HWND page=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,640,480,0,0,0,0);CHECK(page);
  wc.lpfnWndProc=DefWindowProcA;wc.lpszClassName="hlmenu6 decoded title";CHECK(RegisterClassA(&wc));
  /* Actual numeric button order at 1379..1469. */
  static const UINT ids[]={1016,1223,1017,1021,1015,1025,1018,1024,1};
  for(UINT k=0;k<9;k++)CHECK(CreateWindowExA(0,"BUTTON","",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,
      50,180+32*k,196,26,page,(HMENU)(uintptr_t)ids[k],0,0));
  CHECK(CreateWindowExA(0,"BUTTON","",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,6,41,162,26,page,(HMENU)1167,0,0));
  CHECK(CreateWindowExA(0,"BUTTON","",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,592,10,19,19,page,(HMENU)1173,0,0));
  CHECK(CreateWindowExA(0,"BUTTON","",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,611,10,19,19,page,(HMENU)1174,0,0));
  HWND title=CreateWindowExA(0,wc.lpszClassName,"",WS_CHILD|WS_VISIBLE,0,70,640,100,page,0,0,0);CHECK(title);
  /* 69634..69672 plus 69676: 40 children. Undisclosed controls use empty
   * authored statics; no private captions, media or bitmap payloads. */
  for(UINT k=0;k<27;k++)CHECK(CreateWindowExA(0,"STATIC","",WS_CHILD|(k<13 ? WS_VISIBLE : 0),
      260,180+10*k,60,8,page,0,0,0));
  uint64_t start=hm6_clock();ShowWindow(page,5);
  struct dd_lease l;CHECK(!w32_user_display_lease((uintptr_t)page,640,480,16,&l));
  UpdateWindow(page);hm6_title_frame(title);discard();u32_flush_now();
  uint64_t first=hm6_clock()-start;
  UINT reads=resident_model_reads,writes=resident_model_writes,copies=resident_model_copies;
  hm6_resource_ns=hm6_blt_ns=hm6_erase_ns=hm6_owner_ns=0;hm6_resource_calls=hm6_owner_calls=0;
  hm6_title_ns=0;
  start=hm6_clock();
  for(UINT k=0;k<4;k++) {InvalidateRect(page,0,1);UpdateWindow(page);hm6_title_frame(title);u32_flush_now();}
  uint64_t repaint=hm6_clock()-start;
  printf("TRACE fx-hlmenu6 page first_us=%llu repaint_us=%llu erase_us=%llu owner_us=%llu resource_us=%llu blt_us=%llu title_us=%llu owner_calls=%u resource_calls=%u reads=%u writes=%u copies=%u\n",
      (unsigned long long)(first/1000),(unsigned long long)(repaint/4000),
      (unsigned long long)(hm6_erase_ns/4000),(unsigned long long)(hm6_owner_ns/4000),
      (unsigned long long)(hm6_resource_ns/4000),(unsigned long long)(hm6_blt_ns/4000),(unsigned long long)(hm6_title_ns/4000),
      hm6_owner_calls,hm6_resource_calls,resident_model_reads-reads,resident_model_writes-writes,resident_model_copies-copies);
  /* Work oracle, independent of host speed: visibility may visit the live
   * slot range once per visible window, never all 512 reserved slots. */
  if(&hm6_visibility_visits)hm6_visibility_visits=0;
  u32_display_cache();
  unsigned long visits=&hm6_visibility_visits ? hm6_visibility_visits : 0;
  printf("TRACE fx-hlmenu6 visibility visits=%lu end=%u bound=%u\n",visits,u32_window_end,u32_window_end*u32_window_end);
  fflush(stdout);
  if(&hm6_visibility_visits)CHECK(visits && visits<=u32_window_end*u32_window_end);
  else puts("SKIP fx-hlmenu6 visibility work oracle: harness uses uninstrumented display.c");
  DestroyWindow(page);resident_model_enabled=0;resident_model_reset();mbi_find=0;mbi_bytes=0;
  puts("PASS fx-hlmenu6 production page resource/owner-draw/StretchBlt/BitBlt/resident benchmark");
}
