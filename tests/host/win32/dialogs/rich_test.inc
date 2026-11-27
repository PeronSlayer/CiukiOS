/* Production native Rich Edit, independent RTF read-back and USER frames.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/richedit.h>
#include <stdarg.h>
#include "../../../../apps/wordpad/rich.h"
struct rich_stream_test {
  const uint8_t *in;
  size_t size,at,chunk;
  uint8_t out[65536];
  DWORD error;
  BOOL invalid;
  HWND destroy;
};
extern int u32_rich_vsnprintf(char *,size_t,const char *,va_list);
static int rich_format_test(char *out,size_t cap,const char *format,...) {
  va_list args;va_start(args,format);int n=u32_rich_vsnprintf(out,cap,format,args);va_end(args);return n;
}
static DWORD W32API rich_read_test(uintptr_t cookie,uint8_t *buffer,LONG bytes,LONG *done) {
  struct rich_stream_test *s=(void *)cookie;
  if(s->destroy) { HWND h=s->destroy;s->destroy=0;DestroyWindow(h); }
  if(s->error) return s->error;
  if(s->invalid) { *done=bytes+1;return 0; }
  size_t n=s->size-s->at;if(n>(size_t)bytes) n=(size_t)bytes;if(s->chunk && n>s->chunk) n=s->chunk;
  if(n) memcpy(buffer,s->in+s->at,n);s->at+=n;*done=(LONG)n;return 0;
}
static DWORD W32API rich_write_test(uintptr_t cookie,uint8_t *buffer,LONG bytes,LONG *done) {
  struct rich_stream_test *s=(void *)cookie;
  if(s->error) return s->error;
  size_t n=(size_t)bytes;if(s->chunk && n>s->chunk) n=s->chunk;
  CHECK(n<=sizeof(s->out)-s->at);memcpy(s->out+s->at,buffer,n);s->at+=n;*done=(LONG)n;return 0;
}
static DWORD W32API rich_short_ack_test(uintptr_t cookie,uint8_t *buffer,LONG bytes,LONG *done) {
  DWORD error=rich_write_test(cookie,buffer,bytes,done);*done=1;return error;
}
static unsigned rich_change_count,rich_select_count;
static unsigned rich_filter_count,rich_link_count,rich_resize_count,rich_protected_count;
static BOOL rich_filter_veto,rich_protected_veto;
static LRESULT W32API rich_parent_proc(HWND h,UINT m,WPARAM w,LPARAM l) {
  if(m==WM_COMMAND && w>>16==EN_CHANGE) rich_change_count++;
  if(m==WM_NOTIFY && ((NMHDR *)l)->code==EN_SELCHANGE) {
    SELCHANGE *s=(void *)l;CHECK(s->nmhdr.hwndFrom && s->chrg.cpMin<=s->chrg.cpMax);rich_select_count++;
  }
  if(m==WM_NOTIFY && ((NMHDR *)l)->code==EN_MSGFILTER) { rich_filter_count++;return rich_filter_veto; }
  if(m==WM_NOTIFY && ((NMHDR *)l)->code==EN_PROTECTED) { rich_protected_count++;return rich_protected_veto; }
  if(m==WM_NOTIFY && ((NMHDR *)l)->code==EN_LINK) { ENLINK *link=(void *)l;CHECK(link->chrg.cpMin==5 && link->chrg.cpMax==32);rich_link_count++; }
  if(m==WM_NOTIFY && ((NMHDR *)l)->code==EN_REQUESTRESIZE) { REQRESIZE *q=(void *)l;CHECK(q->rc.bottom>q->rc.top);rich_resize_count++; }
  return DefWindowProcA(h,m,w,l);
}
static void test_native_rich_edit(void) {
  char truncated[5];CHECK(rich_format_test(truncated,sizeof(truncated),"0123456789 %d %02x %s",-12,5u,"tail")==22);
  CHECK(!strcmp(truncated,"0123"));
  CHECK(CiukiRichEditRegister());CHECK(CiukiRichEditRegister());
  WNDCLASSA cl={.lpfnWndProc=rich_parent_proc,.hbrBackground=(HANDLE)(uintptr_t)(COLOR_BTNFACE+1),.lpszClassName="Rich Edit Parent"};CHECK(RegisterClassA(&cl));
  HWND parent=CreateWindowExA(0,cl.lpszClassName,"CiukiOS Rich Edit",WS_VISIBLE|WS_CAPTION|WS_SYSMENU,24,44,570,370,0,0,FIXTURE,0);CHECK(parent);
  HWND h=CreateWindowExA(WS_EX_CLIENTEDGE,"RichEdit20A","",WS_VISIBLE|WS_CHILD|ES_MULTILINE|WS_TABSTOP,14,14,520,290,parent,(HANDLE)100,FIXTURE,0);CHECK(h);
  CHECK(!SendMessageA(h,EM_GETEVENTMASK,0,0));
  CHECK(!SendMessageA(h,EM_SETEVENTMASK,0,ENM_CHANGE|ENM_SELCHANGE));
  static const char rtf[]="{\\rtf1\\ansi{\\fonttbl{\\f0 Arial;}{\\f1 Courier New;}}{\\colortbl;\\red255\\green0\\blue0;}Plain \\b bold\\b0\\par \\qc\\cf1 red \\i italic\\i0}";
  struct rich_stream_test stream={.in=(const uint8_t *)rtf,.size=sizeof(rtf)-1,.chunk=3};
  EDITSTREAM es={(uintptr_t)&stream,99,rich_read_test};
  CHECK(SendMessageA(h,EM_STREAMIN,SF_RTF,(LPARAM)&es)==21);CHECK(!es.dwError);
  char buf[256];CHECK(GetWindowTextA(h,buf,sizeof(buf))==22);CHECK(!strcmp(buf,"Plain bold\r\nred italic"));
  CHECK(rich_change_count==1);
  CHARRANGE sel={6,10};SendMessageA(h,EM_EXSETSEL,0,(LPARAM)&sel);
  CHARFORMATA f={.cbSize=sizeof(f)};
  CHECK(SendMessageA(h,EM_GETCHARFORMAT,SCF_SELECTION,(LPARAM)&f)&CFM_BOLD);CHECK(f.dwEffects&CFE_BOLD);
  CHECK(f.yHeight==240 && !strcmp(f.szFaceName,"Arial"));
  sel=(CHARRANGE){0,10};SendMessageA(h,EM_EXSETSEL,0,(LPARAM)&sel);
  f.cbSize=sizeof(f);CHECK(!(SendMessageA(h,EM_GETCHARFORMAT,SCF_SELECTION,(LPARAM)&f)&CFM_BOLD));
  sel=(CHARRANGE){11,21};SendMessageA(h,EM_EXSETSEL,0,(LPARAM)&sel);
  f=(CHARFORMATA){.cbSize=sizeof(f),.dwMask=CFM_SIZE|CFM_FACE|CFM_ITALIC|CFM_COLOR,.dwEffects=CFE_ITALIC,.yHeight=280,.crTextColor=0x000080,.szFaceName="Courier New"};
  CHECK(SendMessageA(h,EM_SETCHARFORMAT,SCF_SELECTION,(LPARAM)&f));
  f.cbSize=sizeof(f);CHECK(SendMessageA(h,EM_GETCHARFORMAT,SCF_SELECTION,(LPARAM)&f));CHECK(f.yHeight==280 && !strcmp(f.szFaceName,"Courier New") && f.crTextColor==0x000080);
  PARAFORMAT pf={.cbSize=sizeof(pf)};
  CHECK(SendMessageA(h,EM_GETPARAFORMAT,0,(LPARAM)&pf)&PFM_ALIGNMENT);CHECK(pf.wAlignment==PFA_CENTER);
  pf=(PARAFORMAT){.cbSize=sizeof(pf),.dwMask=PFM_ALIGNMENT|PFM_STARTINDENT|PFM_TABSTOPS,.wAlignment=PFA_RIGHT,.dxStartIndent=180,.cTabCount=2,.rgxTabs={720,1440}};
  CHECK(SendMessageA(h,EM_SETPARAFORMAT,0,(LPARAM)&pf));pf.cbSize=sizeof(pf);CHECK(SendMessageA(h,EM_GETPARAFORMAT,0,(LPARAM)&pf));CHECK(pf.wAlignment==PFA_RIGHT && pf.dxStartIndent==180 && pf.cTabCount==2);
  stream=(struct rich_stream_test){0};es=(EDITSTREAM){(uintptr_t)&stream,0,rich_write_test};
  LRESULT written=SendMessageA(h,EM_STREAMOUT,SF_RTF,(LPARAM)&es);
  CHECK(written>21 && (size_t)written==stream.at && !es.dwError);
  struct wp_doc independent={0};CHECK(!wp_rtf_read(&independent,(char *)stream.out,stream.at,0));
  CHECK(!strcmp(independent.text,"Plain bold\nred italic"));CHECK(wp_attr_of(&independent,6).flags&WP_BOLD);
  CHECK(wp_attr_of(&independent,11).size==28 && wp_pattr_at(&independent,11).align==WP_RIGHT);wp_free(&independent);
  stream=(struct rich_stream_test){.in=(const uint8_t *)"{\\rtf1\\ansi \\b new}",.size=18,.chunk=1};es=(EDITSTREAM){(uintptr_t)&stream,0,rich_read_test};
  /* Exact length, no reliance on a NUL-terminated callback chunk. */
  stream.size=strlen((const char *)stream.in);
  CHECK(SendMessageA(h,EM_STREAMIN,SF_RTF|SFF_SELECTION,(LPARAM)&es)==3 && !es.dwError);
  CHECK(GetWindowTextA(h,buf,sizeof(buf))==15 && !strcmp(buf,"Plain bold\r\nnew"));
  CHECK(SendMessageA(h,EM_UNDO,0,0));CHECK(GetWindowTextA(h,buf,sizeof(buf))==22);
  CHECK(SendMessageA(h,EM_CANREDO,0,0));CHECK(SendMessageA(h,EM_REDO,0,0));
  CHECK(GetWindowTextA(h,buf,sizeof(buf))==15);
  stream=(struct rich_stream_test){.error=123};es=(EDITSTREAM){(uintptr_t)&stream,0,rich_read_test};
  CHECK(!SendMessageA(h,EM_STREAMIN,SF_RTF,(LPARAM)&es) && es.dwError==123);
  CHECK(GetWindowTextA(h,buf,sizeof(buf))==15);
  stream=(struct rich_stream_test){.invalid=1};es=(EDITSTREAM){(uintptr_t)&stream,0,rich_read_test};
  CHECK(!SendMessageA(h,EM_STREAMIN,SF_RTF,(LPARAM)&es) && es.dwError==13);
  CHECK(SetWindowTextA(h,"One two one"));
  FINDTEXTEXA find={{0,-1},"one",{0,0}};
  CHECK(SendMessageA(h,EM_FINDTEXTEX,FR_DOWN,(LPARAM)&find)==0 && find.chrgText.cpMax==3);
  CHECK(SendMessageA(h,EM_FINDTEXTEX,FR_DOWN|FR_MATCHCASE,(LPARAM)&find)==8);
  CHECK(SendMessageA(h,EM_FINDTEXTEX,FR_DOWN|FR_WHOLEWORD,(LPARAM)&find)==0);
  CHECK(SetWindowTextA(h,"one\r\ntwo\r\nthree"));
  CHECK(SendMessageA(h,EM_GETLINECOUNT,0,0)==3);
  CHECK(SendMessageA(h,EM_LINEINDEX,2,0)==8 && SendMessageA(h,EM_LINEINDEX,3,0)==-1);
  CHECK(SendMessageA(h,EM_EXLINEFROMCHAR,0,9)==2 && SendMessageA(h,EM_LINELENGTH,5,0)==3);
  *(uint16_t *)buf=sizeof(buf);CHECK(SendMessageA(h,EM_GETLINE,2,(LPARAM)buf)==5 && !memcmp(buf,"three",5));
  POINT left,center,right;
  SendMessageA(h,EM_POSFROMCHAR,(WPARAM)&left,0);
  SendMessageA(h,EM_SETSEL,0,0);pf=(PARAFORMAT){.cbSize=sizeof(pf),.dwMask=PFM_ALIGNMENT,.wAlignment=PFA_CENTER};CHECK(SendMessageA(h,EM_SETPARAFORMAT,0,(LPARAM)&pf));
  SendMessageA(h,EM_POSFROMCHAR,(WPARAM)&center,0);pf.wAlignment=PFA_RIGHT;CHECK(SendMessageA(h,EM_SETPARAFORMAT,0,(LPARAM)&pf));
  SendMessageA(h,EM_POSFROMCHAR,(WPARAM)&right,0);CHECK(left.x<center.x && center.x<right.x);
  CHECK(SendMessageA(h,EM_CHARFROMPOS,0,(LPARAM)&right)==0);
  static uint32_t page_pixels[320*160];memset(page_pixels,255,sizeof(page_pixels));
  struct gdi_dib page_dib={.bits=(void *)page_pixels,.width=320,.height=160,.pitch=320*4,.size=sizeof(page_pixels),.bpp=32,.top_down=1,.masks={0xff0000,0xff00,0xff}};
  DWORD page_dc=GDI(surface_dc_t,w32_gdi_surface_dc)(&page_dib,(POINT){0,0},no_damage,0);CHECK(page_dc);
  FORMATRANGE print={(HDC)(uintptr_t)page_dc,(HDC)(uintptr_t)page_dc,{0,0,4000,240},{0,0,4800,2400},{0,-1}};
  LRESULT fits=SendMessageA(h,EM_FORMATRANGE,0,(LPARAM)&print);CHECK(fits>0 && fits<13);
  print.rc.bottom=2400;CHECK(SendMessageA(h,EM_FORMATRANGE,1,(LPARAM)&print)==13);
  unsigned ink=0;for(UINT i=0;i<320*160;i++) if((page_pixels[i]&0xffffff)!=0xffffff) ink++;CHECK(ink>30);
  CHECK(!SendMessageA(h,EM_FORMATRANGE,0,0));CHECK(GDI(BOOL(W32API *)(DWORD),DeleteDC)(page_dc));
  CHECK(SetWindowTextA(h,"One two one"));
  SendMessageA(h,EM_EXLIMITTEXT,0,12);SendMessageA(h,EM_SETSEL,0,-1);
  CHECK(SendMessageA(h,EM_REPLACESEL,1,(LPARAM)"Twelve words") && SendMessageA(h,EM_GETLIMITTEXT,0,0)==12);
  CHECK(!SendMessageA(h,EM_REPLACESEL,1,(LPARAM)"extra"));
  SendMessageA(h,EM_EXLIMITTEXT,0,65536);
  HWND unicode=CreateWindowExA(0,"RichEdit20W","",WS_CHILD|ES_MULTILINE,0,0,100,100,parent,(HANDLE)101,FIXTURE,0);CHECK(unicode && IsWindowUnicode(unicode));
  static const WCHAR original[]={'A',0x03a9,0xd83d,0xde00,'\r','\n','B',0};
  CHECK(SetWindowTextW(unicode,original));WCHAR wide[32];CHECK(GetWindowTextW(unicode,wide,32)==7 && !memcmp(wide,original,sizeof(original)));
  CHARRANGE cr={1,4};SendMessageA(unicode,EM_EXSETSEL,0,(LPARAM)&cr);
  CHECK(SendMessageW(unicode,EM_GETSELTEXT,0,(LPARAM)wide)==3 && wide[0]==0x03a9 && wide[1]==0xd83d && wide[2]==0xde00);
  GETTEXTLENGTHEX len={GTL_NUMCHARS,1200};CHECK(SendMessageA(unicode,EM_GETTEXTLENGTHEX,(WPARAM)&len,0)==6);
  len.flags|=GTL_USECRLF;CHECK(SendMessageA(unicode,EM_GETTEXTLENGTHEX,(WPARAM)&len,0)==7);
  stream=(struct rich_stream_test){0};es=(EDITSTREAM){(uintptr_t)&stream,0,rich_write_test};
  CHECK(SendMessageA(unicode,EM_STREAMOUT,SF_TEXT|SF_UNICODE,(LPARAM)&es)==14 && stream.at==14 && !memcmp(stream.out,original,14));
  stream=(struct rich_stream_test){0};es=(EDITSTREAM){(uintptr_t)&stream,0,rich_short_ack_test};
  CHECK(!SendMessageA(unicode,EM_STREAMOUT,SF_TEXT|SF_UNICODE,(LPARAM)&es) && !es.dwError && stream.at==14 && !memcmp(stream.out,original,14));
  SendMessageA(h,EM_SETSEL,0,-1);f=(CHARFORMATA){.cbSize=sizeof(f),.dwMask=CFM_BOLD,.dwEffects=CFE_BOLD};CHECK(SendMessageA(h,EM_SETCHARFORMAT,SCF_SELECTION,(LPARAM)&f));
  CHECK(SendMessageA(h,0x301,0,0));
  CHECK(SetWindowTextA(unicode,""));CHECK(SendMessageA(unicode,0x302,0,0));CHECK(GetWindowTextW(unicode,wide,32)==12);
  SendMessageA(unicode,EM_SETSEL,0,-1);CHARFORMATW fw={.cbSize=sizeof(fw)};CHECK(SendMessageA(unicode,EM_GETCHARFORMAT,SCF_SELECTION,(LPARAM)&fw)&CFM_BOLD);CHECK(fw.dwEffects&CFE_BOLD);
  SendMessageA(h,EM_SETEVENTMASK,0,ENM_CHANGE|ENM_SELCHANGE|ENM_KEYEVENTS|ENM_LINK|ENM_REQUESTRESIZE|ENM_PROTECTED);
  SendMessageA(h,EM_AUTOURLDETECT,1,0);CHECK(SetWindowTextA(h,"Read http://ciuki.example/guide/ now"));
  POINT link_point;SendMessageA(h,EM_POSFROMCHAR,(WPARAM)&link_point,5);
  SendMessageA(h,WM_MOUSEMOVE,0,(link_point.x&65535)|(LPARAM)(link_point.y&65535)<<16);CHECK(rich_link_count==1);
  rich_filter_veto=1;SendMessageA(h,WM_CHAR,'Z',0);GetWindowTextA(h,buf,sizeof(buf));CHECK(buf[0]=='R' && rich_filter_count);
  rich_filter_veto=0;SendMessageA(h,EM_REQUESTRESIZE,0,0);CHECK(rich_resize_count==1);
  SendMessageA(h,EM_AUTOURLDETECT,0,0);CHECK(SetWindowTextA(h,"Protected"));SendMessageA(h,EM_SETSEL,0,-1);
  f=(CHARFORMATA){.cbSize=sizeof(f),.dwMask=CFM_PROTECTED,.dwEffects=CFE_PROTECTED};CHECK(SendMessageA(h,EM_SETCHARFORMAT,SCF_SELECTION,(LPARAM)&f));
  rich_protected_veto=1;CHECK(!SendMessageA(h,EM_REPLACESEL,1,(LPARAM)"Blocked"));GetWindowTextA(h,buf,sizeof(buf));CHECK(!strcmp(buf,"Protected") && rich_protected_count==1);
  rich_protected_veto=0;CHECK(SendMessageA(h,EM_REPLACESEL,1,(LPARAM)"Allowed"));GetWindowTextA(h,buf,sizeof(buf));CHECK(!strcmp(buf,"Allowed") && rich_protected_count==2);
  CHECK(SetWindowTextA(h,"Installer license agreement\r\nRich text, native USER and GDI."));
  SendMessageA(h,EM_SETSEL,0,27);f=(CHARFORMATA){.cbSize=sizeof(f),.dwMask=CFM_BOLD|CFM_SIZE,.dwEffects=CFE_BOLD,.yHeight=280};CHECK(SendMessageA(h,EM_SETCHARFORMAT,SCF_SELECTION,(LPARAM)&f));
  SendMessageA(h,EM_SETSEL,0,0);SetFocus(h);SendMessageA(h,WM_CHAR,'X',0);CHECK(GetWindowTextA(h,buf,sizeof(buf))>0 && buf[0]=='X');SendMessageA(h,WM_CHAR,8,0);
  SendMessageA(h,EM_SETREADONLY,1,0);SendMessageA(h,WM_CHAR,'Q',0);GetWindowTextA(h,buf,sizeof(buf));CHECK(buf[0]=='I');
  SendMessageA(h,EM_SETSEL,-1,-1);frame("native-rich-edit-640x480");
  u32_screen_w=800;u32_screen_h=600;frame("native-rich-edit-800x600");u32_screen_w=640;u32_screen_h=480;
  CHECK(rich_select_count>8);
  struct u32_logfont logical={.height=-18,.weight=700};strcpy(logical.face,"Courier New");
  DWORD assigned_font=GDI(DWORD(W32API *)(const struct u32_logfont *),CreateFontIndirectA)(&logical);CHECK(assigned_font);
  SendMessageA(unicode,WM_SETFONT,assigned_font,0);fw=(CHARFORMATW){.cbSize=sizeof(fw)};
  CHECK(SendMessageA(unicode,EM_GETCHARFORMAT,0,(LPARAM)&fw)&CFM_SIZE);CHECK(fw.yHeight==270 && (fw.dwEffects&CFE_BOLD));
  CHECK((DWORD)SendMessageA(unicode,WM_GETFONT,0,0)==assigned_font);
  DestroyWindow(unicode);CHECK(GDI(BOOL(W32API *)(DWORD),DeleteObject)(assigned_font));
  HWND doomed=CreateWindowExA(0,"RICHEDIT","",WS_CHILD,0,0,100,100,parent,0,FIXTURE,0);CHECK(doomed);
  stream=(struct rich_stream_test){.destroy=doomed};es=(EDITSTREAM){(uintptr_t)&stream,0,rich_read_test};
  CHECK(!SendMessageA(doomed,EM_STREAMIN,SF_TEXT,(LPARAM)&es) && !IsWindow(doomed));
  HWND legacy=CreateWindowExA(0,"RICHEDIT","a\r\nb",WS_CHILD|ES_MULTILINE,0,0,100,100,parent,0,FIXTURE,0);CHECK(legacy);
  SendMessageA(legacy,EM_SETSEL,0,-1);CHARRANGE legacy_range;SendMessageA(legacy,EM_EXGETSEL,0,(LPARAM)&legacy_range);
  CHECK(legacy_range.cpMin==0 && legacy_range.cpMax==4 && SendMessageA(legacy,EM_LINEINDEX,1,0)==3);
  CHECK(SendMessageA(legacy,EM_GETSELTEXT,0,(LPARAM)buf)==4 && !strcmp(buf,"a\r\nb"));
  SendMessageA(legacy,EM_SETSEL,3,4);CHECK(SendMessageA(legacy,EM_GETSELTEXT,0,(LPARAM)buf)==1 && buf[0]=='b');
  CHECK(SendMessageA(legacy,EM_REPLACESEL,1,(LPARAM)"c"));GetWindowTextA(legacy,buf,sizeof(buf));CHECK(!strcmp(buf,"a\r\nc"));
  CHECK(SendMessageA(legacy,EM_UNDO,0,0));GetWindowTextA(legacy,buf,sizeof(buf));CHECK(!strcmp(buf,"a\r\nb"));
  CHECK(SendMessageA(legacy,EM_UNDO,0,0));GetWindowTextA(legacy,buf,sizeof(buf));CHECK(!strcmp(buf,"a\r\nc"));DestroyWindow(legacy);
  unsigned held=allocations;
  doomed=CreateWindowExA(0,"RichEdit20A","Forced teardown",WS_CHILD,0,0,100,100,parent,0,FIXTURE,0);CHECK(doomed);
  SendMessageA(doomed,EM_SETSEL,0,-1);CHECK(SendMessageA(doomed,EM_REPLACESEL,1,(LPARAM)"Undo snapshot"));
  CHECK(u32_destroy(u32_window(doomed),U32_TEARDOWN) && allocations==held);
  DestroyWindow(parent);CHECK(!IsWindow(h) && !IsWindow(unicode));
  /* Fill exactly the existing USER quota: a subsequent allocation must not
   * wrap its unsigned remaining-space subtraction and escape that quota. */
  DWORD lo=0,hi=4*1024*1024;
  while(lo<hi) { DWORD mid=lo+(hi-lo+1)/2;void *p=u32_alloc(mid);if(p) { u32_free(p);lo=mid; }else hi=mid-1; }
  void *full=u32_alloc(lo);CHECK(full);CHECK(!u32_alloc(1) && GetLastError()==8);u32_free(full);
}


