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

/* FRAME has copied the clip to scanout and still owns the USER shadow.
 * A repaint can now cover even the pixel that just reached the front. */
static struct u32_window *hp_writer;
static UINT hp_frames,hp_writes;
static POINT hp_accepted;
static void hp_present(void) {
  u32_lock();
  u32_display_gdi_present();
  u32_unlock(0);
}
static void hp_write(struct u32_window *w,RECT patch,DWORD rgb) {
  CHECK(u32_try_lock());
  lease_fill(w,patch,rgb);
  w->damage.n=0;
  u32_display_gdi_damage(w,patch);
  u32_unlock(0);
}
static void hp_paced_frame(void) {
  hm9_clock+=20;
  if (++hp_frames%5) return;
  hp_write(hp_writer,(RECT){94,1,95,2},++hp_writes%2 ? 0xff0000 : 0xffffff);
}
static void hp_replace_frame(void) {
  gm_frame_hook=0;
  hp_accepted=(POINT){frame_first&0xffff,frame_first>>16};
  CHECK(gm_scan(hp_accepted.x,hp_accepted.y)==0x00ff00);
  w32_put32(gm_scanout+hp_accepted.y*gm_scanout_pitch+hp_accepted.x*4,0xff00ff);
  w32_user_display_presented(frame_token,frame_generation);
}
static void hp_last_frame(void) {
  hp_replace_frame();
  /* A fresh GDI write beside the renderer pixel must be eligible on
   * the very next flush, even if the interrupted batch just emptied. */
  hp_write(hp_writer,(RECT){1,0,2,1},0xffffff);
}
static void hp_retirement(BOOL paced,BOOL mask) {
  struct dd_lease l;
  HWND base=hp_front(32,&l);
  HWND h=gm_window(WS_VISIBLE|WS_POPUP,8,8,96,24,0,0x00ff00),bar[10];
  for (UINT i=0;i<10;i++) bar[i]=gm_window(WS_VISIBLE|WS_POPUP,14+8*i,8,2,16,0,0xff0000);
  gm_settle();
  hp_writer=u32_window(h);
  w32_user_display_presented(l.token,l.generation);
  memset(gm_scanout,0x77,(size_t)l.pitch*l.height);
  /* The occluders become drawn after the lower window queues a single
   * rectangle. The mask case also overflows its eight exact slots. */
  for (UINT i=0;i<10;i++) u32_window(bar[i])->drawn=(RECT){0};
  if (mask) for (LONG x=0;x<27;x+=3) u32_display_gdi_damage(hp_writer,(RECT){x,20,x+1,21});
  /* A second, overlapping rectangle must also lose the accepted clip. */
  if (!paced) u32_display_gdi_damage(hp_writer,(RECT){80,0,96,18});
  u32_display_gdi_damage(hp_writer,(RECT){0,0,96,16});
  for (UINT i=0;i<10;i++) u32_display_drawn(u32_window(bar[i]),(RECT){0,0,2,16});
  hp_writer->paint_first_show=1;
  hp_writer->paint_first_show_at=hm9_clock-200;
  hp_frames=hp_writes=0;
  UINT start=gm_scanout_frames;
  gm_frame_hook=paced ? hp_paced_frame : hp_replace_frame;
  hp_present();
  if (!paced) {
    /* Refuse the next fragment on the new front. A retry still owes
     * that fragment, and must leave the accepted pixel alone. */
    DWORD refused=frames_refused;
    frame_inject_error=16;
    frame_inject_count=1;
    hp_present();
    CHECK(frames_refused==refused+1);
    hm9_clock+=20;
  }
  for (UINT i=0;i<3;i++) hp_present();
  /* Check the whole strip before allowing a single quiescent flush.
   * The clipped walk is free to start at either edge. */
  if (paced) CHECK(hp_writes>=2);
  else CHECK(gm_scan(hp_accepted.x,hp_accepted.y)==0xff00ff);
  for (LONG x=8;x<104;x++) {
    if (!paced && x==hp_accepted.x && hp_accepted.y==10) continue;
    BOOL hidden=x>=14 && x<88 && (x-14)%8<2;
    if (hidden) CHECK(gm_scan(x,10)==0x777777);
    else CHECK(gm_scan(x,10)==0x00ff00);
  }
  if (mask) for (LONG x=8;x<35;x++)
    CHECK(gm_scan(x,28)==((x-8)%3 ? 0x777777u : 0x00ff00u));
  gm_frame_hook=0;
  if (paced) {
    hp_present();
    CHECK(gm_scan(102,9)==(hp_writes%2 ? 0xff0000u : 0xffffffu));
  } else {
    hp_write(hp_writer,(RECT){0,0,2,1},0x00ff00);
    gm_frame_hook=hp_last_frame;
    hp_present();
    CHECK(!gm_frame_hook && gm_scan(8,8)==0xff00ff);
    hp_present();
    CHECK(gm_scan(8,8)==0xff00ff && gm_scan(9,8)==0xffffff);
  }
  UINT complete=gm_scanout_frames;
  hp_present();
  CHECK(gm_scanout_frames==complete);
  printf("PASS damage retirement paced=%d mask=%d frames=%u writes=%u\n",paced,mask,complete-start,hp_writes);
  w32_user_display_release(U32_PTR(base));
  for (UINT i=0;i<10;i++) CHECK(DestroyWindow(bar[i]));
  CHECK(DestroyWindow(h) && DestroyWindow(base));
}

