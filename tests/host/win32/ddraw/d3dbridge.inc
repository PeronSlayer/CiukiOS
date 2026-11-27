/* Independent provider: all received object pointers have private layouts.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct pb_block { unsigned used,mask; struct provider_fake *texture[8]; };
struct pb_device {
  struct provider_fake base;
  struct provider_fake *target,*textures[8];
  struct pb_block blocks[16],recording;
  unsigned recording_on;
};
static unsigned pb_devices,pb_calls,pb_clears;
static const DDGUID pb_device_iid={0xf5049e79,0x4861,0x11d2,{0xa4,7,0,0xa0,0xc9,6,0x29,0xa8}};
static const DDGUID pb_hal={0x84e63de0,0x46aa,0x11cf,{0x81,0x6f,0,0,0xc0,0x20,0x15,0x6e}};
static DDRESULT pb_query(void *v,const void *iid,void **out) {
  struct provider_fake *p=v; assert(p && p->magic==0xc10c1u); *out=0;
  BOOL supported=dd_equal(iid,&dd_unknown_iid);
  if(p->kind==1) supported|=dd_equal(iid,&dd_direct3d_iids[3]);
  if(p->kind==6) supported|=dd_equal(iid,&pb_device_iid);
  if(p->kind==2) for(unsigned i=0;i<5;i++) supported|=dd_equal(iid,&dd_surface_iids[i]);
  if(!supported)return D3D_REFUSED;
  p->refs++;*out=p;return 0;
}
static void pb_replace(struct provider_fake **slot,struct provider_fake *p) {
  if(p) {pv_checked(p,2);p->refs++;}
  struct provider_fake *old=*slot;*slot=p;
  if(old)pv_release(old);
}
static void pb_block_clear(struct pb_block *b) {
  for(unsigned i=0;i<8;i++)pb_replace(&b->texture[i],0);
  b->mask=b->used=0;
}
static void pb_capture(struct pb_block *b,struct pb_device *d) {
  for(unsigned i=0;i<8;i++)if(b->mask&(1u<<i))pb_replace(&b->texture[i],d->textures[i]);
}
static void pb_destroy(struct provider_fake *p) {
  struct pb_device *d=(void *)p;
  for(unsigned i=0;i<16;i++)pb_block_clear(&d->blocks[i]);
  pb_block_clear(&d->recording);
  for(unsigned i=0;i<8;i++)pb_replace(&d->textures[i],0);
  pb_replace(&d->target,0);pv_release(d->base.root);pb_devices--;
}
static struct pb_device *pb_checked(void *v) {
  struct pb_device *d=v;pv_checked(v,6);assert(d->base.root->kind==1);
  /* The authored root is pinned/busy, but its mutex must be available. */
  pthread_t thread;assert(!pthread_create(&thread,0,pv_lock_thread,0));assert(!pthread_join(thread,0));
  pb_calls++;return d;
}
static const void *const pb_device_vt[];
static DDRESULT API pb_create(void *v,const DDGUID *iid,void *target,void **out) {
  struct provider_fake *root=pv_checked(v,1),*surface=pv_checked(target,2);
  assert(dd_equal(iid,&pb_hal) && surface->root==root);*out=0;
  if(pv_fail==7)return DDERR_OUTOFMEMORY;
  struct pb_device *d=calloc(1,sizeof(*d));assert(d);
  d->base=(struct provider_fake){.vt=pb_device_vt,.refs=1,.magic=0xc10c1u,.kind=6,.root=root};
  root->refs++;pb_replace(&d->target,surface);*out=d;pv_live++;pv_views++;pb_devices++;return 0;
}
static DDRESULT API pb_get_root(void *v,void **out) {
  struct pb_device *d=pb_checked(v);*out=d->base.root;d->base.root->refs++;return 0;
}
static DDRESULT API pb_get_target(void *v,void **out) {
  struct pb_device *d=pb_checked(v);*out=d->target;d->target->refs++;return 0;
}
static DDRESULT API pb_set_target(void *v,void *target,DWORD flags) {
  struct pb_device *d=pb_checked(v);assert(!flags);pv_checked(target,2);
  assert(((struct provider_fake *)target)->root==d->base.root);pb_replace(&d->target,target);return 0;
}
static DDRESULT API pb_set_texture(void *v,DWORD stage,void *texture) {
  struct pb_device *d=pb_checked(v);if(stage>=8)return DDERR_INVALIDPARAMS;
  if(texture)assert(pv_checked(texture,2)->root==d->base.root);
  if(d->recording_on) {pb_replace(&d->recording.texture[stage],texture);d->recording.mask|=1u<<stage;}
  else pb_replace(&d->textures[stage],texture);
  return 0;
}
static DDRESULT API pb_get_texture(void *v,DWORD stage,void **out) {
  struct pb_device *d=pb_checked(v);*out=0;if(stage>=8)return DDERR_INVALIDPARAMS;
  if((*out=d->textures[stage]))d->textures[stage]->refs++;return 0;
}
static DDRESULT API pb_begin(void *v) {
  struct pb_device *d=pb_checked(v);if(d->recording_on)return DDERR_INVALIDPARAMS;
  d->recording_on=1;return 0;
}
static DDRESULT API pb_end(void *v,DWORD *handle) {
  struct pb_device *d=pb_checked(v);if(!d->recording_on || !handle)return DDERR_INVALIDPARAMS;
  for(unsigned i=1;i<16;i++)if(!d->blocks[i].used) {
    d->blocks[i]=d->recording;d->blocks[i].used=1;memset(&d->recording,0,sizeof(d->recording));
    d->recording_on=0;*handle=i;return 0;
  }
  return DDERR_OUTOFMEMORY;
}
static DDRESULT API pb_create_block(void *v,DWORD type,DWORD *handle) {
  struct pb_device *d=pb_checked(v);if(!handle || type<1 || type>3)return DDERR_INVALIDPARAMS;
  for(unsigned i=1;i<16;i++)if(!d->blocks[i].used) {
    struct pb_block *b=&d->blocks[i];b->used=1;b->mask=type==1?255:0;pb_capture(b,d);*handle=i;return 0;
  }
  return DDERR_OUTOFMEMORY;
}
static DDRESULT API pb_capture_block(void *v,DWORD handle) {
  struct pb_device *d=pb_checked(v);if(handle>=16 || !d->blocks[handle].used)return DDERR_INVALIDPARAMS;
  pb_capture(&d->blocks[handle],d);return 0;
}
static DDRESULT API pb_apply(void *v,DWORD handle) {
  struct pb_device *d=pb_checked(v);if(handle>=16 || !d->blocks[handle].used)return DDERR_INVALIDPARAMS;
  for(unsigned i=0;i<8;i++)if(d->blocks[handle].mask&(1u<<i))pb_replace(&d->textures[i],d->blocks[handle].texture[i]);
  return 0;
}
static DDRESULT API pb_delete(void *v,DWORD handle) {
  struct pb_device *d=pb_checked(v);if(handle>=16 || !d->blocks[handle].used)return DDERR_INVALIDPARAMS;
  pb_block_clear(&d->blocks[handle]);return 0;
}
static DDRESULT API pb_clear(void *v,DWORD count,void *rects,DWORD flags,DWORD color,float depth,DWORD stencil) {
  struct pb_device *d=pb_checked(v);assert(!count && !rects && flags==1 && depth==0 && !stencil);
  /* Independent software oracle, not the production DIB helpers. */
  for(unsigned y=0;y<d->target->height;y++)for(unsigned x=0;x<d->target->width;x++) {
    uint32_t p=color;memcpy(d->target->pixels+(y*d->target->width+x)*4,&p,4);
  }
  pb_clears++;return 0;
}
static const void *const pb_root_vt[12]={[4]=pb_create};
static DWORD API pb_add(void *v) {struct provider_fake *p=v;assert(p->magic==0xc10c1u);return ++p->refs;}
static const void *const pb_device_vt[49]={
  [1]=pb_add,
  [7]=pb_get_root,[8]=pb_set_target,[9]=pb_get_target,[10]=pb_clear,
  [22]=pb_begin,[23]=pb_end,[34]=pb_get_texture,[35]=pb_set_texture,
  [39]=pb_apply,[40]=pb_capture_block,[41]=pb_delete,[42]=pb_create_block};
