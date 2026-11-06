/* The shared native driver's modal property page uses production USER.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
IMPORT void *W32API LoadLibraryA(const char *);
IMPORT void *W32API GetProcAddress(void *,const char *);
struct printer_properties {
  uint8_t *mode;
  unsigned base;
  BOOL(W32API *set_prop)(void *,const char *,void *);
  BOOL(W32API *end)(void *,intptr_t);
  intptr_t(W32API *send)(void *,int,unsigned,uintptr_t,intptr_t);
  BOOL(W32API *set_int)(void *,int,unsigned,BOOL);
  unsigned(W32API *get_int)(void *,int,BOOL *,BOOL);
  BOOL(W32API *text)(void *,int,const char *);
};
static void *printer_user_proc(const char *name) {
  void *m=LoadLibraryA("user32.dll"); return m ? GetProcAddress(m,name) : 0;
}
static intptr_t W32API printer_properties_proc(void *window,unsigned msg,uintptr_t wp,intptr_t lp) {
  void *(W32API *get)(void *,const char *)=printer_user_proc("GetPropA");
  struct printer_properties *s=msg==0x110 ? (void *)lp : get ? get(window,"CiukiPrinterProperties") : 0;
  if (!s) return 0;
  if (msg==0x110) {
    if (!s->set_prop(window,"CiukiPrinterProperties",s)) { s->end(window,-1); return 1; }
    static const char *const orientations[]={"Portrait","Landscape"};
    static const char *const papers[]={"Letter (8.5 x 11 in)","Legal (8.5 x 14 in)","A4 (210 x 297 mm)","Custom"};
    for(unsigned i=0;i<2;i++) s->send(window,101,0x143,0,(intptr_t)orientations[i]);
    for(unsigned i=0;i<4;i++) s->send(window,103,0x143,0,(intptr_t)papers[i]);
    s->send(window,101,0x14e,w32_u16(s->mode+s->base+8)-1,0);
    unsigned paper=w32_u16(s->mode+s->base+10);
    s->send(window,103,0x14e,paper==1 ? 0 : paper==5 ? 1 : paper==9 ? 2 : 3,0);
    s->set_int(window,102,w32_u16(s->mode+s->base+18),0);
    return 1;
  }
  if (msg==0x10 || (msg==0x111 && (wp&0xffff)==2)) { s->end(window,2); return 1; }
  if (msg==0x111 && (wp&0xffff)==1) {
    BOOL valid=0; unsigned copies=s->get_int(window,102,&valid,0);
    intptr_t orientation=s->send(window,101,0x147,0,0),paper=s->send(window,103,0x147,0,0);
    if (!valid || !copies || copies>99 || orientation<0 || orientation>1 || paper<0 || paper>3) {
      s->text(window,104,"Enter a number of copies from 1 to 99."); return 1;
    }
    w32_put16(s->mode+s->base+8,(unsigned)orientation+1);
    w32_put16(s->mode+s->base+18,copies);
    unsigned id=paper==0 ? 1 : paper==1 ? 5 : paper==2 ? 9 : 256;
    w32_put16(s->mode+s->base+10,id);
    if (id!=256) {
      w32_put16(s->mode+s->base+12,id==1 ? 2794 : id==5 ? 3556 : 2970);
      w32_put16(s->mode+s->base+14,id==9 ? 2100 : 2159);
    }
    s->end(window,1);return 1;
  }
  return 0;
}
static void properties_word(uint8_t *b,unsigned *at,unsigned v) { w32_put16(b+*at,v);*at+=2; }
static void properties_string(uint8_t *b,unsigned *at,const char *s) {
  do { properties_word(b,at,(uint8_t)*s); } while (*s++);
}
static void properties_item(uint8_t *b,unsigned *at,DWORD style,unsigned x,unsigned y,unsigned w,unsigned h,
                            unsigned id,unsigned cls,const char *title) {
  *at=(*at+3)&~3u;
  w32_put32(b+*at,style|0x50000000u); w32_put32(b+*at+4,0);*at+=8;
  properties_word(b,at,x);properties_word(b,at,y);properties_word(b,at,w);properties_word(b,at,h);
  properties_word(b,at,id);properties_word(b,at,0xffff);properties_word(b,at,cls);
  properties_string(b,at,title);properties_word(b,at,0);
}
static LONG printer_properties(void *owner,uint8_t *mode,int wide) {
  struct printer_properties s={.mode=mode,.base=wide ? 68u : 36u};
  intptr_t(W32API *dialog)(void *,const void *,void *,void *,intptr_t)=printer_user_proc("DialogBoxIndirectParamW");
#define PROP_LOAD(field,name) do { *(void **)(&s.field)=printer_user_proc(name); if (!s.field) { fail(120);return -1; } } while(0)
  PROP_LOAD(set_prop,"SetPropA");PROP_LOAD(end,"EndDialog");PROP_LOAD(send,"SendDlgItemMessageA");
  PROP_LOAD(set_int,"SetDlgItemInt");PROP_LOAD(get_int,"GetDlgItemInt");PROP_LOAD(text,"SetDlgItemTextA");
#undef PROP_LOAD
  if (!dialog) { fail(120);return -1; }
  uint8_t b[2048]={0}; unsigned at=8;
  w32_put32(b,0x80c800c0u);
  properties_word(b,&at,9);properties_word(b,&at,0);properties_word(b,&at,0);properties_word(b,&at,226);properties_word(b,&at,144);
  properties_word(b,&at,0);properties_word(b,&at,0);properties_string(b,&at,"Printer Properties");
  properties_word(b,&at,8);properties_string(b,&at,"MS Sans Serif");
  properties_item(b,&at,0,10,14,60,12,0x201,0x82,"&Orientation:");
  properties_item(b,&at,0x210003,76,11,138,48,101,0x85,"");
  properties_item(b,&at,0,10,42,60,12,0x202,0x82,"&Paper size:");
  properties_item(b,&at,0x210003,76,39,138,72,103,0x85,"");
  properties_item(b,&at,0,10,70,60,12,0x203,0x82,"&Copies:");
  properties_item(b,&at,0x812000,76,67,48,14,102,0x81,"");
  properties_item(b,&at,0,10,88,204,18,104,0x82,"");
  properties_item(b,&at,0x10001,108,116,50,14,1,0x80,"OK");
  properties_item(b,&at,0x10000,164,116,50,14,2,0x80,"Cancel");
  return (LONG)dialog(0,b,owner,printer_properties_proc,(intptr_t)&s);
}
