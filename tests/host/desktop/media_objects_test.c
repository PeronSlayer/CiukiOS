/* SPDX-License-Identifier: MIT. Protocol fixtures: CFB reader, RTF retention,
 * binary OLE clipboard metadata, and malformed-object rejection. */
#include <unistd.h>
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "../../../apps/libdeskui/mediaobj.h"
#include "../../../apps/libdeskui/clipboard.h"
#include "../../../apps/libdeskui/clipstore.h"
#include "../../../apps/wordpad/ole.h"
#include "../../../apps/wordpad/rich.h"
static int call(void *ctx,struct desk_clip_wire *w,const void *data,struct desk_clip_wire *r,void **out){return clip_request(ctx,1,w,data,r,out);}
static uint32_t u32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
int main(void)
{
    const uint8_t wav[]={ 'R','I','F','F',4,0,0,0,'W','A','V','E' };
    void *raw=NULL;uint32_t rn=0;assert(!du_media_pack(0,17,129,0,"/Documents/original.wav",wav,sizeof(wav),&raw,&rn));
    struct du_media_view view;assert(!du_media_parse(raw,rn,&view));assert(view.in==17 && view.out==129 && view.bytes==sizeof(wav) && !memcmp(view.media,wav,sizeof(wav)));
    void *cfb=NULL;uint32_t cn=0;assert(!du_media_cfb(raw,rn,&cfb,&cn));
    const uint8_t *header=cfb;assert(!memcmp(header,"\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1",8));assert(u32(header+56)==4096);
    struct wp_ole storage;assert(!wp_ole_open(&storage,cfb,cn));uint8_t *stream=NULL;size_t sn=0;assert(!wp_ole_read(&storage,"CiukiMedia",&stream,&sn));assert(sn==4096 && !memcmp(stream,raw,rn));wp_ole_close(&storage);free(stream);
    uint32_t directory=u32(header+48);const uint8_t cls[]={0x21,0x94,0xca,0x30,0x40,0x2d,0x8e,0x4b,0x91,0x23,0x43,0x49,0x55,0x4b,0x49,0x4d};
    assert(!memcmp(header+512u*(directory+1)+80,cls,16));free(cfb);
    void *ole=NULL;uint32_t on=0;assert(!du_media_ole1(raw,rn,&ole,&on));const void *restored=NULL;uint32_t restored_n=0;
    assert(!du_media_from_ole1(ole,on,&restored,&restored_n));assert(restored_n==rn && !memcmp(restored,raw,rn));
    for(uint32_t cut=0;cut<on;cut++)assert(du_media_from_ole1(ole,cut,&restored,&restored_n)<0);
    void *rtf=NULL;uint32_t rtf_n=0;assert(!du_media_rtf(raw,rn,&rtf,&rtf_n));struct wp_doc doc,again;assert(!wp_init(&doc) && !wp_init(&again));
    assert(!wp_rtf_read(&doc,rtf,rtf_n-1,NULL));assert(doc.npics==1 && doc.pics[0]->objkind==WP_OBJ_EMB && !strcmp(doc.pics[0]->cls,DU_MEDIA_CLASS));
    assert(doc.pics[0]->objlen==on && !memcmp(doc.pics[0]->objdata,ole,on));char *saved=NULL;size_t saved_n=0;assert(!wp_rtf_write(&doc,&saved,&saved_n));assert(!wp_rtf_read(&again,saved,saved_n,NULL));
    assert(again.npics==1 && again.pics[0]->objlen==on && !memcmp(again.pics[0]->objdata,ole,on));free(saved);free(rtf);free(ole);wp_free(&doc);wp_free(&again);
    struct clip_store clip;clip_init(&clip);du_clip_bind(call,&clip);assert(!du_media_copy(raw,rn));
    int object=du_clip_register("Embedded Object"),priv=du_clip_register("Ole Private Data"),descriptor=du_clip_register("Object Descriptor");assert(object>0 && priv>0 && descriptor>0);
    assert(!du_clip_open());void *got=NULL;uint32_t gn=0;assert(!du_clip_get((unsigned)priv,&got,&gn));assert(gn==152 && u32((uint8_t *)got+12)==2);
    assert(((uint8_t *)got)[24]==(object&255) && u32((uint8_t *)got+40)==8 && u32((uint8_t *)got+72)==1);free(got);
    assert(!du_clip_get((unsigned)descriptor,&got,&gn));assert(u32(got)==gn && !memcmp((uint8_t *)got+4,cls,16));free(got);assert(!du_clip_close());
    /* Source disappearance does not change the clipboard payload. */
    memset(raw,0,rn);free(raw);assert(!du_clip_open());assert(!du_clip_get((unsigned)object,&got,&gn));assert(!wp_ole_open(&storage,got,gn));assert(!wp_ole_read(&storage,"CiukiMedia",&stream,&sn));wp_ole_close(&storage);assert(!du_media_parse(stream,256+sizeof(wav),&view) && !memcmp(view.media,wav,sizeof(wav)));free(stream);free(got);assert(!du_clip_close());
    /* Maximum accepted source name includes both UTF-16 descriptor NULs. */
    char maximum_source[224];memset(maximum_source,'x',sizeof(maximum_source)-1);maximum_source[223]=0;
    void *maximum_object=NULL;uint32_t maximum_bytes=0;
    assert(!du_media_pack(0,0,1,0,maximum_source,wav,sizeof(wav),&maximum_object,&maximum_bytes));
    assert(!du_media_copy(maximum_object,maximum_bytes));free(maximum_object);
    assert(!du_clip_open() && !du_clip_get((unsigned)descriptor,&got,&gn));
    assert(gn==522 && u32(got)==gn && u32((uint8_t *)got+48)==74);
    for(unsigned i=0;i<223;i++)assert(((uint8_t *)got)[74+2*i]=='x' && !((uint8_t *)got)[75+2*i]);
    assert(!((uint8_t *)got)[520] && !((uint8_t *)got)[521]);free(got);assert(!du_clip_close());
    /* More than 109 FAT sectors exercises the DIFAT path used by full-length PCM recordings. */
    uint32_t large_n=8u*1024u*1024u;uint8_t *large=malloc(large_n);assert(large);for(uint32_t i=0;i<large_n;i++)large[i]=(uint8_t)(i*37u+11u);
    assert(!du_media_pack(2,12,150,1,"/Documents/movie.avi",large,large_n,&raw,&rn));assert(!du_media_cfb(raw,rn,&cfb,&cn));assert(u32((uint8_t *)cfb+72)>0);
    assert(!wp_ole_open(&storage,cfb,cn) && !wp_ole_read(&storage,"CiukiMedia",&stream,&sn));assert(!memcmp(stream,raw,rn));wp_ole_close(&storage);free(stream);free(cfb);free(raw);free(large);
    du_clip_bind(NULL,NULL);clip_destroy(&clip);puts("PASS media objects: real CFB/DIFAT and CLSID, embedded bytes/selection, OLE1/RTF save-reload, OLE clipboard metadata, source independence and malformed/truncated input");return 0;
}
