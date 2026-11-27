/* Authored public objects calling the actual Wine provider, native host.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/ddraw/internal.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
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
const struct dd_backend dd_native_backend = {0};
void dd_native_start(void) {}
void dd_native_stop(void) {}
void dd_native_frame_release(void) {}
DDRESULT dd_native_exclusive_window(uintptr_t h,BOOL c) {(void)h;(void)c;return 0;}
DDRESULT dd_native_fullscreen_window(uintptr_t h,DWORD w,DWORD y) {(void)h;(void)w;(void)y;return 0;}
DDRESULT dd_native_window_mode(uintptr_t h,DWORD w,DWORD y) {(void)h;(void)w;(void)y;return 0;}
BOOL dd_native_window_live(uintptr_t h) {return !!h;}
void dd_native_record_modes(DWORD g,DWORD f,DWORD w,DWORD h,DWORD b,DWORD n,DWORD s)
{(void)g;(void)f;(void)w;(void)h;(void)b;(void)n;(void)s;}
static struct dd_lease current;
static BOOL bridge_display(struct dd_display *d) {
  *d=(struct dd_display){.width=320,.height=240,.bpp=32,.vram=32*1024*1024,
      .count=1,.modes={{320,240,32}}}; return 1;
}
static DDRESULT bridge_lease(uintptr_t h,DWORD w,DWORD y,DWORD b,struct dd_lease *l) {
  assert(h==7); current=(struct dd_lease){1,current.token+1,current.generation+1,w,y,b,w*(b/8),0}; *l=current; return 0;
}
static void bridge_revoke(uintptr_t h) {(void)h;current.active=0;}
static void bridge_poll(uintptr_t h,struct dd_lease *l) {(void)h;*l=current;}
static uint64_t bridge_clock(void) {struct timespec t;assert(!clock_gettime(CLOCK_MONOTONIC,&t));return t.tv_sec*1000000000ull+t.tv_nsec;}
static const struct dd_backend backend={.display=bridge_display,.lease=bridge_lease,
    .release=bridge_revoke,.poll=bridge_poll,.clock_ns=bridge_clock};
static void *bridge_proc(const char *name) {
  assert(!strcmp(name,"ciuki_ddraw_provider")); return ddraw_native_ciuki_ddraw_provider;
}
static DD *bridge_surface(DD *root,DWORD caps,DWORD w,DWORD h) {
  DDDESC2 desc={.old={.size=root->generation >= 4 ? sizeof(desc) : sizeof(desc.old),.flags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,
      .width=w,.height=h,.caps=caps,.pixel={32,DDPF_RGB,0,32,0xff0000,0xff00,0xff,0}}};
  DD *s=0; OK(M(root,6,DDRESULT (*)(DD *,const DDDESC *,DD **,void *))(root,&desc.old,&s,0)); return s;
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
    OK(M(device,7,DDRESULT (*)(DD *,void **))(device,(void **)&returned)); assert(returned==d3d); R(returned);
    OK(M(device,9,DDRESULT (*)(DD *,void **))(device,(void **)&returned)); assert(returned==target); R(returned);
    OK(Q(device,&dd_unknown_iid,&identity)); assert(identity==device); R(identity);
    OK(M(device,35,DDRESULT (*)(DD *,DWORD,DD *))(device,0,texture));
    DWORD block=0; OK(M(device,42,DDRESULT (*)(DD *,DWORD,DWORD *))(device,1,&block));
    OK(M(device,35,DDRESULT (*)(DD *,DWORD,DD *))(device,0,0));
    R(texture); /* only the captured block retains its public identity */
    OK(M(device,39,DDRESULT (*)(DD *,DWORD))(device,block));
    OK(M(device,34,DDRESULT (*)(DD *,DWORD,void **))(device,0,(void **)&returned));
    assert(returned==texture); R(returned);
    OK(M(device,41,DDRESULT (*)(DD *,DWORD))(device,block));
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
    assert(!dd_devices && !w32_ddraw_surface_bytes());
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
    assert(!dd_devices && !w32_ddraw_surface_bytes() && !current.active);
    fprintf(stderr,"TRACE public legacy %u allocations %ld bytes %ld\n",version,test_allocations-allocations,test_bytes-bytes);
  }
  dd_wine_proc=saved;
  fprintf(stderr,"TRACE public bridge allocation delta %ld bytes %ld\n",test_allocations-allocations,test_bytes-bytes);
  assert(test_allocations==allocations && test_bytes==bytes);
  d3d_native_no_gpu_client();
  puts("PASS public Wine bridge: live targets/textures before QI, canonical getters, captured texture survives application Release, both release orders, single display owner");
}
