/* Bounded native TWAIN DIB to multipage TIFF. Authored, MIT.
 * Private inclusion, independent host reader verifies the exported pixels. */
static uint32_t tw_u32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static unsigned tw_u16(const uint8_t *p){return p[0]|(unsigned)p[1]<<8;}
static void tw_put16(uint8_t *p,unsigned n){p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);}
static void tw_put32(uint8_t *p,uint32_t n){tw_put16(p,n);tw_put16(p+2,n>>16);}
static int tw_tiff_page(FILE *file,const uint8_t *dib,size_t bytes,uint32_t *previous)
{
    if(!dib||bytes<40||tw_u32(dib)<40||tw_u32(dib)>bytes||tw_u16(dib+12)!=1||tw_u32(dib+16)!=0)return -1;
    int32_t width=(int32_t)tw_u32(dib+4),height=(int32_t)tw_u32(dib+8);unsigned bits=tw_u16(dib+14);
    if(width<=0||width>8192||!height||height< -8192||height>8192||!(bits==1||bits==4||bits==8||bits==24||bits==32))return -1;
    unsigned w=(unsigned)width,h=(unsigned)(height<0?-height:height),colors=bits<=8?tw_u32(dib+32):0;
    if(bits<=8&&!colors)colors=1u<<bits;
    if((uint64_t)w*h>4096u*4096u||colors>(1u<<8)||(bits<=8&&colors>(1u<<bits)))return -1;
    size_t offset=(size_t)tw_u32(dib)+4u*colors,stride=((size_t)w*bits+31)/32*4;
    if(offset>bytes||stride*h>bytes-offset)return -1;
    if(fseek(file,0,SEEK_END))return -1;long end=ftell(file);if(end<0)return -1;
    uint32_t at=end?(uint32_t)end:8,payload=w*h*3u;
    enum { FIELDS=10, HEAD=2+FIELDS*12+4+6 };
    if(at>(32u<<20)-HEAD||payload>(32u<<20)-HEAD-at)return -1;
    uint8_t header[HEAD];memset(header,0,sizeof(header));tw_put16(header,FIELDS);
    const uint32_t values[][4]={{256,4,1,w},{257,4,1,h},{258,3,3,at+HEAD-6},{259,3,1,1},{262,3,1,2},
        {273,4,1,at+HEAD},{277,3,1,3},{278,4,1,h},{279,4,1,payload},{284,3,1,1}};
    for(unsigned i=0;i<FIELDS;i++){uint8_t *p=header+2+12*i;tw_put16(p,values[i][0]);tw_put16(p+2,values[i][1]);tw_put32(p+4,values[i][2]);tw_put32(p+8,values[i][3]);}
    tw_put16(header+HEAD-6,8);tw_put16(header+HEAD-4,8);tw_put16(header+HEAD-2,8);
    if(!end){const uint8_t start[8]={'I','I',42,0,8,0,0,0};if(fwrite(start,1,8,file)!=8)return -1;}
    if(fwrite(header,1,HEAD,file)!=HEAD)return -1;
    uint8_t *row=malloc((size_t)w*3);if(!row)return -1;int error=0;
    for(unsigned y=0;y<h&&!error;y++) {
        const uint8_t *in=dib+offset+stride*(height<0?y:h-1-y);
        for(unsigned x=0;x<w;x++) {
            const uint8_t *color;
            if(bits<=8) {
                unsigned value=bits==8?in[x]:bits==4?(in[x/2]>>(x%2?0:4))&15:(in[x/8]>>(7-x%8))&1;
                if(value>=colors){error=1;break;}color=dib+tw_u32(dib)+value*4;
            } else color=in+(size_t)x*(bits/8);
            row[x*3]=color[2];row[x*3+1]=color[1];row[x*3+2]=color[0];
        }
        if(!error&&fwrite(row,1,w*3,file)!=w*3)error=1;
    }
    free(row);
    if(!error&&*previous){uint8_t next[4];tw_put32(next,at);if(fseek(file,*previous,SEEK_SET)||fwrite(next,1,4,file)!=4)error=1;}
    if(error||fseek(file,0,SEEK_END))return -1;*previous=at+2+FIELDS*12;return 0;
}
