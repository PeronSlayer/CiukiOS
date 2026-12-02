/* fx-modkeys: a dialog/activation is not a keyboard release. */
static void test_modkeys(void) {
  HWND owner=CreateWindowExA(0,"USER fixture","Owner",WS_VISIBLE|WS_CAPTION,20,20,320,200,0,0,0,0);
  CHECK(owner);
  UINT gain[]={1,1}, loss[]={0,1};
  event(u32_window(owner),DESK_V3_ACTIVATE,gain,2);u32_pump();discard();
  bk_edge(owner,0x1d,1);bk_pump();
  CHECK(GetKeyState(VK_CONTROL)<0 && GetAsyncKeyState(VK_CONTROL)<0);
  HWND dialog=CreateWindowExA(0,"USER fixture","Dialog",WS_VISIBLE|WS_CAPTION,30,30,240,120,owner,0,0,0);
  CHECK(dialog);
  event(u32_window(owner),DESK_V3_ACTIVATE,loss,2);u32_pump();
  event(u32_window(dialog),DESK_V3_ACTIVATE,gain,2);u32_pump();discard();
  CHECK(GetKeyState(VK_CONTROL)<0 && GetAsyncKeyState(VK_CONTROL)<0);
  HWND edit=CreateWindowExA(0,"EDIT","original",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,5,5,180,20,dialog,(HMENU)1,0,0);
  CHECK(edit);SetFocus(edit);
  bk_edit_proc=(WNDPROC)(uintptr_t)SetWindowLongA(edit,-4,(LONG)(uintptr_t)bk_subclass);
  bk_reset();bk_key(dialog,0x1e,'a',BK_KERNEL);bk_pump();
  bk_text(edit,"original","Ctrl+A after activation");
  CHECK(bk_char_count==1 && bk_chars[0]==1); /* SOH, never printable 'a' */
  DWORD lo=99,hi=99;SendMessageA(edit,EM_GETSEL,(WPARAM)&lo,(LPARAM)&hi);
  CHECK(lo==0 && hi==0); /* classic EDIT ignores SOH; activation preserves Ctrl */
  SendMessageA(edit,EM_SETSEL,0,-1); /* explicitly select for Copy/Cut */
  bk_key(dialog,0x2e,'c',BK_KERNEL);bk_pump();bk_text(edit,"original","Ctrl+C");
  bk_key(dialog,0x2d,'x',BK_KERNEL);bk_pump();bk_text(edit,"","Ctrl+X");
  bk_key(dialog,0x2f,'v',BK_KERNEL);bk_pump();bk_text(edit,"original","Ctrl+V");
  bk_key(dialog,0x2c,'z',BK_KERNEL);bk_pump();bk_text(edit,"","Ctrl+Z");
  CHECK(bk_char_count==5);
  static const WPARAM chars[]={1,3,24,22,26};bk_chars_are(chars,5,"Ctrl commands after activation");
  /* Firmware source 2 has hardware identity and still belongs to its key. */
  bk_reset();
  struct ciuki_input_event firmware={.type=CIUKI_INPUT_KEY,.source=2,.sequence=100,.generation=1,.code=0x10,.value=1};
  u32_input(u32_window(dialog),&firmware);
  firmware.type=CIUKI_INPUT_TEXT;firmware.code='q';firmware.sequence++;
  u32_input(u32_window(dialog),&firmware);
  firmware.type=CIUKI_INPUT_KEY;firmware.code=0x10;firmware.value=0;firmware.sequence++;
  u32_input(u32_window(dialog),&firmware);bk_pump();
  CHECK(bk_char_count==1 && bk_chars[0]==17);bk_text(edit,"","firmware Ctrl+Q");
  bk_edge(dialog,0x1d,0);bk_pump();
  CHECK(GetKeyState(VK_CONTROL)>=0 && GetAsyncKeyState(VK_CONTROL)>=0);
  bk_key(dialog,0x1e,'a',BK_KERNEL);bk_pump();bk_text(edit,"a","letter after Ctrl release");
  CHECK(DestroyWindow(dialog));CHECK(DestroyWindow(owner));discard();
  puts("PASS fx-modkeys USER32: held Ctrl across activation, queued/async state, control characters and edit commands");
}
