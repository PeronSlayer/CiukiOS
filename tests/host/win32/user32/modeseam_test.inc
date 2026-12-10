/* Real CDS calls and USER messages for boot 162's requested tuples. */
static UINT seam_display_messages;
int modeseam_inventory;
static DWORD seam_display_bpp,seam_display_size;
static void seam_display_hook(const struct ciuki_message *m,BOOL after)
{
  if(after || m->data[1]!=DESK_V3_ACTIVATE || !desk_get32(m->data+16))return;
  for(UINT i=0;i<U32_WINDOWS;i++)if(u32_windows[i].wire==desk_get32(m->data+8)){
    UINT active[2]={1,1};event(&u32_windows[i],DESK_V3_ACTIVATE,active,2);break;
  }
}
static LRESULT W32API seam_display_proc(HWND h,UINT m,WPARAM wp,LPARAM lp)
{
  if(m==0x7e){seam_display_messages++;seam_display_bpp=(DWORD)wp;seam_display_size=(DWORD)lp;}
  return DefWindowProcA(h,m,wp,lp);
}
static void test_modeseam_calls(void)
{
  BOOL saved=host_modules;host_modules=1;
  modeseam_inventory=1;
  void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;
  desk_reply_hook=seam_display_hook;
  CHECK(!ChangeDisplaySettingsA(0,0));
  WNDCLASSA wc={0};wc.lpfnWndProc=seam_display_proc;wc.lpszClassName="modeseam display observer";
  CHECK(RegisterClassA(&wc));
  HWND observer=CreateWindowExA(0,wc.lpszClassName,"",WS_VISIBLE|WS_POPUP,0,0,640,480,0,0,0,0);
  CHECK(observer);seam_display_messages=0;
  UINT requests=sent_count(DESK_V3_LEASE);
  uint8_t dm[156];HWND carrier=0;
  static const DWORD widths[]={1024,800,640},heights[]={768,600,480};
  for(UINT i=0;i<3;i++){
    q3_devmode(dm,148,0x40000|0x80000|0x100000,widths[i],heights[i],16);
    UINT before=sent_count(DESK_V3_LEASE),messages=seam_display_messages;
    CHECK(!ChangeDisplaySettingsA(dm,2));
    CHECK(sent_count(DESK_V3_LEASE)==before && seam_display_messages==messages);
    CHECK(!ChangeDisplaySettingsA(dm,4));
    if(!i)carrier=GetForegroundWindow();
    CHECK(carrier && GetForegroundWindow()==carrier && u32_window(carrier)->lease.active);
    CHECK(seam_display_messages==i+1 && seam_display_bpp==16 && seam_display_size==(heights[i]<<16|widths[i]));
  }
  UINT before=sent_count(DESK_V3_LEASE);
  for(DWORD i=0;i<24;i++) {uint8_t mode[156]={0};w32_put16(mode+36,148);(void)EnumDisplaySettingsA(0,i,mode);}
  CHECK(sent_count(DESK_V3_LEASE)==before);
  CHECK(!ChangeDisplaySettingsA(0,2) && sent_count(DESK_V3_LEASE)==before && seam_display_messages==3);
  /* Another GUI thread of the same process can replace and restore CDS.
   * Its private carrier is activated before the old helper is retired. */
  ui_kernel_switch(1);
  q3_devmode(dm,148,0x40000|0x80000|0x100000,800,600,16);
  CHECK(!ChangeDisplaySettingsA(dm,2) && !ChangeDisplaySettingsA(dm,4));
  CHECK(!u32_window(carrier));carrier=GetForegroundWindow();CHECK(carrier);
  MSG notify;
  ui_kernel_switch(0);(void)PeekMessageA(&notify,0,0x7e,0x7e,0);CHECK(seam_display_messages==4);
  q3_devmode(dm,148,0x40000|0x80000|0x100000,640,480,16);
  CHECK(!ChangeDisplaySettingsA(dm,4) && !u32_window(carrier));
  carrier=GetForegroundWindow();CHECK(carrier && seam_display_messages==5);
  ui_kernel_switch(1);CHECK(!ChangeDisplaySettingsA(0,0) && !u32_window(carrier));
  ui_kernel_switch(0);(void)PeekMessageA(&notify,0,0x7e,0x7e,0);
  CHECK(seam_display_messages==6 && seam_display_bpp==32 && seam_display_size==(600u<<16|800u));
  CHECK(sent_count(DESK_V3_LEASE)>requests);
  CHECK(DestroyWindow(observer));host_modules=saved;modeseam_inventory=0;desk_reply_hook=saved_hook;
  puts("PASS fx-modeseam USER: 1024/800/640 retain one carrier, TEST/enumeration issue no lease, WM_DISPLAYCHANGE carries each mode/registry restore, process ownership across GUI threads");
}
