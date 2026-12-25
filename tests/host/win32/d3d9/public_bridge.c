/* Authored public objects calling the actual Wine provider, native host.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/ddraw/internal.h"
#include <ciuki/present_abi.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#define M(o,n,T) ((T)((o)->vt[n]))
#define Q(o,id,p) M(o,0,DDRESULT (*)(DD *,const DDGUID *,void **))(o,id,(void **)(p))
#define R(o) M(o,2,DWORD (*)(DD *))(o)
#define OK(x) do { DDRESULT r=(x); if(r<0) fprintf(stderr,"%s: %#x line %d\n",#x,(unsigned)r,__LINE__); assert(r>=0); } while(0)
extern const struct dd_provider_ops *ddraw_native_ciuki_ddraw_provider(uint32_t,uint32_t);
extern long test_allocations, test_bytes, test_fail_after;
extern unsigned d3d_display_changes;
extern void d3d_native_no_gpu_client(void);
extern void d3d_native_start_scene(void), d3d_scene_cost(void);
extern void d3d_native_application_readback(int);
extern void provider_format_contract(void *, unsigned, void (*)(void *, const void *), void *);
extern void provider_depth_contract(void *, unsigned, void (*)(void *, const void *), void *);
extern unsigned d3d_native_color_bits(void), d3d_native_presents(void), d3d_native_selected_presents(void);
extern void d3d_native_check_draw(int), d3d_native_check_flip(unsigned,int), d3d_native_fail_present(int);
extern void d3d_native_public_teardown(int);
extern unsigned d3d_mode_w, d3d_mode_h;
extern int d3d_windowed;
extern int d3d_native_window_rendering(void); /* fx-d3d89 */
extern void (*d3d_calloc_hook)(void);
const struct dd_backend dd_native_backend = {0};
void dd_native_start(void) {}
void dd_native_stop(void) {}
void dd_native_frame_release(void) {}
DDRESULT dd_native_exclusive_window(uintptr_t h,BOOL c, BOOL band) {(void)h; (void)band;(void)c;return 0;}
DDRESULT dd_native_fullscreen_window(uintptr_t h,DWORD w,DWORD y) {(void)h;(void)w;(void)y;return 0;}
void dd_native_exclusive_end(uintptr_t o,uintptr_t h,BOOL c) {(void)o;(void)h;(void)c;}
void dd_native_exclusive_primary(uintptr_t h) { (void)h; }
DDRESULT dd_native_exclusive_show(uintptr_t h,BOOL mode) { (void)h;(void)mode;return 0; }
void dd_native_exclusive_shown(uintptr_t h) { (void)h; } /* fx-hlreturn round 7 */
DDRESULT dd_native_window_mode(uintptr_t h,DWORD w,DWORD y) {(void)h;(void)w;(void)y;return 0;}
BOOL dd_native_window_live(uintptr_t h) {return !!h;}
void dd_native_record_modes(DWORD g,DWORD f,DWORD w,DWORD h,DWORD b,DWORD n,DWORD s)
{(void)g;(void)f;(void)w;(void)h;(void)b;(void)n;(void)s;}
static struct dd_lease current;
static BOOL bridge_display(struct dd_display *d) {
  *d=(struct dd_display){.width=d3d_mode_w,.height=d3d_mode_h,.bpp=d3d_native_color_bits(),.vram=32*1024*1024,
      .count=1,.modes={{d3d_mode_w,d3d_mode_h,d3d_native_color_bits()}}}; return 1;
}
static DDRESULT bridge_lease(uintptr_t h,DWORD w,DWORD y,DWORD b,struct dd_lease *l) {
  assert(h==7); current=(struct dd_lease){1,current.token+1,current.generation+1,w,y,b,w*(b/8),0}; *l=current; return 0;
}
static void bridge_revoke(uintptr_t h) {(void)h;current.active=0;}
static void bridge_poll(uintptr_t h,struct dd_lease *l) {(void)h;*l=current;}
static uint64_t bridge_clock(void) {struct timespec t;assert(!clock_gettime(CLOCK_MONOTONIC,&t));return t.tv_sec*1000000000ull+t.tv_nsec;}
static void bridge_wait(uint64_t due) {
  uint64_t now=bridge_clock();
  if (due>now) {uint64_t ns=due-now; struct timespec t={ns/1000000000ull,ns%1000000000ull}; nanosleep(&t,0);}
}
static DDRESULT bridge_clip(uintptr_t hwnd, RECT *rects, DWORD *count) {
  assert(hwnd==7 && count);
  if (rects) {assert(*count); rects[0]=(RECT){0,0,d3d_mode_w,d3d_mode_h};}
  *count=1; return 0;
}
static const struct dd_backend backend={.display=bridge_display,.lease=bridge_lease,
    .release=bridge_revoke,.poll=bridge_poll,.clock_ns=bridge_clock,.wait_ns=bridge_wait,.clip=bridge_clip};
