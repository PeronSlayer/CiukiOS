/* Original bounded USB PID 1.0 device-managed force provider.
 * Sources: USB-IF pid1_01.pdf sections 5, 9; HID 1.11 sections 6, 7.
 * No vendor report guesses; unsupported/ambiguous descriptors expose no FF.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include <ciuki/force.h>
#include <ciuki/usb.h>
#include <ciuki/kernel.h>
#if !defined(CIUKI_USB_HOST) || defined(CIUKI_FORCE_SECURITY_MODEL)
#include <ciuki/security.h>
#endif
#define FIELDS 60u
#define EFFECTS 8u
/* The report collection usages are not report IDs. */
static const uint8_t report_usage[]={0x21,0x5a,0x5f,0x6e,0x73,0x74,0x77,0x7d,0x7f,0x89,0x90,0x95,0xab,0x92};
enum { SET,ENV,COND,PERIODIC,CONSTANT,RAMP,OP,GAIN,POOL,LOAD,FREE,CONTROL,CREATE,STATE,REPORTS };
static const uint8_t effect_usage[]={0x26,0x27,0x30,0x31,0x32,0x33,0x34,0x40,0x41,0x42,0x43};
struct force_field {
    int32_t low,high,physical_low,physical_high;
    uint16_t bit;
    uint8_t size,report,usage;
    int8_t exponent;
};
struct force_report { uint16_t bits; uint8_t id,kind; };
struct force_slot { uint32_t handle; uint16_t block; bool playing; uint8_t pad; };
struct security_subject;
struct usb_force {
    struct force_field field[FIELDS];
    struct force_report report[REPORTS];
    struct force_slot slot[EFFECTS];
    struct process *owner; /* opaque identity only; never dereferenced by the worker */
    struct security_subject *subject; /* retained independently of process lifetime */
    uint32_t token,types,axes,serial;
    uint8_t set_type[11],create_type[11],control[6],operation[3],load[3];
    uint8_t fields;
    bool revoked,enabled,paused,direction_cart,stopping;
};
_Static_assert(sizeof(struct usb_force)<=KHEAP_MAX_REQUEST,"PID provider heap bound");
struct global { uint32_t page,size,count,id,unit; int32_t low,high,plow,phigh,exp; };
static unsigned report_index(unsigned usage)
{ for(unsigned i=0;i<REPORTS;i++) if(report_usage[i]==usage) return i; return REPORTS; }
static unsigned make_usage(unsigned page,unsigned v,unsigned n)
{ return n==4 ? v : (page<<16)|v; }
static bool add_field(struct usb_force *p,const struct global *g,unsigned r,unsigned bit,unsigned usage)
{
    if(p->fields==FIELDS || g->size>32 || !g->size || g->high<g->low || g->exp < -6 || g->exp>6) return false;
    if(g->size<32 && (g->low<0 ? g->low<-(INT32_C(1)<<(g->size-1)) || g->high>=(INT32_C(1)<<(g->size-1)) : (uint32_t)g->high>=(UINT32_C(1)<<g->size))) return false;
    for(unsigned i=0;i<p->fields;i++) if(p->field[i].report==r && p->field[i].usage==usage) return false;
    p->field[p->fields++]=(struct force_field){g->low,g->high,g->plow,g->phigh,(uint16_t)bit,(uint8_t)g->size,(uint8_t)r,(uint8_t)usage,(int8_t)g->exp};
    return true;
}
static struct force_field *field(struct usb_force *p,unsigned r,unsigned usage)
{ for(unsigned i=0;i<p->fields;i++) if(p->field[i].report==r && p->field[i].usage==usage) return &p->field[i]; return NULL; }
static bool have(struct usb_force *p,unsigned r,const uint8_t *usages,unsigned n)
{ for(unsigned i=0;i<n;i++) if(!field(p,r,usages[i])) return false; return true; }
static void selector(struct usb_force *p,unsigned r,unsigned parent,unsigned usage,unsigned value)
{
    if(value>255 || !value || usage>>16!=15) return;
    usage&=65535;
    if(parent==0x25 && (r==SET || r==CREATE)) {
        for(unsigned i=0;i<11;i++) if(effect_usage[i]==usage) (r==SET ? p->set_type : p->create_type)[i]=(uint8_t)value;
    } else if(r==CONTROL && parent==0x96 && usage>=0x97 && usage<=0x9c) p->control[usage-0x97]=(uint8_t)value;
    else if(r==OP && parent==0x78 && usage>=0x79 && usage<=0x7b) p->operation[usage-0x79]=(uint8_t)value;
    else if(r==LOAD && parent==0x8b && usage>=0x8c && usage<=0x8e) p->load[usage-0x8c]=(uint8_t)value;
}
struct usb_force *usb_force_parse(const uint8_t *b,unsigned len)
{
    if(!b || !len || len>USB_HID_DESCRIPTOR_MAX) return NULL;
    struct usb_force *p=kzalloc(sizeof(*p)); if(!p) return NULL;
    struct global g={0},stack[4];
    unsigned sp=0,depth=0,collections[12],roles[12],local[32],used=0,lo=0;
    uint16_t bits[256][3]={{0}}; /* parser scratch below is 1.5 KiB */
    bool pending=false;
    for(unsigned at=0;at<len;) {
        unsigned item=b[at++],n=item&3; if(n==3)n=4;
        if(item==0xfe || n>len-at || (item&12)==12) goto bad;
        uint32_t v=0; for(unsigned i=0;i<n;i++) v|=(uint32_t)b[at+i]<<(8*i);
        int32_t s=n==1 ? (int8_t)v : n==2 ? (int16_t)v : (int32_t)v; at+=n;
        unsigned tag=item&0xfc,type=item&12;
        if(type==4) {
            switch(tag) {
            case 0x04:g.page=v;break; case 0x14:g.low=s;break; case 0x24:g.high=g.low<0?s:(int32_t)v;break;
            case 0x34:g.plow=s;break;case 0x44:g.phigh=g.plow<0?s:(int32_t)v;break;
            case 0x54:g.exp=v<=15?(int32_t)(v<8?v:v-16):s;break;case 0x64:g.unit=v;break;
            case 0x74:g.size=v;break;case 0x84:if(!v||v>255)goto bad;g.id=v;break;case 0x94:g.count=v;break;
            case 0xa4:if(sp==4)goto bad;stack[sp++]=g;break;case 0xb4:if(!sp)goto bad;g=stack[--sp];break;
            default:goto bad;
            }
        } else if(type==8) {
            unsigned u=make_usage(g.page,v,n);
            if(tag==0x08) {if(used==32)goto bad;local[used++]=u;}
            else if(tag==0x18) {lo=u;pending=true;}
            else if(tag==0x28) {if(!pending||u<lo||u-lo>=32-used)goto bad;for(unsigned x=lo;x<=u;x++)local[used++]=x;pending=false;}
            else if(tag!=0x38 && tag!=0x48 && tag!=0x58 && tag!=0x78 && tag!=0x88 && tag!=0x98) goto bad;
        } else {
            if(pending)goto bad;
            if(tag==0xa0) {
                if(depth==12||!used)goto bad;
                unsigned r=report_index(local[0]&65535);
                if(local[0]>>16!=15)r=REPORTS;
                collections[depth]=(local[0]>>16)==15?local[0]:depth?collections[depth-1]:local[0];roles[depth]=r<REPORTS?r:depth?roles[depth-1]:REPORTS;depth++;
            } else if(tag==0xc0) {if(!depth)goto bad;depth--;}
            else if(tag==0x80||tag==0x90||tag==0xb0) {
                unsigned kind=tag==0x80?1:tag==0x90?2:3;
                if(!g.size||g.size>32||!g.count||g.count>512||g.id>255)goto bad;
                unsigned count=g.size*g.count,offset=bits[g.id][kind-1];
                if(count>504-offset)goto bad;
                bits[g.id][kind-1]=(uint16_t)(offset+count);
                unsigned r=depth?roles[depth-1]:REPORTS;
                if(r<REPORTS) {
                    struct force_report *report=&p->report[r];
                    if(!g.id || (report->id && (report->id!=g.id||report->kind!=kind)))goto bad;
                    report->id=(uint8_t)g.id;report->kind=(uint8_t)kind;report->bits=(uint16_t)(offset+count);
                    if(!(v&1)) {
                        unsigned parent=collections[depth-1]&65535;
                        if(!(v&2)) {
                            if(g.count!=1 || (parent!=0x25&&parent!=0x78&&parent!=0x8b&&parent!=0x96))goto bad;
                            if(!add_field(p,&g,r,offset,parent))goto bad;
                            for(unsigned j=0;j<used;j++)selector(p,r,parent,local[j],g.low+j);
                        } else for(unsigned j=0;j<g.count;j++) {
                            unsigned u=used?local[j<used?j:used-1]:0;
                            if(parent==0x55 && u>=0x10030 && u<=0x10031) {
                                if(!add_field(p,&g,r,offset+j*g.size,0xe0+u-0x10030))goto bad;
                                p->axes|=1u<<(u-0x10030);
                            } else if(parent==0x57 && j<2) {
                                if((u==0x10030 || u==0x10031) && (g.unit&15)!=2 && (g.unit&15)!=4)p->direction_cart=true;
                                if(!add_field(p,&g,r,offset+j*g.size,0xe2+j))goto bad;
                            } else if(r==CREATE && u==0x1003b) {
                                if(!add_field(p,&g,r,offset+j*g.size,0xed))goto bad;
                            } else if(u>>16==15) {
                                if(!add_field(p,&g,r,offset+j*g.size,u&65535))goto bad;
                            } else if(r!=POOL && r!=LOAD && r!=STATE) goto bad; /* Never zero unknown active output fields. */
                        }
                    }
                }
            } else goto bad;
            used=0;
        }
    }
    if(depth||sp||pending)goto bad;
    /* Include trailing constant padding in complete report wire lengths. */
    for(unsigned r=0;r<REPORTS;r++) if(p->report[r].id) p->report[r].bits=bits[p->report[r].id][p->report[r].kind-1];
    static const uint8_t set[]={0x22,0x25,0x50,0x52,0x53,0x54,0x56,0xe2};
    static const uint8_t op[]={0x22,0x78,0x7c},load[]={0x22,0x8b},pool[]={0xa9};
    static const uint8_t block[]={0x22},control[]={0x96},create[]={0x25},state[]={0x22,0x94,0xa0};
    if(!p->axes || !have(p,SET,set,sizeof(set)) || !have(p,OP,op,sizeof(op)) ||
       !have(p,LOAD,load,sizeof(load))||!have(p,POOL,pool,sizeof(pool)) ||
       !have(p,FREE,block,sizeof(block)) || !have(p,CONTROL,control,sizeof(control)) ||
       !have(p,CREATE,create,sizeof(create)) || !have(p,STATE,state,sizeof(state)))goto bad;
    if(p->report[SET].kind!=2||p->report[OP].kind!=2||p->report[FREE].kind!=2||p->report[CONTROL].kind!=2||
       p->report[STATE].kind!=1||p->report[POOL].kind!=3||p->report[LOAD].kind!=3||p->report[CREATE].kind!=3)goto bad;
    for(unsigned i=0;i<6;i++)if(!p->control[i])goto bad;
    if(!p->operation[0]||!p->operation[1]||!p->operation[2]||!p->load[0]||!p->load[1]||!p->load[2])goto bad;
    for(unsigned i=0;i<11;i++) if(p->set_type[i]&&p->create_type[i]) {
        unsigned r=i==0?CONSTANT:i==1?RAMP:i<7?PERIODIC:COND;
        static const uint8_t constant[]={0x22,0x70},ramp[]={0x22,0x75,0x76},periodic[]={0x22,0x70,0x6f,0x71,0x72},condition[]={0x22,0x23,0x60,0x61,0x62,0x63,0x64,0x65};
        const uint8_t *u=r==CONSTANT?constant:r==RAMP?ramp:r==PERIODIC?periodic:condition;
        unsigned count=r==CONSTANT?sizeof(constant):r==RAMP?sizeof(ramp):r==PERIODIC?sizeof(periodic):sizeof(condition);
        if(p->report[r].kind==2 && have(p,r,u,count))p->types|=1u<<i;
    }
    if(!p->types)goto bad;
    return p;
bad:kfree(p);return NULL;
}
static void put_bits(const struct force_field *f,uint8_t *b,uint32_t v)
{
    if(!f)return;
    for(unsigned j=0;j<f->size;j++) {unsigned bit=f->bit+j;uint8_t mask=(uint8_t)(1u<<(bit&7));b[1+bit/8]=(uint8_t)((b[1+bit/8]&~mask)|((v>>j&1)?mask:0));}
}
static void put(const struct force_field *f,uint8_t *b,int64_t value)
{
    if(!f)return;
    if(value<f->low)value=f->low;if(value>f->high)value=f->high;
    put_bits(f,b,(uint32_t)value);
}
static void raw(struct usb_force *p,unsigned r,unsigned u,uint8_t *b,int64_t v)
{ put(field(p,r,u),b,v); }
static int32_t get(struct usb_force *p,unsigned r,unsigned u,const uint8_t *b)
{ const struct force_field *f=field(p,r,u);if(!f)return 0;return hid_value(b+1,f->bit,f->size,f->low<0); }
static void scaled(struct usb_force *p,unsigned r,unsigned u,uint8_t *b,int32_t value,unsigned full)
{
    const struct force_field *f=field(p,r,u);if(!f)return;
    int64_t v=value;
    if(f->low<0)v=value<0?-(int64_t)value*f->low/(int32_t)full:(int64_t)value*f->high/full;
    else {if(v<0)v=-v;v=f->low+v*((int64_t)f->high-f->low)/full;}
    put(f,b,v);
}
static void time_value(struct usb_force *p,unsigned r,unsigned u,uint8_t *b,uint32_t us)
{
    const struct force_field *f=field(p,r,u);if(!f)return;
    if(us==UINT32_MAX){put_bits(f,b,UINT32_MAX);return;}
    /* PID time units are seconds; map declared physical range to logical. */
    uint64_t denominator=1;
    for(int e=0;e<6+f->exponent;e++)denominator*=10;
    if(f->physical_low || f->physical_high<0){put(f,b,f->low);return;}
    uint64_t value;
    if(f->physical_high>0) {
        uint64_t span=(uint64_t)((int64_t)f->high-f->low);
        uint64_t numerator=(uint64_t)us*span;
        if(denominator>UINT64_MAX/(uint32_t)f->physical_high)value=0;
        else value=numerator/(denominator*(uint32_t)f->physical_high);
        put(f,b,f->low+(int64_t)value);
    }else put(f,b,(uint64_t)us/denominator);
}
static void direction_vector(uint32_t angle,int32_t *x,int32_t *y)
{
    static const int32_t atan100[]={450000,265651,140362,71250,35763,17900,8952,4476,2238,1119,560,280,140,70,35,17};
    int32_t a=(int32_t)angle*100,sign=1;
    if(a>1800000)a-=3600000;
    if(a>900000){a-=1800000;sign=-1;}else if(a < -900000){a+=1800000;sign=-1;}
    int64_t vx=607252935,vy=0;
    for(unsigned i=0;i<sizeof(atan100)/sizeof(atan100[0]);i++){
        int64_t old=vx,div=INT64_C(1)<<i;
        if(a>=0){vx-=vy/div;vy+=old/div;a-=atan100[i];}else{vx+=vy/div;vy-=old/div;a+=atan100[i];}
    }
    *x=(int32_t)(sign*vx/100000);*y=(int32_t)(sign*vy/100000);
}
static int transfer(struct usb_device *d,struct usb_hid *h,unsigned r,uint8_t b[64],bool read)
{
    struct force_report *report=&h->force->report[r];
    if(!report->id)return -USB_ENOTSUP;
    unsigned n=1+(report->bits+7)/8;b[0]=report->id;
    int e=usb_control(d,read?0xa1:0x21,read?1:9,(uint16_t)((unsigned)report->kind<<8|report->id),h->interface,b,n);
    if(e!=(int)n)return e<0?e:-USB_EPROTO;
    return read&&b[0]!=report->id?-USB_EPROTO:0;
}
static int control(struct usb_device *d,struct usb_hid *h,unsigned command)
{
    uint8_t b[64]={0};struct usb_force *p=h->force;
    raw(p,CONTROL,0x96,b,p->control[command]);
    int e=transfer(d,h,CONTROL,b,false);
    if(!e) {if(command==0)p->enabled=true;if(command==1)p->enabled=false;if(command==4)p->paused=true;if(command==5)p->paused=false;if(command==3){p->enabled=true;p->paused=false;}}
    return e;
}
static void clear_slots(struct usb_force *p)
{memset(p->slot,0,sizeof(p->slot));}
static int reset(struct usb_device *d,struct usb_hid *h)
{
    if(h->force->stopping)return -USB_EIO;
    h->force->stopping=true;
    int e=control(d,h,2),e2=-USB_EIO,e3=-USB_EIO;
    if(d->present && d->configured && !d->quarantined && d->host->ready && !d->host->quarantined)e2=control(d,h,3);
    if(d->present && d->configured && !d->quarantined && d->host->ready && !d->host->quarantined)e3=control(d,h,1);
    h->force->stopping=false;
    clear_slots(h->force);h->force->enabled=false;h->force->paused=false;
    return e?e:e2?e2:e3;
}
static int operation(struct usb_device *d,struct usb_hid *h,struct force_slot *s,unsigned op,unsigned loops)
{
    uint8_t b[64]={0};struct usb_force *p=h->force;
    raw(p,OP,0x22,b,s->block);raw(p,OP,0x78,b,p->operation[op]);raw(p,OP,0x7c,b,loops);
    int e=transfer(d,h,OP,b,false);if(!e)s->playing=op!=2;return e;
}
static int block_free(struct usb_device *d,struct usb_hid *h,struct force_slot *s)
{
    int e=operation(d,h,s,2,0);uint8_t b[64]={0};raw(h->force,FREE,0x22,b,s->block);
    int other=transfer(d,h,FREE,b,false);memset(s,0,sizeof(*s));return e?e:other;
}
static bool valid_effect(struct usb_force *p,const struct ciuki_force_control *q)
{
    if(q->type>=11 || !(p->types&(1u<<q->type)) || !q->axes || (q->axes&~p->axes) ||
       q->gain>10000 || q->direction[0]>=36000 || q->direction[1]>=36000 || q->flags&~7u ||
       q->attack_level>10000 || q->fade_level>10000 || (q->trigger!=UINT32_MAX && q->trigger>31)) return false;
    if(q->start_delay && !field(p,SET,0xa7))return false;
    if(q->sample_period && !field(p,SET,0x51))return false;
    static const uint8_t env[]={0x22,0x5b,0x5c,0x5d,0x5e};
    if(q->flags&2 && !have(p,ENV,env,sizeof(env)))return false;
    for(unsigned a=0;a<2;a++)for(unsigned j=0;j<6;j++) {
        int32_t v=q->parameters[a][j];
        if(j<3 && (v < -10000 || v>10000) && q->type>=7)return false;
        if(j>=3 && (v<0||v>10000) && q->type>=7)return false;
    }
    if(q->type==0 && (q->parameters[0][0]<-10000||q->parameters[0][0]>10000))return false;
    if(q->type==1 && (q->parameters[0][0]<-10000||q->parameters[0][0]>10000||q->parameters[0][1]<-10000||q->parameters[0][1]>10000))return false;
    if(q->type>=2&&q->type<7 && (q->parameters[0][0]<0||q->parameters[0][0]>10000||q->parameters[0][1]<-10000||q->parameters[0][1]>10000||q->parameters[0][2]<0||q->parameters[0][2]>=36000||q->parameters[0][3]<=0))return false;
    return true;
}
static int download(struct usb_device *d,struct usb_hid *h,struct ciuki_force_control *q)
{
    struct usb_force *p=h->force;unsigned slot=0;
    if(!valid_effect(p,q))return -EINVAL;
    for(;slot<EFFECTS;slot++)if(!p->slot[slot].handle)break;
    if(slot==EFFECTS)return -ENOSPC;
    uint8_t b[64]={0};raw(p,CREATE,0x25,b,p->create_type[q->type]);
    int e=transfer(d,h,CREATE,b,false);if(e)return e;
    /* Device-managed allocation is completed by the feature reply, not by
     * guessing the next block number. Bounded by the USB control budget. */
    memset(b,0,sizeof(b));e=transfer(d,h,LOAD,b,true);if(e)return e;
    if(get(p,LOAD,0x8b,b)!=p->load[0])return get(p,LOAD,0x8b,b)==p->load[1]?-ENOSPC:-USB_EIO;
    int32_t block=get(p,LOAD,0x22,b);if(block<=0 || block>65535)return -USB_EPROTO;
    struct force_slot *s=&p->slot[slot];s->block=(uint16_t)block;
    for(unsigned i=0;i<EFFECTS;i++)if(i!=slot&&p->slot[i].block==s->block)return -USB_EPROTO;
    memset(b,0,sizeof(b));raw(p,SET,0x22,b,block);raw(p,SET,0x25,b,p->set_type[q->type]);
    time_value(p,SET,0x50,b,q->duration);time_value(p,SET,0x51,b,q->sample_period);
    scaled(p,SET,0x52,b,q->gain,10000);raw(p,SET,0x53,b,q->trigger==UINT32_MAX?0:q->trigger+1);
    time_value(p,SET,0x54,b,q->trigger_repeat);time_value(p,SET,0xa7,b,q->start_delay);
    raw(p,SET,0x56,b,q->type<7 || (q->flags&4));raw(p,SET,0xe0,b,(q->axes&1)!=0);raw(p,SET,0xe1,b,(q->axes&2)!=0);
    if(p->direction_cart){int32_t x,y;direction_vector(q->direction[0],&x,&y);scaled(p,SET,0xe2,b,x,10000);scaled(p,SET,0xe3,b,y,10000);}
    else {scaled(p,SET,0xe2,b,q->direction[0],35999);scaled(p,SET,0xe3,b,q->direction[1],35999);}
    e=transfer(d,h,SET,b,false);if(e)goto failed;
    if(q->flags&2) {
        memset(b,0,sizeof(b));raw(p,ENV,0x22,b,block);scaled(p,ENV,0x5b,b,q->attack_level,10000);scaled(p,ENV,0x5d,b,q->fade_level,10000);
        time_value(p,ENV,0x5c,b,q->attack_time);time_value(p,ENV,0x5e,b,q->fade_time);e=transfer(d,h,ENV,b,false);if(e)goto failed;
    }
    unsigned r=q->type==0?CONSTANT:q->type==1?RAMP:q->type<7?PERIODIC:COND;
    unsigned passes=r==COND && !(q->flags&4)?2:1;
    for(unsigned a=0;a<passes;a++) {
        if(r==COND && !(q->flags&4) && !(q->axes&(1u<<a)))continue;
        memset(b,0,sizeof(b));raw(p,r,0x22,b,block);
        const int32_t *v=q->parameters[a];
        if(r==CONSTANT)scaled(p,r,0x70,b,v[0],10000);
        else if(r==RAMP){scaled(p,r,0x75,b,v[0],10000);scaled(p,r,0x76,b,v[1],10000);}
        else if(r==PERIODIC){scaled(p,r,0x70,b,v[0],10000);scaled(p,r,0x6f,b,v[1],10000);scaled(p,r,0x71,b,v[2],35999);time_value(p,r,0x72,b,(uint32_t)v[3]);}
        else {raw(p,r,0x23,b,a);for(unsigned j=0;j<6;j++)scaled(p,r,0x60+j,b,v[j],10000);}
        e=transfer(d,h,r,b,false);if(e)goto failed;
    }
    if(++p->serial==0)++p->serial;s->handle=p->serial;q->effect=s->handle;return 0;
failed:block_free(d,h,s);return e;
}
static void owner_drop(struct usb_force *p)
{
    struct security_subject *subject=p->subject;
    p->owner=NULL;p->subject=NULL;p->token=0;p->revoked=false;
#if !defined(CIUKI_USB_HOST) || defined(CIUKI_FORCE_SECURITY_MODEL)
    if(subject)security_subject_put(subject);
#else
    (void)subject;
#endif
}
static int request(struct process *owner,struct usb_device *d,struct usb_hid *h,struct ciuki_force_control *q)
{
    struct usb_force *p=h->force;
    q->types=p->types;q->axes=q->operation==CIUKI_FORCE_QUERY?p->axes:q->axes;
    if(q->operation==CIUKI_FORCE_QUERY)return 0;
    if(!q->token)return -EINVAL;
    if(q->operation==CIUKI_FORCE_ACQUIRE) {
        if(p->owner && (p->owner!=owner||p->token!=q->token||p->revoked))return -16;
        if(!p->owner) {
#if !defined(CIUKI_USB_HOST) || defined(CIUKI_FORCE_SECURITY_MODEL)
            struct security_subject *subject=owner->subject;
            int retained=security_subject_get(subject);if(retained)return retained;
            p->subject=subject;
#endif
            int e=reset(d,h);if(e){owner_drop(p);return e;}
            uint8_t b[64]={0};int e2=transfer(d,h,POOL,b,true);
            if(e2){owner_drop(p);return e2;}
            if(!get(p,POOL,0xa9,b)){owner_drop(p);return -USB_ENOTSUP;}
#if !defined(CIUKI_USB_HOST) || defined(CIUKI_FORCE_SECURITY_MODEL)
            if(!security_subject_live(p->subject)){owner_drop(p);return -13;}
#endif
            p->owner=owner;p->token=q->token;
        }
#if !defined(CIUKI_USB_HOST) || defined(CIUKI_FORCE_SECURITY_MODEL)
        if(p->subject!=owner->subject)return -13;
#endif
        return control(d,h,0);
    }
    if(p->owner!=owner||p->token!=q->token||p->revoked)return -13;
#if !defined(CIUKI_USB_HOST) || defined(CIUKI_FORCE_SECURITY_MODEL)
    if(p->subject!=owner->subject)return -13;
#endif
    if(q->operation==CIUKI_FORCE_RELEASE){int e=reset(d,h);owner_drop(p);return e;}
    if(q->operation==CIUKI_FORCE_GAIN){
        if(q->gain>10000)return -EINVAL;
        if(!field(p,GAIN,0x7e))return -USB_ENOTSUP;
        uint8_t b[64]={0};scaled(p,GAIN,0x7e,b,q->gain,10000);return transfer(d,h,GAIN,b,false);
    }
    if(q->operation==CIUKI_FORCE_DOWNLOAD)return download(d,h,q);
    if(q->operation==CIUKI_FORCE_COMMAND) {
        if(q->state<1||q->state>6)return -EINVAL;
        unsigned cmd=q->state==1?3:q->state==2?2:q->state==3?4:q->state==4?5:q->state==5?0:1;
        int e=control(d,h,cmd);
        if(!e&&(cmd==2||cmd==3))for(unsigned i=0;i<EFFECTS;i++)p->slot[i].playing=false;
        if(cmd==3)clear_slots(p);
        return e;
    }
    if(q->operation==CIUKI_FORCE_STATE){q->state=(p->enabled?1u:0u)|(p->paused?2u:0u);for(unsigned i=0;i<EFFECTS;i++)if(p->slot[i].playing)q->state|=4u;return 0;}
    struct force_slot *s=NULL;for(unsigned i=0;i<EFFECTS;i++)if(p->slot[i].handle==q->effect&&q->effect)s=&p->slot[i];
    if(!s)return -2;
    if(q->operation==CIUKI_FORCE_START){if(!q->iterations)return -EINVAL;return operation(d,h,s,q->flags&1?1:0,q->iterations);}
    if(q->operation==CIUKI_FORCE_STOP)return operation(d,h,s,2,0);
    if(q->operation==CIUKI_FORCE_UNLOAD)return block_free(d,h,s);
    if(q->operation==CIUKI_FORCE_STATUS){q->state=s->playing?1:0;return 0;}
    return -EINVAL;
}
int usb_force_control(struct process *owner,struct ciuki_force_control *q)
{
    if(!owner||!q||q->version!=CIUKI_FORCE_VERSION||q->size!=sizeof(*q)||q->reserved||!q->generation||!q->device||q->device>CIUKI_HID_DEVICES)return -EINVAL;
    unsigned slot=q->device-1;
    struct usb_host *host=(struct usb_host *)usb_get(slot/(USB_DEVICE_MAX*USB_HID_MAX));if(!host)return -19;
    if(!usb_host_take_until(host,host->io.now(host->io.cookie)+2000))return -16;
    struct usb_device *d=&host->devices[(slot/USB_HID_MAX)%USB_DEVICE_MAX];struct usb_hid *h=&d->hid[slot%USB_HID_MAX];
    int e=-19;
#if !defined(CIUKI_USB_HOST) || defined(CIUKI_FORCE_SECURITY_MODEL)
    if(!security_process_live(owner)){usb_host_drop(host);return -13;}
#endif
    if(d->present&&d->configured&&!d->quarantined&&h->active&&h->force&&d->generation==q->generation&&h->reports&&(h->reports->caps.classes&CIUKI_HID_JOYSTICK))e=request(owner,d,h,q);
    if(e==-USB_EIO||e==-USB_EPROTO||e==-USB_ETIMEDOUT||e==-USB_EPIPE)usb_device_quarantine(d,"force_feedback_transport");
    usb_host_drop(host);return e;
}
int usb_force_input(struct usb_hid *h,const uint8_t *b,unsigned length)
{
    struct usb_force *p=h->force;
    if(!p || !length || b[0]!=p->report[STATE].id)return 0;
    if(length!=1+(p->report[STATE].bits+7u)/8)return -USB_EPROTO;
    unsigned block=(unsigned)get(p,STATE,0x22,b);
    for(unsigned i=0;i<EFFECTS;i++)if(p->slot[i].block==block)p->slot[i].playing=get(p,STATE,0x94,b)!=0;
    p->enabled=get(p,STATE,0xa0,b)!=0;
    if(field(p,STATE,0x9f))p->paused=get(p,STATE,0x9f,b)!=0;
    return 1;
}
void usb_force_detach(struct usb_hid *h)
{
    /* Input failure can run while a general TD is in flight: no control I/O
     * here. Retain identity until the serialized worker actually stops motors. */
    if(h->force && h->force->owner)h->force->revoked=true;
}
void usb_force_device_detach(struct usb_device *d,bool physically_removed)
{
    /* Called by usb_detach before address revocation, in the general worker.
     * A transport fault can recursively quarantine during reset. The guard
     * prevents nested control requests; logical ownership is dropped once. */
    for(unsigned i=0;i<USB_HID_MAX;i++) {
        struct usb_hid *h=&d->hid[i];struct usb_force *p=h->force;
        if(!p)continue;
        if(p->owner && !p->stopping && !physically_removed && d->present && d->configured &&
           d->host->ready && !d->host->quarantined && d->host->busy)(void)reset(d,h);
        owner_drop(p);clear_slots(p);
    }
}
void usb_force_process_exit(struct process *owner)
{
    /* Death cleanup may be atomic. USB worker performs the required real
     * Stop All/Disable/Reset before any later owner can acquire this device. */
    for(unsigned i=0;i<usb_count();i++){const struct usb_host *h=usb_get(i);for(unsigned j=0;j<h->device_count;j++)for(unsigned k=0;k<USB_HID_MAX;k++)if(h->devices[j].hid[k].force&&h->devices[j].hid[k].force->owner==owner)h->devices[j].hid[k].force->revoked=true;}
}
void usb_force_service(struct usb_host *host)
{
    for(unsigned j=0;j<host->device_count;j++)for(unsigned k=0;k<USB_HID_MAX;k++){
        struct usb_device *d=&host->devices[j];struct usb_hid *h=&d->hid[k];struct usb_force *p=h->force;
        if(!p||!p->owner||!d->configured||!d->present)continue;
#if !defined(CIUKI_USB_HOST) || defined(CIUKI_FORCE_SECURITY_MODEL)
        if(!p->revoked && !security_subject_live(p->subject))p->revoked=true;
#endif
        if(p->revoked){int e=reset(d,h);owner_drop(p);if(e)usb_device_quarantine(d,"force_feedback_stop_failed");}
    }
}

int usb_force_quiesce(struct usb_host *host)
{
    int error=0;
    for(unsigned j=0;j<host->device_count;j++)for(unsigned k=0;k<USB_HID_MAX;k++){
        struct usb_device *d=&host->devices[j];struct usb_hid *h=&d->hid[k];
        if(!h->force||!h->force->owner||!h->active||!d->present||!d->configured)continue;
        int e=reset(d,h);owner_drop(h->force);
        if(e){if(!error)error=e;usb_device_quarantine(d,"force_feedback_shutdown_stop");}
    }
    return error;
}
