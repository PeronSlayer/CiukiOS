/* Private SF3 decoder, existing stb_vorbis 1.22. SPDX-License-Identifier: MIT.
 * Prefix every external entry point: the desktop/other libraries may also
 * use stb_vorbis. No exported decoder namespace is shared. */
#ifndef CIUKI_SF3_DECODE_H
#define CIUKI_SF3_DECODE_H
#include <alloca.h> /* stb_vorbis temp_alloc, as apps/music/vorbis.c */
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#define stb_vorbis_get_info ciuki_sf3_stb_vorbis_get_info
#define stb_vorbis_get_comment ciuki_sf3_stb_vorbis_get_comment
#define stb_vorbis_get_error ciuki_sf3_stb_vorbis_get_error
#define stb_vorbis_close ciuki_sf3_stb_vorbis_close
#define stb_vorbis_get_sample_offset ciuki_sf3_stb_vorbis_get_sample_offset
#define stb_vorbis_get_file_offset ciuki_sf3_stb_vorbis_get_file_offset
#define stb_vorbis_open_pushdata ciuki_sf3_stb_vorbis_open_pushdata
#define stb_vorbis_decode_frame_pushdata ciuki_sf3_stb_vorbis_decode_frame_pushdata
#define stb_vorbis_flush_pushdata ciuki_sf3_stb_vorbis_flush_pushdata
#define stb_vorbis_decode_filename ciuki_sf3_stb_vorbis_decode_filename
#define stb_vorbis_decode_memory ciuki_sf3_stb_vorbis_decode_memory
#define stb_vorbis_open_memory ciuki_sf3_stb_vorbis_open_memory
#define stb_vorbis_open_filename ciuki_sf3_stb_vorbis_open_filename
#define stb_vorbis_open_file ciuki_sf3_stb_vorbis_open_file
#define stb_vorbis_open_file_section ciuki_sf3_stb_vorbis_open_file_section
#define stb_vorbis_seek_frame ciuki_sf3_stb_vorbis_seek_frame
#define stb_vorbis_seek ciuki_sf3_stb_vorbis_seek
#define stb_vorbis_seek_start ciuki_sf3_stb_vorbis_seek_start
#define stb_vorbis_stream_length_in_samples ciuki_sf3_stb_vorbis_stream_length_in_samples
#define stb_vorbis_stream_length_in_seconds ciuki_sf3_stb_vorbis_stream_length_in_seconds
#define stb_vorbis_get_frame_float ciuki_sf3_stb_vorbis_get_frame_float
#define stb_vorbis_get_frame_short_interleaved ciuki_sf3_stb_vorbis_get_frame_short_interleaved
#define stb_vorbis_get_frame_short ciuki_sf3_stb_vorbis_get_frame_short
#define stb_vorbis_get_samples_float_interleaved ciuki_sf3_stb_vorbis_get_samples_float_interleaved
#define stb_vorbis_get_samples_float ciuki_sf3_stb_vorbis_get_samples_float
#define stb_vorbis_get_samples_short_interleaved ciuki_sf3_stb_vorbis_get_samples_short_interleaved
#define stb_vorbis_get_samples_short ciuki_sf3_stb_vorbis_get_samples_short
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#ifdef __clang__
#pragma clang diagnostic ignored "-Wtautological-compare"
#endif
#include "../../third_party/stb/stb_vorbis.c"
#pragma GCC diagnostic pop
#undef stb_vorbis_get_info
#undef stb_vorbis_get_comment
#undef stb_vorbis_get_error
#undef stb_vorbis_close
#undef stb_vorbis_get_sample_offset
#undef stb_vorbis_get_file_offset
#undef stb_vorbis_open_pushdata
#undef stb_vorbis_decode_frame_pushdata
#undef stb_vorbis_flush_pushdata
#undef stb_vorbis_decode_filename
#undef stb_vorbis_decode_memory
#undef stb_vorbis_open_memory
#undef stb_vorbis_open_filename
#undef stb_vorbis_open_file
#undef stb_vorbis_open_file_section
#undef stb_vorbis_seek_frame
#undef stb_vorbis_seek
#undef stb_vorbis_seek_start
#undef stb_vorbis_stream_length_in_samples
#undef stb_vorbis_stream_length_in_seconds
#undef stb_vorbis_get_frame_float
#undef stb_vorbis_get_frame_short_interleaved
#undef stb_vorbis_get_frame_short
#undef stb_vorbis_get_samples_float_interleaved
#undef stb_vorbis_get_samples_float
#undef stb_vorbis_get_samples_short_interleaved
#undef stb_vorbis_get_samples_short

static int sf3_decode(const uint8_t *data,unsigned bytes,unsigned rate,int16_t *pcm,unsigned frames)
{
    /* Ogg CRC-32 is non-reflected, initial/final zero, polynomial 04c11db7.
     * sf_validate has already checked page lengths, sequencing and EOS. */
    for(unsigned at=0;at<bytes;) {
        if(bytes-at<27 || bytes-at<27u+data[at+26])return -EINVAL;
        unsigned len=27+data[at+26];
        for(unsigned i=0;i<data[at+26];i++)len+=data[at+27+i];
        if(len>bytes-at)return -EINVAL;
        uint32_t crc=0,wanted=0;
        for(unsigned i=0;i<4;i++)wanted|=(uint32_t)data[at+22+i]<<(8*i);
        for(unsigned i=0;i<len;i++) {
            crc^=(uint32_t)(i>=22 && i<26 ? 0 : data[at+i])<<24;
            for(unsigned bit=0;bit<8;bit++)crc=(crc<<1)^((crc&0x80000000u) ? 0x04c11db7u : 0);
        }
        if(crc!=wanted)return -EINVAL;
        at+=len;
    }
    /* A bounded decoder arena also bounds hostile Vorbis setup allocations.
     * It is charged to the pre-existing 16 MiB loader headroom. */
    char *arena=malloc(2u*1024u*1024u);if(!arena)return -ENOMEM;
    stb_vorbis_alloc alloc={arena,2*1024*1024};int error=0;
    stb_vorbis *v=ciuki_sf3_stb_vorbis_open_memory(data,(int)bytes,&error,&alloc);
    if(!v){free(arena);return error==VORBIS_outofmem ? -ENOMEM : -EINVAL;}
    stb_vorbis_info info=ciuki_sf3_stb_vorbis_get_info(v);
    int e=0;
    /* EOS granule is the exact length. stb 1.22 may expose transform padding
     * beyond it on some short final blocks; never copy that padding. */
    if(info.channels!=1 || info.sample_rate!=rate ||
       ciuki_sf3_stb_vorbis_stream_length_in_samples(v)!=frames ||
       ciuki_sf3_stb_vorbis_get_samples_short_interleaved(v,1,pcm,(int)frames)!=(int)frames ||
       ciuki_sf3_stb_vorbis_get_error(v)!=VORBIS__no_error)e=-EINVAL;
    ciuki_sf3_stb_vorbis_close(v);free(arena);return e;
}
#endif