#define PB_SET(d,s,t) METHOD(d,35,DDRESULT (*)(DD *,DWORD,DD *))(d,s,t)
#define PB_GET(d,s,t) METHOD(d,34,DDRESULT (*)(DD *,DWORD,void **))(d,s,(void **)(t))
#define PB_SB(d,n,h) METHOD(d,n,DDRESULT (*)(DD *,DWORD))(d,h)
static void public_bridge_fake(void) {
  void *(*saved)(const char *)=dd_wine_proc;pv_setup();pv_bridge=1;
  for(unsigned order=0;order<2;order++) {
    DD *root=device(),*d3d=0,*device3d=0,*returned=0;
    DD *target=surface(root,13,9,32,DDSCAPS_3DDEVICE|DDSCAPS_SYSTEMMEMORY);
    DD *texture=surface(root,13,9,32,DDSCAPS_TEXTURE|DDSCAPS_SYSTEMMEMORY);
    assert(Q(root,&dd_direct3d_iids[3],&d3d)==0 && !pv_live);
    pv_fail=7; device3d=(void *)1;
    assert(METHOD(d3d,4,DDRESULT (*)(DD *,const DDGUID *,DD *,void **))(d3d,&pb_hal,target,(void **)&device3d)==DDERR_OUTOFMEMORY && !device3d);
    pv_fail=0; host_fail_after=0; device3d=(void *)1;
    assert(METHOD(d3d,4,DDRESULT (*)(DD *,const DDGUID *,DD *,void **))(d3d,&pb_hal,target,(void **)&device3d)==DDERR_OUTOFMEMORY && !device3d && !pb_devices);
    host_fail_after=-1;
    assert(METHOD(d3d,4,DDRESULT (*)(DD *,const DDGUID *,DD *,void **))(d3d,&pb_hal,target,(void **)&device3d)==0);
    assert(pb_devices==1);
    assert(METHOD(device3d,7,DDRESULT (*)(DD *,void **))(device3d,(void **)&returned)==0 && returned==d3d);RELEASE(returned);
    assert(METHOD(device3d,9,DDRESULT (*)(DD *,void **))(device3d,(void **)&returned)==0 && returned==target);RELEASE(returned);
    assert(PB_SET(device3d,0,texture)==0);
    DWORD block=0;assert(METHOD(device3d,42,DDRESULT (*)(DD *,DWORD,DWORD *))(device3d,1,&block)==0);
    assert(PB_SET(device3d,0,0)==0);RELEASE(texture);
    assert(PB_SB(device3d,39,block)==0 && PB_GET(device3d,0,&returned)==0 && returned==texture);RELEASE(returned);
    assert(PB_SB(device3d,41,block)==0);
    /* Recording retains selected slots only. Capture replaces those slots
     * with references acquired before the previous identities can disappear. */
    assert(METHOD(device3d,22,DDRESULT (*)(DD *))(device3d)==0);
    assert(PB_SET(device3d,1,texture)==0);
    assert(METHOD(device3d,23,DDRESULT (*)(DD *,DWORD *))(device3d,&block)==0);
    DD *next=surface(root,13,9,32,DDSCAPS_TEXTURE|DDSCAPS_SYSTEMMEMORY);
    assert(PB_SET(device3d,1,next)==0);
    assert(PB_SB(device3d,40,block)==0);
    assert(PB_SET(device3d,0,0)==0 && PB_SET(device3d,1,0)==0);RELEASE(next);
    assert(PB_SB(device3d,39,block)==0);
    assert(PB_GET(device3d,0,&returned)==0 && !returned);
    assert(PB_GET(device3d,1,&returned)==0 && returned==next);RELEASE(returned);
    assert(PB_SB(device3d,41,block)==0);
    assert(METHOD(device3d,10,DDRESULT (*)(DD *,DWORD,void *,DWORD,DWORD,float,DWORD))(
        device3d,0,0,1,0x123456,0,0)==0);
    DDDESC2 lock={.old.size=sizeof(lock)};
    assert(LOCK(target,0,&lock.old,DDLOCK_READONLY)==0);
    for(unsigned y=0;y<9;y++)for(unsigned x=0;x<13;x++) {
      uint32_t value;memcpy(&value,(uint8_t *)lock.old.pixels+y*lock.old.pitch+x*4,4);assert(value==0x123456);
    }
    assert(UNLOCK(target,0)==0);
    /* Reverse results and failures never publish a private object. */
    DD *other=device(),*foreign=surface(other,13,9,32,DDSCAPS_TEXTURE|DDSCAPS_SYSTEMMEMORY);
    assert(PB_SET(device3d,0,foreign)==DDERR_INVALIDPARAMS);RELEASE(foreign);RELEASE(other);
    assert(METHOD(device3d,22,DDRESULT (*)(DD *))(device3d)==0);
    DD *recorded=surface(root,13,9,32,DDSCAPS_TEXTURE|DDSCAPS_SYSTEMMEMORY);
    assert(PB_SET(device3d,2,recorded)==0); RELEASE(recorded); /* unfinished recording */
    if(order) {RELEASE(root);RELEASE(d3d);RELEASE(target);}
    RELEASE(device3d);
    if(!order) {RELEASE(target);RELEASE(d3d);RELEASE(root);}
    assert(!pv_live && !pb_devices);exit_clean();
  }
  {
    DD *root=device(),*d3d=0,*device3d=0,*primary=0,*back=0;
    assert(COOP(root,1,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN)==0 && SETMODE(root,320,200,32)==0);
    DDDESC2 desc={.old={.size=sizeof(desc),.flags=DDSD_CAPS|DDSD_BACKBUFFERCOUNT,.backbuffers=1,
        .caps=DDSCAPS_PRIMARYSURFACE|DDSCAPS_FLIP|DDSCAPS_COMPLEX|DDSCAPS_3DDEVICE}};
    assert(CREATE(root,&desc.old,&primary)==0);
    DWORD cap=DDSCAPS_BACKBUFFER;assert(ATTACHED(primary,&cap,&back)==0);
    assert(Q(root,&dd_direct3d_iids[3],&d3d)==0);
    assert(METHOD(d3d,4,DDRESULT (*)(DD *,const DDGUID *,DD *,void **))(d3d,&pb_hal,back,(void **)&device3d)==0);
    struct dd_surface *s=back->owner;
    assert(METHOD(device3d,10,DDRESULT (*)(DD *,DWORD,void *,DWORD,DWORD,float,DWORD))(
        device3d,0,0,1,0xabcdef,0,0)==0);
    assert(FLIP(primary,back,DDFLIP_WAIT)==0);
    DDDESC2 locked={.old.size=sizeof(locked)};assert(LOCK(primary,0,&locked.old,DDLOCK_READONLY)==0);
    for(unsigned y=0;y<200;y++)for(unsigned x=0;x<320;x++) {
      uint32_t pixel;memcpy(&pixel,(uint8_t *)locked.old.pixels+y*locked.old.pitch+x*4,4);assert(pixel==0xabcdef);
    }
    assert(UNLOCK(primary,0)==0);
    /* The same public back-buffer identity now owns the old front bytes.
     * Rebinding uploads those bytes before another private read. */
    void *view=0;assert(pv_view(root,back,&view)==0);
    assert(!memcmp(((struct provider_fake *)view)->pixels,s->dib.bits,320*200*4));
    RELEASE(root);RELEASE(d3d);RELEASE(back);RELEASE(device3d);RELEASE(primary);
    assert(!pv_live && !pb_devices);exit_clean();
  }
  {
    DD *root=device(),*d3d=0,*device3d=0;
    DD *target=surface(root,13,9,32,DDSCAPS_3DDEVICE|DDSCAPS_SYSTEMMEMORY);
    assert(Q(root,&dd_direct3d_iids[3],&d3d)==0);
    assert(METHOD(d3d,4,DDRESULT (*)(DD *,const DDGUID *,DD *,void **))(d3d,&pb_hal,target,(void **)&device3d)==0);
    const DDGUID key={0x101,2,3,{4}};
    assert(METHOD(target,40,DDRESULT (*)(DD *,const DDGUID *,void *,DWORD,DWORD))(
        target,&key,device3d,sizeof(void *),DDSPD_IUNKNOWNPOINTER)==0);
    RELEASE(root);RELEASE(d3d);RELEASE(device3d);RELEASE(target);
    /* The private-data/device/target cycle must be broken before wrappers
     * are forced away, so no late IUnknown Release uses retired storage. */
    exit_clean();assert(!pv_live && !pb_devices);
  }
  pv_bridge=0;dd_wine_proc=saved;
  assert(pb_clears==3 && pb_calls);
  printf("TRACE public bridge transfer costs: uploads=%u bytes=%llu downloads=%u bytes=%llu (CPU synchronization, not a no-software-span gate)\n",pv_uploads,(unsigned long long)pv_upload_bytes,pv_downloads,(unsigned long long)pv_download_bytes);
  puts("PASS public bridge: private pointers, reverse identities, active/captured/recorded texture pins, capture replacement/masks, unfinished recording, CPU clear/readback, both release orders");
}
