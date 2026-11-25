/* Offline Ciuki SF3 encoder v1. MIT.
 * One mono S16LE sample on stdin, Ogg Vorbis on stdout. No random serial,
 * tags, dates, gain, resampling or changes to SoundFont metadata.
 * Encoding follows Xiph's libvorbisenc API overview (see validation record). */
#include <vorbis/vorbisenc.h>
#include <ogg/ogg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int page(const ogg_page *p)
{
    return fwrite(p->header,1,(size_t)p->header_len,stdout)==(size_t)p->header_len &&
           fwrite(p->body,1,(size_t)p->body_len,stdout)==(size_t)p->body_len;
}
int main(int argc,char **argv)
{
    if(argc==2 && !strcmp(argv[1],"--version")) {
        printf("ciuki-sf3encode-v1; %s; quality=0.6; serial=1128879435; gain=0dB\n",vorbis_version_string());
        return 0;
    }
    if(argc!=2)return 1;
    char *end;long rate=strtol(argv[1],&end,10);
    if(*end || rate<4000 || rate>192000)return 1;
    vorbis_info info;vorbis_comment comment;vorbis_dsp_state dsp;vorbis_block block;
    ogg_stream_state stream;ogg_packet packet,headers[3];ogg_page out;
    vorbis_info_init(&info);
    if(vorbis_encode_init_vbr(&info,1,rate,0.6f))return 1;
    vorbis_comment_init(&comment);
    if(vorbis_analysis_init(&dsp,&info) || vorbis_block_init(&dsp,&block) ||
       ogg_stream_init(&stream,1128879435))return 1;
    if(vorbis_analysis_headerout(&dsp,&comment,&headers[0],&headers[1],&headers[2]))return 1;
    for(unsigned i=0;i<3;i++)if(ogg_stream_packetin(&stream,&headers[i]))return 1;
    while(ogg_stream_flush(&stream,&out))if(!page(&out))return 1;
    int eof=0;
    while(!eof) {
        unsigned char raw[8192];size_t n=fread(raw,1,sizeof(raw),stdin);
        if(ferror(stdin) || (n&1))return 1;
        if(!n){eof=1;vorbis_analysis_wrote(&dsp,0);}
        else {
            float **pcm=vorbis_analysis_buffer(&dsp,(int)n/2);
            if(!pcm)return 1;
            for(size_t i=0;i<n/2;i++) {
                unsigned word=raw[2*i]+256u*raw[2*i+1];
                pcm[0][i]=(word>=32768 ? (int)word-65536 : (int)word)/32768.0f;
            }
            vorbis_analysis_wrote(&dsp,(int)n/2);
        }
        while(vorbis_analysis_blockout(&dsp,&block)==1) {
            if(vorbis_analysis(&block,NULL) || vorbis_bitrate_addblock(&block))return 1;
            while(vorbis_bitrate_flushpacket(&dsp,&packet)) {
                if(ogg_stream_packetin(&stream,&packet))return 1;
                while(ogg_stream_pageout(&stream,&out))if(!page(&out))return 1;
            }
        }
    }
    while(ogg_stream_flush(&stream,&out))if(!page(&out))return 1;
    ogg_stream_clear(&stream);vorbis_block_clear(&block);vorbis_dsp_clear(&dsp);
    vorbis_comment_clear(&comment);vorbis_info_clear(&info);
    return fflush(stdout) ? 1 : 0;
}
