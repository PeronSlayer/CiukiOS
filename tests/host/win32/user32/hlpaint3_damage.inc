/* Exercise the lease presenter at the boundary between the paint walk
 * and scanout. No application data. The renderer replaces only the front. */
static HWND hp_front(DWORD bpp,struct dd_lease *l) {
  WNDCLASSA wc={.lpfnWndProc=gm_proc,.lpszClassName="gamemenus page"};
  CHECK(RegisterClassA(&wc));
  HWND base=gm_window(WS_VISIBLE|WS_POPUP,0,0,640,480,0,0x0000ff);
  CHECK(!w32_user_display_lease(U32_PTR(base),640,480,bpp,l) && l->bpp==bpp);
  gm_scanout_pitch=l->pitch;gm_scanout_bpp=bpp;gm_scanout_w=640;gm_scanout_h=480;
  gm_settle();
  return base;
}
static void hp_saturated(BOOL split) {
  struct dd_lease l;
  HWND base=hp_front(32,&l),row[65];
  UINT n=split ? 64 : 65;
  /* The first slot has room for an interior occluder. Slots 64 and
   * 65 have a gap over the unchanged blue background. */
  row[0]=gm_window(WS_VISIBLE|WS_POPUP,8,8,40,40,0,0x00ff00);
  for (UINT i=1;i<n;i++)
    row[i]=gm_window(WS_VISIBLE|WS_POPUP,64+(i-1)%16*32,80+(i-1)/16*32,12,12,0,0x00ff00);
  gm_settle(); /* drain the row's WM_PAINTs on its own GUI thread */
  ui_kernel_switch(1);
  HWND top=gm_window(WS_VISIBLE|WS_POPUP,split ? 20 : 320,20,12,12,0,0xff0000);
  gm_settle();
  CHECK(InvalidateRect(top,0,0));
  PAINTSTRUCT ps;
  HDC dc=BeginPaint(top,&ps);CHECK(dc);
  gm_fill(dc,(RECT){0,0,12,12},0xff00ff);
  u32_flush_now();
  CHECK(!u32_paint_tree_ready(u32_window(top),hm9_clock));
  ui_kernel_switch(0);
  w32_user_display_presented(l.token,l.generation);
  memset(gm_scanout,0x77,(size_t)l.pitch*l.height);
  /* A later surface in the same paint walk becomes drawn after the
   * first update was queued. Clip that first update at presentation. */
  struct u32_window *cover=u32_window(top);
  RECT covered=cover->drawn;
  if (split) cover->drawn=(RECT){0};
  for (UINT i=0;i<n;i++) {
    struct u32_window *w=u32_window(row[i]);
    CHECK(w && !IsRectEmpty(&w->drawn));
    u32_display_gdi_damage(w,w->drawn);
  }
  if (split) u32_display_drawn(cover,covered);
  for (UINT pass=0;pass<4;pass++) {
    u32_display_gdi_present();
    if (pass<3) {
      hm9_clock+=100;
      ui_kernel_switch(1);
      gm_fill(dc,(RECT){0,0,12,12},pass%2 ? 0xff00ff : 0xffff00);
      ui_kernel_switch(0);
    }
    CHECK(!u32_paint_tree_ready(cover,hm9_clock));
    if (split) {
      CHECK(gm_scan(38,25)==0x00ff00);
      CHECK(gm_scan(25,25)==0x777777);
      CHECK(gm_scan(516,180)==0x00ff00);
      CHECK(gm_scan(10,25)==0x00ff00 && gm_scan(25,10)==0x00ff00 && gm_scan(25,40)==0x00ff00);
    } else {
      CHECK(gm_scan(532,180)==0x777777);
      CHECK(gm_scan(516,180)==0x00ff00 && gm_scan(548,180)==0x00ff00);
    }
    for (UINT i=1;i<n;i++) CHECK(gm_scan(68+(i-1)%16*32,84+(i-1)/16*32)==0x00ff00);
  }
  ui_kernel_switch(1);
  CHECK(EndPaint(top,&ps));
  ui_kernel_switch(0);
  w32_user_display_release(U32_PTR(base));
  ui_kernel_switch(1);CHECK(DestroyWindow(top));ui_kernel_switch(0);
  while (n) CHECK(DestroyWindow(row[--n]));
  CHECK(DestroyWindow(base));
  printf("PASS damage saturation slots=%u first-pass progress and renderer gap\n",split ? 64 : 65);
}

