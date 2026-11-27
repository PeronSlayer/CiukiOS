/* Windows 98 ActiveMovie sources: bounded MPEG-1 PS and QuickTime <=2.
 * Parser rules: ISO/IEC 11172-1/2/3 and Apple QuickTime File Format sample
 * tables. Video synthesis is the exact upstream PL_MPEG MIT implementation.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "active_movie.h"
#include <stddef.h>
#ifdef W32_HOST_MODEL
#include <stdlib.h>
#include <string.h>
#endif
#ifndef W32_HOST_MODEL
int _fltused;
#endif
#ifndef W32_HOST_MODEL
#define IMPORT __declspec(dllimport)
#else
#define IMPORT
#endif
IMPORT void *W32API GetProcessHeap(void);
IMPORT void *W32API HeapAlloc(void *,uint32_t,uint32_t);
IMPORT int W32API HeapFree(void *,uint32_t,void *);
#define AM_LIMIT (64u*1024u*1024u)
static void *am_alloc(size_t n) {return n && n<=AM_LIMIT?HeapAlloc(GetProcessHeap(),8,(uint32_t)n):0;}
static void am_free(void *p) {if(p)HeapFree(GetProcessHeap(),0,p);}
static void *am_copy(void *d,const void *s,size_t n) {uint8_t *a=d;const uint8_t *b=s;for(size_t i=0;i<n;i++)a[i]=b[i];return d;}
static void *am_fill(void *d,int c,size_t n) {uint8_t *a=d;for(size_t i=0;i<n;i++)a[i]=(uint8_t)c;return d;}
static void *am_move(void *d,const void *s,size_t n) {uint8_t *a=d;const uint8_t *b=s;if((uintptr_t)a<(uintptr_t)b)for(size_t i=0;i<n;i++)a[i]=b[i];else for(size_t i=n;i;i--)a[i-1]=b[i-1];return d;}
static void *am_forbidden_realloc(void *,size_t);
static int am_abs(int value) { return value<0 ? -value : value; }
#define STBI_NO_LIBC
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_FAILURE_STRINGS
#define STBI_ONLY_JPEG
#define STBI_MAX_DIMENSIONS 1920
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_MALLOC(n) am_alloc(n)
#define STBI_FREE(p) am_free(p)
#define STBI_REALLOC_SIZED(p,old,n) am_jpeg_realloc(p,old,n)
#define STBI_ASSERT(x) ((void)0)
static __attribute__((unused)) void *am_jpeg_realloc(void *p,size_t old,size_t n){void *q=am_alloc(n);if(q){am_copy(q,p,old<n?old:n);am_free(p);}return q;}
#define memcpy am_copy
#define memmove am_move
#define memset am_fill
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "../../../third_party/stb/stb_image.h"
#pragma clang diagnostic pop
#undef memcpy
#undef memmove
#undef memset
#define MINIMP3_NO_SIMD
#define MINIMP3_IMPLEMENTATION
#define mp3dec_init am_mp3dec_init
#define mp3dec_decode_frame am_mp3dec_decode_frame
#define mp3dec_f32_to_s16 am_mp3dec_f32_to_s16
#define memcpy am_copy
#define memmove am_move
#define memset am_fill
#include "../../../third_party/minimp3/minimp3.h"
#undef memcpy
#undef memmove
#undef memset
#include "active_smc.h"
#include "ima_step.h"
#include "../../../third_party/ffmpeg/qtpalettes.h"
#define PLM_NO_STDIO
#define PLM_NO_LIBC
#define PLM_MALLOC(n) am_alloc(n)
#define PLM_FREE(p) am_free(p)
#define PLM_REALLOC(p,n) am_forbidden_realloc(p,n)
#define memcpy am_copy
#define memmove am_move
#define memset am_fill
#define abs am_abs
#define PL_MPEG_IMPLEMENTATION
#include "../../../third_party/pl_mpeg/pl_mpeg.h"
#undef memcpy
#undef memmove
#undef memset
#undef abs
struct am_sample {uint32_t offset,size;};
struct am_edit {uint32_t start,count,source,empty;};
struct am_track {
  uint32_t handler,codec,width,height,depth,scale,rate,count,unit,channels,bits;
  uint32_t stsd,stts,stsc,stsz,stco,elst,output_frames,edit_count;
  uint32_t *frame_map;
  struct am_edit edits[32];
  uint8_t palette[256][3];
  struct am_sample *samples;
};
struct am_movie {
  uint8_t *source,*video_bytes,*audio_bytes;
  uint32_t length,video_length,audio_length,kind,video_next,audio_next;
  struct am_info info;
  struct am_track video,audio;
  plm_video_t *mpeg_video;
  plm_audio_t *mpeg_audio;
  plm_frame_t *picture;
  plm_samples_t *sound;
  mp3dec_t audio_decoder;
  int16_t pcm[2304];
  uint32_t audio_offset,sound_count,video_source_frames,video_delay,audio_delay,audio_source_frames;
  uint64_t video_pts,audio_pts;
  uint32_t video_pts_valid,audio_pts_valid;
  uint32_t sound_at,movie_rate,qt_next,media_count,media_begin[16],media_end[16];
  struct cc_cinepak *cinepak;
  struct am_smc *smc;
  uint8_t *indices;
  uint8_t *previous;
};
static uint32_t be32(const uint8_t *p){return cc_be32(p);}
static uint64_t am_divide(uint64_t n,uint64_t d){uint64_t q=0,r=0;for(int i=63;i>=0;i--){r=(r<<1)|((n>>i)&1);if(r>=d){r-=d;q|=(uint64_t)1<<i;}}return q;}
static uint32_t gcd(uint32_t a,uint32_t b){while(b){uint32_t t=a%b;a=b;b=t;}return a;}
static int range(uint32_t at,uint32_t n,uint32_t end){return at<=end && n<=end-at;}
static uint32_t tag(const char *s){return ((uint32_t)(uint8_t)s[0]<<24)|((uint32_t)(uint8_t)s[1]<<16)|((uint32_t)(uint8_t)s[2]<<8)|(uint8_t)s[3];}
/* Fixed-memory decoder buffers never resize. The upstream implementation calls
 * this only for ring buffers, which this adapter never creates. */
