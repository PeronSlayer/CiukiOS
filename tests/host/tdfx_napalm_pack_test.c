/* Independent pixel-format arithmetic for the complete original packers. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "third_party/glide3x/ciuki/napalm_pack.h"
#define W 17u
#define H 9u
#define MAX_OUTPUT ((W*4u+10u)*H+32u)
static void oracle(const struct tdfx_napalm_pixels *r, unsigned target, bool dither,
                   unsigned char *out, unsigned pitch)
{
    unsigned error[4] = {0};
    bool diffusion = dither && (r->shift ||
        (target == TDFX_NAPALM_565 && r->source_format == TDFX_NAPALM_8888) ||
        (target == TDFX_NAPALM_1555 && r->source_format == TDFX_NAPALM_565));
    for (unsigned y = 0; y < r->height; y++) for (unsigned x = 0; x < r->width; x++) {
        unsigned q[4];
        for (unsigned k = 0; k < 4; k++) {
            unsigned bits = target == TDFX_NAPALM_8888 || k == 3 ? 8u :
                target == TDFX_NAPALM_565 && k == 1 ? 6u : 5u;
            unsigned drop = 8-bits, divisor = 1u << (r->shift+drop);
            unsigned value = r->components[(y*r->width+x)*4+k];
            if (diffusion) {
                unsigned adjusted = value + error[k] - (drop ? value/(1u<<bits) : 0u);
                unsigned maximum = ((1u<<bits)-1u)*divisor;
                if (adjusted > maximum) adjusted = maximum;
                q[k] = adjusted/divisor;
                error[k] = adjusted%divisor;
            } else q[k] = value/divisor;
        }
        if (target == TDFX_NAPALM_8888) for (unsigned k = 0; k < 4; k++) out[y*pitch+x*4+k] = q[k];
        else {
            unsigned packed = q[0] | (q[1]<<5) | (q[2]<<(target == TDFX_NAPALM_565 ? 11 : 10));
            out[y*pitch+x*2] = packed;
            out[y*pitch+x*2+1] = packed>>8;
        }
    }
}
int main(void)
{
    uint16_t source[W*H*4];
    unsigned char output[MAX_OUTPUT], expected[MAX_OUTPUT];
    struct tdfx_napalm_pixels r = {source,sizeof(source),W,H,0,TDFX_NAPALM_565};
    unsigned cases = 0;
    for (unsigned format=0;format<3;format++) for (unsigned target=0;target<3;target++)
        for (unsigned shift=0;shift<4;shift++) for (unsigned dither=0;dither<2;dither++) {
            r.source_format = format; r.shift=shift;
            unsigned maximum = 255u<<shift;
            for (unsigned i=0;i<W*H*4;i++) source[i]=(i*197u+(i%7)*13u)%(maximum+1u);
            /* Exact extremes include the RGB1555 red high-bit regression. */
            source[0]=0; source[1]=0; source[2]=maximum; source[3]=maximum;
            unsigned pitch=W*(target==TDFX_NAPALM_8888 ? 4u : 2u)+10u;
            memset(output,0xa5,sizeof(output)); memset(expected,0xa5,sizeof(expected));
            oracle(&r,target,dither,expected,pitch);
            assert(!tdfx_port_napalm_pack(&r,target,dither,output,pitch,sizeof(output)));
            if (memcmp(output,expected,sizeof(output))) {
                for (unsigned i=0;i<sizeof(output);i++) if(output[i]!=expected[i]) {
                    fprintf(stderr,"format=%u target=%u shift=%u dither=%u byte=%u actual=%x expected=%x\n",
                        format,target,shift,dither,i,output[i],expected[i]); break;
                }
                assert(0);
            }
            cases++;
        }
    r.shift=0;
    memset(output,0xa5,sizeof(output)); memcpy(expected,output,sizeof(output));
    for (unsigned i=0;i<W*H*4;i++) source[i]=i%256u;
    source[W*H*4-1]=256;
    assert(tdfx_port_napalm_pack(&r,TDFX_NAPALM_565,true,output,W*2,sizeof(output))==-22);
    source[W*H*4-1]=0;
    r.component_bytes=sizeof(source)-1;
    assert(tdfx_port_napalm_pack(&r,TDFX_NAPALM_565,true,output,W*2,sizeof(output))==-22);
    r.component_bytes=sizeof(source);
    assert(tdfx_port_napalm_pack(&r,TDFX_NAPALM_565,true,output+1,W*2,sizeof(output)-1)==-22);
    assert(tdfx_port_napalm_pack(&r,TDFX_NAPALM_565,true,output,W*2,4)==-22);
    assert(tdfx_port_napalm_pack(&r,TDFX_NAPALM_565,true,output,W*2-2,sizeof(output))==-22);
    assert(tdfx_port_napalm_pack(&r,TDFX_NAPALM_565,true,source,W*2,sizeof(source))==-22);
    assert(tdfx_port_napalm_pack(&r,(enum tdfx_napalm_format)-1,true,output,W*2,sizeof(output))==-22);
    r.shift=4;
    assert(tdfx_port_napalm_pack(&r,TDFX_NAPALM_565,true,output,W*2,sizeof(output))==-22);
    assert(!memcmp(output,expected,sizeof(output)));
    printf("tdfx original final SLI/AA packing: %u exact format/sample/dither/stride cases, 1555 red, atomic bounds PASS\n",cases);
    return 0;
}
