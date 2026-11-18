/* Authored real-COM probe shared by the audio guest and PE host fixture.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_DSOUND_COM_PROBE_H
#define CIUKI_DSOUND_COM_PROBE_H
#include "../../../sdk/win32/audio/audio.h"
extern int32_t W32API CoInitialize(void *);
extern void W32API CoUninitialize(void);
extern int32_t W32API CoCreateInstance(const void *, void *, uint32_t,
                                      const void *, void **);
extern void *W32API LoadLibraryA(const char *);
extern void *W32API GetProcAddress(void *, const char *);
extern int W32API FreeLibrary(void *);
extern void W32API Sleep(uint32_t);
struct probe_ds_guid { uint32_t a; uint16_t b, c; uint8_t d[8]; };
struct probe_ds_desc {
  uint32_t size, flags, bytes, reserved;
  const struct wa_format *format;
  struct probe_ds_guid algorithm;
};
struct probe_dc_desc {
  uint32_t size, flags, bytes, reserved;
  const struct wa_format *format;
  uint32_t effects;
  const void *effect;
};
#define DS_SLOT(o,n) ((*(void ***)(o))[n])
#define DS_DROP(o) do { if (o) { ((uint32_t(W32API *)(void *))DS_SLOT(o,2))(o); (o)=0; } } while (0)
/* Return the first failed assertion's source line. Every path releases COM. */
static unsigned probe_dsound_com(int native_audio) {
  static const struct probe_ds_guid classes[] = {
    {0x47d4d946,0x62e8,0x11cf,{0x93,0xbc,0x44,0x45,0x53,0x54,0,0}},
    {0x3901cc3f,0x84b5,0x4fa4,{0xba,0x35,0xaa,0x81,0x72,0xb8,0xa0,0x9b}},
    {0xb0210780,0x89cd,0x11d0,{0xaf,8,0,0xa0,0xc9,0x25,0xcd,0x16}},
    {0xe4bcac13,0x7f99,0x4908,{0x9a,0x8e,0x74,0xe3,0xbf,0x24,0xb6,0xe1}}};
  static const struct probe_ds_guid ids[] = {
    {0x279afa83,0x4981,0x11ce,{0xa5,0x21,0,0x20,0xaf,0x0b,0xe5,0x60}},
    {0xc50a7e93,0xf395,0x4834,{0x9e,0xf6,0x7f,0xa9,0x9d,0xe5,9,0x66}},
    {0xb0210781,0x89cd,0x11d0,{0xaf,8,0,0xa0,0xc9,0x25,0xcd,0x16}}};
  static const struct probe_ds_guid invalid = {0x1234,0,0,{0}};
  void *module = 0, *device = 0, *buffer = 0, *other = 0;
  unsigned error = 0;
  int initialized = 0;
#define DS_STEP(x) do { if (!(x)) { error=__LINE__; goto done; } } while (0)
  DS_STEP(CoInitialize(0) >= 0);
  initialized = 1;
  module = LoadLibraryA("dsound.dll");
  DS_STEP(module);
  int32_t (W32API *unload)(void) = (void *)GetProcAddress(module,"DllCanUnloadNow");
  DS_STEP(unload && unload()==0);
  for (unsigned i=0;i<4;i++) {
    const struct probe_ds_guid *iid=&ids[i<2 ? i : 2];
    DS_STEP(CoCreateInstance(&classes[i],module,1,iid,&other)==(int32_t)0x80040110 && !other);
    DS_STEP(CoCreateInstance(&classes[i],0,1,&invalid,&other)==(int32_t)0x80004002 && !other);
    DS_STEP(CoCreateInstance(&classes[i],0,1,iid,&device)==0 && device);
    DS_STEP(unload()==1);
    uint32_t caps[24]={i<2 ? 96 : 16};
    DS_STEP(((int32_t(W32API *)(void *,void *))DS_SLOT(device,4))(device,caps)==(int32_t)0x887800aa);
    unsigned init_slot=i<2 ? 10 : 5;
    if (!native_audio) {
      /* The no-device H1 route checks real initialization failure. The
       * device-backed H1 route and guest require successful play/capture. */
      int32_t r=((int32_t(W32API *)(void *,const void *))DS_SLOT(device,init_slot))(device,0);
      DS_STEP(r==(int32_t)0x88780078 || r==(int32_t)0x8878000a);
      DS_STEP(((int32_t(W32API *)(void *,void *))DS_SLOT(device,4))(device,caps)==(int32_t)0x887800aa);
      DS_DROP(device);
      DS_STEP(unload()==0);
      continue;
    }
    DS_STEP(((int32_t(W32API *)(void *,const void *))DS_SLOT(device,init_slot))(device,0)==0);
    DS_STEP(((int32_t(W32API *)(void *,const void *))DS_SLOT(device,init_slot))(device,0)==(int32_t)0x88780082);
    DS_STEP(((int32_t(W32API *)(void *,void *))DS_SLOT(device,4))(device,caps)==0);
    struct wa_format format={1,1,22050,44100,2,16,0};
    struct probe_ds_desc desc={sizeof(desc),0x80,4096,0,&format,{0}};
    struct probe_dc_desc capture={sizeof(capture),0,4096,0,&format,0,0};
    DS_STEP(((int32_t(W32API *)(void *,const void *,void **,void *))DS_SLOT(device,3))(
        device,i<2 ? (const void *)&desc : (const void *)&capture,&buffer,0)==0 && buffer);
    if (i<2) {
      void *a=0,*b=0; uint32_t na=0,nb=0;
      DS_STEP(((int32_t(W32API *)(void *,uint32_t,uint32_t,void **,uint32_t *,void **,uint32_t *,uint32_t))DS_SLOT(buffer,11))(
          buffer,0,4096,&a,&na,&b,&nb,0)==0);
      for (unsigned n=0;n<na/2;n++) ((int16_t *)a)[n]=(n&32) ? 8192 : -8192;
      for (unsigned n=0;n<nb/2;n++) ((int16_t *)b)[n]=(n&32) ? 8192 : -8192;
      DS_STEP(((int32_t(W32API *)(void *,void *,uint32_t,void *,uint32_t))DS_SLOT(buffer,19))(buffer,a,na,b,nb)==0);
      DS_STEP(((int32_t(W32API *)(void *,uint32_t,uint32_t,uint32_t))DS_SLOT(buffer,12))(buffer,0,0,1)==0);
    } else {
      DS_STEP(((int32_t(W32API *)(void *,uint32_t))DS_SLOT(buffer,9))(buffer,1)==0);
    }
    Sleep(50);
    DS_DROP(device);
    DS_STEP(unload()==1); /* active buffer owns the device */
    DS_DROP(buffer); /* final Release must stop/unregister or close capture */
    DS_STEP(unload()==0);
  }
  {
    /* fx-inst-dxredist round 3: DSOUND ordinal 10, DirectSoundFullDuplexCreate (render + capture pair). */
    struct wa_format fd_format={1,1,22050,44100,2,16,0};
    struct probe_ds_desc fd_render={sizeof(fd_render),0x80,4096,0,&fd_format,{0}};
    struct probe_dc_desc fd_capture={sizeof(fd_capture),0,4096,0,&fd_format,0,0};
    int32_t (W32API *create)(const void *,const void *,const void *,const void *,void *,uint32_t,
                             void **,void **,void **,void *)=(void *)GetProcAddress(module,"DirectSoundFullDuplexCreate");
    void *fd=0,*cbuf=0,*rbuf=0,*cbuf2=0,*rbuf2=0;
    DS_STEP(create);
    DS_STEP(create(0,0,&fd_capture,&fd_render,0,2,&fd,&cbuf,&rbuf,module)==(int32_t)0x80040110 && !fd);
    DS_STEP(create(0,0,&fd_capture,&fd_render,0,2,0,&cbuf,&rbuf,0)==(int32_t)0x80070057);
    if (!native_audio) {
      int32_t r=create(0,0,&fd_capture,&fd_render,0,2,&fd,&cbuf,&rbuf,0);
      DS_STEP((r==(int32_t)0x88780078 || r==(int32_t)0x8878000a) && !fd && !cbuf && !rbuf);
      DS_STEP(unload()==0);
    } else {
      DS_STEP(create(0,0,&fd_capture,&fd_render,0,2,&fd,&cbuf,&rbuf,0)==0 && fd && cbuf && rbuf);
      DS_STEP(((int32_t(W32API *)(void *,const void *,const void *,const void *,const void *,void *,uint32_t,
                                  void **,void **))DS_SLOT(fd,3))(fd,0,0,&fd_capture,&fd_render,0,2,&cbuf2,&rbuf2)
              ==(int32_t)0x88780082 && !cbuf2 && !rbuf2);
      DS_STEP(((int32_t(W32API *)(void *,const void *,void **))DS_SLOT(fd,0))(fd,&ids[1],&other)==(int32_t)0x80004002);
      DS_DROP(rbuf); DS_DROP(cbuf);
      DS_STEP(unload()==1); /* the full-duplex object owns both devices */
      DS_DROP(fd);
      DS_STEP(unload()==0);
    }
  }
done:
  DS_DROP(other); DS_DROP(buffer); DS_DROP(device);
  if (module) FreeLibrary(module);
  if (initialized) CoUninitialize();
#undef DS_STEP
  return error;
}
#undef DS_DROP
#undef DS_SLOT
#endif