static void *bridge_proc(const char *name) {
  assert(!strcmp(name,"ciuki_ddraw_provider")); return ddraw_native_ciuki_ddraw_provider;
}
static DD *bridge_surface(DD *root,DWORD caps,DWORD w,DWORD h) {
  DDDESC2 desc={.old={.size=root->generation >= 4 ? sizeof(desc) : sizeof(desc.old),.flags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,
      .width=w,.height=h,.caps=caps,.pixel={32,DDPF_RGB,0,32,0xff0000,0xff00,0xff,0}}};
  DD *s=0; OK(M(root,6,DDRESULT (*)(DD *,const DDDESC *,DD **,void *))(root,&desc.old,&s,0)); return s;
}
static void create_format(void *context, const void *pixel) {
  DD *root=context, *surface=0;
  DDDESC2 desc={.old={.size=root->generation>=4 ? sizeof(desc) : sizeof(desc.old),
      .flags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,
      .width=16,.height=16,.caps=DDSCAPS_TEXTURE|DDSCAPS_SYSTEMMEMORY}};
  memcpy(&desc.old.pixel,pixel,sizeof(DDPF));
  if (desc.old.pixel.flags & 0x400u) desc.old.caps=DDSCAPS_ZBUFFER|DDSCAPS_SYSTEMMEMORY;
  OK(M(root,6,DDRESULT (*)(DD *,const DDDESC *,DD **,void *))(root,&desc.old,&surface,0));
  DDDESC2 locked={.old.size=desc.old.size};
  OK(M(surface,25,DDRESULT (*)(DD *,const RECT *,DDDESC *,DWORD,void *))(surface,0,&locked.old,0,0));
  assert(!memcmp(&locked.old.pixel,pixel,sizeof(DDPF)) && locked.old.pixels);
  memset(locked.old.pixels,0x3a,locked.old.pitch*locked.old.height);
  OK(M(surface,32,DDRESULT (*)(DD *,const void *))(surface,0));
  /* Import the exact format into actual Wine storage, not just a public DIB. */
  void *view=0;
  { GUARD; OK(dd_provider_view(root->owner,surface,&view)); assert(view); }
  R(surface);
  uint64_t before=dd_private_bytes;
  desc.old.flags |= 0x20000u; surface=(void *)1;
  assert(M(root,6,DDRESULT (*)(DD *,const DDDESC *,DD **,void *))(root,&desc.old,&surface,0)==DDERR_INVALIDCAPS && !surface);
  assert(dd_private_bytes==before);
}
static struct { DD *root,*device,*texture; unsigned ran; } concurrent;
static void *concurrent_work(void *unused) {
  (void)unused;
  DD *d3d=0;
  OK(Q(concurrent.root,&dd_direct3d_iids[3],&d3d)); R(d3d);
  DDDESC2 desc={.old={.size=sizeof(desc),.flags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT,
      .width=7,.height=5,.caps=DDSCAPS_SYSTEMMEMORY|DDSCAPS_OFFSCREENPLAIN}};
  DD *temporary=(void *)1;
  assert(M(concurrent.root,6,DDRESULT (*)(DD *,const DDDESC *,DD **,void *))(
      concurrent.root,&desc.old,&temporary,0)==DDERR_SURFACEBUSY);
  OK(DirectDrawCreateClipper(0,&temporary,0)); R(temporary);
  assert(M(concurrent.device,10,DDRESULT (*)(DD *,DWORD,void *,DWORD,DWORD,float,DWORD))(
      concurrent.device,0,0,1,0,1,0)==DDERR_SURFACEBUSY);
  assert(M(concurrent.root,20,DDRESULT (*)(DD *,uintptr_t,DWORD))(concurrent.root,7,DDSCL_NORMAL)==DDERR_SURFACEBUSY);
  assert(M(concurrent.device,35,DDRESULT (*)(DD *,DWORD,DD *))(concurrent.device,0,0)==DDERR_SURFACEBUSY);
  R(concurrent.texture); /* bindings and in-flight work preserve its mapping */
  concurrent.ran++;
  return 0;
}
static void concurrent_allocation(void) {
  pthread_t thread;
  assert(!pthread_create(&thread,0,concurrent_work,0));
  assert(!pthread_join(thread,0));
}
static DDRESULT no_hal_enum(void *description, void *name, void *caps, void *context) {
  (void)description;(void)name;(void)caps;
  (*(unsigned *)context)++;
  return 1;
}
static DDRESULT no_hal_zbuffer(void *format, void *context) {
  (void)format;
  (*(unsigned *)context)++;
  return 1;
}
/* fx-triwin32 round 2: count provider OPENs and the resident handoff reads.
 * The resident boundary is this harness's (resident.c's weak
 * dd_native_surface); only public_no_hal marks a surface resident. */
