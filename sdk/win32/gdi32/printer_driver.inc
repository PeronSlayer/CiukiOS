/* Native driver contracts used by Win98 COMDLG32. Included in printing.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct native_driver_info {
  DWORD version;
  void *name, *environment, *driver, *data, *config;
  void *help, *dependencies, *monitor, *datatype;
};
static BOOL get_driver(void *handle, const void *env, DWORD level, void *out,
                       DWORD bytes, DWORD *needed, int wide) {
  if (!needed) return fail(87);
  *needed = 0;
  if (!lookup(handle)) return 0;
  if (env) {
    char name[64];
    if (wide ? !narrow(name, sizeof(name), env) : !copy_name(name, sizeof(name), env)) return 0;
    if (*name && w32_stricmp(name, "Windows 4.0") && w32_stricmp(name, "Windows x86")) return fail(1805);
  }
  if (level < 1 || level > 3) return fail(124);
  DWORD head = level == 1 ? sizeof(void *) : level == 2 ?
               __builtin_offsetof(struct native_driver_info, help) : sizeof(struct native_driver_info);
  const char *names[] = {"CiukiOS native", "Windows 4.0", "WINSPOOL", "", "", "", "", "", "RAW"};
  unsigned count = level == 1 ? 1 : level == 2 ? 5 : 9;
  *needed = head;
  for (unsigned i = 0; i < count; i++) *needed += str_bytes(names[i], wide);
  if (level == 3) *needed += wide ? 2 : 1; /* dependent files MULTI_SZ */
  if (!out || bytes < *needed) return fail(122);
  w32_fill(out, 0, *needed);
  uint8_t *next = (uint8_t *)out + head;
  struct native_driver_info *d = out;
  if (level == 1) { *(void **)out = pack_string(&next, names[0], wide); return 1; }
  d->version = 0; /* Windows 9x driver environment */
  d->name = pack_string(&next, names[0], wide);
  d->environment = pack_string(&next, names[1], wide);
  d->driver = pack_string(&next, names[2], wide);
  d->data = pack_string(&next, names[3], wide);
  d->config = pack_string(&next, names[4], wide);
  if (level == 3) {
    d->help = pack_string(&next, names[5], wide);
    d->dependencies = pack_string(&next, names[6], wide);
    next += wide ? 2 : 1;
    d->monitor = pack_string(&next, names[7], wide);
    d->datatype = pack_string(&next, names[8], wide);
  }
  return 1;
}
BOOL W32API GetPrinterDriverA(void *h, char *e, DWORD l, void *b, DWORD s, DWORD *n) {
  GDI_GUARD; return get_driver(h,e,l,b,s,n,0);
}
BOOL W32API GetPrinterDriverW(void *h, WCHAR *e, DWORD l, void *b, DWORD s, DWORD *n) {
  GDI_GUARD; return get_driver(h,e,l,b,s,n,1);
}
static int printer_named(const void *name, int wide, struct cp_printer *out) {
  char n[64];
  if (!name || (wide ? !narrow(n,sizeof(n),name) : !copy_name(n,sizeof(n),name))) return fail(1801);
  struct cp_config *c = config_load(); if (!c) return 0;
  int found = 0;
  for (unsigned i=0;i<CP_PRINTERS;i++) if (c->printers[i].present && !w32_stricmp(n,c->printers[i].name)) {
    *out=c->printers[i]; found=1; break;
  }
  gdi_free(c,sizeof(*c));
  return found ? 1 : fail(1801);
}
#include "printer_properties.inc"
static LONG document_properties(void *owner, void *handle, const void *name,
                                void *out, const void *in, DWORD flags, int wide) {
  struct cp_printer p;
  if (handle) {
    gdi_lock();struct printer_handle *h=lookup(handle);
    struct cp_config *c=h ? config_load() : 0;
    int loaded=c!=0,present=c && c->printers[h->index].present;
    if (present) p=c->printers[h->index];
    if (c) gdi_free(c,sizeof(*c));gdi_unlock(0);
    if (!present) { if (loaded) fail(1801);return -1; }
  }
  else if (!printer_named(name,wide,&p)) return -1;
  if (!flags) return (LONG)printer_mode_size(wide);
  if (flags & ~15u || ((flags&2u) && !out) || ((flags&8u) && !in)) { fail(87); return -1; }
  uint8_t mode[220]; printer_mode(mode,&p,wide);
  unsigned base=wide ? 68 : 36;
  if (flags&8u) {
    const uint8_t *src=in;
    unsigned size=w32_u16(src+base);
    if (size < base+24 || w32_u16(src+base+2)) { fail(13); return -1; }
    DWORD fields=w32_u32(src+base+4);
    /* Each declared member must lie inside dmSize, including old Win3.x modes. */
    static const DWORD bits[]={1,2,4,8,16,0x100,0x200,0x400,0x800,0x1000,0x2000,0x4000,0x8000};
    for (unsigned i=0;i<13;i++) if (fields&bits[i]) {
      if (size < base+10+2*i) { fail(13); return -1; }
      w32_copy(mode+base+8+2*i,src+base+8+2*i,2);
    }
    unsigned orientation=w32_u16(mode+base+8), paper=w32_u16(mode+base+10);
    unsigned copies=w32_u16(mode+base+18);
    if ((orientation!=1 && orientation!=2) || (paper!=1 && paper!=5 && paper!=9 && paper!=256) ||
        !copies || copies>99 || w32_u16(mode+base+16)!=100 ||
        w32_u16(mode+base+20)!=7 || (int16_t)w32_u16(mode+base+22)>96 ||
        w32_u16(mode+base+24)!=1 || w32_u16(mode+base+26)!=1 ||
        w32_u16(mode+base+28)!=96 || w32_u16(mode+base+32)!=0) { fail(87); return -1; }
    /* Choosing a named paper overrides stale dimensions unless the caller
     * explicitly supplies custom dimensions. */
    if ((fields&2u) && !(fields&12u) && paper!=256) {
      w32_put16(mode+base+12,paper==1 ? 2794 : paper==5 ? 3556 : 2970);
      w32_put16(mode+base+14,paper==9 ? 2100 : 2159);
    }
    if (w32_u16(mode+base+12)<508 || w32_u16(mode+base+12)>8636 ||
        w32_u16(mode+base+14)<508 || w32_u16(mode+base+14)>8636) { fail(87); return -1; }
    int quality=(int16_t)w32_u16(mode+base+22);
    if (!quality || quality< -4) { fail(87);return -1; }
    if (quality<0) w32_put16(mode+base+22,96);
  }
  if (flags&4u) {
    LONG result=printer_properties(owner,mode,wide);
    if (result!=1) return result;
  }
  if (flags&1u) {
    if (!device_mode(&p.page,mode,wide) || !config_lock()) return -1;
    struct cp_config *c=config_load();
    int found=0,ok=0;
    if (c) {
      for(unsigned i=0;i<CP_PRINTERS;i++) if (c->printers[i].present && !w32_stricmp(c->printers[i].name,p.name)) {
        c->printers[i].page=p.page;found=1;break;
      }
      if (found) ok=save_config(c);else fail(1801);
      gdi_free(c,sizeof(*c));
    }
    config_unlock();
    if (!ok) return -1;
    if (handle) { gdi_lock(); struct printer_handle *h=lookup(handle);if (h) h->printer.page=p.page;gdi_unlock(0); }
  }
  if (flags&2u) w32_copy(out,mode,printer_mode_size(wide));
  return 1;
}
LONG W32API DocumentPropertiesA(void *o,void *h,char *n,void *b,void *i,DWORD f) {
  return document_properties(o,h,n,b,i,f,0);
}
LONG W32API DocumentPropertiesW(void *o,void *h,WCHAR *n,void *b,void *i,DWORD f) {
  return document_properties(o,h,n,b,i,f,1);
}
static int device_capabilities(const void *name, uint16_t cap, void *out, int wide) {
  struct cp_printer p; if (!printer_named(name,wide,&p)) return -1;
  static const unsigned papers[]={1,5,9};
  static const char *const paper_names[]={"Letter","Legal","A4"};
  static const LONG sizes[][2]={{2159,2794},{2159,3556},{2100,2970}};
  switch (cap) {
  case 1: return 0xef1f;
  case 2: if (out) for(unsigned i=0;i<3;i++) w32_put16((uint8_t *)out+2*i,papers[i]); return 3;
  case 3: if (out) for(unsigned i=0;i<3;i++) for(unsigned j=0;j<2;j++) w32_put32((uint8_t *)out+8*i+4*j,sizes[i][j]); return 3;
  case 4: return 508|(508<<16);
  case 5: return 8636|(8636<<16);
  case 6: if (out) w32_put16(out,7); return 1;
  case 7: case 9: case 14: case 19: case 22: case 32: return 0;
  case 8: return printer_mode_size(wide);
  case 10: return 0x401;
  case 11: return 0x100;
  case 12: if (out) { uint8_t *next=out; w32_fill(out,0,24*(wide ? 2 : 1)); pack_string(&next,"Automatically Select",wide); } return 1;
  case 13: if (out) { w32_put32(out,96); w32_put32((uint8_t *)out+4,96); } return 1;
  case 15: return 2; /* DCTT_BITMAP */
  case 16: if (out) for (unsigned i=0;i<3;i++) { uint8_t *next=(uint8_t *)out+i*64*(wide ? 2 : 1); w32_fill(next,0,64*(wide ? 2 : 1)); pack_string(&next,paper_names[i],wide); } return 3;
  case 17: return 90;
  case 18: return 99;
  case 20: return 1;
  default: fail(87); return -1;
  }
}
int W32API DeviceCapabilitiesA(const char *n,const char *p,uint16_t c,char *o,const void *m) {
  GDI_GUARD; (void)p; (void)m; return device_capabilities(n,c,o,0);
}
int W32API DeviceCapabilitiesW(const WCHAR *n,const WCHAR *p,uint16_t c,WCHAR *o,const void *m) {
  GDI_GUARD; (void)p; (void)m; return device_capabilities(n,c,o,1);
}