/* Application-visible formatting, including standalone and remapped slices. */
static LRESULT rich_test_char_format(HWND h,UINT message,WPARAM flags,CHARFORMATA *f) {
  if(!IsWindowUnicode(h)) return SendMessageA(h,message,flags,(LPARAM)f);
  CHARFORMATW wide={.cbSize=sizeof(wide),.dwMask=f->dwMask,.dwEffects=f->dwEffects,
    .yHeight=f->yHeight,.crTextColor=f->crTextColor};
  for(UINT i=0;i<32;i++) wide.szFaceName[i]=(uint8_t)f->szFaceName[i];
  LRESULT result=SendMessageW(h,message,flags,(LPARAM)&wide);
  f->dwMask=wide.dwMask;f->dwEffects=wide.dwEffects;f->yHeight=wide.yHeight;f->crTextColor=wide.crTextColor;
  for(UINT i=0;i<32;i++) f->szFaceName[i]=(char)wide.szFaceName[i];
  return result;
}
static void rich_check_inserted_format(HWND h, LONG at) {
  SendMessageA(h,EM_SETSEL,at,at+1);
  CHARFORMATA f={.cbSize=sizeof(f)};
  CHECK(rich_test_char_format(h,EM_GETCHARFORMAT,SCF_SELECTION,&f)&CFM_FACE);
  CHECK(!strcmp(f.szFaceName,"Comic Sans MS"));
  CHECK(f.crTextColor==0x563412 && f.yHeight==280 && (f.dwEffects&CFE_ITALIC));
  struct rich_stream_test stream={0};
  EDITSTREAM es={(uintptr_t)&stream,0,rich_write_test};
  CHECK(SendMessageA(h,EM_STREAMOUT,SF_RTF,(LPARAM)&es)>0 && !es.dwError);
  struct wp_doc independent={0};
  CHECK(!wp_rtf_read(&independent,(char *)stream.out,stream.at,0));
  struct wp_cattr a=wp_attr_of(&independent,(size_t)at);
  CHECK(!strcmp(independent.fonts[a.font].name,"Comic Sans MS"));
  CHECK(independent.colors[a.color]==0x123456 && a.size==28 && (a.flags&WP_ITALIC));
  wp_free(&independent);
}
static void test_rich_plain_format(void) {
  CHECK(CiukiRichEditRegister());
  const char *classes[]={"RICHEDIT","RichEdit20A","RichEdit20W"};
  for(UINT c=0;c<3;c++) for(UINT context=0;context<3;context++) for(UINT path=0;path<10;path++) {
    HWND h=CreateWindowExA(0,classes[c],context ? "ab" : "",ES_MULTILINE,0,0,200,100,0,0,FIXTURE,0);CHECK(h);
    /* Pre-existing custom entries make the source/destination indices differ. */
    CHARFORMATA f={.cbSize=sizeof(f),.dwMask=CFM_FACE|CFM_COLOR,.crTextColor=0xabcdef,.szFaceName="Prior face"};
    CHECK(rich_test_char_format(h,EM_SETCHARFORMAT,SCF_ALL,&f));
    LONG at=context==1 ? 1 : 0;
    SendMessageA(h,EM_SETSEL,at,context==2 ? -1 : at);
    f=(CHARFORMATA){.cbSize=sizeof(f),.dwMask=CFM_FACE|CFM_COLOR|CFM_SIZE|CFM_ITALIC,
      .dwEffects=CFE_ITALIC,.yHeight=280,.crTextColor=0x563412,.szFaceName="Comic Sans MS"};
    CHECK(rich_test_char_format(h,EM_SETCHARFORMAT,path>=8 ? 0 : SCF_SELECTION,&f));
    /* Refresh the insertion attributes from the newly formatted selection. */
    if(context==2 && path<8) SendMessageA(h,EM_SETSEL,0,-1);
    static const WCHAR xw[]={'x',0};
    if(path==0) CHECK(c==2 ? SendMessageW(h,EM_REPLACESEL,1,(LPARAM)xw) : SendMessageA(h,EM_REPLACESEL,1,(LPARAM)"x"));
    else if(path==1) SendMessageA(h,WM_CHAR,'x',0);
    else if(path==2) { SETTEXTEX set={ST_SELECTION|ST_KEEPUNDO,1252};CHECK(SendMessageA(h,EM_SETTEXTEX,(WPARAM)&set,(LPARAM)"x")==1); }
    else if(path==3) CHECK(SendMessageW(h,EM_REPLACESEL,1,(LPARAM)xw));
    else if(path==4 || path==5 || path==9) {
      BOOL wide=path==5;
      struct rich_stream_test stream={.in=wide ? (const uint8_t *)xw : (const uint8_t *)"x",.size=wide ? 2 : 1,.chunk=1};
      EDITSTREAM es={(uintptr_t)&stream,0,rich_read_test};
      CHECK(SendMessageA(h,EM_STREAMIN,SF_TEXT|(wide ? SF_UNICODE : 0)|(path==9 ? 0 : SFF_SELECTION),(LPARAM)&es)==1 && !es.dwError);
    } else if(path==6 || path==7) {
      CHECK(OpenClipboard(h));CHECK(EmptyClipboard());
      DWORD bytes=path==7 ? sizeof(xw) : 2;
      HANDLE data=GlobalAlloc(2,bytes);CHECK(data);
      memcpy(GlobalLock(data),path==7 ? (const void *)xw : (const void *)"x",bytes);GlobalUnlock(data);
      CHECK(SetClipboardData(path==7 ? CF_UNICODETEXT : CF_TEXT,data));CHECK(CloseClipboard());
      CHECK(SendMessageA(h,0x302,0,0));
    } else CHECK(SetWindowTextA(h,"x"));
    if(path>=8) at=0;
    fprintf(stderr,"plain-format class=%s context=%u path=%u\n",classes[c],context,path);
    rich_check_inserted_format(h,at);
    if(context==1 && path<8) {
      SendMessageA(h,EM_SETSEL,0,1);CHARFORMATA old={.cbSize=sizeof(old)};
      CHECK(rich_test_char_format(h,EM_GETCHARFORMAT,SCF_SELECTION,&old));
      CHECK(!strcmp(old.szFaceName,"Prior face") && old.crTextColor==0xabcdef);
    }
    CHECK(DestroyWindow(h));
  }
}

