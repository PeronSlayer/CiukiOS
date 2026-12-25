/* SPDX-License-Identifier: MIT
 * Bounded Celsius PictOpSrc quad subset for the full-DDX rotation fixture.
 * Decodes actual commands and memory; no expected pixels enter this model.
 * Definitions: nouveau 1.0.1 nv10_exa.c:377-450,540-625 and hwdefs/nv10_3d.xml.h;
 * envytools rnndb/graph/nv10_3d.xml. Not a complete texture/blend emulator. */
#include <math.h>
#include <stdbool.h>
static void nvgm_ddx_celsius_quad(struct nvgm *g, struct nvgm_object *o)
{
    uint32_t format=o->graph[0x208/4], pitch=o->graph[0x20c/4]&0xffff;
    uint32_t texture=o->graph[0x220/4], tw=o->graph[0x240/4]>>16, th=o->graph[0x240/4]&0xffff;
    uint32_t tpitch=o->graph[0x230/4]>>16, tdma=(texture&3)==1 ? o->dma[1] : o->dma[2];
    if ((format&0xf00)!=0x100 || ((format&15)!=5 && (format&15)!=8) ||
        (texture&0xf80)!=0x900 || (texture&3)<1 || (texture&3)>2 ||
        !o->dma[5] || !tdma || !tw || !th || tw>2048 || th>2048 || tpitch<tw*4 ||
        o->graph[0x344/4]!=1 || o->graph[0x348/4]!=0 ||
        (o->graph[0x248/4]&0xff000000)!=0x11000000 ||
        o->graph[0x268/4]!=0x08300000) goto unsupported; /* texture0 RGB times one */
    double (*v)[4]=o->ddx_quad;
    double dx=v[1][0]-v[0][0], dy=v[3][1]-v[0][1];
    if (dx<=0 || dy<=0 || dx>4096 || dy>4096 || v[2][0]!=v[1][0] || v[2][1]!=v[3][1] ||
        v[0][1]!=v[1][1] || v[0][0]!=v[3][0] || v[0][0]<0 || v[0][1]<0 ||
        v[2][0]>4096 || v[2][1]>4096 || pitch<v[2][0]*4) goto unsupported;
    for (unsigned y=(unsigned)v[0][1];y<(unsigned)v[3][1];y++)
        for (unsigned x=(unsigned)v[0][0];x<(unsigned)v[1][0];x++) {
            double fx=(x+0.5-v[0][0])/dx, fy=(y+0.5-v[0][1])/dy;
            double s=v[0][2]+fx*(v[1][2]-v[0][2])+fy*(v[3][2]-v[0][2]);
            double t=v[0][3]+fx*(v[1][3]-v[0][3])+fy*(v[3][3]-v[0][3]);
            if (o->graph[0x3e0/4]) {
                double m[16];for(unsigned i=0;i<16;i++)m[i]=nvgm_float(o->graph[0x540/4+i]);
                double q=m[12]*s+m[13]*t+m[15];
                if (!isfinite(q) || !q) goto unsupported;
                double u=(m[0]*s+m[1]*t+m[3])/q;
                t=(m[4]*s+m[5]*t+m[7])/q;s=u;
            }
            if (!isfinite(s) || !isfinite(t) || fabs(s)>65536 || fabs(t)>65536) goto unsupported;
            int sx=(int)floor(s), sy=(int)floor(t);
            unsigned ws=(texture>>24)&15, wt=texture>>28;
            if ((ws!=3 && ws!=4) || (wt!=3 && wt!=4)) goto unsupported;
            uint32_t pixel=0;
            bool border=(ws==4 && (sx<0 || sx>=(int)tw)) || (wt==4 && (sy<0 || sy>=(int)th));
            if (!border) {
                if (sx<0)sx=0;if(sx>=(int)tw)sx=(int)tw-1;
                if (sy<0)sy=0;if(sy>=(int)th)sy=(int)th-1;
                uint8_t *src=nvgm_dma(g,tdma,o->graph[0x218/4]+(unsigned)sy*tpitch+(unsigned)sx*4,4);
                if (!src) goto unsupported;
                memcpy(&pixel,src,4);
            }
            uint8_t *dst=nvgm_dma(g,o->dma[5],o->graph[0x210/4]+y*pitch+x*4,4);
            if (!dst) goto unsupported;
            memcpy(dst,&pixel,4);g->fragments++;
        }
    g->triangles+=2;
    return;
unsupported:
    fprintf(stderr,"Celsius quad: unsupported format=%x tex=%x blend=%x/%x\n",format,texture,o->graph[0x344/4],o->graph[0x348/4]);
    g->raster_errors++;
}
static void nvgm_ddx_celsius_method(struct nvgm *g,struct nvgm_object *o,uint32_t method,uint32_t data)
{
    if (o->grclass!=0x56 && o->grclass!=0x96 && o->grclass!=0x99) return;
    if (method==0xdfc) {
        if (!data && o->ddx_primitive==8) {
            if (o->ddx_vertices==4)nvgm_ddx_celsius_quad(g,o);else g->raster_errors++;
        }
        o->ddx_primitive=data;o->ddx_vertices=0;
    } else if (method==0xc08 && o->ddx_primitive==8) {
        if(o->ddx_vertices>=4){g->raster_errors++;return;}
        double *v=o->ddx_quad[o->ddx_vertices++];
        v[0]=nvgm_float(o->graph[0xc00/4]);v[1]=nvgm_float(o->graph[0xc04/4]);
        v[2]=(int16_t)o->graph[0xc98/4];v[3]=(int16_t)(o->graph[0xc98/4]>>16);
    }
}
