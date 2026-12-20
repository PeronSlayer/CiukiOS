/* SPDX-License-Identifier: GPL-2.0-only
 * Independent host reference, included only by radeon_kms_classic_model.c.
 * Register vocabulary: pristine Mesa 7.11.2 radeon_reg.h / r200_reg.h;
 * equations: OpenGL 1.3, 3.8.7/8/12. No production driver includes this.
 * Single-level 2D only. Unsupported controls are refused explicitly.
 * Normalized double arithmetic is a functional oracle, not ASIC rounding.
 */
static void texture_channels(uint32_t color, double out[4])
{ for(unsigned j=0;j<4;j++) out[j]=((color>>(8*j))&255)/255.0; }

static int texture_index(int index, unsigned size, unsigned mode)
{
    if(mode==0 || mode==1) {
        int period=(int)size*(mode==1?2:1);
        index%=period; if(index<0) index+=period;
        if(index>=(int)size) index=period-1-index;
        return index;
    }
    if(mode==2 || mode==3) return index<0?0:index>=(int)size?(int)size-1:index;
    return index<0 || index>=(int)size?-1:index;
}

static int texture_texel(struct r1d *m, const struct r3d_mem *mem, unsigned unit,
                          unsigned fmt, unsigned pitch, unsigned offset,
                          int x, int y, double out[4])
{
    if(x<0 || y<0) {
        texture_channels(R(m,m->r200?0x2c14+unit*32:0x1d40+unit*4),out);
        return 0;
    }
    unsigned tf=fmt&31, cpp=tf==0 || tf==2 || tf==8?1:tf==1 || (tf>=3 && tf<=5)?2:4;
    if(tf>8 && !(m->r200 && tf==22)) return fail(m,"unmodeled compressed/YUV/vector texture format");
    int64_t at=cpp==1 && !(offset&12)?(int64_t)y*pitch+x:
        r1d_surface_offset(cpp,pitch,(offset>>2)&3,0,m->r200,(unsigned)x,(unsigned)y);
    if(at<0) return fail(m,"texture pitch/tiling");
    void *src=memory(m,mem,(uint64_t)(offset&~31u)+(uint64_t)at,cpp);
    if(!src) return -1;
    uint32_t value=0, color; memcpy(&value,src,cpp);
    switch(tf) {
    case 0: color=value*0x01010101u; break;
    case 1: color=(value&255)*0x010101u | (value>>8)<<24; break;
    case 2: color=0xff000000u | expand(value>>5,3)<<16 | expand((value>>2)&7,3)<<8 | expand(value&3,2); break;
    case 3: case 4: case 5: color=unpack(tf==5?15:tf,value); break;
    case 6: color=value; break;
    case 7: color=(value>>8) | value<<24; break;
    case 8: color=0xff000000u | value*0x010101u; break;
    default: color=(value&0xff00ff00u) | (value&255)<<16 | (value>>16&255); break; /* ABGR8888 */
    }
    if(!(fmt&64)) color|=0xff000000u;
    texture_channels(color,out);
    return 0;
}

