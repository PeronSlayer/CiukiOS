/* fx-cxrtstnw: standalone codec, loopback and font checks. Included by exercise.c.
 * All handles are process-owned. No user settings, LAN peers or media are used.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#if RTFM_MODE == 7
#include "../../../sdk/win32/codecs/codec.h"
#include "../win32_codecs/samples.h"
extern uint32_t W32API acmFormatSuggest(uintptr_t,const struct cc_wave *,struct cc_wave *,uint32_t,uint32_t);
extern uint32_t W32API acmStreamOpen(uintptr_t *,uintptr_t,const struct cc_wave *,const struct cc_wave *,void *,uintptr_t,uintptr_t,uint32_t);
extern uint32_t W32API acmStreamPrepareHeader(uintptr_t,struct cc_acm_header *,uint32_t);
extern uint32_t W32API acmStreamConvert(uintptr_t,struct cc_acm_header *,uint32_t);
extern uint32_t W32API acmStreamUnprepareHeader(uintptr_t,struct cc_acm_header *,uint32_t);
extern uint32_t W32API acmStreamClose(uintptr_t,uint32_t);
extern uintptr_t W32API ICOpen(uint32_t,uint32_t,uint32_t);
extern intptr_t W32API ICSendMessage(uintptr_t,uint32_t,uintptr_t,uintptr_t);
extern int32_t ICDecompress(uintptr_t,uint32_t,struct cc_bitmap *,const void *,struct cc_bitmap *,void *); /* VFWAPIV: cdecl */
extern int32_t W32API ICClose(uintptr_t);
static void audio(unsigned bit,const uint8_t *wave,const uint8_t *source,unsigned bytes,const uint8_t *golden,unsigned count)
{
  struct cc_wave dest={0}; uintptr_t stream=0; uint8_t decoded[512]={0};
  unsigned step=1;
  if (!acmFormatSuggest(0,(const struct cc_wave *)wave,&dest,sizeof(dest),0)) {
    step=2;
    if (!acmStreamOpen(&stream,0,(const struct cc_wave *)wave,&dest,0,0,0,0)) {
      struct cc_acm_header h={.size=sizeof(h),.src=(uint8_t *)source,.src_len=bytes,.dst=decoded,.dst_len=sizeof(decoded)};
      step=3;
      if (!acmStreamPrepareHeader(stream,&h,0)) {
        step=acmStreamConvert(stream,&h,0x30) ? 4 : h.src_used!=bytes || h.dst_used!=count || !same(decoded,golden,count) ? 5 : 0;
        if (acmStreamUnprepareHeader(stream,&h,0) && !step) step=6;
      }
      if (acmStreamClose(stream,0) && !step) step=7;
    }
  }
  report(bit,step);
}
static void video(unsigned bit,uint32_t kind,unsigned bits,uint32_t compression,const uint8_t *frame,unsigned bytes,const uint8_t *golden,unsigned count)
{
  uintptr_t decoder=ICOpen(CC_FOUR('v','i','d','c'),kind,2); uint8_t output[64]={0};
  unsigned step=1;
  if (decoder) {
    struct cc_bitmap in={.size=40,.width=4,.height=4,.planes=1,.bits=(uint16_t)bits,.compression=compression,.bytes=bytes};
    struct cc_bitmap out=in; out.compression=0; out.bits=kind==CC_FOUR('c','v','i','d') ? 24 : (uint16_t)bits; out.bytes=count;
    step=ICSendMessage(decoder,0x400c,(uintptr_t)&in,(uintptr_t)&out) ? 2 :
      ICDecompress(decoder,0,&in,frame,&out,output) ? 3 : !same(output,golden,count) ? 4 : 0;
    if (ICClose(decoder) && !step) step=5;
  }
  report(bit,step);
}
static void run(void)
{
  mode_name="codecs";
  audio(0,ima_wave,ima_block,sizeof(ima_block),ima_golden,sizeof(ima_golden));
  audio(1,ms_wave,ms_block,sizeof(ms_block),ms_golden,sizeof(ms_golden));
  video(2,CC_FOUR('m','r','l','e'),8,1,rle_frame,sizeof(rle_frame),rle_golden,sizeof(rle_golden));
  video(3,CC_FOUR('m','s','v','c'),16,CC_FOUR('m','s','v','c'),msvc_frame,sizeof(msvc_frame),msvc_golden,sizeof(msvc_golden));
  video(4,CC_FOUR('c','v','i','d'),24,CC_FOUR('c','v','i','d'),cinepak_frame,sizeof(cinepak_frame),cinepak_golden,sizeof(cinepak_golden));
}
#elif RTFM_MODE == 8
extern HANDLE W32API LoadLibraryA(const char *);
extern void *W32API GetProcAddress(HANDLE,const char *);
extern BOOL W32API FreeLibrary(HANDLE);
typedef uint32_t SOCKET;
#define INVALID_SOCKET 0xffffffffu
struct address { uint16_t family,port; uint32_t ip; uint8_t zero[8]; };
struct socket_set { uint32_t count; SOCKET sockets[64]; };
struct socket_time { int32_t sec,usec; };
/* Keep the public stdcall widths explicit: tested against the pinned Wine specs. */
#define SOCKET_APIS(X) \
  X(int,WSAStartup,(uint16_t,void *),8) \
  X(int,WSACleanup,(void),0) \
  X(SOCKET,socket,(int,int,int),12) \
  X(int,bind,(SOCKET,const struct address *,int),12) \
  X(int,getsockname,(SOCKET,struct address *,int *),12) \
  X(int,ioctlsocket,(SOCKET,int32_t,uint32_t *),12) \
  X(int,sendto,(SOCKET,const char *,int,int,const struct address *,int),24) \
  X(int,recvfrom,(SOCKET,char *,int,int,struct address *,int *),24) \
  X(int,select,(int,struct socket_set *,struct socket_set *,struct socket_set *,const struct socket_time *),20) \
  X(int,listen,(SOCKET,int),8) \
  X(int,connect,(SOCKET,const struct address *,int),12) \
  X(SOCKET,accept,(SOCKET,struct address *,int *),12) \
  X(int,getsockopt,(SOCKET,int,int,char *,int *),20) \
  X(int,send,(SOCKET,const char *,int,int),16) \
  X(int,recv,(SOCKET,char *,int,int),16) \
  X(int,closesocket,(SOCKET),4)
