/* Packet preparation and decoder evidence only; NOT backend qualification.
 * Independent float raster oracle for the untextured address/vertex fixtures.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/unichrome/unichrome3d.h"
#include "unichrome3d_oracle.h"

static struct uc3d_bindings binding;
static struct render3d_request request;
static uint32_t scalar_color[32*32],model_color[32*32];
static uint16_t scalar_depth[32*32],model_depth[32*32];
static uint32_t seed=0x574f4f46;
static uint32_t random_word(void) { seed=seed*1664525u+1013904223u; return seed; }
static float as_float(uint32_t word) { float f; memcpy(&f,&word,4); return f; }
static uint32_t float_word(float f) { uint32_t word; memcpy(&word,&f,4); return word; }
static struct uc3d_bindings bindings(void)
{
    struct uc3d_bindings b={.heap={4096,8*1024*1024}};
    assert(!uc3d_surface_layout(8192,32,32,false,&b.color));
    assert(!uc3d_surface_layout(32768,32,32,true,&b.depth));
    assert(!uc3d_texture_layout(65536,32,16,6,&b.texture[0]));
    assert(!uc3d_texture_layout(131072,16,32,6,&b.texture[1]));
    return b;
}
static void layouts(void)
{
    assert(uc3d_chip_class(0x1106,0x3122)==UC3D_CLE266);
    assert(uc3d_chip_class(0x1106,0x7205)==UC3D_KM400);
    assert(uc3d_chip_class(0x1106,0x3108)==UC3D_K8M800);
    assert(uc3d_chip_class(0x1106,0x3118)==UC3D_PM800);
    assert(!uc3d_chip_class(0x1106,0x3157) && !uc3d_chip_class(0x5333,0x3122));
    struct uc3d_surface surface;
    assert(!uc3d_surface_layout(4096,1024,768,false,&surface));
    assert(surface.pitch==4096 && surface.bytes==3145728);
    assert(!uc3d_surface_layout(4096,17,3,true,&surface));
    assert(surface.pitch==64 && surface.bytes==4096);
    assert(uc3d_surface_layout(0xfffff000,1024,1024,false,&surface)<0);
    assert(uc3d_surface_layout(4097,16,16,false,&surface)<0);
    struct uc3d_texture t;
    assert(!uc3d_texture_layout(0x1000000,512,512,10,&t));
    uint32_t at=t.first,w=512,h=512;
    for (unsigned i=0;i<10;i++) {
        unsigned pitch=w*4<32 ? 32 : w*4;
        assert(t.level[i].first==at && t.level[i].pitch==pitch);
        assert(t.level[i].width==w && t.level[i].height==h);
        at+=pitch*h; if (w>1) w/=2; if (h>1) h/=2;
    }
    assert(t.bytes==((at-t.first+4095)&~4095u));
    assert(uc3d_texture_layout(4096,1024,1024,11,&t)<0);
    assert(uc3d_texture_layout(4096,512,512,11,&t)<0);
    assert(uc3d_texture_layout(4096,31,16,1,&t)<0);
    assert(uc3d_texture_layout(0xfffff000,512,512,10,&t)<0);
    struct render3d_extent reserved[]={{0,0x200001},{0x400001,0x1ffffe},{0xfff000,4096}},heap;
    assert(!uc3d_heap_candidate(32u<<20,16u<<20,reserved,3,UC3D_TEXTURE_MIN,&heap));
    assert(heap.first==0x600000 && heap.bytes==0x9ff000);
    assert(uc3d_heap_candidate(0,16u<<20,reserved,3,4096,&heap)<0);
    assert(uc3d_heap_candidate(16u<<20,16u<<20,reserved,3,16u<<20,&heap)<0);
    reserved[0]=(struct render3d_extent){0xfffff000,8192};
    assert(uc3d_heap_candidate(16u<<20,16u<<20,reserved,3,4096,&heap)<0);
    for (unsigned trial=0;trial<2000;trial++) {
        uint32_t n=random_word();
        for (unsigned frac=0;frac<=32;frac++)
            assert(uc3d_fixed_ieee(n,frac)==float_word((float)ldexp((double)n,-(int)frac)));
    }
    puts("PASS layout: four PCI classes, measured UMA intersection, exclusions, mip tails, 66000 IEEE conversions");
}
static size_t stream(uint32_t *out,unsigned units,unsigned enable,unsigned compare)
{
    binding=bindings();
    size_t count=(size_t)uc3d_target_packet(&binding,enable|(units ? UC3D_TEXTURE : 0),compare,out,512);
    assert(count==11 || count==15);
    if (units) {
        out[count++]=0xf210f110; out[count++]=0xfe020000; out[count++]=units==2 ? 8 : 0;
        for (unsigned i=0;i<units;i++) {
            int n=uc3d_texture_packet(&binding.texture[i],i,out+count,512-count); assert(n>0); count+=(size_t)n;
        }
    }
    int state_words=uc3d_state_packet(&request.state,units,out+count,512-count); assert(state_words>0); count+=(size_t)state_words;
    int32_t uv1[3][2]={{0,0},{65536,0},{0,65536}};
    int n=uc3d_triangle_packet(request.vertices,units,uv1,out+count,512-count); assert(n>0);
    return count+(size_t)n;
}
static void reject(const uint32_t *words,size_t count,const struct uc3d_bindings *b)
{
    struct uc3d_verified unchanged={0xaaaaaaaa,0xbbbbbbbb,0xcccccccc,0xdddddddd},result=unchanged;
    assert(uc3d_verify(words,count,b,&result)<0);
    assert(!memcmp(&result,&unchanged,sizeof(result)));
}
static void packets_and_fuzz(void)
{
    uint32_t words[512],changed[512];
    struct uc3d_verified result;
    unsigned accepted=0,rejected=0,upstream_rejected=0;
    for (unsigned z=0;z<=65535;z++) {
        struct render3d_vertex v[3]={{.z=z},{.z=z},{.z=z}};
        assert(uc3d_triangle_packet(v,0,NULL,words,512)==17);
        assert(words[6]==float_word((float)((double)z/65535)));
    }
    for (unsigned units=0;units<=2;units++) {
        size_t count=stream(words,units,UC3D_ZTEST|UC3D_ZWRITE,1);
        assert(!uc3d_verify(words,count,&binding,&result));
        assert(drm_h2_oracle(words,count));
        assert(result.triangles==1 && result.texture_units==units);
        assert(words[3]==0x40002000 && words[4]==0x41000000 && words[5]==0x42090080);
        assert(words[count-1]==0xee121300);
        if (!units) assert(words[32]==0xec007400 && words[33]==0xee021000);
        for (size_t end=0;end<count;end++) {
            int e=uc3d_verify(words,end,&binding,&result);
            if (!e) assert(drm_h2_oracle(words,end));
        }
        /* Every reserved/memory-mode subaddress, even when followed by a
         * correct overwrite, must refuse the ENTIRE stream. */
        for (unsigned sub=0;sub<256;sub++) {
            memcpy(changed,words,count*4);
            changed[3]=sub<<24|0x002001;
            int e=uc3d_verify(changed,count,&binding,&result);
            assert(e<0); /* no other state can replace this required base */
        }
        for (unsigned trial=0;trial<50000;trial++) {
            memcpy(changed,words,count*4);
            size_t which=random_word()%count;
            changed[which]^=1u<<(random_word()%32);
            if (trial&1) changed[random_word()%count]=random_word();
            bool source=drm_h2_oracle(changed,count);
            int e=uc3d_verify(changed,count,&binding,&result);
            if (!source) { upstream_rejected++; assert(e<0); }
            if (!e) { accepted++; assert(source); }
            else rejected++;
        }
        /* A malicious address followed by the original safe address is not
         * made safe by checking only the final register image. */
        memcpy(changed,words,3*4); changed[3]=0x40000000;
        memcpy(changed+4,words+3,(count-3)*4);
        reject(changed,count+1,&binding);
        struct uc3d_bindings bad=binding;
        bad.color.first=bad.heap.first; reject(words,count,&bad); /* no leading guard */
        bad=binding; bad.heap.bytes=8192; reject(words,count,&bad);
        bad=binding; bad.depth.first=bad.color.first; reject(words,count,&bad);
        bad=binding; bad.texture[0].level[0].pitch+=32; reject(words,count,&bad);
        bad=binding; bad.heap.first=0xfffff000; reject(words,count,&bad);
        reject(words,UC3D_MAX_WORDS+1,&binding);
        for (unsigned trial=0;trial<10000;trial++) {
            unsigned n=random_word()%512;
            for (unsigned i=0;i<n;i++) changed[i]=random_word();
            reject(changed,n,&binding);
        }
    }
    uint32_t guard[64],before[64]; memset(guard,0xa5,sizeof(guard)); memcpy(before,guard,sizeof(guard));
    binding=bindings();
    assert(uc3d_target_packet(&binding,0,0,guard,10)<0 && !memcmp(guard,before,sizeof(guard)));
    assert(uc3d_triangle_packet(request.vertices,2,NULL,guard,64)<0 && !memcmp(guard,before,sizeof(guard)));
    assert(uc3d_texture_packet(&binding.texture[0],2,guard,64)<0 && !memcmp(guard,before,sizeof(guard)));
    /* Packed high bytes must change per mip when a chain crosses 32 MiB.
     * Both ten-level 512 and nine-level 256 chains exercise all dimension
     * groups and the last (partial) packed address group. */
    binding.heap=(struct render3d_extent){0x1000000,0x2000000};
    assert(!uc3d_surface_layout(0x1001000,32,32,false,&binding.color));
    assert(!uc3d_surface_layout(0x1005000,32,32,true,&binding.depth));
    assert(!uc3d_texture_layout(0x1fff000,512,512,10,&binding.texture[0]));
    assert(!uc3d_texture_layout(0x2300000,256,256,9,&binding.texture[1]));
    size_t count=(size_t)uc3d_target_packet(&binding,UC3D_TEXTURE,0,words,512);
    assert(count==11);
    words[count++]=0xf210f110; words[count++]=0xfe020000; words[count++]=8;
    size_t texture_start=count;
    int n=uc3d_texture_packet(&binding.texture[0],0,words+count,512-count);
    assert(n==32 && words[count+24]==0x20020201); count+=(size_t)n;
    n=uc3d_texture_packet(&binding.texture[1],1,words+count,512-count); assert(n==29); count+=(size_t)n;
    n=uc3d_state_packet(&request.state,2,words+count,512-count); assert(n>0); count+=(size_t)n;
    const int32_t uv1[3][2]={{0,0},{65536,0},{0,65536}};
    n=uc3d_triangle_packet(request.vertices,2,uv1,words+count,512-count); assert(n==32); count+=(size_t)n;
    assert(!uc3d_verify(words,count,&binding,&result) && result.texture_units==2 && drm_h2_oracle(words,count));
    words[texture_start+24]^=0x100;
    reject(words,count,&binding);
    printf("PASS verifier: 150000 mutations (%u accepted/%u refused, %u upstream grammar refusals), 30000 arbitrary streams, guards/rollback\n",
           accepted,rejected,upstream_rejected);
}
struct point { double x,y,z; uint32_t color; };
static double cross(struct point a,struct point b,double x,double y)
{ return (b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x); }
static bool inclusive(struct point a,struct point b)
{ return b.y<a.y || (b.y==a.y && b.x>a.x); }
static bool depth_pass(unsigned a,unsigned b,unsigned func)
{
    switch (func) { case 0:return false; case 1:return a<b; case 2:return a==b;
    case 3:return a<=b; case 4:return a>b; case 5:return a!=b; case 6:return a>=b; default:return true; }
}
/* The model consumes words, never the original render3d request. This small
 * oracle intentionally implements ONLY the untextured fixture subset. */
