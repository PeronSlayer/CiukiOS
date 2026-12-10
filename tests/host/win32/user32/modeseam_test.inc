/* Real CDS calls and USER messages for boot 162's requested tuples. */
static UINT seam_display_messages;
int modeseam_inventory;
DWORD modeseam_registry[3];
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
/* fx-modeseam round 2 (review M3): Alt+Tab, Ctrl+Alt+Del or the kernel
 * watchdog revoked the CDS tuple while the program kept its mode; its next
 * CDS of the same mode (from WM_ACTIVATE, as Quake III does) gets a fresh
 * lease and succeeds, as before fx-modeseam. */
static void test_modeseam_revoked_cds(void)
{
  BOOL saved=host_modules;host_modules=1;modeseam_inventory=1;
  void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;
  desk_reply_hook=seam_display_hook;
  uint8_t dm[156];
  q3_devmode(dm,148,0x40000|0x80000|0x100000,800,600,16);
  CHECK(!ChangeDisplaySettingsA(dm,4));
  HWND carrier=GetForegroundWindow();
  struct u32_window *w=u32_window(carrier);
  CHECK(w && w->lease.active);
  DWORD token=w->lease.token;
  lease_event(w->wire,w->generation,3,800,600,16);   /* the desktop's revoke */
  MSG msg;(void)PeekMessageA(&msg,0,0,0,0);
  w=u32_window(carrier);
  CHECK(w && !w->lease.active);
  UINT before=sent_count(DESK_V3_LEASE);
  LONG again=ChangeDisplaySettingsA(dm,4);
  carrier=GetForegroundWindow();w=u32_window(carrier);
  printf("TRACE fx-modeseam USER M3: CDS after revoke result=%d active=%d requests=%u\n",
         (int)again,w ? (int)w->lease.active : -1,sent_count(DESK_V3_LEASE)-before);
  CHECK(again==0 && w && w->lease.active && w->lease.token!=token && sent_count(DESK_V3_LEASE)>before);
  DWORD mode[3]={0};
  CHECK(w32_user_display_mode(mode) && mode[0]==800 && mode[1]==600 && mode[2]==16);
  CHECK(!ChangeDisplaySettingsA(0,0) && !w32_user_display_mode(0));
  host_modules=saved;modeseam_inventory=0;desk_reply_hook=saved_hook;
  puts("PASS fx-modeseam USER M3: same-mode CDS after a revoke takes a fresh lease and succeeds");
}
/* fx-modeseam round 2 (review H2): the driver or the desktop refuses the
 * next mode. ChangeDisplaySettings returns DISP_CHANGE_FAILED and the
 * program keeps its current mode (Microsoft Learn, ChangeDisplaySettingsEx);
 * USER takes that mode back in place before the desktop's grace expires. */
static void test_modeseam_refused_cds(void)
{
  BOOL saved=host_modules;host_modules=1;modeseam_inventory=1;
  void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;
  desk_reply_hook=seam_display_hook;
  uint8_t dm[156];
  q3_devmode(dm,148,0x40000|0x80000|0x100000,800,600,16);
  CHECK(!ChangeDisplaySettingsA(dm,4));
  HWND carrier=GetForegroundWindow();
  CHECK(u32_window(carrier) && u32_window(carrier)->lease.active);
  q3_devmode(dm,148,0x40000|0x80000|0x100000,640,480,16);
  lease_refuse_w=640;
  LONG refused=ChangeDisplaySettingsA(dm,4);
  lease_refuse_w=0;
  struct u32_window *w=u32_window(carrier);
  DWORD mode[3]={0};
  BOOL kept=w32_user_display_mode(mode);
  printf("TRACE fx-modeseam USER H2: refused CDS result=%d carrier=%d active=%d mode=%ux%ux%u\n",(int)refused,
         w!=0,w ? (int)w->lease.active : -1,mode[0],mode[1],mode[2]);
  CHECK(refused==-1 /* DISP_CHANGE_FAILED */ && w && GetForegroundWindow()==carrier);
  CHECK(w->lease.active && w->lease_w==800 && w->lease_h==600 && w->lease_bpp==16);
  CHECK(kept && mode[0]==800 && mode[1]==600 && mode[2]==16);
  /* The kept mode is the program's: the next change and CDS(NULL) work. */
  CHECK(!ChangeDisplaySettingsA(dm,4) && u32_window(carrier) && u32_window(carrier)->lease.active);
  CHECK(w32_user_display_mode(mode) && mode[0]==640 && mode[1]==480);
  CHECK(!ChangeDisplaySettingsA(0,0) && !w32_user_display_mode(0));
  host_modules=saved;modeseam_inventory=0;desk_reply_hook=saved_hook;
  puts("PASS fx-modeseam USER H2: refused CDS returns DISP_CHANGE_FAILED, the 800x600 mode stays on the same carrier");
}