static int texture_sample(struct r1d *m, const struct r3d_mem *mem, unsigned unit,
                           double s, double t, double rho, double out[4])
{
    unsigned base=m->r200?0x2c00+unit*32:0x1c54+unit*24;
    unsigned filter=R(m,base), fmt=R(m,base+4), tf=fmt&31;
    unsigned sz=R(m,m->r200?base+12:0x1d04+unit*8);
    unsigned width=(fmt&128)?(sz&0x7ff)+1:1u<<((fmt>>8)&15);
    unsigned height=(fmt&128)?((sz>>16)&0x7ff)+1:1u<<((fmt>>12)&15);
    unsigned cpp=tf==0 || tf==2 || tf==8?1:tf==1 || (tf>=3 && tf<=5)?2:4;
    unsigned pitch_reg=R(m,m->r200?base+16:0x1d08+unit*8);
    unsigned pitch=(fmt&128)?pitch_reg+32:(width*cpp+31)&~31u;
    unsigned offset=R(m,m->r200?0x2d00+unit*24:base+8);
    unsigned min=(filter>>1)&15, ms=(filter>>23)&7, mt=(filter>>27)&7;
    if((fmt&0x70000000u) || (!m->r200 && (fmt&0x0c000000u)) || (offset&19) ||
       (filter&0x00300000u)) return fail(m,"unmodeled texture cube/key/endian/YUV");
    if(width>2048 || height>2048 || pitch>16384 || !pitch || ((fmt&128) && (pitch_reg&~0x1fe0u)))
        return fail(m,"texture extent/pitch");
    if((filter&0x000f00e0u) || (min!=0 && min!=1 && min!=2 && min!=3 && min!=6 && min!=7))
        return fail(m,"unmodeled mip chain/anisotropic texture");
    if(m->r200 && (R(m,base+8)&0xf000)) return fail(m,"unmodeled minimum mip level");
    /* GL's half-texel footprint: CLAMP first clamps to [0,1]; border
     * clamp retains coordinates; edge clamp clamps each resulting tap.
     * Mirror-once variants fold about zero before the same operation. */
    if(ms&1) s=fabs(s);
    if(mt&1) t=fabs(t);
    if(ms>=6 && !(filter>>31)) s=fmin(1,fmax(0,s));
    if(mt>=6 && !(filter>>31)) t=fmin(1,fmax(0,t));
    unsigned linear=rho>1?(min==1 || min==6 || min==7):filter&1;
    if(!linear && !(filter>>31)) { if(ms>=6) ms=2; if(mt>=6) mt=2; }
    double sx=s*width-(linear?.5:0), sy=t*height-(linear?.5:0);
    if(!isfinite(sx) || !isfinite(sy) || fabs(sx)>1e9 || fabs(sy)>1e9)
        return fail(m,"texture sample coordinate range");
    int ix=(int)floor(sx), iy=(int)floor(sy);
    double fx=sx-ix, fy=sy-iy;
    memset(out,0,4*sizeof(*out));
    for(unsigned y=0;y<=(unsigned)linear;y++) for(unsigned x=0;x<=(unsigned)linear;x++) {
        double tap[4], weight=linear?(x?fx:1-fx)*(y?fy:1-fy):1;
        if(texture_texel(m,mem,unit,fmt,pitch,offset,texture_index(ix+(int)x,width,ms),
                         texture_index(iy+(int)y,height,mt),tap)) return -1;
        for(unsigned j=0;j<4;j++) out[j]+=weight*tap[j];
    }
    m->states|=R1D_TEXTURE;
    if(linear) m->states|=R1D_FILTER;
    return 0;
}

static int texture_argument(struct r1d *m, unsigned selector, int alpha, unsigned stage,
                              unsigned extra, const double current[4], const double primary[4],
                              double temp[6][4], double out[4])
{
    unsigned group=selector/2, component=selector&1;
    double constant[4]; const double *source;
    if(!selector) { memset(out,0,4*sizeof(*out)); return 0; }
    if(!m->r200 && alpha) { group=selector; component=1; }
    if(group==1) source=current;
    else if(group==2) source=primary;
    else if(group==3) return fail(m,"unmodeled secondary combiner argument");
    else if(group==4 || (m->r200 && group==13)) {
        unsigned unit=m->r200?(extra>>(group==13?4:0))&7:stage;
        texture_channels(R(m,m->r200?0x2ee0+unit*4:0x1c68+unit*24),constant); source=constant;
    } else if(group>=5 && group<5+(m->r200?6u:3u)) source=temp[group-5];
    else return fail(m,"reserved combiner argument");
    for(unsigned j=0;j<4;j++) out[j]=source[alpha?(m->r200 && component?0:3):component?3:j];
    return 0;
}

