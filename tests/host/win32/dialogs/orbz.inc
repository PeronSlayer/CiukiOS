/* Synthetic licence text: no commercial text or resources. */
static void test_orbz_text(void) {
  HWND parent=owner_window("Installer text layout",WS_CAPTION|WS_SYSMENU,580,360);
  HWND e=CreateWindowExA(WS_EX_CLIENTEDGE,"EDIT","",WS_VISIBLE|WS_CHILD|ES_MULTILINE|ES_READONLY,
                        12,18,530,140,parent,0,FIXTURE,0);
  CHECK(e);
  const struct u32_graphics *g=u32_graphics();
  struct u32_logfont lf={.height=-11};strcpy(lf.face,"MS Sans Serif");
  HFONT font=(HFONT)(uintptr_t)g->font_indirect(&lf);CHECK(font);
  SendMessageA(e,WM_SETFONT,(WPARAM)font,0);
  const struct u32_font_info *f=u32_font_info(font);
  CHECK(SetWindowTextA(e,"\t1. Limited licence\r\n\tText at the next tab stop.\r\nANSI: \247 \225 \200 \351"));
  int start=(int16_t)SendMessageA(e,EM_POSFROMCHAR,0,0);
  int tab=(int16_t)SendMessageA(e,EM_POSFROMCHAR,1,0);
  CHECK(tab-start==8*f->base_x);
  frame("orbz-default-tabs");
  int stops[]={16,48};CHECK(SendMessageA(e,EM_SETTABSTOPS,2,(LPARAM)stops));
  CHECK((int16_t)SendMessageA(e,EM_POSFROMCHAR,1,0)-start==4*f->base_x);
  frame("orbz-explicit-tabs");
  CHECK(SetWindowTextA(e,"A\tB\tC"));
  int repeat=20;CHECK(SendMessageA(e,EM_SETTABSTOPS,1,(LPARAM)&repeat));
  int x0=(int16_t)SendMessageA(e,EM_POSFROMCHAR,0,0);
  int x2=(int16_t)SendMessageA(e,EM_POSFROMCHAR,2,0);
  int x4=(int16_t)SendMessageA(e,EM_POSFROMCHAR,4,0);
  CHECK(x2-x0==5*f->base_x && x4-x0==10*f->base_x);
  LRESULT hit=SendMessageA(e,EM_CHARFROMPOS,0,(LPARAM)((uint16_t)x2 | (4u<<16)));
  CHECK((hit&0xffff)==2);
  CHECK(SendMessageA(e,EM_SETTABSTOPS,0,0));
  CHECK(SetWindowTextA(e,"A\001\014\177B"));frame("orbz-controls-hidden");
  CHECK((int16_t)SendMessageA(e,EM_POSFROMCHAR,4,0)-x0==f->widths['A']);
  CHECK(SetWindowTextA(e,"AB"));frame("orbz-controls-reference");
  CHECK(SetWindowTextA(e,"ANSI: \247 \225 \200 \351"));frame("orbz-ansi");
  static const WCHAR unicode[]={'A','N','S','I',':',' ',0xa7,' ',0x2022,' ',0x20ac,' ',0xe9,0};
  CHECK(SetWindowTextW(e,unicode));frame("orbz-unicode");
  CHECK(CiukiRichEditRegister());
  HWND rich=CreateWindowExA(WS_EX_CLIENTEDGE,"RichEdit20A","\tRich Edit tab and ANSI \225",
                           WS_CHILD|WS_VISIBLE|ES_MULTILINE,12,180,530,90,parent,0,FIXTURE,0);
  CHECK(rich);frame("orbz-rich-tabs");
  DestroyWindow(parent);CHECK(g->delete_object(U32_PTR(font)));
  puts("PASS fx-orbz text: default/explicit/repeating tabs, caret and hit testing, hidden controls, ANSI1252 Unicode pixel equivalence, Rich Edit tab frame");
}
