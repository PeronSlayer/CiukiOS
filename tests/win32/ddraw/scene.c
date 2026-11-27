/* Same COM workload executes in the guest, sanitizer fixture and PE replay.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "scene.h"
#define REQUIRE(e) do { if (!(e)) return __LINE__; } while (0)
#define CALL DD8_CALL
static DWORD desc_size(const struct dd8_scene *s) {
  return s->generation >= 4 ? sizeof(DDDESC2) : sizeof(DDDESC);
}
static int upload(struct dd8_scene *s) {
  DDDESC2 lock = {0};
  lock.old.size = desc_size(s);
  REQUIRE(CALL(s->sprite,25,DDRESULT(W32API *)(DD *,const RECT *,DDDESC *,DWORD,void *))(
      s->sprite,0,&lock.old,DDLOCK_WAIT,0)==0);
  for (DWORD y=0;y<32;y++) for (DWORD x=0;x<64;x++)
    ((uint8_t *)lock.old.pixels)[y*lock.old.pitch+x] = ((x/8+y/8)&1) ? 2 : 0;
  REQUIRE(CALL(s->sprite,32,DDRESULT(W32API *)(DD *,const void *))(s->sprite,0)==0);
  return 0;
}
int dd8_cycle(struct dd8_scene *s, DWORD phase) {
  /* Saturated colours make the expected scanout independent of 565/888.
   * Only entries 1 and 2 are modified, without touching surface bytes. */
  PALETTEENTRY colors[2] = {{255,0,0,0},{0,255,0,0}};
  if (phase&1) { colors[0]=(PALETTEENTRY){0,0,255,0}; colors[1]=(PALETTEENTRY){255,255,0,0}; }
  REQUIRE(CALL(s->palette,6,DDRESULT(W32API *)(DD *,DWORD,DWORD,DWORD,PALETTEENTRY *))(
      s->palette,0,1,2,colors)==0);
  s->phase=phase;
  return 0;
}
int dd8_open(struct dd8_scene *s, uintptr_t hwnd, DWORD width, DWORD height, DWORD generation) {
  *s=(struct dd8_scene){.generation=generation,.width=width,.height=height};
  DD *base=0;
  REQUIRE(DirectDrawCreate(0,&base,0)==0);
  const DDGUID ids[] = {{0x6c14db80,0xa733,0x11ce,{0xa5,0x21,0,0x20,0xaf,0x0b,0xe5,0x60}},
    {0xb3a6f3e0,0x2b43,0x11cf,{0xa2,0xde,0,0xaa,0,0xb9,0x33,0x56}},
    {0x9c59509a,0x39bd,0x11d1,{0x8c,0x4a,0,0xc0,0x4f,0xd9,0x30,0xc5}},
    {0x15e65ec0,0x3b9c,0x11d2,{0xb9,0x2f,0,0x60,0x97,0x97,0xea,0x5b}}};
  DWORD index=generation==1?0:generation==2?1:generation==4?2:3;
  REQUIRE(CALL(base,0,DDRESULT(W32API *)(DD *,const DDGUID *,void **))(base,&ids[index],(void **)&s->device)==0);
  DD8_RELEASE(base);
  REQUIRE(CALL(s->device,20,DDRESULT(W32API *)(DD *,uintptr_t,DWORD))(
      s->device,hwnd,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN)==0);
  if (generation==1) {
    REQUIRE(CALL(s->device,21,DDRESULT(W32API *)(DD *,DWORD,DWORD,DWORD))(s->device,width,height,8)==0);
  } else {
    REQUIRE(CALL(s->device,21,DDRESULT(W32API *)(DD *,DWORD,DWORD,DWORD,DWORD,DWORD))(s->device,width,height,8,0,0)==0);
  }
  DDDESC2 desc={0};
  desc.old=(DDDESC){.size=desc_size(s),.flags=DDSD_CAPS|DDSD_BACKBUFFERCOUNT,
    .caps=DDSCAPS_PRIMARYSURFACE|DDSCAPS_FLIP|DDSCAPS_COMPLEX,.backbuffers=1};
  REQUIRE(CALL(s->device,6,DDRESULT(W32API *)(DD *,const DDDESC *,DD **,void *))(s->device,&desc.old,&s->primary,0)==0);
  DWORD caps[4]={DDSCAPS_BACKBUFFER,0,0,0};
  REQUIRE(CALL(s->primary,12,DDRESULT(W32API *)(DD *,const DWORD *,DD **))(s->primary,caps,&s->back)==0);
  desc.old=(DDDESC){.size=desc_size(s),.flags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT,
    .caps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_VIDEOMEMORY,.width=64,.height=32,
    .pixel={32,DDPF_RGB|DDPF_PALETTEINDEXED8,0,8,0,0,0,0}};
  REQUIRE(CALL(s->device,6,DDRESULT(W32API *)(DD *,const DDDESC *,DD **,void *))(s->device,&desc.old,&s->sprite,0)==0);
  DDKEY key={0,0};
  REQUIRE(CALL(s->sprite,29,DDRESULT(W32API *)(DD *,DWORD,const DDKEY *))(s->sprite,DDCKEY_SRCBLT,&key)==0);
  PALETTEENTRY colors[256]={0};
  REQUIRE(CALL(s->device,5,DDRESULT(W32API *)(DD *,DWORD,PALETTEENTRY *,DD **,void *))(
      s->device,DDPCAPS_8BIT|DDPCAPS_ALLOW256,colors,&s->palette,0)==0);
  REQUIRE(CALL(s->primary,31,DDRESULT(W32API *)(DD *,DD *))(s->primary,s->palette)==0);
  REQUIRE(dd8_cycle(s,0)==0);
  REQUIRE(upload(s)==0);
  return dd8_draw(s);
}
int dd8_draw(struct dd8_scene *s) {
  DDFX fill={.size=sizeof(fill),.fill=1};
  REQUIRE(CALL(s->back,5,DDRESULT(W32API *)(DD *,const RECT *,DD *,const RECT *,DWORD,const DDFX *))(
      s->back,0,0,0,DDBLT_COLORFILL|DDBLT_WAIT,&fill)==0);
  RECT target={16,16,80,48};
  REQUIRE(CALL(s->back,5,DDRESULT(W32API *)(DD *,const RECT *,DD *,const RECT *,DWORD,const DDFX *))(
      s->back,&target,s->sprite,0,DDBLT_KEYSRC|DDBLT_WAIT,0)==0);
  REQUIRE(CALL(s->primary,11,DDRESULT(W32API *)(DD *,DD *,DWORD))(s->primary,0,DDFLIP_WAIT)==0);
  return 0;
}
int dd8_loss(struct dd8_scene *s) {
  REQUIRE(DD8_LOST(s->primary)==DDERR_SURFACELOST);
  REQUIRE(DD8_LOST(s->back)==DDERR_SURFACELOST);
  REQUIRE(DD8_LOST(s->sprite)==DDERR_SURFACELOST);
  DDDESC2 lock={0}; lock.old.size=desc_size(s);
  REQUIRE(CALL(s->sprite,25,DDRESULT(W32API *)(DD *,const RECT *,DDDESC *,DWORD,void *))(
      s->sprite,0,&lock.old,DDLOCK_WAIT,0)==DDERR_SURFACELOST);
  REQUIRE(CALL(s->primary,11,DDRESULT(W32API *)(DD *,DD *,DWORD))(s->primary,0,DDFLIP_WAIT)==DDERR_SURFACELOST);
  REQUIRE(DD8_RESTORE(s->primary)==DDERR_NOEXCLUSIVEMODE);
  return 0;
}
int dd8_restore(struct dd8_scene *s) {
  REQUIRE(DD8_LOST(s->primary)==DDERR_SURFACELOST);
  DDRESULT restored=DD8_RESTORE(s->primary);
  if (restored==DDERR_NOEXCLUSIVEMODE) return -1;
  REQUIRE(restored==0);
  REQUIRE(DD8_LOST(s->back)==0);
  REQUIRE(DD8_LOST(s->sprite)==DDERR_SURFACELOST);
  REQUIRE(DD8_RESTORE(s->sprite)==0);
  /* Restore did not recover the application's sprite: upload it again. */
  REQUIRE(upload(s)==0);
  REQUIRE(dd8_cycle(s,s->phase)==0);
  return dd8_draw(s);
}
int dd8_close(struct dd8_scene *s) {
  DD8_RELEASE(s->sprite); DD8_RELEASE(s->back); DD8_RELEASE(s->primary); DD8_RELEASE(s->palette);
  REQUIRE(CALL(s->device,19,DDRESULT(W32API *)(DD *))(s->device)==0);
  REQUIRE(CALL(s->device,20,DDRESULT(W32API *)(DD *,uintptr_t,DWORD))(s->device,0,DDSCL_NORMAL)==0);
  REQUIRE(DD8_RELEASE(s->device)==0);
  *s=(struct dd8_scene){0};
  return 0;
}
