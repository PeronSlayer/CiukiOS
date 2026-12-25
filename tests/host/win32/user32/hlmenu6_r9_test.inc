/* Exact backing-store accounting, independently observing bytes and publication.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static UINT hm6_r9_cases,hm6_r9_half,hm6_r9_black,hm6_r9_checks;
extern DWORD host_gdi_accounting_font(void) __attribute__((weak));
static void hm6_r9_observe(HWND root,DWORD complete) {
  DWORD seen=hm6_r5_shared(root);hm6_r9_checks++;
  hm6_r9_half+=seen!=complete;hm6_r9_black+=!seen;
  CHECK(!hm6_r9_half && !hm6_r9_black);
}
static BOOL hm6_r9_draw(HDC dc,const char *path,BOOL failure) {
  DWORD h=U32_PTR(dc);
  DWORD(W32API *stock)(int)=host_gdi_proc("GetStockObject");
  DWORD(W32API *select)(DWORD,DWORD)=host_gdi_proc("SelectObject");
  BOOL(W32API *pat)(DWORD,int,int,int,int,DWORD)=host_gdi_proc("PatBlt");
  CHECK(stock && select && pat);
  if(!strcmp(path,"null")) {
    DWORD old=select(h,stock(5));CHECK(old);
    BOOL result=pat(h,0,0,20,20,0xf00021);CHECK(select(h,old));return result;
  }
  if(!strcmp(path,"line")) {
    BOOL(W32API *move)(DWORD,int,int,POINT *)=host_gdi_proc("MoveToEx");
    BOOL(W32API *line)(DWORD,int,int)=host_gdi_proc("LineTo");
    CHECK(move && line && move(h,0,0,0));return line(h,20,20);
  }
  if(!strcmp(path,"text")) {
    BOOL(W32API *text)(DWORD,int,int,UINT,const RECT *,const char *,UINT,const int *)=host_gdi_proc("ExtTextOutA");
    RECT outside={30,30,40,40};CHECK(text);
    DWORD font=host_gdi_accounting_font();CHECK(font);DWORD old=select(h,font);CHECK(old);
    BOOL result=text(h,0,0,4 /* ETO_CLIPPED */,&outside,"X",1,0);
    CHECK(select(h,old) && gm_delete(font));return result;
  }
  if(!strcmp(path,"colors")) {
    BOOL(W32API *colors)(DWORD)=host_gdi_proc("UpdateColors");CHECK(colors);return colors(h);
  }
  if(!strcmp(path,"fill") || !strcmp(path,"same")) {
    DWORD b=gm_brush(!strcmp(path,"same") ? 0x0000ff : 0x00ff00);CHECK(b);
    DWORD old=select(h,b);CHECK(old);
    if(failure) {resident_model_fail_operation=CIUKI_PRESENT2D_FILL;resident_model_fail_nth=2;}
    BOOL result=pat(h,0,0,20,20,0xf00021);CHECK(select(h,old) && gm_delete(b));return result;
  }
  CHECK(!strcmp(path,"copy"));
  BOOL(W32API *blt)(DWORD,int,int,int,int,DWORD,int,int,DWORD)=host_gdi_proc("BitBlt");
  DWORD(W32API *create)(DWORD,const void *,UINT,void **,HANDLE,DWORD)=host_gdi_proc("CreateDIBSection");
  DWORD(W32API *compatible)(DWORD)=host_gdi_proc("CreateCompatibleDC");
  BOOL(W32API *delete_dc)(DWORD)=host_gdi_proc("DeleteDC");
  struct {DWORD size;LONG width,height;uint16_t planes,bpp;DWORD compression,bytes;
      LONG xppm,yppm;DWORD used,important,masks[3];} info={40,20,-20,1,16,3,0,0,0,0,0,{0xf800,0x7e0,0x1f}};
  uint16_t *bits=0;DWORD memory=compatible(0),bitmap=create(memory,&info,0,(void **)&bits,0,0);
  CHECK(blt && bitmap && memory && bits);for(UINT i=0;i<400;i++)bits[i]=0x7e0;
  DWORD old=select(memory,bitmap);CHECK(old);
  if(failure) {resident_model_fail_operation=CIUKI_PRESENT2D_WRITE;resident_model_fail_nth=2;}
  BOOL result=blt(h,0,0,20,20,memory,0,0,0xcc0020);
  CHECK(select(memory,old) && delete_dc(memory) && gm_delete(bitmap));return result;
}
/* The native raster partial-failure contract also serves DirectDraw and
 * external resident adapters. USER windows now stage in RAM, so this test
 * explicitly attaches that independent native transport to the backing;
 * the normal window seam is tested separately by Round 12. */