static unsigned no_hal_opens, no_hal_reads, no_hal_destroys;
static const struct dd_provider_ops *no_hal_real;
static struct dd_provider_ops no_hal_ops;
static int32_t DD_PROVIDER_API no_hal_open(uintptr_t driver, uint32_t modern,
    const struct dd_provider_budget *budget, void **root) {
  no_hal_opens++;
  return no_hal_real->open(driver,modern,budget,root);
}
static const struct dd_provider_ops *DD_PROVIDER_API no_hal_provider(uint32_t version, uint32_t size) {
  dd_provider_get_ops get=(dd_provider_get_ops)bridge_proc("ciuki_ddraw_provider");
  if (!(no_hal_real=get(version,size))) return 0;
  no_hal_ops=*no_hal_real; no_hal_ops.open=no_hal_open;
  return &no_hal_ops;
}
static void *no_hal_proc(const char *name) {
  assert(!strcmp(name,"ciuki_ddraw_provider")); return (void *)no_hal_provider;
}
DDRESULT dd_native_surface(const struct dd_lease *lease, struct ciuki_present2d *q) {
  (void)lease;
  if (q->operation==CIUKI_PRESENT2D_READ) no_hal_reads++;
  else if (q->operation==CIUKI_PRESENT2D_DESTROY) no_hal_destroys++;
  return 0;
}
/* A refused root is remembered for its display snapshot and driver: several
 * Direct3D calls open the provider once and hand resident surfaces over once.
 * The refusal leaves provider_ops unset, so 2D residency stays available
 * (resident.c dd_resident_ensure); the harness re-marks the surface resident
 * as the next 2D operation would. A cooperative-level change retries once. */
