/* Independent resident VRAM vs lazy staging oracle. */
enum { R_FILL=3, R_COPY=4, R_WRITE=5, R_READ=6 }; /* literal wire oracle */
extern BOOL W32API w32_gdi_resident_surface(const void *,
    int (W32API *)(void *,unsigned,const RECT *,const void *,const POINT *,DWORD),void *);
static unsigned resident_reads,resident_writes,resident_fills,resident_copies;
static int resident_fail,resident_read_refusal;
static int resident_stamp;
static int W32API resident_model(void *opaque,unsigned op,const RECT *r,const void *input,const POINT *p,DWORD value) {
  if (!op) return 1;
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
    uint8_t before[16*12*4]; memcpy(before,vram->bits,sizeof(before));
    for (int y=r->top;y<r->bottom;y++) for (int x=r->left;x<r->right;x++)
      memcpy(vram->bits+y*vram->pitch+x*4,before+(p->y+y-r->top)*vram->pitch+(p->x+x-r->left)*4,4);
  } else {
    if (op==R_READ) resident_reads++; else { assert(op==R_WRITE); resident_writes++; }
    for (int y=r->top;y<r->bottom;y++) for (int x=r->left;x<r->right;x++) {
      uint8_t *gpu=vram->bits+y*vram->pitch+x*4;
      int sx=p ? p->x+x-r->left : x, sy=p ? p->y+y-r->top : y;
      uint8_t *cpu=src->bits+sy*src->pitch+sx*4;
      if (op==R_READ) memcpy(cpu,gpu,4); else memcpy(gpu,cpu,4);
    }
  }
  return 1;
}
static void resident_gdi_test(void) {
  uint8_t shadow[16*12*4],gpu[sizeof(shadow)];
  memset(shadow,0xa5,sizeof(shadow)); memset(gpu,0,sizeof(gpu));
  struct w32_dib s=test_dib(shadow,16,12,32,0,1),vram=s; vram.bits=gpu;
  HDC dc=dc_for(&s); assert(w32_gdi_resident_surface(&s,resident_model,&vram));
  HBRUSH b=CreateSolidBrush(RGB(0x12,0x34,0x56)); RECT all={0,0,16,12};
  assert(FillRect(dc,&all,b));
  assert(resident_fills==1 && !resident_reads && !resident_writes && shadow[0]==0xa5);
  assert(gpu[0]==0x56 && gpu[1]==0x34 && gpu[2]==0x12);
  /* The same surface source remains in VRAM, including overlap. */
  assert(BitBlt(dc,2,2,8,6,dc,0,0,0x00cc0020));
  assert(resident_copies && !resident_reads && !resident_writes);
  assert(GetPixel(dc,3,3)==RGB(0x12,0x34,0x56) && resident_reads==1);
  assert(SetPixel(dc,4,4,RGB(0x77,0x88,0x99))==RGB(0x77,0x88,0x99));
  assert(resident_reads==1 && resident_writes && gpu[4*64+4*4]==0x99);
  gpu[0]=0x42;resident_stamp++; /* another consumer writes shared primary */
  assert(GetPixel(dc,0,0)==RGB(0x12,0x34,0x42) && resident_reads==2);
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
  assert(DeleteObject(b) && DeleteDC(dc));
  test_reset();
  puts("PASS fx-hlaccel GDI resident primary: engine fills/copies without shadow reads or writes; overlapping blit, lazy GetPixel/software raster, bounded uploads, stale/busy refusals recover without replay, fatal errors remain latched");
}
