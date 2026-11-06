/* SPDX-License-Identifier: MIT. Native/OLE media persistence, [MS-OLEDS]/[MS-CFB]. */
#ifndef CIUKI_MEDIAOBJ_H
#define CIUKI_MEDIAOBJ_H
#include <stdint.h>
#include <stddef.h>
#define DU_MEDIA_CLASS "CiukiOS.Media.1"
#define DU_MEDIA_MAX (15u*1024u*1024u)
#define DU_MEDIA_HEADER 256u
/* The private stream is byte encoded (not an ABI structure): magic[8], version,
 * kind, in, out, scale, media bytes, UTF-8 source[224], then media. */
struct du_media_view { unsigned kind,in,out,scale; const char *source; const uint8_t *media; uint32_t bytes; };
int du_media_pack(unsigned kind,unsigned in,unsigned out,unsigned scale,const char *,const void *,uint32_t,void **,uint32_t *);
int du_media_parse(const void *,uint32_t,struct du_media_view *);
int du_media_read(const char *,void **,uint32_t *);
int du_media_temp(const void *,uint32_t,char *,size_t);
int du_media_cfb(const void *,uint32_t,void **,uint32_t *);
int du_media_rtf(const void *,uint32_t,void **,uint32_t *);
int du_media_ole1(const void *,uint32_t,void **,uint32_t *);
int du_media_from_ole1(const void *,uint32_t,const void **,uint32_t *);
int du_media_copy(const void *,uint32_t);
#endif
