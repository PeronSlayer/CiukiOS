/* Native transport model; the COM, storage rotation and GDI are production. */
static struct resident_model_surface { DWORD id,w,h,pitch; uint8_t *bits; } resident_model_surfaces[16];
static DWORD resident_model_serial,resident_model_shown;
static unsigned resident_model_reads,resident_model_writes,resident_model_fills,resident_model_copies,resident_model_flips;
static BOOL resident_model_enabled,resident_model_error;
static BOOL resident_model_busy,resident_model_wait;
static DWORD resident_model_show_flags;
BOOL host_resident_gdi;
uint64_t host_resident_clock(void) { return now; }
void host_resident_wait(uint64_t target) { if (target>now) now=target; }
void dd_native_presented(const struct dd_lease *l) { (void)l; }
static struct resident_model_surface *resident_model_find(DWORD id) {
  for (unsigned i=0;i<16;i++) if (resident_model_surfaces[i].id==id && id) return &resident_model_surfaces[i];
  return 0;
}
static uint8_t *resident_model_address(DWORD address,DWORD bytes) {
  for (struct dd_device *d=dd_devices;d;d=d->next) for (struct dd_surface *s=d->surfaces;s;s=s->next) {
    DWORD base=(DWORD)(uintptr_t)s->dib.bits,off=address-base;
    if (s->dib.bits && off<=s->dib.size && bytes<=s->dib.size-off) return s->dib.bits+off;
  }
  return 0;
}
DDRESULT dd_native_surface(const struct dd_lease *l,struct ciuki_present2d *q) {
  if (!resident_model_enabled) return DDERR_UNSUPPORTED;
  if (resident_model_error) return DDERR_SURFACELOST;
  unsigned b=l->bpp/8;
  struct resident_model_surface *d=resident_model_find(q->id);
  if (q->operation==CIUKI_PRESENT2D_CREATE) {
    if (!q->source && resident_model_surfaces[0].id) d=&resident_model_surfaces[0];
    else {
      unsigned i=q->source ? 1 : 0;
      while (i<16 && resident_model_surfaces[i].id) i++;
      assert(i<16); d=&resident_model_surfaces[i];
      *d=(struct resident_model_surface){++resident_model_serial,q->width,q->height,q->width*b,0};
      d->bits=calloc(d->h,d->pitch); assert(d->bits);
    }
    q->id=d->id; q->pitch=d->pitch; return 0;
  }
  assert(d);
  if (q->operation==CIUKI_PRESENT2D_DESTROY) {
    if (d!=resident_model_surfaces) { free(d->bits); *d=(struct resident_model_surface){0}; }
    return 0;
  }
  if (q->operation==CIUKI_PRESENT2D_SHOW) {
    resident_model_show_flags=q->flags;
    if (resident_model_busy && (q->flags&CIUKI_PRESENT2D_DONOTWAIT)) return DDERR_WASSTILLDRAWING;
    resident_model_wait=!(q->flags&(CIUKI_PRESENT2D_NOVSYNC|CIUKI_PRESENT2D_DONOTWAIT));
    if (resident_model_wait) now+=16666667;
    resident_model_shown=q->id;resident_model_flips++;return 0;
  }
  struct resident_model_surface *s=resident_model_find(q->source);
  if (q->operation==CIUKI_PRESENT2D_READ) resident_model_reads++;
  else if (q->operation==CIUKI_PRESENT2D_WRITE) resident_model_writes++;
  else if (q->operation==CIUKI_PRESENT2D_FILL) resident_model_fills++;
  else { assert(q->operation==CIUKI_PRESENT2D_COPY && s); resident_model_copies++; }
  for (DWORD y=0;y<q->height;y++) {
    uint8_t *dst=d->bits+(q->y+y)*d->pitch+q->x*b;
    if (q->operation==CIUKI_PRESENT2D_FILL) {
      for (DWORD x=0;x<q->width;x++) for (unsigned c=0;c<b;c++) dst[x*b+c]=(uint8_t)(q->colour>>(c*8));
    } else if (q->operation==CIUKI_PRESENT2D_COPY)
      memmove(dst,s->bits+(q->source_y+y)*s->pitch+q->source_x*b,q->width*b);
    else {
      uint8_t *cpu=resident_model_address(q->address+y*q->pitch,q->width*b); assert(cpu);
      if (q->operation==CIUKI_PRESENT2D_READ) memcpy(cpu,dst,q->width*b); else memcpy(dst,cpu,q->width*b);
    }
  }
  return 0;
}
/* fx-hlblack2: a primary that becomes resident after the program's RAM
 * frames (the accelerator finished its initialisation late: trial upd13f,
 * "first-frame ... path=direct"). The picture the program drew in RAM is
 * uploaded when the primary attaches; a Lock afterwards reads it back, and
 * a partial Blt shows it around the blitted part. A primary the program
 * never drew in RAM still takes the shared image as it is (the existing
 * case below). */