static void *am_forbidden_realloc(void *p,size_t n){(void)p;(void)n;return 0;}
void am_movie_close(struct am_movie *m){
  if(!m)return;
  if(m->mpeg_video)plm_video_destroy(m->mpeg_video);
  if(m->mpeg_audio)plm_audio_destroy(m->mpeg_audio);
  am_free(m->smc);am_free(m->indices);am_free(m->video.frame_map);am_free(m->audio.frame_map);am_free(m->video.samples);am_free(m->audio.samples);cc_cinepak_release(m->cinepak);am_free(m->cinepak);
  am_free(m->previous);am_free(m->source);am_free(m->video_bytes);am_free(m->audio_bytes);am_free(m);
}
static int mpeg_split(struct am_movie *m){
  /* Read MPEG-1 packs/PES only. MPEG-2 pack headers are rejected. */
  uint8_t *p=m->source;uint32_t n=m->length,at=0,v=0,a=0,pack=0;
  m->video_bytes=am_alloc(n);m->audio_bytes=am_alloc(n);
  if(!m->video_bytes || !m->audio_bytes)return 0;
  if(n>=4 && !p[0] && !p[1] && p[2]==1 && p[3]==0xb3){cc_copy(m->video_bytes,p,n);v=n;pack=1;at=n;}
  else if(n>=4 && p[0]==255 && (p[1]&0xe0)==0xe0){cc_copy(m->audio_bytes,p,n);a=n;pack=1;at=n;}
  while(at<n){
    if(!range(at,4,n) || p[at] || p[at+1] || p[at+2]!=1)return 0;
    uint32_t id=p[at+3];at+=4;
    if(id==0xb9)break;
    if(id==0xba){if(!range(at,8,n) || (p[at]&0xf1)!=0x21)return 0;at+=8;pack=1;continue;}
    if(!range(at,2,n))return 0;
    uint32_t size=cc_be16(p+at);at+=2;
    if(!size || !range(at,size,n))return 0;
    uint32_t end=at+size;
    if((id>=0xc0 && id<=0xdf) || (id>=0xe0 && id<=0xef)){
      uint32_t q=at;
      while(q<end && p[q]==255)q++;
      if(q<end && (p[q]&0xc0)==0x40)q+=2;
      if(q>=end)return 0;
      uint64_t pts=0;int timed=0;
      if((p[q]&0xf0)==0x20 || (p[q]&0xf0)==0x30){
        uint32_t stamp_bytes=(p[q]&0xf0)==0x20?5:10;
        if(!range(q,stamp_bytes,end) || !(p[q]&1) || !(p[q+2]&1) || !(p[q+4]&1))return 0;
        pts=((uint64_t)((p[q]>>1)&7)<<30)|((uint64_t)p[q+1]<<22)|((uint64_t)(p[q+2]>>1)<<15)|((uint64_t)p[q+3]<<7)|(p[q+4]>>1);timed=1;q+=stamp_bytes;
      }
      else if(p[q]==0x0f)q++;
      else return 0;
      if(q>end)return 0;
      if(id==0xe0 && timed && !v){m->video_pts=pts;m->video_pts_valid=1;}
      if(id==0xc0 && timed && !a){m->audio_pts=pts;m->audio_pts_valid=1;}
      if(id==0xe0){cc_copy(m->video_bytes+v,p+q,end-q);v+=end-q;}
      if(id==0xc0){cc_copy(m->audio_bytes+a,p+q,end-q);a+=end-q;}
    }
    at=end;
  }
  if(!pack || (!v && !a))return 0;
  m->video_length=v;m->audio_length=a;
  uint32_t width=0,height=0,fps=0,frames=0;
  static const uint32_t rates[9]={0,24000,24,25,30000,30,50,60000,60};
  static const uint32_t scales[9]={0,1001,1,1,1001,1,1,1001,1};
  for(uint32_t i=0;i+8<v;i++)if(!m->video_bytes[i] && !m->video_bytes[i+1] && m->video_bytes[i+2]==1){
    if(m->video_bytes[i+3]==0xb3){
      const uint8_t *q=m->video_bytes+i+4;
      uint32_t w=(q[0]<<4)|(q[1]>>4),h=((q[1]&15)<<8)|q[2],r=q[3]&15;
      if(!w || !h || w>1920 || h>1088 || !r || r>8 || (width && (w!=width || h!=height || r!=fps)))return 0;
      width=w;height=h;fps=r;
    }else if(!m->video_bytes[i+3]){if(++frames>65536)return 0;}
  }
  if(v && (!width || !frames))return 0;
  m->info=(struct am_info){width,height,frames,scales[fps],rates[fps],0,0,0};
  if(v){
    plm_buffer_t *vb=plm_buffer_create_with_memory(m->video_bytes,v,0);
    if(!vb)return 0;
    m->mpeg_video=plm_video_create_with_buffer(vb,1);
    if(!m->mpeg_video){plm_buffer_destroy(vb);return 0;}
    if(!plm_video_has_header(m->mpeg_video))return 0;
  }
  if(a){
    uint32_t pos=0,count=0,rate=0,packets=0,layer=0;
    mp3dec_t probe;mp3dec_init(&probe);
    while(pos<a){
      if(!range(pos,4,a) || (m->audio_bytes[pos+1]&0x18)!=0x18)return 0;
      mp3dec_frame_info_t fi={0};int samples=mp3dec_decode_frame(&probe,m->audio_bytes+pos,(int)(a-pos),0,&fi);
      if(samples<=0 || fi.frame_offset || fi.frame_bytes<=0 || (uint32_t)fi.frame_bytes>a-pos ||
         fi.hz<8000 || fi.hz>48000 || (rate && rate!=(uint32_t)fi.hz) ||
         (layer && layer!=(uint32_t)fi.layer) || count>0x7fffffffu-(uint32_t)samples || ++packets>65536)return 0;
      rate=(uint32_t)fi.hz;layer=(uint32_t)fi.layer;count+=(uint32_t)samples;pos+=(uint32_t)fi.frame_bytes;
    }
    mp3dec_init(&m->audio_decoder);
    m->info.audio_frames=count;m->info.audio_rate=rate;m->info.audio_channels=2;
    if(!v)m->info=(struct am_info){0,0,0,1,rate,count,rate,2};
  }
  m->video_source_frames=m->info.frames;m->audio_source_frames=m->info.audio_frames;
  if(v && a && m->video_pts_valid && m->audio_pts_valid){
    int64_t delta=(int64_t)m->audio_pts-(int64_t)m->video_pts;
    if(delta>((int64_t)1<<32))delta-=((int64_t)1<<33);
    if(delta< -((int64_t)1<<32))delta+=((int64_t)1<<33);
    uint64_t ticks=(uint64_t)(delta<0?-delta:delta),delay;
    if(delta>=0){delay=am_divide(ticks*m->info.audio_rate+45000,90000);if(delay>0x7fffffffu-m->info.audio_frames)return 0;
      m->audio_delay=(uint32_t)delay;m->info.audio_frames+=(uint32_t)delay;
    }else{delay=am_divide(ticks*m->info.rate+(uint64_t)90000*m->info.scale-1,(uint64_t)90000*m->info.scale);
      if(delay>65536-m->info.frames)return 0;m->video_delay=(uint32_t)delay;m->info.frames+=(uint32_t)delay;
    }
    /* Renderer completion follows the longer stream, retaining the last video
     * frame after video EOS. Initial PTS offsets are preserved; video starts
     * on the first display-frame boundary at or after its timestamp. */
  }
  m->kind=1;return 1;
}
static int atom_scan(struct am_movie *m,struct am_track *t,uint32_t at,uint32_t end,uint32_t depth,uint32_t *budget){
  const uint8_t *p=m->source;
  if(depth>8)return 0;
  while(at<end){
    if(!(*budget)-- || !range(at,8,end))return 0;
    uint32_t size=be32(p+at),id=be32(p+at+4),q=at+8;
    if(size==0)size=end-at;
    if(size<8 || !range(at,size,end))return 0;
    uint32_t next=at+size;
    if(id==tag("mdat")){
      if(m->media_count==16)return 0;
      m->media_begin[m->media_count]=q;m->media_end[m->media_count++]=next;
    }else if(id==tag("trak")){
      struct am_track track;am_fill(&track,0,sizeof(track));
      if(!atom_scan(m,&track,q,next,depth+1,budget))return 0;
      if(track.handler==tag("vide")){if(m->video.handler)return 0;am_copy(&m->video,&track,sizeof(track));}
      else if(track.handler==tag("soun")){if(m->audio.handler)return 0;am_copy(&m->audio,&track,sizeof(track));}
    }else if(id==tag("moov") || id==tag("mdia") || id==tag("minf") || id==tag("stbl") || id==tag("dinf") || id==tag("edts")){
      if(!atom_scan(m,t,q,next,depth+1,budget))return 0;
    }else if(id==tag("mvhd")){if(!range(q,20,next) || p[q])return 0;m->movie_rate=be32(p+q+12);
    }else if(t){
      if(id==tag("elst")){if(t->elst || size<16)return 0;t->elst=at;}
      else if(id==tag("hdlr")){if(!range(q,12,next))return 0;t->handler=be32(p+q+8);}
      else if(id==tag("mdhd")){if(!range(q,24,next) || p[q])return 0;t->rate=be32(p+q+12);}
      else if(id==tag("stsd")){if(t->stsd || size<16)return 0;t->stsd=at;}
      else if(id==tag("stts")){if(t->stts || size<16)return 0;t->stts=at;}
      else if(id==tag("stsc")){if(t->stsc || size<16)return 0;t->stsc=at;}
      else if(id==tag("stsz")){if(t->stsz || size<20)return 0;t->stsz=at;}
      else if(id==tag("stco")){if(t->stco || size<16)return 0;t->stco=at;}
      else if(id==tag("dref")){
        if(size<16 || be32(p+q+4)!=1 || size<28 || be32(p+q+8)!=size-16 || !(be32(p+q+16)&1))return 0;
      }
    }
    at=next;
  }
  return at==end;
}
static int table(struct am_movie *m,uint32_t at,uint32_t stride,uint32_t *count){
  if(!at)return 0;const uint8_t *p=m->source;uint32_t size=be32(p+at);
  *count=be32(p+at+12);return *count && *count<=65536 && *count<=(size-16)/stride;
}
static int track_open(struct am_movie *m,struct am_track *t,int video){
  const uint8_t *p=m->source;uint32_t nt,nc,ns;
  if(!t->rate || !t->stsd || !t->stsz || !table(m,t->stts,8,&nt) || !table(m,t->stsc,12,&ns) || !table(m,t->stco,4,&nc))return 0;
  uint32_t sd=t->stsd,size=be32(p+sd),desc=sd+16;
  if(be32(p+sd+12)!=1 || size<24 || be32(p+desc)<(video?86u:36u) || be32(p+desc)>size-16 || cc_be16(p+desc+14)!=1)return 0;
  t->codec=be32(p+desc+4);
  if(video){
    t->width=cc_be16(p+desc+32);t->height=cc_be16(p+desc+34);t->depth=cc_be16(p+desc+82)&31;if(!t->depth && (cc_be16(p+desc+82)&63)==32)t->depth=32;
    if(!t->width || !t->height || t->width>1920 || t->height>1088 ||
       (t->codec!=tag("raw ") && t->codec!=tag("cvid") && t->codec!=tag("rle ") && t->codec!=tag("rpza") && t->codec!=tag("smc ") && t->codec!=tag("jpeg")))return 0;
    if(t->depth!=8 && t->depth!=16 && t->depth!=24 && t->depth!=32)return 0;
    if(t->codec==tag("smc ") && t->depth!=8)return 0;
    if(t->depth==8){
      if(cc_be16(p+desc+82)&32)for(uint32_t i=0;i<256;i++)for(uint32_t c=0;c<3;c++)t->palette[i][c]=(uint8_t)(255-i);
      else for(uint32_t i=0;i<256;i++)for(uint32_t c=0;c<3;c++)t->palette[i][c]=qt_default_palette_256[i*3+c];
      if(cc_be16(p+desc+84)==0){
        uint32_t ct=desc+86,limit=desc+be32(p+desc);
        if(!range(ct,8,limit))return 0;uint32_t flags=cc_be16(p+ct+4),last=cc_be16(p+ct+6);
        if(last>=256 || !range(ct+8,(last+1)*8,limit))return 0;
        for(uint32_t i=0;i<=last;i++){uint32_t entry=ct+8+i*8,slot=flags&0x8000?i:cc_be16(p+entry);if(slot>=256)return 0;
          for(uint32_t c=0;c<3;c++)t->palette[slot][c]=p[entry+2+c*2];}
      }
    }
  }else{
    t->channels=cc_be16(p+desc+24);t->bits=cc_be16(p+desc+26);
    if(cc_be16(p+desc+16)>1 || !t->channels || t->channels>2 || (t->bits!=8 && t->bits!=16) ||
       (t->codec!=tag("raw ") && t->codec!=tag("twos") && t->codec!=tag("sowt") && t->codec!=tag("ulaw") && t->codec!=tag("alaw") && t->codec!=tag("ima4")))return 0;
    if(be32(p+desc+32)>>16!=t->rate)return 0;
    if(t->codec==tag("raw ") && t->bits!=8)return 0;
    if(t->codec==tag("ima4")){
      if(t->bits!=16)return 0;
      if(cc_be16(p+desc+16)==1 && (be32(p+desc)<52 || be32(p+desc+36)!=64 || be32(p+desc+40)!=34 || be32(p+desc+44)!=34*t->channels || be32(p+desc+48)!=2))return 0;
    }
  }
  t->count=be32(p+t->stsz+16);t->unit=be32(p+t->stsz+12);
  if(!t->count || (video && t->count>65536) || (!t->unit && t->count>(be32(p+t->stsz)-20)/4))return 0;
  uint32_t declared_count=t->count;
  t->samples=am_alloc((video?t->count:nc)*sizeof(*t->samples));if(!t->samples)return 0;
  uint32_t sample=0,sc=0;
  if(be32(p+t->stsc+16)!=1)return 0;
  for(uint32_t chunk=1;chunk<=nc;chunk++){
    while(sc+1<ns && be32(p+t->stsc+16+(sc+1)*12)<=chunk)sc++;
    const uint8_t *e=p+t->stsc+16+sc*12;
    uint32_t num=be32(e+4),offset=be32(p+t->stco+12+chunk*4);
    if(!num || num>t->count-sample || be32(e+8)!=1)return 0;
    uint32_t chunk_offset=offset,chunk_bytes=0;
    for(uint32_t j=0;j<num;j++){
      uint32_t bytes=t->unit?t->unit:be32(p+t->stsz+20+sample*4);
      if(!bytes || !range(offset,bytes,m->length))return 0;
      int in_media=0;for(uint32_t k=0;k<m->media_count;k++)if(offset>=m->media_begin[k] && range(offset,bytes,m->media_end[k]))in_media=1;
      if(!in_media)return 0;
      if(video)t->samples[sample]=(struct am_sample){offset,bytes};
      sample++;offset+=bytes;chunk_bytes+=bytes;
    }
    if(!video)t->samples[chunk-1]=(struct am_sample){chunk_offset,chunk_bytes};
  }
  if(sample!=t->count)return 0;
  uint32_t total=0,delta=0;uint64_t duration=0;
  for(uint32_t i=0;i<nt;i++){
    uint32_t n=be32(p+t->stts+16+i*8),d=be32(p+t->stts+20+i*8);
    if(!n || !d || n>declared_count-total)return 0;
    total+=n;delta=gcd(delta,d);duration+=(uint64_t)n*d;
    if(duration>0x7fffffffu)return 0;
  }
  if(total!=declared_count)return 0;
  if(t->elst){
    uint32_t ne=0;if(!m->movie_rate || !table(m,t->elst,12,&ne) || ne>32 || p[t->elst+8])return 0;
    uint32_t start=0;
    for(uint32_t i=0;i<ne;i++){
      const uint8_t *e=p+t->elst+16+i*12;uint64_t scaled=(uint64_t)be32(e)*t->rate;
      uint64_t ticks=am_divide(scaled,m->movie_rate);int32_t media=(int32_t)be32(e+4);
      if(ticks>0x7fffffffu || ticks*m->movie_rate!=scaled || !ticks || be32(e+8)!=0x10000u || media< -1 ||
         (media>=0 && ((uint64_t)(uint32_t)media+ticks>duration)) || ticks>0x7fffffffu-start)return 0;
      t->edits[t->edit_count++]=(struct am_edit){start,(uint32_t)ticks,media<0?0:(uint32_t)media,media<0};start+=(uint32_t)ticks;
      if(video){delta=gcd(delta,(uint32_t)ticks);if(media>=0)delta=gcd(delta,(uint32_t)media);}
    }
  }
  if(video){
    uint64_t expanded=am_divide(duration,delta);if(expanded>65536)return 0;
    uint32_t *map=am_alloc((uint32_t)expanded*4);if(!map)return 0;
    uint32_t pos=0,sample_index=0;
    for(uint32_t i=0;i<nt;i++){
      uint32_t n=be32(p+t->stts+16+i*8),d=be32(p+t->stts+20+i*8),repeat=d/delta;
      for(uint32_t j=0;j<n;j++,sample_index++)for(uint32_t k=0;k<repeat;k++)map[pos++]=sample_index;
    }
    if(t->edit_count){
      struct am_edit *last=&t->edits[t->edit_count-1];uint32_t output=(last->start+last->count)/delta;
      if(!output || output>65536){am_free(map);return 0;}
      t->frame_map=am_alloc(output*4);if(!t->frame_map){am_free(map);return 0;}
      for(uint32_t e=0;e<t->edit_count;e++){
        struct am_edit *edit=&t->edits[e];for(uint32_t k=0;k<edit->count/delta;k++)t->frame_map[edit->start/delta+k]=edit->empty?0xffffffffu:map[edit->source/delta+k];
      }
      am_free(map);t->output_frames=output;
    }else{t->frame_map=map;t->output_frames=(uint32_t)expanded;}
  }else{
    /* PCM and companded audio media time is exactly one sample frame. */
    if(delta!=(t->codec==tag("ima4")?64u:1u))return 0;
    t->count=nc;
  }
  t->scale=delta;
  return 1;
}
struct am_movie *am_movie_open(const uint8_t *data,uint32_t n,struct am_info *info){
  if(!data || n<12 || n>AM_LIMIT || !info)return 0;
  struct am_movie *m=am_alloc(sizeof(*m));if(!m)return 0;
  m->source=am_alloc(n);if(!m->source){am_free(m);return 0;}
  cc_copy(m->source,data,n);m->length=n;
  if((!data[0] && !data[1] && data[2]==1 && (data[3]==0xba || data[3]==0xb3)) || (data[0]==255 && (data[1]&0xe0)==0xe0)){
    if(!mpeg_split(m)){am_movie_close(m);return 0;}
  }else{
    uint32_t budget=1000000;
    if(!atom_scan(m,0,0,n,0,&budget) || (!m->video.handler && !m->audio.handler) || (m->video.handler && !track_open(m,&m->video,1)) ||
       (m->audio.handler && !track_open(m,&m->audio,0))){am_movie_close(m);return 0;}
    struct am_track *v=&m->video,*a=&m->audio;
    m->info=(struct am_info){v->width,v->height,v->output_frames,v->scale,v->rate,0,0,0};
    if(a->handler){
      uint32_t total=0,unit=a->codec==tag("ima4")?a->channels*34:a->channels*((a->codec==tag("ulaw") || a->codec==tag("alaw"))?1:a->bits/8),per=a->codec==tag("ima4")?64:1;
      for(uint32_t i=0;i<a->count;i++){if(a->samples[i].size%unit || a->samples[i].size/unit>(0x7fffffffu-total)/per){am_movie_close(m);return 0;}total+=a->samples[i].size/unit*per;}
      if(a->edit_count){struct am_edit *last=&a->edits[a->edit_count-1];total=last->start+last->count;}
      m->info.audio_frames=total;m->info.audio_rate=a->rate;m->info.audio_channels=a->channels;
    }
    if(!v->handler){m->info.scale=1;m->info.rate=a->rate;}
    uint32_t bytes=((v->width*3+3)&~3u)*v->height;
    m->previous=v->handler ? am_alloc(bytes) : 0;if(v->handler && !m->previous){am_movie_close(m);return 0;}
    if(v->codec==tag("cvid")){m->cinepak=am_alloc(sizeof(*m->cinepak));if(!m->cinepak){am_movie_close(m);return 0;}}
    if(v->codec==tag("smc ")){
      m->smc=am_alloc(sizeof(*m->smc));m->indices=am_alloc(((v->width+3)/4)*((v->height+3)/4)*16);
      if(!m->smc || !m->indices){am_movie_close(m);return 0;}
    }
    m->kind=2;
  }
  uint32_t d=gcd(m->info.scale,m->info.rate);m->info.scale/=d;m->info.rate/=d;
  /* A shared display timeline follows the longer track in both containers.
   * Keep source maps bounded; decoders hold their last actual video frame. */
  if(m->info.frames && m->info.audio_frames){
    uint64_t unit=(uint64_t)m->info.audio_rate*m->info.scale;
    uint64_t frames=am_divide((uint64_t)m->info.audio_frames*m->info.rate+unit-1,unit);
    if(frames>65536){am_movie_close(m);return 0;}
    if(frames>m->info.frames)m->info.frames=(uint32_t)frames;
  }
  *info=m->info;return m;
}
static void rgb555(uint8_t *d,uint32_t c){d[0]=(uint8_t)((c&31)*255/31);d[1]=(uint8_t)(((c>>5)&31)*255/31);d[2]=(uint8_t)(((c>>10)&31)*255/31);}
static void qt_pixel(uint8_t *d,const uint8_t *s,uint32_t depth){if(depth==16)rgb555(d,cc_be16(s));else {if(depth==32)s++;d[0]=s[2];d[1]=s[1];d[2]=s[0];}}
static int qt_frame(struct am_movie *m,uint32_t index){
  struct am_track *v=&m->video;struct am_sample *sample=&v->samples[index];
  const uint8_t *p=m->source+sample->offset;uint32_t n=sample->size,w=v->width,h=v->height,pitch=(w*3+3)&~3u,unit=v->depth/8;
  if(v->codec==tag("jpeg")){
    int width=0,height=0,channels=0;
    if(!stbi_info_from_memory(p,(int)n,&width,&height,&channels) || width!=(int)w || height!=(int)h)return 0;
    uint8_t *rgb=stbi_load_from_memory(p,(int)n,&width,&height,&channels,3);if(!rgb)return 0;
    for(uint32_t y=0;y<h;y++)for(uint32_t x=0;x<w;x++)qt_pixel(m->previous+y*pitch+x*3,rgb+(y*w+x)*3,24);
    stbi_image_free(rgb);return 1;
  }
  if(v->codec==tag("smc ")){
    uint32_t bw=(w+3)/4,blocks=bw*((h+3)/4);
    if(!am_smc_decode(m->smc,p,n,m->indices,blocks))return 0;
    for(uint32_t y=0;y<h;y++)for(uint32_t x=0;x<w;x++){
      uint8_t color=m->indices[((y/4)*bw+x/4)*16+(y&3)*4+(x&3)];
      qt_pixel(m->previous+y*pitch+x*3,v->palette[color],24);
    }
    return 1;
  }
  if(v->codec==tag("cvid")){
    struct cc_bitmap in={40,(int32_t)w,(int32_t)h,1,(uint16_t)v->depth,CC_FOUR('c','v','i','d'),n,0,0,0,0};
    struct cc_bitmap out={40,(int32_t)w,-(int32_t)h,1,24,0,pitch*h,0,0,0,0};
    return !cc_video(CC_FOUR('c','v','i','d'),m->cinepak,&in,p,&out,m->previous);
  }
  if(v->codec==tag("raw ")){
    uint32_t srcpitch=(w*unit+1)&~1u;if(n!=srcpitch*h)return 0;
    for(uint32_t y=0;y<h;y++)for(uint32_t x=0;x<w;x++){const uint8_t *src=p+y*srcpitch+x*unit;qt_pixel(m->previous+y*pitch+x*3,v->depth==8?v->palette[*src]:src,v->depth==8?24:v->depth);}
    return 1;
  }
  if(v->codec==tag("rle ")){
    if(n<6 || be32(p)>n)return 0;uint32_t flags=cc_be16(p+4),at=6,y=0,end=h,group=v->depth==8?4:1;
    if(v->depth==8)unit=4;
    if(flags&8){if(n<14)return 0;y=cc_be16(p+6);end=y+cc_be16(p+10);at=14;}
    if(y>h || end>h)return 0;
    while(y<end && at<n){uint32_t skip=p[at++];if(!skip)break;uint32_t x=(skip-1)*group;
      for(;;){if(at>=n || x>w)return 0;int op=(int8_t)p[at++];if(op==-1)break;
        if(!op){if(at>=n || !p[at])return 0;x+=(p[at++]-1)*group;continue;}
        uint32_t count=op<0?(uint32_t)-op:(uint32_t)op,bytes=unit*(op<0?1:count);
        if(count>(w-x)/group || !range(at,bytes,n))return 0;
        for(uint32_t i=0;i<count;i++)for(uint32_t k=0;k<group;k++){
          const uint8_t *src=p+at+(op<0?0:i*unit)+k;
          qt_pixel(m->previous+y*pitch+(x+i*group+k)*3,v->depth==8?v->palette[*src]:src,v->depth==8?24:v->depth);
        }
        x+=count*group;at+=bytes;
      }y++;
    }return 1;
  }
  /* Apple Video (RPZA): 4x4 block skip, solid, four-colour and literal modes. */
  if(n<4 || p[0]!=0xe1 || cc_be24(p+1)>n)return 0;
  uint32_t at=4,block=0,bw=(w+3)/4,bh=(h+3)/4;
  while(at<n && block<bw*bh){uint32_t op=p[at++],run=(op&31)+1;uint16_t ca=0,cb=0;
    if((op&0xe0)==0x80){if(run>bw*bh-block)return 0;block+=run;continue;}
    if((op&0xe0)==0xa0){if(!range(at,2,n))return 0;ca=(uint16_t)cc_be16(p+at);at+=2;}
    else if((op&0xe0)==0xc0){if(!range(at,4,n))return 0;ca=(uint16_t)cc_be16(p+at);cb=(uint16_t)cc_be16(p+at+2);at+=4;}
    else if(!(op&0x80)){if(at>=n)return 0;ca=(uint16_t)((op<<8)|p[at++]);run=1;op=0;
      if(at<n && (p[at]&128)){if(!range(at,2,n))return 0;cb=(uint16_t)(cc_be16(p+at)&0x7fff);at+=2;op=0xc0;}
    }
    else return 0;
    if(run>bw*bh-block)return 0;
    for(uint32_t b=0;b<run;b++,block++){
      uint8_t colors[4][3];uint32_t mixed1=0,mixed2=0;
      for(uint32_t c=0;c<3;c++){uint32_t a5=(ca>>(c*5))&31,b5=(cb>>(c*5))&31;
        mixed1|=((11*a5+21*b5)>>5)<<(c*5);mixed2|=((21*a5+11*b5)>>5)<<(c*5);}
      rgb555(colors[0],cb);rgb555(colors[1],mixed1);rgb555(colors[2],mixed2);rgb555(colors[3],ca);
      uint32_t bits=0;if((op&0xe0)==0xc0){if(!range(at,4,n))return 0;bits=be32(p+at);at+=4;}
      for(uint32_t y=0;y<4;y++)for(uint32_t x=0;x<4;x++){
        uint8_t rgb[3];uint32_t cell=y*4+x;
        if(!op){uint32_t c=ca;if(cell){if(!range(at,2,n))return 0;c=cc_be16(p+at);at+=2;}rgb555(rgb,c);}
        else cc_copy(rgb,colors[(op&0xe0)==0xa0?3:(bits>>(30-cell*2))&3],3);
        uint32_t px=(block%bw)*4+x,py=(block/bw)*4+y;
        if(px<w && py<h)cc_copy(m->previous+py*pitch+px*3,rgb,3);
      }
    }
  }
  return block==bw*bh;
}
int am_movie_video(struct am_movie *m,uint32_t frame,uint8_t *out,uint32_t pitch){
  if(!m || !out || frame>=m->info.frames || pitch<m->info.width*3)return 0;
  if(m->kind==1){
    if(!m->mpeg_video || frame<m->video_delay){for(uint32_t y=0;y<m->info.height;y++)cc_zero(out+y*pitch,m->info.width*3);return 1;}
    frame-=m->video_delay;if(frame>=m->video_source_frames)frame=m->video_source_frames-1;
    if(frame<m->video_next){plm_video_rewind(m->mpeg_video);m->video_next=0;m->picture=0;}
    while(m->video_next<=frame){m->picture=plm_video_decode(m->mpeg_video);if(!m->picture)return 0;m->video_next++;}
    plm_frame_to_bgr(m->picture,out,(int)pitch);return 1;
  }
  if(frame>=m->video.output_frames)frame=m->video.output_frames-1;
  uint32_t target=m->video.frame_map[frame],stride=(m->info.width*3+3)&~3u;
  if(target==0xffffffffu){for(uint32_t y=0;y<m->info.height;y++)cc_zero(out+y*pitch,m->info.width*3);return 1;}
  if(target<m->qt_next){m->qt_next=0;cc_zero(m->previous,stride*m->info.height);if(m->cinepak)cc_cinepak_release(m->cinepak);if(m->smc)cc_zero(m->smc,sizeof(*m->smc));if(m->indices)cc_zero(m->indices,((m->info.width+3)/4)*((m->info.height+3)/4)*16);}
  while(m->qt_next<=target){if(!qt_frame(m,m->qt_next))return 0;m->qt_next++;}
  m->video_next=frame+1;
  for(uint32_t y=0;y<m->info.height;y++)cc_copy(out+y*pitch,m->previous+y*stride,m->info.width*3);
  return 1;
}
static int16_t compand(uint8_t q,int alaw){
  int value;if(alaw){q^=0x55;value=(q&15)<<4;int e=(q>>4)&7;value+=e?0x108:8;if(e>1)value<<=e-1;return (int16_t)(q&128?value:-value);}
  q=(uint8_t)~q;value=(((q&15)<<3)+132)<<((q>>4)&7);return (int16_t)(q&128?132-value:value-132);
}
static int qt_audio_raw(struct am_movie *m,uint32_t start,uint32_t count,uint8_t *out){
  struct am_track *a=&m->audio;
  if(a->codec==tag("ima4")){
    uint32_t pos=0,written=0,unit=34*a->channels;
    for(uint32_t i=0;i<a->count && count;i++){
      uint32_t frames=a->samples[i].size/unit*64;
      if(start>=pos+frames){pos+=frames;continue;}
      uint32_t offset=start-pos;
      while(offset<frames && count){
        const uint8_t *p=m->source+a->samples[i].offset+(offset/64)*unit;int16_t pcm[128];
        for(uint32_t c=0;c<a->channels;c++){
          const uint8_t *block=p+c*34;uint32_t header=cc_be16(block);int predictor=(int16_t)(header&0xff80u),index=cc_clip((int)(header&127),0,88);
          for(uint32_t k=0;k<64;k++){int code=(block[2+k/2]>>((k&1)*4))&15;pcm[k*a->channels+c]=(int16_t)ima(code,&predictor,&index);}
        }
        uint32_t skip=offset%64,take=64-skip;if(take>count)take=count;
        for(uint32_t k=0;k<take*a->channels;k++){int16_t value=pcm[skip*a->channels+k];out[written++]=(uint8_t)value;out[written++]=(uint8_t)((uint16_t)value>>8);}
        start+=take;offset+=take;count-=take;
      }
      pos+=frames;
    }
    return !count;
  }
  uint32_t srcunit=a->channels*((a->codec==tag("ulaw") || a->codec==tag("alaw"))?1:a->bits/8),pos=0,written=0;
  for(uint32_t i=0;i<a->count && count;i++){
    uint32_t frames=a->samples[i].size/srcunit;
    if(start>=pos+frames){pos+=frames;continue;}
    uint32_t offset=start-pos,take=frames-offset;if(take>count)take=count;
    const uint8_t *p=m->source+a->samples[i].offset+offset*srcunit;
    for(uint32_t f=0;f<take;f++)for(uint32_t c=0;c<a->channels;c++){
      int value;
      if(a->codec==tag("ulaw") || a->codec==tag("alaw"))value=compand(*p++,a->codec==tag("alaw"));
      else if(a->bits==8){value=(a->codec==tag("raw ")?(int)*p-128:(int)(int8_t)*p)*256;p++;}
      else {value=(int16_t)(a->codec==tag("sowt")?cc_le16(p):cc_be16(p));p+=2;}
      out[written++]=(uint8_t)value;out[written++]=(uint8_t)(value>>8);
    }
    count-=take;start+=take;pos+=frames;
  }
  return !count;
}
static int mpeg_audio_raw(struct am_movie *m,uint32_t start,uint32_t count,uint8_t *out){
    if(start<m->audio_next){mp3dec_init(&m->audio_decoder);m->audio_next=0;m->audio_offset=0;m->sound_count=0;m->sound_at=0;}
    uint32_t end=start+count,written=0;
    while(m->audio_next<end){
      if(!m->sound_count || m->sound_at==m->sound_count){
        if(m->audio_offset>=m->audio_length)return 0;
        const uint8_t *input=m->audio_bytes+m->audio_offset;mp3dec_frame_info_t fi={0};
        uint32_t expected=(uint32_t)hdr_frame_samples(input);int decoded=mp3dec_decode_frame(&m->audio_decoder,input,(int)(m->audio_length-m->audio_offset),m->pcm,&fi);
        if(fi.frame_bytes<=0 || fi.frame_offset || (uint32_t)fi.frame_bytes>m->audio_length-m->audio_offset)return 0;
        m->audio_offset+=(uint32_t)fi.frame_bytes;m->sound_at=0;m->sound_count=expected;
        if(decoded<=0)cc_zero(m->pcm,expected*2*sizeof(int16_t));
        else if(fi.channels==1)for(uint32_t i=(uint32_t)decoded;i;i--){m->pcm[(i-1)*2]=m->pcm[i-1];m->pcm[(i-1)*2+1]=m->pcm[i-1];}
      }
      if(m->audio_next>=start)for(uint32_t c=0;c<2;c++){
        int value=m->pcm[m->sound_at*2+c];out[written++]=(uint8_t)value;out[written++]=(uint8_t)(value>>8);
      }
      m->sound_at++;m->audio_next++;
    }return 1;
}
int am_movie_audio(struct am_movie *m,uint32_t start,uint32_t count,uint8_t *out){
  if(!m || !out || start>m->info.audio_frames || count>m->info.audio_frames-start)return 0;
  if(m->kind==1){
    if(start<m->audio_delay){uint32_t take=m->audio_delay-start;if(take>count)take=count;cc_zero(out,take*4);start+=take;count-=take;out+=take*4;}
    return !count || mpeg_audio_raw(m,start-m->audio_delay,count,out);
  }
  struct am_track *a=&m->audio;
  if(!a->edit_count)return qt_audio_raw(m,start,count,out);
  for(uint32_t i=0;i<a->edit_count && count;i++){
    struct am_edit *e=&a->edits[i];if(start>=e->start+e->count)continue;
    uint32_t offset=start-e->start,take=e->count-offset;if(take>count)take=count;
    uint32_t bytes=take*a->channels*2;
    if(e->empty)cc_zero(out,bytes);else if(!qt_audio_raw(m,e->source+offset,take,out))return 0;
    start+=take;count-=take;out+=bytes;
  }
  return !count;
}