/* Independent per-pixel model. The real USER lease accepts RGB565 and
 * XRGB8888. Replay the exact admitted FRAMEs in indexed RGB332 and packed
 * BGR24 as well, without enabling unsupported lease modes. */
enum { HP_W=64, HP_H=48, HP_TREES=6 };
static DWORD hp_rng,hp_depth,hp_next[HP_H][HP_W];
static uint8_t hp_screen[HP_H][HP_W*4];
static DWORD hp_rand(UINT bound) {
  hp_rng^=hp_rng<<13;hp_rng^=hp_rng>>17;hp_rng^=hp_rng<<5;
  return hp_rng%bound;
}
static DWORD hp_pack(DWORD rgb) {
  if (hp_depth==8) return ((rgb>>16)&0xe0)|((rgb>>11)&0x1c)|((rgb>>6)&3);
  return hl_pack(hp_depth,rgb);
}
static void hp_frame(void) {
  UINT x=frame_first&0xffff,y=frame_first>>16,w=frame_count&0xffff,h=frame_count>>16;
  CHECK(w && h && x+w<=HP_W && y+h<=HP_H);
  for (UINT j=y;j<y+h;j++) for (UINT i=x;i<x+w;i++) {
    DWORD value=gm_scan(i,j);
    /* Check every transfer, including transient overwrites repaired
     * later in the same flush. */
    CHECK(value==hl_pack(gm_scanout_bpp,hp_next[j][i]));
    if (hp_depth==8) value=hp_pack(value);
    memcpy(hp_screen[j]+i*(hp_depth/8),&value,hp_depth/8);
  }
}
static void hp_property(DWORD depth,DWORD seed) {
  struct dd_lease l;
  HWND base=hp_front(depth==16 ? 16 : 32,&l);
  struct u32_window *tree[HP_TREES];
  RECT original[HP_TREES];
  static const DWORD colours[]={0xff0000,0x00ff00,0x0000ff,0xffff00,0xff00ff,0x00ffff};
  for (UINT i=0;i<HP_TREES;i++) {
    HWND h=gm_window(WS_VISIBLE|WS_POPUP,32*i,0,24,16,0,colours[i]);
    tree[i]=u32_window(h);
    original[i]=tree[i]->rect;
  }
  gm_settle();
  for (UINT i=0;i<HP_TREES;i++) {
    CHECK(!tree[i]->paint_first_show && !tree[i]->update.n);
    CHECK(EqualRect(&tree[i]->drawn,&(RECT){0,0,24,16}));
  }
  hp_depth=depth;hp_rng=seed;
  UINT transfers=gm_scanout_frames;
  for (UINT trial=0;trial<1024;trial++) {
    DWORD start=hm9_clock+300;
    hm9_clock=start;
    w32_user_display_presented(l.token,l.generation);
    int owner[HP_H][HP_W];
    DWORD ink[HP_H][HP_W]={0};
    UINT due[HP_TREES];
    UINT renderer=hp_rand(HP_TREES);
    memset(owner,0xff,sizeof(owner));
    for (UINT y=0;y<HP_H;y++) {
      memset(gm_scanout+y*l.pitch,0x77,HP_W*(l.bpp/8));
      for (UINT x=0;x<HP_W;x++) {
        DWORD front=hp_pack(depth==16 ? 0x70ecb8 : 0x777777);
        memcpy(hp_screen[y]+x*(depth/8),&front,depth/8);
      }
    }
    /* Queue bottom to top. Higher surfaces gain coverage later in the
     * walk, so the presenter must resolve current visibility itself. */
    for (UINT i=0;i<HP_TREES;i++) {
      tree[i]->drawn=(RECT){0};
      lease_fill(tree[i],(RECT){0,0,24,16},colours[i]);
      tree[i]->damage.n=0; /* queue the generated rectangles directly below */
    }
    for (UINT i=0;i<HP_TREES;i++) {
      struct u32_window *w=tree[i];
      LONG left=hp_rand(HP_W-23),top=hp_rand(HP_H-15);
      w->rect=(RECT){left,top,left+24,top+16};
      CHECK(!i || tree[i-1]->z<w->z);
      w->pixel_format=0;
      u32_display_drawn(w,(RECT){0,0,24,16});
      due[i]=hp_rand(5)*50;
      w->paint_batch_depth=due[i]!=0;
      w->paint_batch_at=start+due[i]-200;
      for (LONG y=top;y<top+16;y++) for (LONG x=left;x<left+24;x++) {
        owner[y][x]=(int)i;
        ink[y][x]=0;
      }
      if (i==renderer) {w->pixel_format=1;continue;}
      UINT count=trial%8==0 ? 13 : 1+hp_rand(4);
      for (UINT k=0;k<count;k++) {
        LONG x=hp_rand(23),y=hp_rand(15);
        RECT r={x,y,x+1+(LONG)hp_rand(24-x),y+1+(LONG)hp_rand(16-y)};
        if (count==13) r=(RECT){(LONG)(k%7*3),(LONG)(k/7*4),(LONG)(k%7*3+1),(LONG)(k/7*4+2)};
        u32_display_gdi_damage(w,r);
        for (LONG v=r.top;v<r.bottom;v++) for (LONG u=r.left;u<r.right;u++) ink[top+v][left+u]=colours[i];
      }
    }
    gm_frame_hook=hp_frame;
    for (UINT ms=0;ms<=200;ms+=50) {
      hm9_clock=start+ms;
      if (ms==100) {
        /* A second paint can replace a pending pixel or one already
         * on screen. A lower tree may only become ready later. */
        UINT i=(renderer+1+hp_rand(HP_TREES-1))%HP_TREES;
        struct u32_window *w=tree[i];
        LONG left=hp_rand(17),top=hp_rand(11);
        RECT patch={left,top,left+8,top+6};
        lease_fill(w,patch,0xffffff);
        w->damage.n=0;
        u32_display_gdi_damage(w,patch);
        OffsetRect(&patch,w->rect.left,w->rect.top);
        for (LONG y=patch.top;y<patch.bottom;y++) for (LONG x=patch.left;x<patch.right;x++)
          if (owner[y][x]==(int)i) ink[y][x]=0xffffff;
      }
      for (UINT y=0;y<HP_H;y++) for (UINT x=0;x<HP_W;x++) {
        int i=owner[y][x];
        hp_next[y][x]=i>=0 && ink[y][x] && due[i]<=ms ? ink[y][x] :
            (depth==16 ? 0x70ecb8 : 0x777777);
      }
      u32_display_gdi_present();
      for (UINT y=0;y<HP_H;y++) for (UINT x=0;x<HP_W;x++) {
        DWORD seen=0;
        memcpy(&seen,hp_screen[y]+x*(depth/8),depth/8);
        if (seen!=hp_pack(hp_next[y][x])) {
          fprintf(stderr,"damage seed=%08x trial=%u ms=%u xy=%u,%u owner=%d got=%x expected=%x\n",
                  seed,trial,ms,x,y,owner[y][x],seen,hp_pack(hp_next[y][x]));
          CHECK(0);
        }
      }
    }
    gm_frame_hook=0;
    for (UINT i=0;i<HP_TREES;i++) {
      tree[i]->paint_batch_depth=0;
      tree[i]->pixel_format=0;
      tree[i]->rect=original[i];
    }
  }
  printf("PASS damage properties depth=%u seed=%08x configurations=1024 flushes=5120 frames=%u\n",
         depth,seed,gm_scanout_frames-transfers);
  w32_user_display_release(U32_PTR(base));
  for (UINT i=0;i<HP_TREES;i++) CHECK(DestroyWindow(tree[i]->handle));
  CHECK(DestroyWindow(base));
}