/* Independent per-pixel model. The real USER lease accepts RGB565 and
 * XRGB8888. Replay the exact admitted FRAMEs in indexed RGB332 and packed
 * BGR24 as well, without enabling unsupported lease modes. */
enum { HP_W=64, HP_H=48, HP_TREES=6 };
static DWORD hp_rng,hp_depth,hp_next[HP_H][HP_W];
static uint8_t hp_screen[HP_H][HP_W*4];
static struct u32_window *hp_tree[HP_TREES];
static int hp_owner[HP_H][HP_W];
static DWORD hp_ink[HP_H][HP_W];
static BOOL hp_inject;
static UINT hp_injected;
static DWORD hp_before;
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
  if (hp_inject) {
    hp_inject=0;
    hp_injected++;
    int i=hp_owner[y][x];
    CHECK(i>=0 && i<HP_TREES);
    struct u32_window *owner=hp_tree[i];
    RECT patch={x,y,x+1,y+1};
    OffsetRect(&patch,-owner->rect.left,-owner->rect.top);
    hp_accepted=(POINT){x,y};
    hp_before=hp_next[y][x];
    hp_write(owner,patch,0x803080);
    hp_next[y][x]=hp_ink[y][x]=0x803080;
  }
}
static void hp_property(DWORD depth,DWORD seed) {
  struct dd_lease l;
  HWND base=hp_front(depth==16 ? 16 : 32,&l);
  struct u32_window **tree=hp_tree;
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
  hp_depth=depth;hp_rng=seed;hp_injected=0;
  UINT transfers=gm_scanout_frames,flushes=0;
  for (UINT trial=0;trial<1024;trial++) {
    DWORD start=hm9_clock+300;
    hm9_clock=start;
    w32_user_display_presented(l.token,l.generation);
    int (*owner)[HP_W]=hp_owner;
    DWORD (*ink)[HP_W]=hp_ink;
    UINT due[HP_TREES];
    UINT renderer=hp_rand(HP_TREES);
    memset(owner,0xff,sizeof(hp_owner));
    memset(ink,0,sizeof(hp_ink));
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
    hp_inject=1;
    for (UINT ms=0;ms<=200;ms+=50) {
      hm9_clock=start+ms;
      if (ms==100) {
        /* A second paint can replace a pending pixel or one already
         * on screen. A lower tree may only become ready later. */
        UINT i=(renderer+1+hp_rand(HP_TREES-1))%HP_TREES;
        struct u32_window *w=tree[i];
        LONG left=hp_rand(17),top=hp_rand(11);
        RECT patch={left,top,left+8,top+6};
        hp_write(w,patch,0xffffff);
        OffsetRect(&patch,w->rect.left,w->rect.top);
        for (LONG y=patch.top;y<patch.bottom;y++) for (LONG x=patch.left;x<patch.right;x++)
          if (owner[y][x]==(int)i) ink[y][x]=0xffffff;
      }
      for (UINT y=0;y<HP_H;y++) for (UINT x=0;x<HP_W;x++) {
        int i=owner[y][x];
        hp_next[y][x]=i>=0 && ink[y][x] && due[i]<=ms ? ink[y][x] :
            (depth==16 ? 0x70ecb8 : 0x777777);
      }
      BOOL follow;
      do {
        BOOL armed=hp_inject;
        hp_present();flushes++;
        /* Check the deadline for every original pixel on the first
         * flush. Only the pixel written during FRAME may need another. */
        follow=armed && !hp_inject;
        for (UINT y=0;y<HP_H;y++) for (UINT x=0;x<HP_W;x++) {
          DWORD seen=0;
          memcpy(&seen,hp_screen[y]+x*(depth/8),depth/8);
          if (seen==hp_pack(hp_next[y][x])) continue;
          if (follow && x==(UINT)hp_accepted.x && y==(UINT)hp_accepted.y && seen==hp_pack(hp_before))
            continue;
          fprintf(stderr,"damage seed=%08x trial=%u ms=%u xy=%u,%u owner=%d got=%x expected=%x\n",
                  seed,trial,ms,x,y,owner[y][x],seen,hp_pack(hp_next[y][x]));
          CHECK(0);
        }
      } while (follow);
    }
    gm_frame_hook=0;
    for (UINT i=0;i<HP_TREES;i++) {
      tree[i]->paint_batch_depth=0;
      tree[i]->pixel_format=0;
      tree[i]->rect=original[i];
    }
  }
  CHECK(hp_injected>=1000);
  printf("PASS damage properties depth=%u seed=%08x configurations=1024 flushes=%u frames=%u writes=%u\n",
         depth,seed,flushes,gm_scanout_frames-transfers,hp_injected);
  w32_user_display_release(U32_PTR(base));
  for (UINT i=0;i<HP_TREES;i++) CHECK(DestroyWindow(tree[i]->handle));
  CHECK(DestroyWindow(base));
}