static void resident_late_primary_test(void) {
  w32_ddraw_set_backend(&backend);
  DD *root=device();
  assert(!COOP(root,1,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN) && !SETMODE(root,640,480,16));
  DD *front=primary(root,0);
  struct dd_surface *f=front->owner;
  /* RAM frames: no resident storage yet. */
  DDDESC2 locked={.old.size=sizeof(locked)};
  assert(!LOCK(front,0,&locked.old,DDLOCK_WAIT));
  for (unsigned y=0;y<480;y++) for (unsigned x=0;x<640;x++) {
    uint16_t v=(uint16_t)(x*7u+y*13u+1u);memcpy((uint8_t *)locked.old.pixels+y*locked.old.pitch+x*2,&v,2);
  }
  assert(!UNLOCK(front,0) && !f->resident_id);
  /* The accelerator is ready: the kernel hands out a primary (cleared in
   * this model; a copy of the screen in the kernel). */
  resident_model_enabled=1; dd_backend=&dd_native_backend;
  unsigned writes=resident_model_writes,reads=resident_model_reads;
  DDFX fx={.size=sizeof(fx),.fill=0x07e0};RECT patch={100,120,116,128};
  f->device->next_frame=0; /* the frame slot is free */
  assert(!BLT(front,&patch,0,0,DDBLT_COLORFILL|DDBLT_WAIT,&fx));
  assert(f->resident_id && resident_model_writes==writes+1 && resident_model_fills && resident_model_reads==reads);
  struct resident_model_surface *shown=resident_model_find(f->resident_id);
  assert(shown && resident_model_shown==f->resident_id);
  for (unsigned y=0;y<480;y++) for (unsigned x=0;x<640;x++) {
    uint16_t v;memcpy(&v,shown->bits+y*shown->pitch+x*2,2);
    BOOL in=x>=100 && x<116 && y>=120 && y<128;
    assert(v==(in ? 0x07e0 : (uint16_t)(x*7u+y*13u+1u)));
  }
  /* The program's next Lock sees its own picture, not cleared rows. */
  assert(!LOCK(front,0,&locked.old,DDLOCK_READONLY|DDLOCK_WAIT));
  uint16_t v;memcpy(&v,(uint8_t *)locked.old.pixels+479*locked.old.pitch+639*2,2);
  assert(v==(uint16_t)(639u*7u+479u*13u+1u));
  memcpy(&v,(uint8_t *)locked.old.pixels+121*locked.old.pitch+101*2,2);assert(v==0x07e0);
  assert(!UNLOCK(front,0));
  /* Attached once: nothing is uploaded again. */
  writes=resident_model_writes;
  assert(!BLT(front,&patch,0,0,DDBLT_COLORFILL|DDBLT_WAIT,&fx) && resident_model_writes==writes);
  RELEASE(front);
  dd_backend=&backend; clean(root);
  for (unsigned i=0;i<16;i++) { free(resident_model_surfaces[i].bits); resident_model_surfaces[i]=(struct resident_model_surface){0}; }
  resident_model_enabled=0;resident_model_shown=0;
  resident_model_reads=resident_model_writes=resident_model_fills=resident_model_copies=resident_model_flips=0;
  puts("PASS fx-hlblack2 DirectDraw late resident primary: the picture drawn through RAM frames is uploaded when the primary attaches, a partial Blt shows it whole and the next Lock reads it back");
}
static void resident_ddraw_test(void) {
  resident_late_primary_test();
  w32_ddraw_set_backend(&backend);
  DD *root=device();
  assert(!COOP(root,1,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN) && !SETMODE(root,640,480,16));
  DD *front=primary(root,2),*back=0;
  DWORD cap=DDSCAPS_BACKBUFFER; assert(!ATTACHED(front,&cap,&back));
  resident_model_enabled=1; dd_backend=&dd_native_backend;
  struct dd_surface *f=front->owner,*b=back->owner;
  struct ciuki_present2d existing={.size=sizeof(existing),.operation=CIUKI_PRESENT2D_CREATE,.width=640,.height=480};
  assert(!dd_native_surface(&f->device->lease,&existing));
  memset(resident_model_find(existing.id)->bits,0x2a,640u*480u*2u);
  assert(dd_resident_ensure(f) && dd_resident_ensure(b) && dd_resident_ensure(f->attached[1]));
  assert(f->resident_id==existing.id && resident_model_find(existing.id)->bits[0]==0x2a);
  DDFX fx={.size=sizeof(fx),.fill=0x5a39};
  unsigned writes=resident_model_writes,reads=resident_model_reads;
  assert(!BLT(back,0,0,0,DDBLT_COLORFILL|DDBLT_WAIT,&fx));
  assert(resident_model_fills==1 && resident_model_writes==writes && resident_model_reads==reads);
  assert(!BLT(front,0,back,0,DDBLT_WAIT,0) && resident_model_copies==1);
  DWORD id=b->resident_id,other=f->attached[1]->resident_id;
  assert(!FLIP(front,back,DDFLIP_WAIT));
  assert(f->resident_id==id && f->attached[1]->resident_id==other && resident_model_shown==id);
  assert(resident_model_flips);
  assert(resident_model_writes==writes && resident_model_reads==reads);
  DDDESC2 locked={.old.size=sizeof(locked)};
  assert(!LOCK(front,0,&locked.old,DDLOCK_READONLY|DDLOCK_WAIT));
  assert(((uint8_t *)locked.old.pixels)[0]==0x39 && ((uint8_t *)locked.old.pixels)[1]==0x5a);
  assert(!UNLOCK(front,0) && resident_model_reads>reads);
  /* USER/GDI shares the primary and can update it between two Locks. */
  struct resident_model_surface *shown=resident_model_find(f->resident_id);
  shown->bits[0]=0x21;shown->bits[1]=0x43;
  assert(!LOCK(front,0,&locked.old,DDLOCK_READONLY|DDLOCK_WAIT));
  assert(((uint8_t *)locked.old.pixels)[0]==0x21 && ((uint8_t *)locked.old.pixels)[1]==0x43);
  assert(!UNLOCK(front,0));
  host_resident_gdi=1;
  HDC primary_dc=0;
  assert(!METHOD(front,17,DDRESULT (*)(DD *,HDC *))(front,&primary_dc) && f->resident_dc);
  reads=resident_model_reads;writes=resident_model_writes;
  shown->bits[0]=0;shown->bits[1]=0xf8;
  assert(GetPixel(primary_dc,0,0)==RGB(255,0,0));
  shown->bits[0]=0xe0;shown->bits[1]=0x07; /* another USER/GDI write while DC stays held */
  assert(GetPixel(primary_dc,0,0)==RGB(0,255,0));
  assert(resident_model_reads==reads+2 && resident_model_writes==writes);
  /* A held primary DC must refresh between API calls, never between the
   * pixels of one software primitive. Check VRAM directly (no GetPixel). */
  HPEN pen=CreatePen(0,1,RGB(255,255,255));
  HGDIOBJ old_pen=SelectObject(primary_dc,pen); assert(old_pen);
  assert(MoveToEx(primary_dc,2,3,0));
  reads=resident_model_reads;writes=resident_model_writes;
  assert(LineTo(primary_dc,14,3));
  for (unsigned x=2;x<14;x++) {
    uint16_t pixel;memcpy(&pixel,shown->bits+3*shown->pitch+x*2,2);assert(pixel==0xffff);
  }
  assert(resident_model_reads==reads+1 && resident_model_writes==writes+1);
  assert(SelectObject(primary_dc,old_pen)==pen && DeleteObject(pen));
  HBRUSH hatch=CreateHatchBrush(0,RGB(255,0,0)); assert(hatch);
  assert(SetBkColor(primary_dc,RGB(0,0,255))!=0xffffffffu);
  RECT pattern={16,16,32,32};reads=resident_model_reads;writes=resident_model_writes;
  assert(FillRect(primary_dc,&pattern,hatch));
  for (unsigned y=16;y<32;y++) for (unsigned x=16;x<32;x++) {
    uint16_t pixel;memcpy(&pixel,shown->bits+y*shown->pitch+x*2,2);
    assert(pixel==((y%8)==0 ? 0xf800:0x001f));
  }
  assert(resident_model_reads==reads+1 && resident_model_writes==writes+1 && DeleteObject(hatch));
  assert(!METHOD(front,26,DDRESULT (*)(DD *,HDC))(front,primary_dc));
  assert(!LOCK(front,0,&locked.old,DDLOCK_READONLY|DDLOCK_WAIT));
  assert(!UNLOCK(front,0) && !f->resident_stale);
  shown=resident_model_find(f->resident_id);shown->bits[0]=0x1f;shown->bits[1]=0;
  DWORD departing=f->resident_id;reads=resident_model_reads;
  assert(!FLIP(front,back,DDFLIP_WAIT) && b->resident_id==departing && b->resident_stale);
  assert(!LOCK(back,0,&locked.old,DDLOCK_READONLY|DDLOCK_WAIT));
  assert(((uint8_t *)locked.old.pixels)[0]==0x1f && !((uint8_t *)locked.old.pixels)[1]);
  assert(!UNLOCK(back,0) && resident_model_reads==reads+1);
  HDC dc=0;
  assert(!METHOD(back,17,DDRESULT (*)(DD *,HDC *))(back,&dc) && b->resident_dc);
  unsigned fills=resident_model_fills;writes=resident_model_writes;reads=resident_model_reads;
  HBRUSH brush=CreateSolidBrush(RGB(0x33,0x66,0x99)); RECT patch={3,4,11,9};
  assert(FillRect(dc,&patch,brush) && resident_model_fills==fills+1);
  assert(resident_model_reads==reads && resident_model_writes==writes);
  assert(GetPixel(dc,5,5)==RGB(0x31,0x65,0x9c)); /* RGB565 expansion */
  writes=resident_model_writes;
  assert(!METHOD(back,26,DDRESULT (*)(DD *,HDC))(back,dc) && !b->resident_dc);
  assert(resident_model_writes==writes); /* GetPixel/ReleaseDC is not a full upload */
  assert(DeleteObject(brush)); host_resident_gdi=0;
  /* Actual COM Flip -> resident SHOW transport; no second default-wait
   * present may erase the caller's nonblocking/NOVSYNC policy. */
  uint64_t before=now;unsigned flips=resident_model_flips;
  f->device->next_frame=now+100000000;
  assert(!FLIP(front,back,DDFLIP_WAIT|DDFLIP_NOVSYNC));
  assert(now==before && !resident_model_wait && resident_model_show_flags==CIUKI_PRESENT2D_NOVSYNC);
  assert(resident_model_flips==flips+1);
  f->device->next_frame=0;
  assert(!FLIP(front,back,DDFLIP_DONOTWAIT));
  assert(now==before && !resident_model_wait && resident_model_show_flags==CIUKI_PRESENT2D_DONOTWAIT);
  f->device->next_frame=0;resident_model_busy=1;id=f->resident_id;flips=resident_model_flips;
  assert(FLIP(front,back,DDFLIP_DONOTWAIT)==DDERR_WASSTILLDRAWING);
  assert(now==before && f->resident_id==id && resident_model_flips==flips);
  resident_model_busy=0;
  f->device->next_frame=now+100000000;
  assert(FLIP(front,back,DDFLIP_DONOTWAIT)==DDERR_WASSTILLDRAWING && now==before && resident_model_flips==flips);
  f->device->next_frame=0;
  DWORD old=f->resident_id,old_stale=f->resident_stale;
  resident_model_error=1;
  assert(FLIP(front,back,DDFLIP_WAIT)==DDERR_SURFACELOST && f->resident_id==old && f->resident_stale==old_stale);
  resident_model_error=0;
  RELEASE(back); RELEASE(front);
  dd_backend=&backend; clean(root);
  for (unsigned i=0;i<16;i++) { free(resident_model_surfaces[i].bits); resident_model_surfaces[i]=(struct resident_model_surface){0}; }
  puts("PASS fx-hlaccel DirectDraw resident primary: video-memory fill/copy/Flip without CPU transfers, target override preserves third buffer, lazy Lock readback includes departing shared fronts, held primary GetDC observes USER writes, GetDC uses the real GDI engine seam, ReleaseDC never uploads a whole frame, failed flip preserves associations");
}
