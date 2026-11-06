/* Production property-sheet and wizard notification/ownership regressions.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/propsheet.h>
static struct { UINT page,code; } ps_events[256];
static UINT ps_event_count,ps_released[32],ps_release_count,ps_creates,ps_addrefs;
static BOOL ps_veto_next,ps_veto_kill,ps_veto_finish,ps_veto_cancel,ps_invalid_apply;
static UINT ps_apply_count,ps_reset_count;
static uintptr_t ps_redirect;
static HWND ps_modal_owner,ps_destroy_notify;
static UINT ps_destroy_code;
static UINT W32API ps_callback(HWND h,UINT m,PROPSHEETPAGEA *p) {
  (void)h;
  if(m==PSPCB_CREATE) ps_creates++;
  if(m==PSPCB_ADDREF) ps_addrefs++;
  if(m==PSPCB_RELEASE) { CHECK(ps_release_count<32);ps_released[ps_release_count++]=(UINT)p->lParam; }
  return 1;
}
static intptr_t W32API ps_page_proc(HWND h,UINT m,WPARAM w,LPARAM l) {
  (void)w;
  if(m==WM_INITDIALOG) {
    PROPSHEETPAGEA *p=(void *)l;SetWindowLongA(h,DWL_USER,p->lParam);
    CreateWindowExA(0,"Static",p->lParam==0?"Welcome to the Setup Wizard":p->lParam==1?"Choose installation options":"Setup is ready to finish",WS_CHILD|WS_VISIBLE,16,16,300,22,h,(HANDLE)20,FIXTURE,0);
    CreateWindowExA(WS_EX_CLIENTEDGE,"Edit","",WS_CHILD|WS_VISIBLE|WS_TABSTOP,16,50,250,24,h,(HANDLE)21,FIXTURE,0);
    return 1;
  }
  if(m==WM_NOTIFY) {
    PSHNOTIFY *n=(void *)l;UINT index=(UINT)GetWindowLongA(h,DWL_USER);
    CHECK(n->hdr.hwndFrom==GetParent(h));CHECK(ps_event_count<256);ps_events[ps_event_count].page=index;ps_events[ps_event_count++].code=n->hdr.code;
    intptr_t answer=0;
    if(n->hdr.code==PSN_SETACTIVE) SendMessageA(GetParent(h),PSM_SETWIZBUTTONS,0,(index?PSWIZB_BACK:0)|(index==2?PSWIZB_FINISH:PSWIZB_NEXT));
    if(n->hdr.code==PSN_WIZNEXT) answer=ps_veto_next?-1:(intptr_t)ps_redirect;
    if(n->hdr.code==PSN_KILLACTIVE) answer=ps_veto_kill;
    if(n->hdr.code==PSN_WIZFINISH) { answer=ps_veto_finish;if(ps_modal_owner) CHECK(!IsWindowEnabled(ps_modal_owner)); }
    if(n->hdr.code==PSN_QUERYCANCEL) answer=ps_veto_cancel;
    if(n->hdr.code==PSN_APPLY) { ps_apply_count++;if(ps_invalid_apply && index==1) answer=PSNRET_INVALID; }
    if(n->hdr.code==PSN_RESET) ps_reset_count++;
    SetWindowLongA(h,DWL_MSGRESULT,answer);
    if(ps_destroy_notify && n->hdr.code==ps_destroy_code) { HWND x=ps_destroy_notify;ps_destroy_notify=0;DestroyWindow(x); }
    return 1;
  }
  return 0;
}
static int W32API ps_sheet_callback(HWND h,UINT m,LPARAM l) {
  if(m==PSCB_PRECREATE) { DLGTEMPLATE *t=(void *)l;CHECK(t->style&WS_CAPTION); }
  if(m==PSCB_INITIALIZED && ps_modal_owner) PostMessageA(h,PSM_PRESSBUTTON,PSBTN_FINISH,0);
  return 0;
}
static void test_native_property_sheet(void) {
  static struct { DLGTEMPLATE dialog;uint16_t menu,klass,title; } templates[3];
  PROPSHEETPAGEA pages[3];UINT refs=0;
  memset(templates,0,sizeof(templates));memset(pages,0,sizeof(pages));
  for(UINT i=0;i<3;i++) {
    templates[i].dialog=(DLGTEMPLATE){WS_CHILD|DS_CONTROL,0,0,0,0,190,100};
    pages[i]=(PROPSHEETPAGEA){.dwSize=sizeof(pages[i]),.dwFlags=PSP_DLGINDIRECT|PSP_USETITLE|PSP_USECALLBACK|PSP_USEREFPARENT|PSP_USEHEADERTITLE|PSP_USEHEADERSUBTITLE,
      .hInstance=FIXTURE,.pResource=&templates[i],.pszTitle=i==0?"Welcome":i==1?"Options":"Finish",.pfnDlgProc=ps_page_proc,.lParam=i,.pfnCallback=ps_callback,.pcRefParent=&refs,
      .pszHeaderTitle="Setup Options",.pszHeaderSubTitle="Select the options you want to install."};
  }
  pages[0].dwFlags|=PSP_HIDEHEADER;pages[2].dwFlags|=PSP_HIDEHEADER;
  HWND owner=owner_window("Installer",WS_CAPTION|WS_SYSMENU,300,180);
  PROPSHEETHEADERA header={.dwSize=sizeof(header),.dwFlags=PSH_PROPSHEETPAGE|PSH_MODELESS|PSH_WIZARD97|PSH_USECALLBACK,.hwndParent=owner,.hInstance=FIXTURE,.pszCaption="CiukiOS Setup Wizard",.nPages=3,.ppsp=pages,.pfnCallback=ps_sheet_callback};
  HWND h=(HWND)PropertySheetA(&header);CHECK(h && h!=(HWND)(intptr_t)-1 && IsWindow(h));
  CHECK(refs==3 && ps_addrefs==3 && ps_creates==1);
  HWND first=(HWND)SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0);CHECK(first && GetWindowLongA(first,DWL_USER)==0);
  CHECK(!IsWindowEnabled(GetDlgItem(h,ID_WIZBACK)) && IsWindowVisible(GetDlgItem(h,ID_WIZNEXT)) && !IsWindowVisible(GetDlgItem(h,ID_WIZFINISH)));
  ps_veto_next=1;SendMessageA(h,PSM_PRESSBUTTON,PSBTN_NEXT,0);CHECK((HWND)SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0)==first);
  ps_veto_next=0;ps_veto_kill=1;SendMessageA(h,PSM_PRESSBUTTON,PSBTN_NEXT,0);CHECK((HWND)SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0)==first);
  ps_veto_kill=0;UINT before=ps_event_count;SendMessageA(h,PSM_PRESSBUTTON,PSBTN_NEXT,0);
  CHECK(ps_event_count==before+3 && ps_events[before].code==PSN_WIZNEXT && ps_events[before+1].code==PSN_KILLACTIVE && ps_events[before+2].code==PSN_SETACTIVE);
  HWND second=(HWND)SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0);CHECK(second && second!=first && GetWindowLongA(second,DWL_USER)==1);
  char title[256];GetDlgItemTextA(h,0x3100,title,sizeof(title));CHECK(!strcmp(title,"Setup Options"));
  CHECK(IsWindowVisible(GetDlgItem(h,0x3100)));CHECK(!IsWindowVisible(first) && IsWindowVisible(second));
  SendMessageA(h,PSM_SETHEADERTITLEA,1,(LPARAM)"Installation Options");GetDlgItemTextA(h,0x3100,title,sizeof(title));CHECK(!strcmp(title,"Installation Options"));
  frame("native-wizard97-640x480");u32_screen_w=800;u32_screen_h=600;frame("native-wizard97-800x600");u32_screen_w=640;u32_screen_h=480;
  MSG mnemonic={.hwnd=GetDlgItem(h,ID_WIZBACK),.message=WM_SYSCHAR,.wParam='b'};
  CHECK(IsDialogMessageA(h,&mnemonic));CHECK((HWND)SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0)==first);
  ps_redirect=(uintptr_t)&templates[2];SendMessageA(h,PSM_PRESSBUTTON,PSBTN_NEXT,0);ps_redirect=0;
  HWND last=(HWND)SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0);CHECK(last && GetWindowLongA(last,DWL_USER)==2);
  CHECK(!IsWindowVisible(GetDlgItem(h,0x3100)) && IsWindowVisible(GetDlgItem(h,ID_WIZFINISH)) && !IsWindowVisible(GetDlgItem(h,ID_WIZNEXT)));
  ps_veto_finish=1;SendMessageA(h,PSM_PRESSBUTTON,PSBTN_FINISH,0);CHECK((HWND)SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0)==last);
  ps_veto_finish=0;SendMessageA(h,PSM_PRESSBUTTON,PSBTN_FINISH,0);CHECK(!SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0) && IsWindow(h));CHECK(SendMessageA(h,PSM_GETRESULT,0,0)==IDOK);
  DestroyWindow(h);CHECK(refs==0 && ps_release_count==3 && ps_released[0]==2 && ps_released[1]==1 && ps_released[2]==0);
  /* Regular sheet, lazy/premature pages, dirty/apply/reset and dynamic ownership. */
  for(UINT i=0;i<3;i++) pages[i].dwFlags|=PSP_PREMATURE;
  header.dwFlags=PSH_PROPSHEETPAGE|PSH_MODELESS;h=(HWND)PropertySheetA(&header);CHECK(IsWindow(h));
  CHECK(SendMessageA(h,PSM_GETTABCONTROL,0,0));CHECK(SendMessageA(h,PSM_SETCURSEL,1,0));
  uint8_t keys[256]={0};keys[VK_CONTROL]=0x80;CHECK(SetKeyboardState(keys));
  MSG nextpage={.hwnd=(HWND)SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0),.message=WM_KEYDOWN,.wParam=VK_TAB};
  CHECK(IsDialogMessageA(h,&nextpage));CHECK(GetWindowLongA((HWND)SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0),DWL_USER)==2);
  keys[VK_SHIFT]=0x80;CHECK(SetKeyboardState(keys));nextpage.hwnd=(HWND)SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0);CHECK(IsDialogMessageA(h,&nextpage));
  memset(keys,0,sizeof(keys));CHECK(SetKeyboardState(keys));CHECK(GetWindowLongA((HWND)SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0),DWL_USER)==1);
  second=(HWND)SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0);SendMessageA(h,PSM_CHANGED,(WPARAM)second,0);CHECK(IsWindowEnabled(GetDlgItem(h,ID_APPLY_NOW)));
  ps_invalid_apply=1;CHECK(!SendMessageA(h,PSM_APPLY,0,0));CHECK((HWND)SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0)==second);
  ps_invalid_apply=0;CHECK(SendMessageA(h,PSM_APPLY,0,0));CHECK(!IsWindowEnabled(GetDlgItem(h,ID_APPLY_NOW)) && ps_apply_count==5);
  HPROPSHEETPAGE extra=CreatePropertySheetPageA(&pages[0]);CHECK(extra && refs==4);CHECK(SendMessageA(h,PSM_ADDPAGE,0,(LPARAM)extra));CHECK(!DestroyPropertySheetPage(extra));
  CHECK(SendMessageA(h,PSM_PAGETOINDEX,0,(LPARAM)extra)==3);CHECK((HPROPSHEETPAGE)SendMessageA(h,PSM_INDEXTOPAGE,3,0)==extra);
  SendMessageA(h,PSM_REMOVEPAGE,0,(LPARAM)extra);CHECK(refs==3);
  ps_veto_cancel=1;SendMessageA(h,PSM_PRESSBUTTON,PSBTN_CANCEL,0);CHECK(SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0));
  ps_veto_cancel=0;SendMessageA(h,PSM_PRESSBUTTON,PSBTN_CANCEL,0);CHECK(!SendMessageA(h,PSM_GETCURRENTPAGEHWND,0,0) && ps_reset_count==3);DestroyWindow(h);CHECK(!refs);
  /* Modal loop owns/enables its owner; page callbacks are the real USER pump. */
  header.dwFlags=PSH_PROPSHEETPAGE|PSH_WIZARD|PSH_USECALLBACK;ps_modal_owner=owner;
  CHECK(PropertySheetA(&header)==IDOK);CHECK(IsWindowEnabled(owner) && !refs);ps_modal_owner=0;
  /* Destruction from a notification cannot retain freed page/sheet records. */
  header.dwFlags=PSH_PROPSHEETPAGE|PSH_MODELESS|PSH_WIZARD;h=(HWND)PropertySheetA(&header);CHECK(IsWindow(h));
  ps_destroy_notify=h;ps_destroy_code=PSN_WIZNEXT;SendMessageA(h,PSM_PRESSBUTTON,PSBTN_NEXT,0);CHECK(!IsWindow(h) && !refs);
  /* Independent handles are freed by the caller until a sheet takes them. */
  HPROPSHEETPAGE p=CreatePropertySheetPageA(&pages[0]);CHECK(p && refs==1);CHECK(DestroyPropertySheetPage(p) && !refs);CHECK(!DestroyPropertySheetPage(p));
  unsigned held=allocations,releases=ps_release_count;
  h=(HWND)PropertySheetA(&header);CHECK(IsWindow(h) && refs==3);
  CHECK(u32_destroy(u32_window(h),U32_TEARDOWN) && allocations==held && ps_release_count==releases);
  /* A callback-free teardown does not dereference caller-owned pointers,
   * which may already be on a reclaimed thread stack. */
  CHECK(refs==3);refs=0;
  DestroyWindow(owner);
}