static int texture_combine(struct r1d *m, unsigned stage, int alpha, const double current[4],
                             const double primary[4], double temp[6][4], double out[4])
{
    unsigned base=m->r200?0x2f00+stage*16:0x1c60+stage*24;
    unsigned instruction=R(m,base+(alpha?(m->r200?8:4):0));
    unsigned extra=m->r200?R(m,base+(alpha?12:4)):0;
    unsigned op=(instruction>>(m->r200?28:18))&7;
    double arg[3][4];
    for(unsigned i=0;i<3;i++) {
        unsigned selector=(instruction>>(i*(!m->r200 && alpha?4:5)))&(!m->r200 && alpha?15:31);
        if(texture_argument(m,selector,alpha,stage,extra,current,primary,temp,arg[i])) return -1;
        unsigned modifier=instruction>>(m->r200?16+i*4:15+i);
        unsigned repl=m->r200?(extra>>(26+i*2))&3:0;
        if(repl) for(unsigned j=0;j<4;j++) arg[i][j]=arg[i][3-repl];
        for(unsigned j=0;j<4;j++) {
            if(modifier&1) arg[i][j]=1-arg[i][j];
            if(m->r200) {
                if(modifier&2) arg[i][j]-=.5;
                if(modifier&4) arg[i][j]*=2;
                if(modifier&8) arg[i][j]=-arg[i][j];
            }
        }
    }
    unsigned shift=m->r200?(extra>>8)&7:(instruction>>21)&3;
    if(shift==4 || (!m->r200 && shift==3)) return fail(m,"reserved combiner scale");
    double scale=m->r200 && shift>=5?1.0/(1u<<(shift-4)):1u<<shift;
    if(m->r200 && ((extra>>12)&3)!=1) return fail(m,"unmodeled combiner wrap/signed clamp");
    for(unsigned j=0;j<4;j++) {
        double a=arg[0][j], b=arg[1][j], c=arg[2][j], value;
        if(!op) value=a*b+c;
        else if(op==3) value=a*(1-c)+b*c;
        else if(op==4 && !alpha) {
            value=0;
            for(unsigned k=0;k<3;k++) value+=(arg[0][k]-(m->r200?0:.5))*(arg[1][k]-(m->r200?0:.5));
        } else if(!m->r200 && op==1) value=a*b-c;
        else if(!m->r200 && op==2) value=a*b+c-.5;
        else return fail(m,"unmodeled combiner instruction");
        out[j]=fmin(1,fmax(0,value*scale));
    }
    return 0;
}

static int texture_coordinates(struct r1d *m, unsigned unit, const struct vertex *a,
                                 const struct vertex *b, const struct vertex *c,
                                 double u, double v, double w, double result[6])
{
    unsigned fmt=R(m,m->r200?0x2c04+unit*32:0x1c58+unit*24), route=(fmt>>24)&(m->r200?7:3);
    if(route>=(m->r200?6u:4u)) return fail(m,"texture coordinate route");
    int perspective=m->r200 || (fmt>>31);
    double aw=perspective?a->w:1, bw=perspective?b->w:1, cw=perspective?c->w:1;
    double divisor=u*aw+v*bw+w*cw;
    unsigned mode=m->r200?(R(m,0x2c08+unit*32)>>16)&7:3;
    if(mode!=0 && mode!=3) return fail(m,"unmodeled texture coordinate mode");
    if(mode==3) divisor=u*a->tex[route][3]*aw+v*b->tex[route][3]*bw+w*c->tex[route][3]*cw;
    if(!isfinite(divisor) || divisor==0) return fail(m,"zero/nonfinite texture divisor");
    double area=(double)edge(a,b,c->rx,c->ry);
    double du[2]={16.0*(b->ry-c->ry)/area,16.0*(c->rx-b->rx)/area};
    double dv[2]={16.0*(c->ry-a->ry)/area,16.0*(a->rx-c->rx)/area};
    for(unsigned channel=0;channel<2;channel++) {
        double av=a->tex[route][channel]*aw, bv=b->tex[route][channel]*bw, cv=c->tex[route][channel]*cw;
        double numerator=u*av+v*bv+w*cv;
        result[channel]=numerator/divisor;
        for(unsigned axis=0;axis<2;axis++) {
            double da=du[axis], db=dv[axis], dc=-da-db;
            double dd=mode==3?da*a->tex[route][3]*aw+db*b->tex[route][3]*bw+dc*c->tex[route][3]*cw:
                da*aw+db*bw+dc*cw;
            result[2+axis*2+channel]=((da*av+db*bv+dc*cv)*divisor-numerator*dd)/(divisor*divisor);
        }
    }
    if(perspective) m->states|=R1D_PERSPECTIVE;
    if(mode==3 && (a->tex[route][3]!=1 || b->tex[route][3]!=1 || c->tex[route][3]!=1)) m->states|=R1D_PROJECTIVE;
    return 0;
}