static void model(const uint32_t *words,size_t count)
{
    uint32_t enable=0,zmode=0,base=0,high=0,pitch=0;
    size_t at=0;
    while (at<count) {
        assert(words[at++]==0xf210f110); unsigned type=words[at++];
        if (type==0x10000) {
            while (at<count && words[at]!=0xf210f110) {
                uint32_t word=words[at++],v=word&0xffffff;
                switch (word>>24) { case 0:enable=v;break; case 0x15:zmode=v>>16;break;
                case 0x40:base=v;break;case 0x41:high=v;break;case 0x42:pitch=v&0x3fff;break; }
            }
            continue;
        }
        assert(!type && words[at++]==0xec007400);
        uint32_t cmd=words[at++];
        struct point p[3];
        for (unsigned i=0;i<3;i++) {
            p[i]=(struct point){as_float(words[at]),as_float(words[at+1]),as_float(words[at+2])*65535,words[at+3]}; at+=4;
        }
        assert(words[at++]==(cmd|0x100300));
        double area=cross(p[0],p[1],p[2].x,p[2].y);
        if (!area) continue;
        if (area<0) { struct point temp=p[1];p[1]=p[2];p[2]=temp;area=-area; }
        for (unsigned y=0;y<32;y++) for (unsigned x=0;x<32;x++) {
            double edge[3]={cross(p[1],p[2],x+0.5,y+0.5),cross(p[2],p[0],x+0.5,y+0.5),cross(p[0],p[1],x+0.5,y+0.5)};
            bool covered=true;
            for (unsigned k=0;k<3;k++) if (edge[k]<0 || (!edge[k] && !inclusive(p[(k+1)%3],p[(k+2)%3]))) covered=false;
            if (!covered) continue;
            unsigned z=(unsigned)floor((edge[0]*p[0].z+edge[1]*p[1].z+edge[2]*p[2].z)/area+0.5);
            if ((enable&0x2000) && !depth_pass(z,model_depth[y*32+x],zmode)) continue;
            uint32_t color=0;
            for (unsigned shift=0;shift<32;shift+=8) {
                double channel=0;
                for (unsigned k=0;k<3;k++) channel+=edge[k]*((p[k].color>>shift)&255)/area;
                color|=(uint32_t)floor(channel+0.5)<<shift;
            }
            uint32_t address=(high<<24|base)+y*pitch+x*4;
            assert(address>=binding.color.first && (uint64_t)address+4<=(uint64_t)binding.color.first+binding.color.bytes);
            model_color[y*32+x]=color;
            if (enable&0x1000) model_depth[y*32+x]=(uint16_t)z;
        }
    }
}
static void differential(void)
{
    static const unsigned api_compare[]={R3D_NEVER,R3D_LESS,R3D_EQUAL,R3D_LEQUAL,R3D_GREATER,R3D_NOTEQUAL,R3D_GEQUAL,R3D_ALWAYS};
    struct render3d_resource color={.kind=R3D_COLOR,.width=32,.height=32,.pitch=128,.shadow=scalar_color};
    struct render3d_resource depth={.kind=R3D_D16,.width=32,.height=32,.pitch=64,.shadow=scalar_depth};
    struct render3d_resource *refs[R3D_REFS]={&color,&depth,0,0,0};
    unsigned cases=0;
    for (unsigned func=0;func<8;func++) for (unsigned flat=0;flat<2;flat++)
    for (unsigned order=0;order<2;order++) for (unsigned trial=0;trial<20;trial++) {
        request=(struct render3d_request){.flags=R3D_DEPTH_TEST|R3D_DEPTH_WRITE,.count=3};
        request.state.depth_func=api_compare[func];
        request.vertices[0]=(struct render3d_vertex){0,0,16000,65536,0xff112233,0,0};
        request.vertices[1]=(struct render3d_vertex){32*65536,0,32000,65536,0xffeeddcc,65536,0};
        request.vertices[2]=(struct render3d_vertex){0,32*65536,48000,65536,0xff80ff20,0,65536};
        if (trial) for (unsigned i=0;i<3;i++) { request.vertices[i].color=random_word(); request.vertices[i].z=20000; }
        if (flat) for (unsigned i=1;i<3;i++) request.vertices[i].color=request.vertices[0].color;
        if (order) { struct render3d_vertex temp=request.vertices[1]; request.vertices[1]=request.vertices[2]; request.vertices[2]=temp; }
        unsigned existing=trial&1 ? 20000 : 65535;
        for (unsigned i=0;i<1024;i++) { scalar_color[i]=model_color[i]=0xff010203; scalar_depth[i]=model_depth[i]=(uint16_t)existing; }
        uint32_t words[512]; size_t count=stream(words,0,UC3D_ZTEST|UC3D_ZWRITE,func);
        struct uc3d_verified verified; assert(!uc3d_verify(words,count,&binding,&verified));
        model(words,count);
        struct render3d_job job={0};
        unsigned slices=0;
        while (!render3d_scalar_slice(&request,refs,&job,NULL)) assert(++slices<100);
        for (unsigned i=0;i<1024;i++) {
            assert((scalar_color[i]==0xff010203)==(model_color[i]==0xff010203));
            for (unsigned shift=0;shift<32;shift+=8) {
                int delta=(int)((scalar_color[i]>>shift)&255)-(int)((model_color[i]>>shift)&255);
                assert(delta>=-2 && delta<=2);
            }
            int delta=(int)scalar_depth[i]-model_depth[i]; assert(delta>=-1 && delta<=1);
        }
        cases++;
    }
    printf("PASS untextured packet differential: %u flat/Gouraud/depth/winding cases, independent decoder vs scalar (colour <=2, D16 <=1)\n",cases);
}
int main(void)
{
    request.vertices[0]=(struct render3d_vertex){0,0,0,65536,0xffffffff,0,0};
    request.vertices[1]=(struct render3d_vertex){32*65536,0,32768,65536,0xff112233,65536,0};
    request.vertices[2]=(struct render3d_vertex){0,32*65536,65535,65536,0xff445566,0,65536};
    layouts(); packets_and_fuzz(); differential();
    puts("PASS pure packet suite; runtime and independent textured fake engine are tested separately.");
    return 0;
}