#define DECLARE(ret,name,args,width) ret (W32API *name) args;
static struct { SOCKET_APIS(DECLARE) } net;
#undef DECLARE
static int ready(SOCKET s,int writing)
{
  struct socket_set set={.count=1,.sockets={s}};
  const struct socket_time timeout={2,0};
  return net.select(0,writing ? 0 : &set,writing ? &set : 0,0,&timeout)==1 && set.count==1 && set.sockets[0]==s;
}
static int stream_bytes(SOCKET s,char *data,int bytes,int writing)
{
  int done=0;
  while (done<bytes) {
    if (!ready(s,writing)) return 0;
    int n=writing ? net.send(s,data+done,bytes-done,0) : net.recv(s,data+done,bytes-done,0);
    if (n<=0 || n>bytes-done) return 0;
    done+=n;
  }
  return 1;
}
static unsigned exchange(int stream)
{
  SOCKET a=INVALID_SOCKET,b=INVALID_SOCKET,c=INVALID_SOCKET;
  unsigned step=1; uint32_t nonblock=1;
  struct address addr={.family=2,.ip=0x0100007fu}; /* 127.0.0.1, ephemeral port */
  int size=sizeof(addr); char data[16]={0};
  a=net.socket(2,stream ? 1 : 2,0); b=net.socket(2,stream ? 1 : 2,0);
  if (a==INVALID_SOCKET || b==INVALID_SOCKET) goto done;
  step=2;
  if (net.ioctlsocket(a,(int32_t)0x8004667eu,&nonblock) || net.ioctlsocket(b,(int32_t)0x8004667eu,&nonblock) ||
      net.bind(a,&addr,sizeof(addr)) || net.getsockname(a,&addr,&size) || size!=sizeof(addr) || !addr.port) goto done;
  if (stream) {
    step=3;
    if (net.listen(a,1)) goto done;
    (void)net.connect(b,&addr,sizeof(addr));
    int error=-1,len=sizeof(error);
    if (!ready(b,1) || net.getsockopt(b,0xffff,0x1007,(char *)&error,&len) || error || !ready(a,0)) goto done;
    step=4; c=net.accept(a,0,0);
    if (c==INVALID_SOCKET || net.ioctlsocket(c,(int32_t)0x8004667eu,&nonblock)) goto done;
    step=5;
    char question[]="Ciuki",answer[]="woof";
    if (!stream_bytes(b,question,5,1) || !stream_bytes(c,data,5,0) || !same(data,question,5)) goto done;
    if (!stream_bytes(c,answer,4,1) || !stream_bytes(b,data,4,0) || !same(data,answer,4)) goto done;
  } else {
    step=6;
    struct address peer={0}; int peer_size=sizeof(peer);
    if (net.sendto(b,"Ciuki",5,0,&addr,sizeof(addr))!=5 || !ready(a,0) ||
        net.recvfrom(a,data,sizeof(data),0,&peer,&peer_size)!=5 || !same(data,"Ciuki",5) || peer.family!=2 || !peer.port) goto done;
    step=7;
    if (net.sendto(a,"woof",4,0,&peer,peer_size)!=4 || !ready(b,0) ||
        net.recvfrom(b,data,sizeof(data),0,0,0)!=4 || !same(data,"woof",4)) goto done;
  }
  step=0;
done:
  if (c!=INVALID_SOCKET && net.closesocket(c) && !step) step=8;
  if (b!=INVALID_SOCKET && net.closesocket(b) && !step) step=8;
  if (a!=INVALID_SOCKET && net.closesocket(a) && !step) step=8;
  return step;
}
static void run(void)
{
  mode_name="winsock";
  const char *dlls[]={"wsock32.dll","ws2_32.dll"};
  for (unsigned i=0;i<2;i++) {
    HANDLE module=LoadLibraryA(dlls[i]);
    if (!module) { report(i*3,1); continue; }
    int loaded=1;
#define LOAD(ret,name,args,width) net.name=(ret (W32API *) args)GetProcAddress(module,#name); loaded=loaded && net.name!=0;
    SOCKET_APIS(LOAD)
#undef LOAD
    union { uint32_t align; uint8_t bytes[512]; } data={0};
    unsigned version=i ? 0x202 : 0x101;
    int started=loaded && !net.WSAStartup((uint16_t)version,data.bytes);
    report(i*3,!started ? 2 : *(uint16_t *)data.bytes!=version ? 3 : 0);
    if (started) {
      report(i*3+1,exchange(0)); report(i*3+2,exchange(1));
      if (net.WSACleanup()) report(i*3,4);
    }
    if (!FreeLibrary(module)) report(i*3,5);
  }
}
#elif RTFM_MODE == 9
#include <w32/gdi32.h>