static int texture_fragment(struct r1d *m, const struct r3d_mem *mem,
                              const struct vertex *a, const struct vertex *b, const struct vertex *c,
                              double u, double v, double w, uint32_t color, uint32_t *out)
{
    unsigned control=R(m,0x1c38);
    if(!(control&(m->r200?0x7fbf0u:0x7070u))) { *out=color; return 0; }
    if(m->r200 && ((control&0x80800) || (R(m,0x2cc4)&0x3f))) return fail(m,"unmodeled multipass/fragment shader");
    double primary[4], current[4], temp[6][4]={{0}};
    texture_channels(color,primary); memcpy(current,primary,sizeof(current));
    for(unsigned unit=0;unit<(m->r200?6u:3u);unit++) if(control&(0x10u<<unit)) {
        unsigned fmt=R(m,m->r200?0x2c04+unit*32:0x1c58+unit*24);
        if(m->r200 && (fmt&(1u<<27))) continue; /* original R200 dummy sampler workaround */
        unsigned proc=R(m,m->r200?0x22b0:0x2268);
        if(a->tcl) {
            if(m->r200) {
                /* r200_validate_texgen enables the block even when every
                 * component passes through. CTL_2 selects those original
                 * components; CTL_3 selects their input texture coordinate.
                 * The enable bit alone does not mean generated coordinates. */
                if((proc&(1u<<(8+unit))) || ((proc&(1u<<unit)) &&
                   (((R(m,0x22a8)>>(unit*4))&15)!=15 || ((R(m,0x22ac)>>(unit*4))&15)!=unit)))
                    return fail(m,"unmodeled texture generation/matrix/routing");
            } else if(proc&((1u|1u<<4)<<unit)) return fail(m,"unmodeled texture generation/matrix");
        }
        double sample[6];
        if(texture_coordinates(m,unit,a,b,c,u,v,w,sample)) return -1;
        unsigned sz=R(m,m->r200?0x2c0c+unit*32:0x1d04+unit*8);
        unsigned width=fmt&128?(sz&0x7ff)+1:1u<<((fmt>>8)&15);
        unsigned height=fmt&128?((sz>>16)&0x7ff)+1:1u<<((fmt>>12)&15);
        double rho=fmax(hypot(sample[2]*width,sample[3]*height),hypot(sample[4]*width,sample[5]*height));
        if(texture_sample(m,mem,unit,sample[0],sample[1],rho,temp[unit])) return -1;
    }
    for(unsigned stage=0;stage<(m->r200?7u:3u);stage++) if(control&(0x1000u<<stage)) {
        double rgb[4], alpha[4];
        if(texture_combine(m,stage,0,current,primary,temp,rgb) ||
           texture_combine(m,stage,1,current,primary,temp,alpha)) return -1;
        if(m->r200) {
            unsigned extra=R(m,0x2f04+stage*16), ae=R(m,0x2f0c+stage*16);
            unsigned dest=(extra>>16)&7, ad=(ae>>16)&7, mask=(extra>>20)&7;
            static const unsigned masks[]={7,6,5,4,3,2,1,0};
            if(dest>6 || ad>6 || (extra&0x03000000u) || (ae&(1u<<20)))
                return fail(m,"unmodeled combiner output rotate/dot-alpha");
            if(dest) for(unsigned j=0;j<3;j++) if(masks[mask]&(1u<<j)) temp[dest-1][j]=rgb[j];
            if(ad) temp[ad-1][3]=alpha[3];
        } else {
            for(unsigned j=0;j<3;j++) current[j]=rgb[j];
            unsigned instruction=R(m,0x1c60+stage*24);
            current[3]=((instruction>>18)&7)==4 && !(R(m,0x1c64+stage*24)&0x1000)?rgb[0]:alpha[3];
        }
        m->states|=R1D_COMBINE;
    }
    if(m->r200) memcpy(current,temp[0],sizeof(current));
    *out=0;
    for(unsigned j=0;j<4;j++) *out|=(unsigned)nearest_even(fmin(1,fmax(0,current[j]))*255)<<(8*j);
    return 0;
}