static void test_rich_print_bounds(void) {
  CHECK(CiukiRichEditRegister());
  HWND h=CreateWindowExA(0,"RichEdit20A","First line\r\nSecond line",ES_MULTILINE,0,0,200,100,0,0,FIXTURE,0);CHECK(h);
  enum { PW=160,PH=100 };
  uint32_t pixels[PW*PH];
  struct gdi_dib dib={.bits=(void *)pixels,.width=PW,.height=PH,.pitch=PW*4,.size=sizeof(pixels),.bpp=32,.top_down=1,.masks={0xff0000,0xff00,0xff}};
  DWORD dc=GDI(surface_dc_t,w32_gdi_surface_dc)(&dib,(POINT){0,0},no_damage,0);CHECK(dc);
  FORMATRANGE fr={(HDC)(uintptr_t)dc,(HDC)(uintptr_t)dc,{300,300,1800,315},{0,0,PW*15,PH*15},{0,-1}};
  /* A one-pixel-high area cannot fit a line and must not print it. */
  memset(pixels,255,sizeof(pixels));
  CHECK(SendMessageA(h,EM_FORMATRANGE,0,(LPARAM)&fr)==0);
  CHECK(SendMessageA(h,EM_FORMATRANGE,1,(LPARAM)&fr)==0);
  for(UINT i=0;i<PW*PH;i++) CHECK(pixels[i]==0xffffffff);
  /* Find the first full line: the next page must start at the returned cp. */
  LONG first=0;int height=0;
  for(height=2;height<50;height++) {
    fr.rc.bottom=fr.rc.top+height*15;
    first=SendMessageA(h,EM_FORMATRANGE,0,(LPARAM)&fr);
    if(first) break;
  }
  CHECK(first>0 && first<SendMessageA(h,WM_GETTEXTLENGTH,0,0));
  /* Leave room for part of the next line; it must remain wholly unpainted. */
  fr.rc.bottom=fr.rc.top+(height+height/2)*15;
  for(UINT page=0;page<2;page++) {
    memset(pixels,255,sizeof(pixels));
    fr.chrg.cpMin=page ? first : 0;
    LONG next=SendMessageA(h,EM_FORMATRANGE,0,(LPARAM)&fr);
    CHECK(SendMessageA(h,EM_FORMATRANGE,1,(LPARAM)&fr)==next && next>fr.chrg.cpMin);
    UINT ink=0;
    for(UINT y=0;y<PH;y++) for(UINT x=0;x<PW;x++) if(pixels[y*PW+x]!=0xffffffff) {
      CHECK(x>=20 && x<120 && y>=20 && y<20+(UINT)height);ink++;
    }
    CHECK(ink>10);
    char path[600];snprintf(path,sizeof(path),"%s/frames/rich-print-page-%u.bin",out_dir,page);
    FILE *f=fopen(path,"wb");CHECK(f);CHECK(fwrite(pixels,1,sizeof(pixels),f)==sizeof(pixels));CHECK(!fclose(f));
    printf("FRAME rich-print-page-%u %u %u\n",page,PW,PH);
  }
  /* Bullet/negative indent and a too-wide glyph need the same hard clip. */
  CHECK(SetWindowTextA(h,"WWWWWWWWWWWWWWWWWWWW"));
  PARAFORMAT pf={.cbSize=sizeof(pf),.dwMask=PFM_STARTINDENT|PFM_OFFSET|PFM_NUMBERING,.dxStartIndent=-300,.dxOffset=-150,.wNumbering=PFN_BULLET};
  CHECK(SendMessageA(h,EM_SETPARAFORMAT,0,(LPARAM)&pf));
  fr.chrg=(CHARRANGE){0,-1};fr.rc=(RECT){600,300,645,1200};
  RECT original_clip;
  CHECK(GDI(int(W32API *)(DWORD,int,int,int,int),IntersectClipRect)(dc,41,10,150,90));
  CHECK(GDI(int(W32API *)(DWORD,RECT *),GetClipBox)(dc,&original_clip));
  memset(pixels,255,sizeof(pixels));
  CHECK(SendMessageA(h,EM_FORMATRANGE,1,(LPARAM)&fr)>0);
  RECT after;CHECK(GDI(int(W32API *)(DWORD,RECT *),GetClipBox)(dc,&after));CHECK(EqualRect(&original_clip,&after));
  UINT ink=0;
  for(UINT y=0;y<PH;y++) for(UINT x=0;x<PW;x++) if(pixels[y*PW+x]!=0xffffffff) {
    CHECK(x>=41 && x<43 && y>=20 && y<80);ink++;
  }
  CHECK(ink>0);
  CHECK(!SendMessageA(h,EM_FORMATRANGE,0,0));
  CHECK(GDI(BOOL(W32API *)(DWORD),DeleteDC)(dc));CHECK(DestroyWindow(h));
}
