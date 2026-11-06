/* fx-bc: production native driver properties through real USER and GDI. */
static BOOL printer_cancel;
static void printer_step(HWND dlg,UINT reason,UINT step) {
  (void)reason;
  if (printer_cancel) { PostMessageA(dlg,WM_COMMAND,2,0);return; }
  if (!step) {
    CHECK(SendDlgItemMessageA(dlg,101,CB_GETCOUNT,0,0)==2);
    CHECK(SendDlgItemMessageA(dlg,103,CB_GETCOUNT,0,0)==4);
    char name[80];snprintf(name,sizeof(name),"printer-properties-%ux%u",u32_screen_w,u32_screen_h);frame(name);
    SetDlgItemInt(dlg,102,0,0);PostMessageA(dlg,WM_COMMAND,1,0);
  } else if (step==1) {
    char error[96];CHECK(GetDlgItemTextA(dlg,104,error,sizeof(error)) && strstr(error,"1 to 99"));
    SendDlgItemMessageA(dlg,101,CB_SETCURSEL,1,0);SendDlgItemMessageA(dlg,103,CB_SETCURSEL,2,0);
    SetDlgItemInt(dlg,102,4,0);PostMessageA(dlg,WM_COMMAND,1,0);
  } else CHECK(!"printer dialog did not close");
}
static void test_printer_properties(void) {
  struct cp_config config={.magic=CP_CONFIG_MAGIC,.version=1};
  config.printers[0]=(struct cp_printer){.present=1,.driver=CP_POSTSCRIPT,.page={.width=612,.height=792,.copies=1}};
  strcpy(config.printers[0].name,"PostScript");strcpy(config.printers[0].port,"/WINDOWS/TEMP/test.prn");
  char file[1024];CHECK(host_path(CP_ROOT "/printers",file,sizeof(file),1));
  FILE *f=fopen(file,"wb");CHECK(f && fwrite(&config,sizeof(config),1,f)==1 && !fclose(f));
  LONG(W32API *properties)(void *,void *,char *,void *,void *,DWORD)=gdi_symbol("DocumentPropertiesA");CHECK(properties);
  for (unsigned display=0;display<2;display++) {
    u32_screen_w=display ? 800 : 640;u32_screen_h=display ? 600 : 480;
    HWND owner=owner_window("Print document",WS_CAPTION|0x80000u,400,260);
    uint8_t mode[156];CHECK(properties(owner,0,"PostScript",mode,0,2)==1);
    script(printer_step);printer_cancel=0;
    CHECK(properties(owner,0,"PostScript",mode,mode,14)==1);
    CHECK(w32_u16(mode+44)==2 && w32_u16(mode+46)==9 && w32_u16(mode+54)==4 &&
          w32_u16(mode+48)==2970 && w32_u16(mode+50)==2100 && IsWindowEnabled(owner));
    uint8_t before[156];memcpy(before,mode,sizeof(mode));
    script(printer_step);printer_cancel=1;
    CHECK(properties(owner,0,"PostScript",mode,mode,14)==2 && !memcmp(before,mode,sizeof(mode)) && IsWindowEnabled(owner));
    DestroyWindow(owner);drain(0);
  }
  script(NULL);puts("TRACE fx-bc printer Properties production USER/GDI frames at 640x480 and 800x600, validation, A4/landscape/copies, accept/cancel and owner re-enable");
}