static void test_modeseam_registry(void)
{
  BOOL saved=host_modules;host_modules=1;modeseam_inventory=1;
  void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;
  desk_reply_hook=seam_display_hook;
  WNDCLASSA wc={0};wc.lpfnWndProc=seam_display_proc;wc.lpszClassName="modeseam registry observer";
  CHECK(RegisterClassA(&wc));
  HWND observer=CreateWindowExA(0,wc.lpszClassName,"",WS_VISIBLE|WS_POPUP,0,0,640,480,0,0,0,0);
  CHECK(observer);
  uint8_t dm[156],mode[156]={0};w32_put16(mode+36,148);
  modeseam_registry[0]=800;modeseam_registry[1]=600;modeseam_registry[2]=32;
  q3_devmode(dm,148,0x40000|0x80000|0x100000,640,480,16);
  CHECK(!ChangeDisplaySettingsA(dm,4));
  display_override[0]=640;display_override[1]=480;display_override[2]=16;
  CHECK(EnumDisplaySettingsA(0,0xfffffffeu,mode));
  CHECK(w32_u32(mode+108)==800 && w32_u32(mode+112)==600 && w32_u32(mode+104)==32);
  CHECK(!ChangeDisplaySettingsA(0,0));
  /* Another process's Display Properties changes the authoritative desktop. */
  modeseam_registry[0]=1024;modeseam_registry[1]=768;modeseam_registry[2]=32;
  display_override[0]=1024;display_override[1]=768;display_override[2]=32;
  CHECK(EnumDisplaySettingsA(0,0xfffffffeu,mode));
  CHECK(w32_u32(mode+108)==1024 && w32_u32(mode+112)==768);
  CHECK(!ChangeDisplaySettingsA(dm,4));
  display_override[0]=640;display_override[1]=480;display_override[2]=16;
  CHECK(!ChangeDisplaySettingsA(0,0));
  CHECK(seam_display_bpp==32 && seam_display_size==(768u<<16|1024u));
  w32_fill(display_override,0,sizeof(display_override));w32_fill(modeseam_registry,0,sizeof(modeseam_registry));
  CHECK(DestroyWindow(observer));host_modules=saved;modeseam_inventory=0;desk_reply_hook=saved_hook;
  puts("PASS fx-modeseam USER registry: full-screen enumeration and restore follow current desktop settings");
}

#ifdef MODESEAM_CHAIN
static void test_modeseam_chain(void)
{
  host_modules=1;modeseam_inventory=1;desk_reply_hook=seam_display_hook;
  modeseam_chain_init();seam_chain_active=1;
  uint8_t dm[156];
  q3_devmode(dm,148,0x40000|0x80000|0x100000,1024,768,16);
  CHECK(!ChangeDisplaySettingsA(dm,4));
  HWND carrier=GetForegroundWindow();CHECK(carrier && u32_window(carrier)->lease.active);
  DWORD old_generation=u32_window(carrier)->lease.generation;
  const char *fault=getenv("CIUKI_CHAIN_CASE");CHECK(fault);
  modeseam_chain_fault((unsigned)atoi(fault));
  q3_devmode(dm,148,0x40000|0x80000|0x100000,640,480,16);
  CHECK(ChangeDisplaySettingsA(dm,4)==-1);
  struct u32_window *w=u32_window(carrier);DWORD mode[3]={0};
  CHECK(w && w->lease.active && w->lease.generation!=old_generation);
  CHECK(w->lease_w==1024 && w->lease_h==768 && w->lease_bpp==16);
  CHECK(w32_user_display_mode(mode) && mode[0]==1024 && mode[1]==768 && mode[2]==16);
  modeseam_chain_fault(0);
  CHECK(!ChangeDisplaySettingsA(dm,4));
  CHECK(!ChangeDisplaySettingsA(0,0));
  modeseam_chain_finish();seam_chain_active=0;
  puts("PASS fx-modeseam chain: production USER/desktop/kernel failed replacement returns failure, retains application mode and live generation, next mode and exit succeed");
}
#endif