#include RTFM_SAMPLES
static DWORD *font_pixels;
static int draw(HDC dc,const WCHAR *text,int n)
{
  memset(font_pixels,255,128*64*4);
  if (!TextOutW(dc,0,0,text,n)) return 0;
  for (unsigned i=0;i<128*64;i++) if ((font_pixels[i]&0xffffffu)!=0xffffffu) return 1;
  return 0;
}
static void run(void)
{
  mode_name="fonts";
  HDC dc=CreateCompatibleDC(0);
  BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=128,.biHeight=-64,.biPlanes=1,.biBitCount=32}};
  HBITMAP bitmap=CreateDIBSection(dc,&info,0,(void **)&font_pixels,0,0);
  if (!dc || !bitmap || !font_pixels) { report(0,1); if (bitmap) DeleteObject(bitmap); if (dc) DeleteDC(dc); return; }
  HGDIOBJ old_bitmap=SelectObject(dc,bitmap);
  SetTextColor(dc,0); SetBkColor(dc,0xffffff);
  const WCHAR latin[]={'C','i','u','k','i'};
  HFONT ttf=CreateFontA(-16,0,0,0,400,0,0,0,0,0,0,0,0,"Liberation Sans");
  HGDIOBJ old_font=SelectObject(dc,ttf); TEXTMETRICA metrics={0}; char face[64]={0};
  report(0,!ttf || !GetTextMetricsA(dc,&metrics) || !(metrics.tmPitchAndFamily&4) ||
    !GetTextFaceA(dc,sizeof(face),face) || !equal(face,"Liberation Sans") || !draw(dc,latin,5) ? 2 : 0);
  SelectObject(dc,old_font); if (ttf) DeleteObject(ttf);

  char path[232]; int added=0;
  if (!sample("private.fon",rtfm_raster,sizeof(rtfm_raster),path,sizeof(path)) ||
      !(added=AddFontResourceA(path))) report(1,1);
  else {
    HFONT raster=CreateFontA(8,0,0,0,400,0,0,0,0,0,0,0,0,"CiukiAreaRaster");
    old_font=SelectObject(dc,raster); memset(&metrics,0,sizeof(metrics)); memset(face,0,sizeof(face));
    const WCHAR ab[]={'A','B'};
    unsigned step=!raster || !GetTextMetricsA(dc,&metrics) || (metrics.tmPitchAndFamily&4) ||
      metrics.tmHeight!=8 || metrics.tmAveCharWidth!=3 || !GetTextFaceA(dc,sizeof(face),face) ||
      !equal(face,"CiukiAreaRaster") || !draw(dc,ab,2) ? 2 : 0;
    for (unsigned y=0;y<8 && !step;y++) for (unsigned x=0;x<6;x++) {
      int ink=x<3 ? x==0 || y==0 : x-3==y%3;
      if ((font_pixels[y*128+x]&0xffffffu)!=(ink ? 0u : 0xffffffu)) step=3;
    }
    report(1,step);
    /* The base face has only A/B: Omega must be missing locally yet render
     * through the default link, differently from an unmapped codepoint. */
    const WCHAR omega[]={0x3a9},missing[]={0xffff}; uint16_t glyph=0;
    static DWORD saved[128*64];
    int fallback=GetGlyphIndicesW(dc,omega,1,&glyph,1)==1 && glyph==0xffff && draw(dc,omega,1);
    memcpy(saved,font_pixels,sizeof(saved));
    fallback=fallback && draw(dc,missing,1) && !same(saved,font_pixels,sizeof(saved));
    report(2,fallback ? 0 : 1);
    SelectObject(dc,old_font); if (raster) DeleteObject(raster);
  }
  if (added && !RemoveFontResourceA(path)) report(1,4);
  const char *symbols[]={"Wingdings","Webdings"}; const WCHAR symbol[]={0xf021};
  for (unsigned i=0;i<2;i++) {
    HFONT font=CreateFontA(-24,0,0,0,400,0,0,0,2 /* SYMBOL_CHARSET */,0,0,0,0,symbols[i]);
    old_font=SelectObject(dc,font); uint16_t glyph=0xffff; memset(face,0,sizeof(face));
    report(3+i,!font || !GetTextFaceA(dc,sizeof(face),face) || !equal(face,symbols[i]) ||
      GetGlyphIndicesW(dc,symbol,1,&glyph,1)!=1 || glyph==0xffff || !glyph || !draw(dc,symbol,1) ? 1 : 0);
    SelectObject(dc,old_font); if (font) DeleteObject(font);
  }
  SelectObject(dc,old_bitmap); DeleteObject(bitmap); DeleteDC(dc);
}
#endif
