/* QT SMC algorithm: FFmpeg (C) 2003, Mike Melanson. LGPL-2.1-or-later.
 * Independent bounded block representation; original source and licence:
 * https://github.com/FFmpeg/FFmpeg/blob/n7.1/libavcodec/smc.c */
struct am_smc {uint8_t pairs[256][2],quads[256][4],octets[256][8];};
static int am_smc_decode(struct am_smc *s,const uint8_t *p,uint32_t n,uint8_t *out,uint32_t blocks){
  if(n<4 || cc_be24(p+1)>n)return 0;
  uint32_t at=4,b=0,pi=0,qi=0,oi=0;
  while(b<blocks){
    if(at>=n)return 0;
    uint32_t op=p[at++],kind=op>>4,run=(op&15)+1;
    if(kind<8 && (kind&1)){if(at>=n)return 0;run=(uint32_t)p[at++]+1;}
    if(kind==4 || kind==5){if(run>0xffffffffu/2)return 0;run*=2;}
    if(run>blocks-b)return 0;
    if(kind<2){b+=run;continue;}
    if(kind<6){uint32_t previous=kind<4?1:2;if(b<previous)return 0;
      uint32_t base=b-previous;for(uint32_t j=0;j<run;j++,b++)cc_copy(out+b*16,out+(base+j%previous)*16,16);continue;}
    if(kind<8){if(at>=n)return 0;uint8_t color=p[at++];for(uint32_t j=0;j<run;j++,b++)for(uint32_t k=0;k<16;k++)out[b*16+k]=color;continue;}
    if(kind>=14){if(run>(n-at)/16)return 0;cc_copy(out+b*16,p+at,run*16);at+=run*16;b+=run;continue;}
    uint32_t colors=kind<10?2:kind<12?4:8,index=0;
    uint8_t *table=colors==2?&s->pairs[0][0]:colors==4?&s->quads[0][0]:&s->octets[0][0];
    uint32_t *next=colors==2?&pi:colors==4?&qi:&oi;
    if(!(kind&1)){if(colors>n-at)return 0;index=*next;cc_copy(table+index*colors,p+at,colors);at+=colors;*next=(index+1)&255;}
    else {if(at>=n)return 0;index=p[at++];}
    for(uint32_t j=0;j<run;j++,b++){
      if(colors==2){if(n-at<2)return 0;uint32_t flags=cc_be16(p+at);at+=2;for(uint32_t k=0;k<16;k++)out[b*16+k]=table[index*2+((flags>>(15-k))&1)];}
      else if(colors==4){if(n-at<4)return 0;uint32_t flags=cc_be32(p+at);at+=4;for(uint32_t k=0;k<16;k++)out[b*16+k]=table[index*4+((flags>>(30-k*2))&3)];}
      else {if(n-at<6)return 0;uint32_t a=cc_be16(p+at),c=cc_be16(p+at+2),d=cc_be16(p+at+4);at+=6;
        uint32_t first=((a&0xfff0)<<8)|(c>>4),second=((d&0xfff0)<<8)|((a&15)<<8)|((c&15)<<4)|(d&15);
        for(uint32_t k=0;k<16;k++){uint32_t flags=k<8?first:second;out[b*16+k]=table[index*8+((flags>>(21-(k&7)*3))&7)];}}
    }
  }
  return 1;
}