void public_no_hal(void) {
  void *(*saved)(const char *)=dd_wine_proc;
  long allocations=test_allocations,bytes=test_bytes;
  w32_ddraw_set_backend(&backend);dd_wine_proc=no_hal_proc;
  no_hal_opens=no_hal_reads=no_hal_destroys=0;
  DD *root=0,*d3d=0;
  OK(DirectDrawCreateEx(0,(void **)&root,&dd_iids[3],0));
  OK(M(root,20,DDRESULT (*)(DD *,uintptr_t,DWORD))(root,7,DDSCL_NORMAL));
  OK(Q(root,&dd_direct3d_iids[3],&d3d));
  DD *target=bridge_surface(root,DDSCAPS_3DDEVICE|DDSCAPS_SYSTEMMEMORY,64,64);
  DD *image=bridge_surface(root,DDSCAPS_OFFSCREENPLAIN,16,16);
  struct dd_surface *resident=(void *)image->owner;
  struct dd_device *device=root->owner;
  resident->resident_id=1; resident->resident_stale=1;
  unsigned enumerated=0;
  DDRESULT result=M(d3d,3,DDRESULT (*)(DD *,void *,void *))(d3d,no_hal_enum,&enumerated);
  fprintf(stderr,"TRACE public no HAL: EnumDevices hr=%08x callbacks=%u opens=%u reads=%u\n",
      (unsigned)result,enumerated,no_hal_opens,no_hal_reads);
  OK(result);assert(!enumerated);
  assert(no_hal_opens==1 && no_hal_reads==1 && no_hal_destroys==1 && !resident->resident_id);
  assert(!device->provider_root && !device->provider_ops && device->provider_refused);
  resident->resident_id=2; resident->resident_stale=1;
  static const DDGUID hal={0x84e63de0,0x46aa,0x11cf,{0x81,0x6f,0,0,0xc0,0x20,0x15,0x6e}};
  void *created=(void *)1;
  result=M(d3d,4,DDRESULT (*)(DD *,const DDGUID *,DD *,void **))(d3d,&hal,target,&created);
  assert(result==DDERR_OUTOFMEMORY && !created);
  unsigned formats=0;
  OK(M(d3d,6,DDRESULT (*)(DD *,const DDGUID *,void *,void *))(d3d,&hal,no_hal_zbuffer,&formats));
  assert(!formats);
  enumerated=0;
  OK(M(d3d,3,DDRESULT (*)(DD *,void *,void *))(d3d,no_hal_enum,&enumerated));
  assert(!enumerated);
  fprintf(stderr,"TRACE public no HAL: after CreateDevice/EnumZBufferFormats/EnumDevices opens=%u reads=%u\n",
      no_hal_opens,no_hal_reads);
  assert(no_hal_opens==1 && no_hal_reads==1 && resident->resident_id==2);
  /* A new display snapshot (cooperative flags) is a new question. */
  OK(M(root,20,DDRESULT (*)(DD *,uintptr_t,DWORD))(root,7,DDSCL_NORMAL|DDSCL_FPUSETUP));
  enumerated=0;
  OK(M(d3d,3,DDRESULT (*)(DD *,void *,void *))(d3d,no_hal_enum,&enumerated));
  OK(M(d3d,3,DDRESULT (*)(DD *,void *,void *))(d3d,no_hal_enum,&enumerated));
  assert(!enumerated && no_hal_opens==2 && no_hal_reads==2 && !resident->resident_id);
  R(image);R(target);R(d3d);R(root);dd_wine_proc=saved;
  assert(!dd_private_bytes && test_allocations==allocations && test_bytes==bytes);
  printf("PASS public no-HAL Wine provider: no enumerated devices, CreateDevice OUTOFMEMORY, "
      "%u provider opens and %u resident readbacks over 6 Direct3D calls and one cooperative change, clean teardown\n",
      no_hal_opens,no_hal_reads);
}
void public_bridge(void) {
  void *(*saved)(const char *)=dd_wine_proc;
  w32_ddraw_set_backend(&backend); dd_wine_proc=bridge_proc;
  unsigned changes=d3d_display_changes;
  long allocations=test_allocations, bytes=test_bytes;
  fprintf(stderr,"TRACE public bridge start\n");
  for(unsigned order=0;order<3;order++) {
    DD *root=0,*d3d=0,*device=0,*target,*texture,*returned=0,*identity=0;
    OK(DirectDrawCreateEx(0,(void **)&root,&dd_iids[3],0));
    OK(M(root,20,DDRESULT (*)(DD *,uintptr_t,DWORD))(root,7,order<2 ? DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN : DDSCL_NORMAL));
    if(order<2) OK(M(root,21,DDRESULT (*)(DD *,DWORD,DWORD,DWORD,DWORD,DWORD))(root,320,240,32,0,0));
    target=bridge_surface(root,DDSCAPS_3DDEVICE|DDSCAPS_VIDEOMEMORY,320,240);
    texture=bridge_surface(root,DDSCAPS_TEXTURE|DDSCAPS_SYSTEMMEMORY,16,16);
    DD *depth=0;
    DDDESC2 zd={.old={.size=sizeof(zd),.flags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,
        .width=320,.height=240,.caps=DDSCAPS_ZBUFFER|DDSCAPS_VIDEOMEMORY,.pixel={32,0x400,0,16,0,0xffff,0,0}}};
    OK(M(root,6,DDRESULT (*)(DD *,const DDDESC *,DD **,void *))(root,&zd.old,&depth,0));
    OK(M(target,3,DDRESULT (*)(DD *,DD *))(target,depth));R(depth);
    DDDESC2 target_desc={.old.size=sizeof(target_desc)};
    OK(M(target,22,DDRESULT (*)(DD *,DDDESC *))(target,&target_desc.old));
    assert(!target_desc.old.backbuffers && !(target_desc.old.flags & DDSD_BACKBUFFERCOUNT));
    test_fail_after=0; OK(Q(root,&dd_direct3d_iids[3],&d3d)); test_fail_after=-1;
    assert(!((struct dd_device *)root->owner)->provider_root);
    static const DDGUID hal={0x84e63de0,0x46aa,0x11cf,{0x81,0x6f,0,0,0xc0,0x20,0x15,0x6e}};
    fprintf(stderr,"TRACE public bridge creating device\n");
    OK(M(d3d,4,DDRESULT (*)(DD *,const DDGUID *,DD *,void **))(d3d,&hal,target,(void **)&device));
    fprintf(stderr,"TRACE public bridge created device\n");
    assert(device && device != target);
    concurrent.root=root; concurrent.device=device; concurrent.texture=texture; concurrent.ran=0;
    provider_format_contract(device,7,create_format,root);
    provider_depth_contract(d3d,7,create_format,root);
    assert(dd_private_bytes && ((struct dd_device *)root->owner)->provider_peak);
    DWORD memcaps= DDSCAPS_TEXTURE, total=0, available=0;
    OK(M(root,23,DDRESULT (*)(DD *,const DWORD *,DWORD *,DWORD *))(root,&memcaps,&total,&available));
    assert(total==dd_budget && available==dd_budget-dd_bytes-dd_private_bytes);
    OK(M(device,7,DDRESULT (*)(DD *,void **))(device,(void **)&returned)); assert(returned==d3d); R(returned);
    OK(M(device,9,DDRESULT (*)(DD *,void **))(device,(void **)&returned)); assert(returned==target); R(returned);
    OK(Q(device,&dd_unknown_iid,&identity)); assert(identity==device); R(identity);
    OK(M(device,35,DDRESULT (*)(DD *,DWORD,DD *))(device,0,texture));
    DWORD block=0;
    d3d_calloc_hook=concurrent_allocation;
    OK(M(device,42,DDRESULT (*)(DD *,DWORD,DWORD *))(device,1,&block));
    assert(!d3d_calloc_hook && concurrent.ran==1);
    DD *retained=0;
    OK(M(device,34,DDRESULT (*)(DD *,DWORD,void **))(device,0,(void **)&retained));
    assert(retained==texture); /* replaces the application ref released by worker */
    OK(M(device,35,DDRESULT (*)(DD *,DWORD,DD *))(device,0,0));
    R(texture); /* only the captured block retains its public identity */
    OK(M(device,39,DDRESULT (*)(DD *,DWORD))(device,block));
    OK(M(device,34,DDRESULT (*)(DD *,DWORD,void **))(device,0,(void **)&returned));
    assert(returned==texture); R(returned);
    OK(M(device,41,DDRESULT (*)(DD *,DWORD))(device,block));
    for (DWORD slot=39;slot<=41;slot++)
      assert(M(device,slot,DDRESULT (*)(DD *,DWORD))(device,0xffffffffu)==DDERR(2100));
    DD *foreign_root=0;
    OK(DirectDrawCreateEx(0,(void **)&foreign_root,&dd_iids[3],0));
    DD *foreign=bridge_surface(foreign_root,DDSCAPS_TEXTURE|DDSCAPS_SYSTEMMEMORY,16,16);
    assert(M(device,35,DDRESULT (*)(DD *,DWORD,DD *))(device,0,foreign)==DDERR_INVALIDPARAMS);
    R(foreign); R(foreign_root);
    struct {DWORD size,caps,fvf,count;} vbdesc={16,0,0x42,4};
    DD *failed=(void *)1;
    uint64_t reserved=dd_private_bytes;
    test_fail_after=0;
    DDRESULT failure=M(d3d,5,DDRESULT (*)(DD *,void *,void **,DWORD))(d3d,&vbdesc,(void **)&failed,0);
    test_fail_after=-1;
    assert(failure==DDERR_OUTOFMEMORY && !failed && dd_private_bytes==reserved);
    /* A recorded slot captures a replacement identity after the original
     * recording. Only that captured block keeps the replacement alive. */
    OK(M(device,22,DDRESULT (*)(DD *))(device));
    OK(M(device,35,DDRESULT (*)(DD *,DWORD,DD *))(device,1,texture));
    OK(M(device,23,DDRESULT (*)(DD *,DWORD *))(device,&block));
    DD *replacement=bridge_surface(root,DDSCAPS_TEXTURE|DDSCAPS_SYSTEMMEMORY,16,16);
    OK(M(device,35,DDRESULT (*)(DD *,DWORD,DD *))(device,1,replacement));
    OK(M(device,40,DDRESULT (*)(DD *,DWORD))(device,block));
    OK(M(device,35,DDRESULT (*)(DD *,DWORD,DD *))(device,1,0)); R(replacement);
    OK(M(device,39,DDRESULT (*)(DD *,DWORD))(device,block));
    OK(M(device,34,DDRESULT (*)(DD *,DWORD,void **))(device,1,(void **)&returned));
    assert(returned==replacement); R(returned);
    OK(M(device,34,DDRESULT (*)(DD *,DWORD,void **))(device,0,(void **)&returned));
    assert(returned==texture); R(returned);
    OK(M(device,41,DDRESULT (*)(DD *,DWORD))(device,block));
    OK(M(device,35,DDRESULT (*)(DD *,DWORD,DD *))(device,1,0));
    OK(M(device,10,DDRESULT (*)(DD *,DWORD,void *,DWORD,DWORD,float,DWORD))(device,0,0,1,0x123456,0.5f,0));
    if (!order) {
      struct {DWORD x,y,width,height;float min_z,max_z;} viewport={0,0,320,240,0,1};
      struct {float x,y,z,rhw;DWORD color;} vertices[]={
          {8,8,.25f,1,0xffffffffu},{80,8,.25f,1,0xffffffffu},
          {8,80,.25f,1,0xffffffffu},{80,80,.25f,1,0xffffffffu}};
      OK(M(device,13,DDRESULT (*)(DD *,void *))(device,&viewport));
      OK(M(device,20,DDRESULT (*)(DD *,DWORD,DWORD))(device,137,0)); /* LIGHTING */
      OK(M(device,20,DDRESULT (*)(DD *,DWORD,DWORD))(device,22,1)); /* CULL_NONE */
      d3d_native_start_scene();
      OK(M(device,5,DDRESULT (*)(DD *))(device));
      OK(M(device,25,DDRESULT (*)(DD *,DWORD,DWORD,void *,DWORD,DWORD))(device,5,0x44,vertices,4,0));
      OK(M(device,6,DDRESULT (*)(DD *))(device));
      d3d_scene_cost();
      d3d_native_application_readback(1);
    }
    DDDESC2 cpu={.old.size=sizeof(cpu)};
    OK(M(target,25,DDRESULT (*)(DD *,const RECT *,DDDESC *,DWORD,void *))(target,0,&cpu.old,DDLOCK_READONLY,0));
    assert(cpu.old.pixels && cpu.old.width==320 && cpu.old.height==240 && cpu.old.pitch>=1280);
    if (!order) for (DWORD y=0;y<240;y++) for(DWORD x=0;x<320;x++) {
      DWORD value;memcpy(&value,(char *)cpu.old.pixels+y*cpu.old.pitch+x*4,4);
      assert(value==0x0013579bu); /* Independent transport bytes, not GPU rasterization. */
    }
    OK(M(target,32,DDRESULT (*)(DD *,const void *))(target,0));
    if (!order) d3d_native_application_readback(0);
    if(order<2) {
    current.active=0;
    assert(M(device,10,DDRESULT (*)(DD *,DWORD,void *,DWORD,DWORD,float,DWORD))(device,0,0,1,0,0.5f,0)==DDERR_SURFACELOST);
    OK(M(device,34,DDRESULT (*)(DD *,DWORD,void **))(device,0,(void **)&returned));assert(returned==texture);R(returned);
    struct dd_lease grant;
    OK(bridge_lease(7,320,240,32,&grant));
    OK(M(root,25,DDRESULT (*)(DD *))(root));
    OK(M(device,10,DDRESULT (*)(DD *,DWORD,void *,DWORD,DWORD,float,DWORD))(device,0,0,1,0x654321,0.5f,0));
    OK(M(device,9,DDRESULT (*)(DD *,void **))(device,(void **)&returned));assert(returned==target);R(returned);
    }
    OK(M(device,22,DDRESULT (*)(DD *))(device));
    DD *unfinished=bridge_surface(root,DDSCAPS_TEXTURE|DDSCAPS_SYSTEMMEMORY,16,16);
    OK(M(device,35,DDRESULT (*)(DD *,DWORD,DD *))(device,2,unfinished)); R(unfinished);
    /* Destruction also releases a recording that never reaches EndStateBlock. */
    if(order==1) {R(root);R(d3d);R(target);}
    R(device);
    if(order!=1) {R(target);R(d3d);R(root);}
    assert(!dd_devices && !w32_ddraw_surface_bytes() && !dd_private_bytes);
    assert(d3d_display_changes==changes && !current.active);
  }
  for(unsigned version=1;version<=3;version++) {
    fprintf(stderr,"TRACE public legacy version %u\n",version);
    DD *first=0,*root=0,*d3d=0,*device=0,*target=0,*texture=0,*alias=0,*returned=0;
    OK(DirectDrawCreate(0,&first,0));
    if(version==1) root=first;
    else {OK(Q(first,&dd_iids[2],&root));R(first);}
    OK(M(root,20,DDRESULT (*)(DD *,uintptr_t,DWORD))(root,7,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
    if(root->generation==1) OK(M(root,21,DDRESULT (*)(DD *,DWORD,DWORD,DWORD))(root,320,240,32));
    else OK(M(root,21,DDRESULT (*)(DD *,DWORD,DWORD,DWORD,DWORD,DWORD))(root,320,240,32,0,0));
    target=bridge_surface(root,DDSCAPS_3DDEVICE|DDSCAPS_VIDEOMEMORY,320,240);
    texture=bridge_surface(root,DDSCAPS_TEXTURE|DDSCAPS_SYSTEMMEMORY,16,16);
    OK(Q(root,&dd_direct3d_iids[version-1],&d3d));
    static const DDGUID hal={0x84e63de0,0x46aa,0x11cf,{0x81,0x6f,0,0,0xc0,0x20,0x15,0x6e}};
    if(version==1) OK(Q(target,&hal,&device));
    else if(version==2) OK(M(d3d,8,DDRESULT (*)(DD *,const DDGUID *,DD *,void **))(d3d,&hal,target,(void **)&device));
    else OK(M(d3d,8,DDRESULT (*)(DD *,const DDGUID *,DD *,void **,void *))(d3d,&hal,target,(void **)&device,0));
    provider_format_contract(device,version,create_format,root);
    if (version==3) provider_depth_contract(d3d,3,create_format,root);
    const DDGUID tex1={0x2cdcd9e0,0x25a0,0x11cf,{0xa3,0x1a,0,0xaa,0,0xb9,0x33,0x56}};
    const DDGUID tex2={0x93281502,0x8cf8,0x11d0,{0x89,0xab,0,0xa0,0xc9,5,0x41,0x29}};
    OK(Q(texture,version==1?&tex1:&tex2,&alias));
    OK(Q(alias,&dd_unknown_iid,&returned));assert(returned==&((struct dd_surface *)texture->owner)->base.interfaces[0]);R(returned);
    OK(Q(device,&dd_unknown_iid,&returned));
    if(version==1)assert(returned==&((struct dd_surface *)target->owner)->base.interfaces[0]);
    R(returned);
    DWORD handle=0;
    DD *handle_device=device;
    if(version==3) {
      static const DDGUID device2={0x93281501,0x8cf8,0x11d0,{0x89,0xab,0,0xa0,0xc9,5,0x41,0x29}};
      OK(Q(device,&device2,&handle_device));
    }
    OK(M(alias,version==1?4:3,DDRESULT (*)(DD *,DD *,DWORD *))(alias,handle_device,&handle));assert(handle);
    if(version==3) R(handle_device);
    if(version==2) OK(M(device,23,DDRESULT (*)(DD *,DWORD,DWORD))(device,1,handle));
    if(version==3) {
      OK(M(device,38,DDRESULT (*)(DD *,DWORD,DD *))(device,0,alias));
      OK(M(device,37,DDRESULT (*)(DD *,DWORD,void **))(device,0,(void **)&returned));assert(returned==alias);R(returned);
    }
    OK(M(device,version==1?21:version==2?12:11,DDRESULT (*)(DD *,void **))(device,(void **)&returned));assert(returned==d3d);R(returned);
    DD *viewport=0,*material=0;
    OK(M(d3d,version==1?7:6,DDRESULT (*)(DD *,void **,void *))(d3d,(void **)&viewport,0));
    OK(M(d3d,version==1?6:5,DDRESULT (*)(DD *,void **,void *))(d3d,(void **)&material,0));
    OK(M(material,version==1?6:5,DDRESULT (*)(DD *,DD *,DWORD *))(material,device,&handle));
    OK(M(device,version==1?9:version==2?6:5,DDRESULT (*)(DD *,DD *))(device,viewport));
    OK(M(device,version==1?11:version==2?8:7,DDRESULT (*)(DD *,DD *,void **,DWORD))(
        device,viewport,(void **)&returned,2)); assert(returned==viewport);
    R(viewport); R(material); /* the device retains the public viewport */
    R(alias);R(texture);R(root);R(d3d);R(target);R(device);
    assert(!dd_devices && !w32_ddraw_surface_bytes() && !dd_private_bytes && !current.active);
    fprintf(stderr,"TRACE public legacy %u allocations %ld bytes %ld\n",version,test_allocations-allocations,test_bytes-bytes);
  }
  dd_wine_proc=saved;
  fprintf(stderr,"TRACE public bridge allocation delta %ld bytes %ld\n",test_allocations-allocations,test_bytes-bytes);
  assert(test_allocations==allocations && test_bytes==bytes);
  d3d_native_no_gpu_client();
  puts("PASS public Wine bridge: live targets/textures before QI, canonical getters, captured texture survives application Release, both release orders, single display owner");
}

/* The public chain reaches the actual Wine/Mesa selected-plane presenter.
 * The DRM boundary validates packets/planes/costs; it does not rasterize. */
void public_presentation(void) {
  void *(*saved)(const char *)=dd_wine_proc;
  w32_ddraw_set_backend(&backend); dd_wine_proc=bridge_proc;
  long allocations=test_allocations, bytes=test_bytes;
  unsigned changes=d3d_display_changes;
  DD *root=0,*primary=0,*target=0,*d3d=0,*device=0,*texture=0;
  OK(DirectDrawCreateEx(0,(void **)&root,&dd_iids[3],0));
  OK(M(root,20,DDRESULT (*)(DD *,uintptr_t,DWORD))(root,7,d3d_windowed ? DDSCL_NORMAL : DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
  if (!d3d_windowed) OK(M(root,21,DDRESULT (*)(DD *,DWORD,DWORD,DWORD,DWORD,DWORD))(
      root,d3d_mode_w,d3d_mode_h,d3d_native_color_bits(),0,0));
  DDDESC2 pd={.old={.size=sizeof(pd),.flags=DDSD_CAPS,.caps=DDSCAPS_PRIMARYSURFACE|DDSCAPS_3DDEVICE}};
  if (!d3d_windowed) {
    pd.old.flags |= DDSD_BACKBUFFERCOUNT; pd.old.backbuffers=1;
    pd.old.caps |= DDSCAPS_COMPLEX|DDSCAPS_FLIP;
  }
  OK(M(root,6,DDRESULT (*)(DD *,const DDDESC *,DD **,void *))(root,&pd.old,&primary,0));
  if (!d3d_windowed) {
    DWORD caps=DDSCAPS_BACKBUFFER;
    OK(M(primary,12,DDRESULT (*)(DD *,const DWORD *,DD **))(primary,&caps,&target));
  } else {
    DDDESC2 desc={.old={.size=sizeof(desc),.flags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT,
        .width=d3d_mode_w,.height=d3d_mode_h,.caps=DDSCAPS_3DDEVICE|DDSCAPS_VIDEOMEMORY}};
    OK(M(root,6,DDRESULT (*)(DD *,const DDDESC *,DD **,void *))(root,&desc.old,&target,0));
    DD *clipper=0;
    OK(DirectDrawCreateClipper(0,&clipper,0));
    OK(M(clipper,8,DDRESULT (*)(DD *,DWORD,uintptr_t))(clipper,0,7));
    OK(M(primary,28,DDRESULT (*)(DD *,DD *))(primary,clipper)); R(clipper);
  }
  texture=bridge_surface(root,DDSCAPS_TEXTURE|DDSCAPS_SYSTEMMEMORY,16,16);
  OK(Q(root,&dd_direct3d_iids[3],&d3d));
  static const DDGUID hal={0x84e63de0,0x46aa,0x11cf,{0x81,0x6f,0,0,0xc0,0x20,0x15,0x6e}};
  DDRESULT created=M(d3d,4,DDRESULT (*)(DD *,const DDGUID *,DD *,void **))(d3d,&hal,target,(void **)&device);
  /* fx-d3d89: a windowed device is refused only where the family does not
   * render windows (mesa_common.inc d3d_native_window_rendering; Savage at
   * 16 bpp too since fx-gpuhist round 22/25, opengl32 gl_module_window16). */
  if (d3d_windowed && !d3d_native_window_rendering()) {
    assert(created<0 && !device);
    R(root); R(d3d); R(texture); R(target); R(primary);
    assert(!dd_devices && !dd_bytes && !dd_private_bytes && !current.active);
    assert(test_allocations==allocations && test_bytes==bytes && d3d_display_changes==changes);
    d3d_native_no_gpu_client(); dd_wine_proc=saved;
    puts("PASS public Wine presentation: window device refused without windowed rendering, unchanged display and no GPU client");
    return;
  }
  OK(created);
  OK(M(device,35,DDRESULT (*)(DD *,DWORD,DD *))(device,0,texture));
  struct {DWORD x,y,width,height;float min_z,max_z;} viewport={0,0,d3d_mode_w,d3d_mode_h,0,1};
  struct {float x,y,z,rhw;DWORD color;float u,v;} vertices[]={
      {8,8,.25f,1,0xffffffffu,0,0},{80,8,.25f,1,0xffffffffu,1,0},
      {8,80,.25f,1,0xffffffffu,0,1},{80,80,.25f,1,0xffffffffu,1,1}};
  OK(M(device,13,DDRESULT (*)(DD *,void *))(device,&viewport));
  OK(M(device,20,DDRESULT (*)(DD *,DWORD,DWORD))(device,137,0));
  OK(M(device,20,DDRESULT (*)(DD *,DWORD,DWORD))(device,22,1));
  for (unsigned frame=0;frame<4;frame++) {
    if (frame==2 && !d3d_windowed) {
      current.active=0;
      assert(M(device,10,DDRESULT (*)(DD *,DWORD,void *,DWORD,DWORD,float,DWORD))(device,0,0,1,0,1,0)==DDERR_SURFACELOST);
      struct dd_lease grant;
      OK(bridge_lease(7,d3d_mode_w,d3d_mode_h,d3d_native_color_bits(),&grant));
      OK(M(root,25,DDRESULT (*)(DD *))(root));
    }
    d3d_native_start_scene();
    OK(M(device,10,DDRESULT (*)(DD *,DWORD,void *,DWORD,DWORD,float,DWORD))(device,0,0,1,frame*0x102030,1,0));
    OK(M(device,5,DDRESULT (*)(DD *))(device));
    if (!frame) {
      concurrent.root=root; concurrent.device=device; concurrent.texture=texture; concurrent.ran=0;
      d3d_calloc_hook=concurrent_allocation;
    }
    OK(M(device,25,DDRESULT (*)(DD *,DWORD,DWORD,void *,DWORD,DWORD))(device,5,0x144,vertices,4,0));
    if (!frame) {
      assert(!d3d_calloc_hook && concurrent.ran==1);
      DD *retained=0;
      OK(M(device,34,DDRESULT (*)(DD *,DWORD,void **))(device,0,(void **)&retained));
      assert(retained==texture);
    }
    OK(M(device,6,DDRESULT (*)(DD *))(device));
    d3d_scene_cost();
    unsigned before=d3d_native_selected_presents(), presented=d3d_native_presents();
    if (!d3d_windowed) {
      d3d_native_check_draw(!(frame&1));
      if (!frame) {
        void *front=((struct dd_surface *)primary->owner)->dib.bits;
        d3d_native_fail_present(1);
        assert(M(primary,11,DDRESULT (*)(DD *,DD *,DWORD))(primary,target,DDFLIP_NOVSYNC)<0);
        d3d_native_fail_present(0);
        assert(((struct dd_surface *)primary->owner)->dib.bits==front && d3d_native_presents()==presented);
      }
      OK(M(primary,11,DDRESULT (*)(DD *,DD *,DWORD))(primary,frame&1 ? 0 : target,DDFLIP_NOVSYNC));
      d3d_native_check_flip(before,!(frame&1));
    } else {
      RECT area={0,0,d3d_mode_w,d3d_mode_h};
      OK(M(primary,5,DDRESULT (*)(DD *,const RECT *,DD *,const RECT *,DWORD,const DDFX *))(
          primary,&area,target,0,DDBLT_WAIT,0));
    }
    assert(d3d_native_presents()==presented+1);
    d3d_scene_cost();
    DD *returned=0;
    OK(M(device,9,DDRESULT (*)(DD *,void **))(device,(void **)&returned)); assert(returned==target); R(returned);
  }
  if (!d3d_windowed) {
    unsigned presented=d3d_native_presents();
    OK(M(device,8,DDRESULT (*)(DD *,DD *,DWORD))(device,primary,0));
    OK(M(device,10,DDRESULT (*)(DD *,DWORD,void *,DWORD,DWORD,float,DWORD))(device,0,0,1,0,1,0));
    OK(M(device,5,DDRESULT (*)(DD *))(device));
    OK(M(device,25,DDRESULT (*)(DD *,DWORD,DWORD,void *,DWORD,DWORD))(device,5,0x144,vertices,4,0));
    OK(M(device,6,DDRESULT (*)(DD *))(device));
    w32_ddraw_tick();
    assert(d3d_native_presents()==presented);
    d3d_scene_cost();
    OK(M(device,8,DDRESULT (*)(DD *,DD *,DWORD))(device,target,0));
  }
  printf("PASS public Wine presentation: %ux%ux%u %s, four GPU presents, zero attachment transfers/software spans, peak_storage=%llu\n",
      d3d_mode_w,d3d_mode_h,d3d_native_color_bits(),d3d_windowed ? "window Blt" : "Flip/regrant/rejected-present rollback",
      (unsigned long long)dd_storage_peak);
  if (d3d_windowed) d3d_native_public_teardown(1);
  R(root); R(d3d); R(texture); R(target); R(primary); R(device);
  if (d3d_windowed) d3d_native_public_teardown(0);
  assert(!dd_devices && !dd_bytes && !dd_private_bytes && !current.active);
  assert(test_allocations==allocations && test_bytes==bytes && d3d_display_changes==changes);
  d3d_native_no_gpu_client(); dd_wine_proc=saved;
}