struct hm6_fault_dib {uint8_t *bits;DWORD width,height,pitch,size,bpp,top_down;};
static DWORD hm6_fault_id;
static int W32API hm6_fault_native(void *opaque,unsigned op,const RECT *r,const void *input,const POINT *p,DWORD colour) {
  (void)opaque;
  if (op==~0u) return 0;
  const struct hm6_fault_dib *s=input;RECT all;
  BOOL seed=!op;
  if (seed) {CHECK(s);all=(RECT){0,0,(LONG)s->width,(LONG)s->height};r=&all;op=CIUKI_PRESENT2D_WRITE;}
  struct ciuki_present2d q={.operation=op,.id=hm6_fault_id,.x=r->left,.y=r->top,
      .width=(DWORD)(r->right-r->left),.height=(DWORD)(r->bottom-r->top),.colour=colour};
  if (op==CIUKI_PRESENT2D_WRITE || op==CIUKI_PRESENT2D_READ) {
    CHECK(s);POINT at=p ? *p : (POINT){r->left,r->top};q.pitch=s->pitch;
    q.address=U32_PTR(s->bits+at.y*s->pitch+at.x*(s->bpp/8));
  } else if (op==CIUKI_PRESENT2D_COPY) return 0;
  DWORD error=resident_model_call(&q);
  return error ? -(int)error : seed ? 2 : 1;
}
static void hm6_r9_schedule(const char *path,BOOL primary,BOOL handoff,BOOL failure,DWORD age) {
  BOOL noop=!strcmp(path,"null") || !strcmp(path,"line") || !strcmp(path,"text") || !strcmp(path,"colors");
  HWND root=gm_window(WS_POPUP|WS_VISIBLE,0,0,primary ? 640 : 96,primary ? 480 : 80,0,0x203040);CHECK(root);
  gm_settle();ui_kernel_switch(1);CHECK(u32_thread());ui_kernel_switch(0);hm6_r6_activate(1);
  InvalidateRect(root,0,0);gm_settle();
  DWORD complete=hm6_r5_shared(root);CHECK(complete);
  if (failure) {
    hm6_fault_id=0;
    for (UINT i=1;i<32;i++) if (resident_model_surfaces[i].width==96 && resident_model_surfaces[i].height==80)
      hm6_fault_id=resident_model_surfaces[i].id;
    CHECK(hm6_fault_id && u32_gdi_resident_surface(u32_display_target(u32_window(root)),hm6_fault_native,0));
  }
  InvalidateRect(root,0,0);PAINTSTRUCT ps={0};HDC dc=BeginPaint(root,&ps);CHECK(dc);
  gm_fill(dc,(RECT){0,0,20,20},0xff0000);u32_flush_now();hm6_r9_observe(root,complete);
  /* No-write cases run before/after handoff; partial native failures are
   * drawn while native, then cross the handoff if requested. */
  if(handoff && !failure) {CHECK(!ChangeDisplaySettingsA(0,0));hm6_r9_observe(root,complete);}
  u32_flush_hold++;
  hm6_sequence_clock+=age;ui_kernel_pause(age);
  CHECK(u32_paint_tree_ready(u32_window(root),u32_ticks())==(age>=200));
  DWORD(W32API *rect)(int,int,int,int)=host_gdi_proc("CreateRectRgn");
  int(W32API *combine)(DWORD,DWORD,DWORD,int)=host_gdi_proc("CombineRgn");
  int(W32API *clip)(DWORD,DWORD)=host_gdi_proc("SelectClipRgn");CHECK(rect && combine && clip);
  DWORD region=rect(2,2,6,6),other=rect(10,2,14,6);CHECK(region && other);
  if(!strcmp(path,"line"))CHECK(combine(region,other,other,5 /* RGN_COPY */));
  else CHECK(combine(region,region,other,2 /* RGN_OR */));
  CHECK(clip(U32_PTR(dc),region));CHECK(gm_delete(region) && gm_delete(other));
  const struct u32_surface *target=u32_display_target(u32_window(root));
  size_t bytes=(size_t)target->pitch*target->height;void *before=malloc(bytes);CHECK(before);memcpy(before,target->pixels,bytes);
  printf("TRACE fx-hlmenu6 r9 path=%s native=%u handoff=%u failure=%u age=%u\n",path,resident_model_enabled,handoff,failure,age);fflush(stdout);
  CHECK(hm6_r9_draw(dc,path,failure)==!failure);
  if(failure)CHECK(!resident_model_fail_nth);
  if(noop || !strcmp(path,"same"))CHECK(!memcmp(before,target->pixels,bytes));
  else CHECK(memcmp(before,target->pixels,bytes));
  free(before);
  BOOL ready=u32_paint_tree_ready(u32_window(root),u32_ticks());
  CHECK(ready==(noop && age>=200));
  /* Repeated damage-only notifications cannot hold a stopped paint. */
  if(noop && age>=200)for(UINT i=0;i<3;i++) {
    hm6_sequence_clock+=201;ui_kernel_pause(201);CHECK(hm6_r9_draw(dc,path,0));
    CHECK(u32_paint_tree_ready(u32_window(root),u32_ticks()));
  }
  u32_flush_hold--;u32_flush_now();
  if(!noop || age<200)hm6_r9_observe(root,complete);
  if(failure && handoff) {CHECK(!ChangeDisplaySettingsA(0,0));hm6_r9_observe(root,complete);}
  if(!noop) {
    hm6_sequence_clock+=199;ui_kernel_pause(199);u32_flush_now();hm6_r9_observe(root,complete);
    hm6_sequence_clock++;ui_kernel_pause(1);CHECK(u32_paint_tree_ready(u32_window(root),u32_ticks()));
  }
  CHECK(EndPaint(root,&ps));CHECK(DestroyWindow(root));discard();outgoing_count=0;hm6_r9_cases++;
}
static void hm6_round9(const char *only) {
  BOOL primary=strstr(only,"primary")!=0;
  gm_scanout_pitch=640*2;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;
  resident_model_enabled=primary || strstr(only,"native");resident_model_reset();resident_model_bpp=16;
  resident_model_refuse_offscreen=primary;
  extern int modeseam_inventory;modeseam_inventory=1;
  void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;desk_reply_hook=seam_display_hook;
  DWORD (*saved_ticks)(void)=u32_backend.ticks;hm6_sequence_clock=u32_ticks();u32_backend.ticks=hm6_sequence_ticks;
  if(strstr(only,"partial")) {
    CHECK(resident_model_enabled && !primary);
    hm6_r9_schedule(strstr(only,"copy") ? "copy" : "fill",0,strstr(only,"handoff")!=0,1,201);
  } else {
    const char *paths[]={"null","line","text","colors","fill","copy","same"};
    for(UINT p=0;p<sizeof(paths)/sizeof(*paths);p++) {
      if(!strstr(only,"generated") && strncmp(only,paths[p],strlen(paths[p])))continue;
      if(!strcmp(paths[p],"text") && !host_gdi_accounting_font) {
        printf("SKIP fx-hlmenu6 r9 text %s: harness has no deterministic glyph provider\n",only);continue;
      }
      if(strstr(only,"generated")) {
        for(UINT handoff=0;handoff<2;handoff++)for(UINT age=199;age<=201;age++)
          hm6_r9_schedule(paths[p],primary,handoff,0,age);
      } else hm6_r9_schedule(paths[p],primary,strstr(only,"handoff")!=0,0,201);
    }
  }
  printf("PASS fx-hlmenu6 r9 %s cases=%u desktop_checks=%u half=%u black=%u stopped_bound_ms=200\n",
      only,hm6_r9_cases,hm6_r9_checks,hm6_r9_half,hm6_r9_black);
  u32_backend.ticks=saved_ticks;desk_reply_hook=saved_hook;resident_model_enabled=0;resident_model_reset();
}
