/* Independent resident VRAM vs staging oracle. fx-hlblack2: an engine fill or
 * copy is repeated in the staging image, and a readback covers only what
 * VRAM holds and RAM does not. */
enum { R_FILL=3, R_COPY=4, R_WRITE=5, R_READ=6 }; /* literal wire oracle */
extern BOOL W32API w32_gdi_resident_surface(const void *,
    int (W32API *)(void *,unsigned,const RECT *,const void *,const POINT *,DWORD),void *);
static unsigned resident_reads,resident_writes,resident_fills,resident_copies;
static int resident_fail,resident_read_refusal;
static int resident_stamp;
static unsigned resident_read_pixels; /* fx-hlblack2: the area READ moved, not only its count */
static RECT resident_read_rect;
static int resident_attach=1; /* 2: the owner seeded VRAM from the staging image (USER windows) */
static const uint8_t *resident_copy_staging,*resident_copy_vram; /* a second resident surface as COPY source */
static int W32API resident_model(void *opaque,unsigned op,const RECT *r,const void *input,const POINT *p,DWORD value) {
  if (!op) return resident_attach;
  if (op==~0u) return resident_stamp;
  const struct w32_dib *src=input;
  struct w32_dib *vram=opaque;
  if (op==R_READ && resident_read_refusal) { int e=resident_read_refusal;resident_read_refusal=0;return e; }
  if (resident_fail) return resident_fail;
  if (op==R_FILL) {
    resident_fills++;
    for (int y=r->top;y<r->bottom;y++) for (int x=r->left;x<r->right;x++) w32_dib_put(vram,x,y,value);
  } else if (op==R_COPY) {
    resident_copies++;
    uint8_t before[16*12*4];
    memcpy(before,src->bits==resident_copy_staging ? resident_copy_vram : vram->bits,sizeof(before));
    for (int y=r->top;y<r->bottom;y++) for (int x=r->left;x<r->right;x++)
      memcpy(vram->bits+y*vram->pitch+x*4,before+(p->y+y-r->top)*vram->pitch+(p->x+x-r->left)*4,4);
  } else {
    if (op==R_READ) {
      resident_reads++;resident_read_rect=*r;
      resident_read_pixels+=(unsigned)((r->right-r->left)*(r->bottom-r->top));
    } else { assert(op==R_WRITE); resident_writes++; }
    for (int y=r->top;y<r->bottom;y++) for (int x=r->left;x<r->right;x++) {
      uint8_t *gpu=vram->bits+y*vram->pitch+x*4;
      int sx=p ? p->x+x-r->left : x, sy=p ? p->y+y-r->top : y;
      uint8_t *cpu=src->bits+sy*src->pitch+sx*4;
      if (op==R_READ) memcpy(cpu,gpu,4); else memcpy(gpu,cpu,4);
    }
  }
  return 1;
}
/* Buffered-primary contract, independent of USER's callback. No mutation
 * reaches the old front until the consumer explicitly publishes staging. */
struct buffered_model {struct w32_dib front;const void *staging;int attach,stamp;unsigned reads,writes;};
static int W32API buffered_call(void *opaque,unsigned op,const RECT *r,const void *input,const POINT *p,DWORD value) {
  (void)p;(void)value;
  struct buffered_model *m=opaque;
  const struct w32_dib *s=input;
  if(!op)return m->attach;
  if(op==~0u)return m->stamp;
  if(op==R_WRITE) {assert(s->bits==m->staging);m->writes++;return 1;}
  if(op!=R_READ)return 0;
  m->reads++;
  for(LONG y=r->top;y<r->bottom;y++)
    memcpy(s->bits+y*s->pitch+r->left*4,m->front.bits+y*m->front.pitch+r->left*4,(r->right-r->left)*4);
  return 1;
}
static void buffered_gdi_test(void) {
  unsigned schedules=0;
  for(unsigned stale=0;stale<2;stale++)for(unsigned same=0;same<2;same++)
    for(unsigned direction=0;direction<4;direction++)for(unsigned clipped=0;clipped<2;clipped++)
      for(unsigned advance=0;advance<2;advance++)for(unsigned whole=0;whole<2;whole++) {
    if(whole && direction)continue;
    uint8_t staging[16*12*4],front[sizeof(staging)],source[sizeof(staging)],expected[sizeof(staging)];
    for(unsigned i=0;i<sizeof(front);i++)front[i]=(uint8_t)(i*17u+i/64u);
    for(unsigned i=0;i<sizeof(source);i++)source[i]=(uint8_t)(i*31u+7u);
    memcpy(staging,front,sizeof(front));
    if(stale)memset(staging,0xa5,sizeof(staging));
    struct w32_dib d=test_dib(staging,16,12,32,0,1),v=d;v.bits=front;
    struct buffered_model m={v,staging,stale ? 3 : 4,0,0,0};
    HDC dc=dc_for(&d),src=CreateCompatibleDC(0);
    HBITMAP bitmap=CreateBitmap(16,12,1,32,source);assert(dc && src && bitmap);
    HGDIOBJ previous=SelectObject(src,bitmap);assert(previous);
    assert(w32_gdi_resident_surface(&d,buffered_call,&m));
    if(advance){for(unsigned i=0;i<sizeof(front);i++)front[i]^=0x5a;m.stamp++;}
    memcpy(expected,front,sizeof(front));
    HRGN stripes=CreateRectRgn(0,0,0,0);
    if(clipped) {
      for(int y=0;y<12;y+=2) {
        HRGN band=CreateRectRgn(0,y,16,y+1);assert(band && CombineRgn(stripes,stripes,band,2));DeleteObject(band);
      }
      assert(SelectClipRgn(dc,stripes));
    }
    int dx=whole ? 0 : (direction&1) ? 4 : 0,dy=whole ? 0 : (direction&2) ? 3 : 0;
    int sx=whole ? 0 : 4-dx,sy=whole ? 0 : 3-dy;
    int width=whole ? 16 : 10,height=whole ? 12 : 7;
    const uint8_t *from=same ? front : source;
    for(int y=0;y<height;y++)for(int x=0;x<width;x++)if(!clipped || !((dy+y)&1))
      memcpy(expected+(dy+y)*64+(dx+x)*4,from+(sy+y)*64+(sx+x)*4,3); /* DIB keeps padding byte */
    assert(BitBlt(dc,dx,dy,width,height,same ? dc : src,sx,sy,0xcc0020));
    /* The unused X byte of XRGB is not a colour component. */
    for(unsigned i=0;i<sizeof(expected);i++)if(i%4!=3)assert(staging[i]==expected[i]);
    unsigned reads=!same && whole && !clipped ? 0u : (stale || advance ? 1u : 0u);
    assert(m.reads==reads);
    uint8_t saved[sizeof(front)];memcpy(saved,staging,sizeof(saved));
    (void)GetPixel(dc,15,11);assert(!memcmp(staging,saved,sizeof(saved))); /* no stale read erases the patch */
    assert(w32_gdi_resident_surface(&d,0,0));
    assert(SelectObject(src,previous) && DeleteObject(bitmap));
    assert(DeleteDC(src) && DeleteDC(dc) && DeleteObject(stripes));
    schedules++;
  }
  printf("PASS fx-hlmenu6 r5 GDI buffered copies schedules=%u (stale/coherent, native/same, four overlap directions, bands, frame stamp, full overwrite without readback)\n",schedules);
}
static void resident_gdi_test(void) {
  uint8_t shadow[16*12*4],gpu[sizeof(shadow)];
  memset(shadow,0xa5,sizeof(shadow)); memset(gpu,0,sizeof(gpu));
  struct w32_dib s=test_dib(shadow,16,12,32,0,1),vram=s; vram.bits=gpu;
  HDC dc=dc_for(&s); assert(w32_gdi_resident_surface(&s,resident_model,&vram));
  HBRUSH b=CreateSolidBrush(RGB(0x12,0x34,0x56)); RECT all={0,0,16,12};
  assert(FillRect(dc,&all,b));
  assert(resident_fills==1 && !resident_reads && !resident_writes);
  assert(gpu[0]==0x56 && gpu[1]==0x34 && gpu[2]==0x12);
  /* fx-hlblack2: the staging image follows the engine fill. */
  assert(!memcmp(shadow,gpu,sizeof(gpu)));
  /* The same surface source remains in VRAM, including overlap. */
  assert(BitBlt(dc,2,2,8,6,dc,0,0,0x00cc0020));
  assert(resident_copies && !resident_reads && !resident_writes);
  /* fx-hlblack2 (trial upd13f, "Display op=513 action=9 ... ms=396"): a
   * software primitive after engine draws needs no readback at all. */
  assert(!memcmp(shadow,gpu,sizeof(gpu)));
  assert(GetPixel(dc,3,3)==RGB(0x12,0x34,0x56) && !resident_reads);
  assert(SetPixel(dc,4,4,RGB(0x77,0x88,0x99))==RGB(0x77,0x88,0x99));
  assert(!resident_reads && resident_writes && gpu[4*64+4*4]==0x99);
  gpu[0]=0x42;resident_stamp++; /* another consumer writes shared primary */
  assert(GetPixel(dc,0,0)==RGB(0x12,0x34,0x42) && resident_reads==1 && resident_read_pixels==16*12);
  for (int refusal=-11;refusal>=-16;refusal-=5) {
    unsigned fills=resident_fills,copied=resident_copies,writes=resident_writes;
    uint8_t before[sizeof(gpu)];memcpy(before,gpu,sizeof(gpu));
    resident_fail=refusal;assert(!FillRect(dc,&all,b));resident_fail=0;
    assert(resident_fills==fills && resident_copies==copied && resident_writes==writes && !memcmp(gpu,before,sizeof(gpu)));
    assert(FillRect(dc,&all,b)); /* transient failure did not poison the binding */
    resident_fail=refusal;assert(!BitBlt(dc,0,0,4,4,dc,2,2,0x00cc0020));resident_fail=0;
    assert(resident_copies==copied && BitBlt(dc,0,0,4,4,dc,2,2,0x00cc0020));
    assert(GetPixel(dc,0,0)==RGB(0x12,0x34,0x56));
    memcpy(before,gpu,sizeof(gpu));writes=resident_writes;
    resident_fail=refusal;assert(SetPixel(dc,0,0,RGB(1,2,3))==0xffffffffu);resident_fail=0;
    assert(resident_writes==writes && !memcmp(gpu,before,sizeof(gpu)));
    assert(GetPixel(dc,0,0)==RGB(0x12,0x34,0x56)); /* discard refused CPU staging damage */
    assert(resident_writes==writes && FillRect(dc,&all,b));
  }
  /* READ can fail before a CPU primitive changes a byte. Its later void
   * damage notification must not upload the older cached pixel instead. */
  assert(GetPixel(dc,0,0)==RGB(0x12,0x34,0x56)); /* prime cpu=1 */
  gpu[0]=0x42;resident_stamp++;resident_read_refusal=-11;
  unsigned aborted_writes=resident_writes;
  (void)SetPixel(dc,0,0,RGB(1,2,3));
  assert(resident_writes==aborted_writes && gpu[0]==0x42);
  assert(GetPixel(dc,0,0)==RGB(0x12,0x34,0x42));
  /* Restore the distinctive shared pixel used by the fatal-latch oracle. */
  gpu[0]=0x42;resident_stamp++;assert(GetPixel(dc,0,0)==RGB(0x12,0x34,0x42));
  unsigned copies=resident_copies;
  resident_fail=-1;
  assert(!FillRect(dc,&all,b));
  assert(!BitBlt(dc,0,0,4,4,dc,2,2,0x00cc0020));
  assert(resident_copies==copies);
  resident_fail=0;
  /* A failed submission can have changed hardware. Never replay it from
   * the staging image, even after the transport itself recovers. */
  assert(!FillRect(dc,&all,b));
  assert(GetPixel(dc,0,0)==0xffffffffu);
  assert(w32_gdi_resident_surface(&s,0,0));
  assert(w32_gdi_resident_surface(&s,resident_model,&vram));
  assert(GetPixel(dc,0,0)==RGB(0x12,0x34,0x42));
  /* Software raster's void damage callback must also latch an upload
   * failure rather than advertising current resident contents. */
  resident_fail=-1;
  (void)SetPixel(dc,0,0,RGB(1,2,3));
  resident_fail=0;
  assert(!FillRect(dc,&all,b));
  assert(GetPixel(dc,0,0)==0xffffffffu);
  assert(w32_gdi_resident_surface(&s,0,0));
  /* fx-hlblack2: what the engine drew and RAM could not repeat is read
   * back as that rectangle only. A second resident surface whose staging
   * image is unknown (bound over existing VRAM) is copied into a seeded
   * window by the engine: the window's stale part is the copied rectangle. */
  uint8_t shadow2[16*12*4],gpu2[sizeof(shadow2)],shadow3[16*12*4],gpu3[sizeof(shadow3)];
  memset(shadow2,0x11,sizeof(shadow2));memcpy(gpu2,shadow2,sizeof(gpu2)); /* seeded: VRAM equals staging */
  memset(shadow3,0xee,sizeof(shadow3));
  for (unsigned i=0;i<sizeof(gpu3);i++) gpu3[i]=(uint8_t)(i*7u+3u);
  struct w32_dib window=test_dib(shadow2,16,12,32,0,1),window_vram=window;window_vram.bits=gpu2;
  struct w32_dib other=test_dib(shadow3,16,12,32,0,1),other_vram=other;other_vram.bits=gpu3;
  HDC wdc=dc_for(&window),odc=dc_for(&other);
  resident_attach=2;assert(w32_gdi_resident_surface(&window,resident_model,&window_vram));
  resident_attach=1;assert(w32_gdi_resident_surface(&other,resident_model,&other_vram));
  unsigned reads=resident_reads,pixels=resident_read_pixels;
  /* A seeded window draws in software without any readback. */
  assert(SetPixel(wdc,1,1,RGB(9,8,7))==RGB(9,8,7) && resident_reads==reads);
  assert(gpu2[1*64+1*4]==7 && gpu2[1*64+1*4+1]==8 && gpu2[1*64+1*4+2]==9);
  resident_copy_staging=shadow3;resident_copy_vram=gpu3;
  unsigned copies2=resident_copies;
  assert(BitBlt(wdc,3,2,8,6,odc,2,1,0x00cc0020) && resident_copies==copies2+1);
  resident_copy_staging=resident_copy_vram=0;
  assert(!memcmp(gpu2+2*64+3*4,gpu3+1*64+2*4,8*4) && !memcmp(gpu2+7*64+3*4,gpu3+6*64+2*4,8*4));
  assert(resident_reads==reads); /* the engine copy itself reads nothing */
  COLORREF expect=RGB(gpu2[2*64+3*4+2],gpu2[2*64+3*4+1],gpu2[2*64+3*4]);
  assert(GetPixel(wdc,3,2)==expect);
  assert(resident_reads==reads+1 && resident_read_pixels==pixels+8*6);
  assert(resident_read_rect.left==3 && resident_read_rect.top==2 && resident_read_rect.right==11 && resident_read_rect.bottom==8);
  assert(!memcmp(shadow2,gpu2,sizeof(gpu2))); /* staging and VRAM agree everywhere */
  assert(GetPixel(wdc,0,0)==RGB(0x11,0x11,0x11) && resident_reads==reads+1);
  /* A clipped bitmap/text primitive has many raster pieces but needs one
   * resident upload, before the next API can copy or display its pixels. */
  HRGN stripes=CreateRectRgn(0,0,0,0);
  for(int x=0;x<16;x+=2) {
    HRGN one=CreateRectRgn(x,0,x+1,12);
    assert(one && CombineRgn(stripes,stripes,one,2));DeleteObject(one);
  }
  assert(SelectClipRgn(wdc,stripes));
  uint8_t before_batch[sizeof(gpu2)];memcpy(before_batch,gpu2,sizeof(gpu2));
  unsigned batch_writes=resident_writes;
  assert(PatBlt(wdc,0,0,16,12,0x00550009 /* DSTINVERT */));
  printf("TRACE fx-hlmenu5 raster fragments=8 uploads=%u\n",resident_writes-batch_writes);
  assert(resident_writes==batch_writes+1);
  for(unsigned y=0;y<12;y++)for(unsigned x=0;x<16;x++)for(unsigned c=0;c<3;c++)
    assert(gpu2[y*64+x*4+c]==(uint8_t)(before_batch[y*64+x*4+c]^(x%2 ? 0 : 255)));
  assert(!memcmp(shadow2,gpu2,sizeof(gpu2)));
  assert(SelectClipRgn(wdc,0));DeleteObject(stripes);
  puts("PASS fx-hlmenu5 resident raster: eight clipped pieces, one upload, independent pixels");
  assert(w32_gdi_resident_surface(&window,0,0) && w32_gdi_resident_surface(&other,0,0));
  assert(DeleteDC(wdc) && DeleteDC(odc));
  assert(DeleteObject(b) && DeleteDC(dc));
  test_reset();
  buffered_gdi_test();
  test_reset();
  puts("PASS fx-hlaccel GDI resident primary: engine fills/copies without readback, repeated in the staging image (fx-hlblack2: no READ for a software primitive after engine draws, a stale part read as its rectangle only); overlapping blit, GetPixel/software raster, bounded uploads, stale/busy refusals recover without replay, fatal errors remain latched");
}
