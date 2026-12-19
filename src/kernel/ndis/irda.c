/* Bounded IrLAP discovery, connected and connectionless information,
 * derived from Linux net/irda/irlap_frame.c (GPL-2.0-or-later), encoding and
 * validation; see docs/design/ndis-host-netif.md. GPL-2.0-only */
#include "irda.h"
#include "miniport.h"
#include <ciuki/kernel.h>
static uint32_t u32(const uint8_t *p) { return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static void put32(uint8_t *p,uint32_t n) { for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(n>>(8*i)); }
void ndis_irda_init(struct ndis_irda *d,uint32_t address)
{ if(d) *d=(struct ndis_irda){.address=address && address!=UINT32_MAX?address:1,.random=address?address:1,
                            .speed=9600,.tx_max=64,.max_turn=500000,.disconnect=3000000}; }
static uint32_t random_word(struct ndis_irda *d,uint64_t now)
{
    uint32_t n=d->random^(uint32_t)now^(uint32_t)(now>>32);
    if(!n) n=0x9e3779b9u;n^=n<<13;n^=n>>17;n^=n<<5;d->random=n;return n;
}
bool ndis_irda_frame_valid(const uint8_t *p,unsigned n)
{
    if(!p || n<2 || n>NDIS_RING_FRAME || !(p[0]&0xfe)) return false;
    uint8_t control=p[1]&~0x10u;
    if(control==0x2fu || control==0xafu) { /* XID command / response */
        if((p[0]&0xfe)!=0xfe || n<14 || p[2]!=1 || !u32(p+3) || u32(p+3)==UINT32_MAX ||
           (p[11]&~3u) || p[13]) return false;
        static const uint8_t slots[]={1,6,8,16};
        if(p[12]!=0xff && p[12]>=slots[p[11]]) return false;
        if((control==0x2f)!=!!(p[0]&1)) return false;
        if(control==0xaf || p[12]==0xff) {
            if(n<16) return false;
            unsigned hint=14;while(p[hint]&0x80) { if(++hint>=n) return false; }
            if(++hint>=n) return false; /* character-set octet */
            if(n-hint-1>22) return false;
        }
        return true;
    }
    if(!(control&1)) return true; /* I frame, sequence numbers belong to IrLAP */
    if((control&3)==1) return n==2; /* RR/RNR/REJ/SREJ */
    switch(control) {
    case 0x03:return true; /* UI */
    case 0x83:return n==2 || n>=11; /* SNRM */
    case 0x63:return n==2 || n>=10; /* UA */
    case 0x43:case 0x0f:return n==2; /* DISC/RD, DM */
    case 0x87:return n==5; /* FRMR */
    case 0xe3:return n==2 || n>=10; /* TEST */
    default:return false;
    }
}
unsigned ndis_irda_xid(const struct ndis_irda *d,uint8_t *p,bool command,uint32_t destination,uint8_t slot,uint8_t flags)
{
    if(!d || !p || !d->address || d->address==UINT32_MAX || flags>3) return 0;
    static const uint8_t slots[]={1,6,8,16};if(slot!=0xff && slot>=slots[flags]) return 0;
    p[0]=command?0xff:0xfe;p[1]=command?0x3f:0xbf;p[2]=1;
    put32(p+3,d->address);put32(p+7,command?UINT32_MAX:destination);
    p[11]=flags;p[12]=slot;p[13]=0;
    if(!command || slot==0xff) {
        p[14]=0x04; /* computer hint */
        p[15]=0; /* ASCII */
        memcpy(p+16,"CiukiOS",7);return 23;
    }
    return 14;
}
static void peer_info(struct ndis_irda *d,const uint8_t *p,unsigned n)
{
    d->peer=u32(p+3);memset(d->peer_name,0,sizeof(d->peer_name));
    if(n<=15) return;
    unsigned at=14;while(at<n && (p[at]&0x80)) at++;
    if(at+2<n && !p[at+1]) { at+=2;unsigned len=n-at;if(len>21) len=21;memcpy(d->peer_name,p+at,len); }
}
static const uint32_t speeds[]={2400,9600,19200,38400,57600,115200,576000,1152000,4000000,16000000};
static const uint32_t turn_times[]={10000,5000,1000,500,100,50,10,0};
static const uint32_t bofs[]={48,24,12,5,3,2,1,0};
static unsigned high_bit(unsigned n) { unsigned i=0;while(n>>1) { n>>=1;i++; }return i; }
static uint32_t speed_bits(const struct ndis_irda *d)
{
    uint32_t bits=2; /* every IrDA miniport starts at 9600 */
    if(d->miniport) for(unsigned i=0;i<d->miniport->irda_speed_count;i++)
        for(unsigned j=0;j<sizeof(speeds)/sizeof(speeds[0]);j++) if(d->miniport->irda_speeds[i]==speeds[j]) bits|=1u<<j;
    return bits;
}
/* Linux qos.c: speed and disconnect are mutual intersections; data,
 * window, BOFs and turnaround describe each receiver independently. */
static int qos_read(struct ndis_irda *d,const uint8_t *p,unsigned bytes)
{
    uint32_t baud=2,mt=1,data=1,bo=1,min=1,disc=1;
    while(bytes) {
        if(bytes<2 || !p[1] || p[1]>bytes-2) return 0;
        unsigned value=p[2];if(p[1]==2) value|=(unsigned)p[3]<<8;
        switch(p[0]) {
        case 1:if(p[1]>2 || !(value&speed_bits(d))) return 0;baud=value&speed_bits(d);break;
        case 0x82:if(p[1]!=1 || !(value&15)) return 0;mt=value&15;break;
        case 0x83:if(p[1]!=1 || !(value&63)) return 0;data=value&63;break;
        case 0x84:if(p[1]!=1 || !(value&127)) return 0;break;
        case 0x85:if(p[1]!=1 || !value) return 0;bo=value;break;
        case 0x86:if(p[1]!=1 || !value) return 0;min=value;break;
        case 8:if(p[1]!=1 || !value) return 0;disc=value;break;
        default:break; /* unknown parameter identifiers are skipped */
        }
        bytes-=p[1]+2;p+=p[1]+2;
    }
    static const uint32_t max_turns[]={500000,250000,100000,50000};
    d->speed=speeds[high_bit(baud)];d->max_turn=max_turns[high_bit(mt)];
    /* SIR consumes 10 serial bits/octet; reserve BOFs/header/FCS and MTT
     * from the negotiated turn, as Linux irlap_max_line_capacity does. */
    d->turnaround=turn_times[high_bit(min)];d->bofs=bofs[high_bit(bo)];
    d->tx_max=64u<<high_bit(data);
    uint64_t capacity=(uint64_t)d->speed*(d->max_turn>d->turnaround?d->max_turn-d->turnaround:0)/10000000u;
    unsigned reserve=d->speed<=115200?d->bofs+6:6;
    while(d->tx_max>64 && (capacity<reserve || d->tx_max>capacity-reserve)) d->tx_max>>=1;
    if(capacity<reserve || d->tx_max>capacity-reserve) return 0;
    static const uint32_t secs[]={3,8,12,16,20,25,30,40};d->disconnect=secs[high_bit(disc)]*1000000u;
    return 1;
}
static unsigned qos_write(struct ndis_irda *d,uint8_t *p,bool selected)
{
    unsigned bits=selected?1u<<high_bit(speed_bits(d)):speed_bits(d);
    if(selected) for(unsigned i=0;i<10;i++) if(speeds[i]==d->speed) bits=1u<<i;
    p[0]=1;p[1]=2;p[2]=(uint8_t)bits;p[3]=(uint8_t)(bits>>8);
    uint32_t mt=d->miniport?d->miniport->irda_turnaround:10000,xb=d->miniport?d->miniport->irda_bofs:48;
    unsigned m=0,b=0;for(unsigned i=0;i<8;i++) { if(turn_times[i]>=mt) m|=1u<<i;if(bofs[i]>=xb) b|=1u<<i; }
    const uint8_t rest[]={0x82,1,1,0x83,1,63,0x84,1,1,0x85,1,(uint8_t)(b?b:1),0x86,1,(uint8_t)(m?m:1),8,1,255};
    memcpy(p+4,rest,sizeof(rest));return 4+sizeof(rest);
}
static int lap_tx(struct ndis_irda *d,struct ndis_channel *c,const uint8_t *p,unsigned bytes,uint64_t now)
{
    if(d->tx_token) return 0;
    if(d->miniport) { d->miniport->irda_tx_bofs=d->bofs;d->miniport->irda_tx_turnaround=d->turnaround; }
    uint32_t token=0;int r=ndis_channel_send(c,p,bytes,&token);
    if(r==1) { d->tx_token=token;d->tx_complete=d->tx_failed=false;d->transmitted++;d->deadline=now+d->max_turn; }
    return r;
}
void ndis_irda_tx_done(struct ndis_irda *d,uint32_t token,int status)
{ if(d && token && d->tx_token==token) { d->tx_token=0;d->tx_complete=true;d->tx_failed=status!=0; } }
static void ndm(struct ndis_irda *d)
{
    d->state=IRDA_SPEED_WAIT;d->caddr=0;d->speed=9600;d->speed_requested=false;
    d->bofs=48;d->turnaround=10000;
    d->unacked=d->remote_busy=d->turn=d->tx_queued=false;d->retry_bytes=0;
}
static int lap_progress(struct ndis_irda *d,struct ndis_channel *c,uint64_t now)
{
    if(d->tx_failed) return -1;
    if(d->state==IRDA_UA_TX && d->tx_complete) { d->state=IRDA_SPEED_WAIT;d->speed_requested=false; }
    if(d->state==IRDA_CLOSING && !d->caddr && d->tx_complete) ndm(d);
    if(d->state==IRDA_SPEED_WAIT) {
        if(d->miniport) {
            if(!d->speed_requested) {
                int r=ndis_mp_irda_speed(d->miniport,d->speed);if(r<=0) return r;
                d->speed_requested=true;return 0;
            }
            if(d->miniport->irda_speed_pending) return 0;
            if(d->miniport->irda_speed_error) { if(d->speed==9600) return -1;ndm(d);return 0; }
            d->miniport->irda_tx_bofs=d->bofs;d->miniport->irda_tx_turnaround=d->turnaround;
        }
        d->state=d->caddr?(d->primary?IRDA_PRIMARY:IRDA_SECONDARY):IRDA_NDM;
        d->turn=d->primary;d->deadline=now+d->max_turn;d->last_rx=now;return 0;
    }
    if(d->state==IRDA_NDM || d->tx_token) return 0;
    if(now-d->last_rx>=d->disconnect) { ndm(d);return 0; }
    if(now<d->deadline) return 0;
    if(d->state==IRDA_SETUP || (d->state==IRDA_CLOSING && d->primary) || (d->primary && d->unacked && !d->remote_busy)) {
        if(!d->retry_bytes) return 0;
        int r=lap_tx(d,c,d->retry,d->retry_bytes,now);if(r==1) d->turn=false;return r;
    }
    if(d->state==IRDA_PRIMARY) {
        uint8_t rr[2]={d->caddr|1,(uint8_t)((d->vr<<5)|0x11)};
        int r=lap_tx(d,c,rr,2,now);if(r==1) d->turn=false;return r;
    }
    return 0;
}
int ndis_irda_connect(struct ndis_irda *d,struct ndis_channel *c,uint32_t peer,uint64_t now)
{
    if(!d || !c || !c->tx.irda || d->state!=IRDA_NDM || !peer || peer==UINT32_MAX || peer==d->address) return -1;
    d->peer=peer;d->caddr=(uint8_t)((((d->address^peer)%126)+1)<<1);d->primary=true;
    d->speed=9600;d->bofs=48;d->turnaround=10000;
    uint8_t *p=d->retry;p[0]=0xff;p[1]=0x93;put32(p+2,d->address);put32(p+6,peer);p[10]=d->caddr;
    d->retry_bytes=11+qos_write(d,p+11,false);
    int r=lap_tx(d,c,p,d->retry_bytes,now);
    if(r==1) { d->state=IRDA_SETUP;d->last_rx=now;d->vs=d->vr=d->va=0; }return r;
}
int ndis_irda_disconnect(struct ndis_irda *d,struct ndis_channel *c,uint64_t now)
{
    if(!d || !c || (d->state!=IRDA_PRIMARY && d->state!=IRDA_SECONDARY) ||
       d->tx_token || d->unacked || d->tx_queued || (d->primary && !d->turn)) return 0;
    d->retry[0]=d->caddr|(d->primary?1:0);d->retry[1]=0x53;d->retry_bytes=2;
    if(!d->primary && !d->turn) { d->state=IRDA_CLOSING;return 1; } /* RD at the next poll. */
    int r=lap_tx(d,c,d->retry,2,now);if(r==1) { d->state=IRDA_CLOSING;d->turn=false; }return r;
}
/* 1 handled, 0 not connected control, -1 ring fault. */
static int lap_input(struct ndis_irda *d,struct ndis_channel *c,uint8_t *p,unsigned n,uint64_t now,
                     struct ndis_activation *a,uint32_t *probe)
{
    uint8_t ctrl=p[1]&~0x10u;bool command=!!(p[0]&1),pf=!!(p[1]&0x10);
    if(ctrl==0x83 && command && n>=11 && p[0]==0xff && u32(p+6)==d->address && !(p[10]&1) && p[10] && p[10]!=0xfe) {
        if(d->state!=IRDA_NDM || !qos_read(d,p+11,n-11)) return 1;
        d->peer=u32(p+2);if(!d->peer || d->peer==UINT32_MAX || d->peer==d->address) return 1;
        d->caddr=p[10]&0xfe;d->primary=false;d->vs=d->vr=d->va=0;d->last_rx=now;
        p[0]=d->caddr;p[1]=0x73;put32(p+2,d->address);put32(p+6,d->peer);n=10+qos_write(d,p+10,true);
        /* SNRM/UA are sent at the discovery rate. New QoS becomes active
         * only after MiniportSend completes the UA. */
        uint32_t b=d->bofs,t=d->turnaround;d->bofs=48;d->turnaround=10000;
        bool testing=a && a->state==NDIS_ACT_TESTING && !a->attempt;
        if(testing && !ndis_activation_probe(a,now)) return 1;
        if(testing) ndis_activation_packet(a,false,true);
        int r=lap_tx(d,c,p,n,now);d->bofs=b;d->turnaround=t;
        if(testing) {
            if(r==1) *probe=d->tx_token;
            else ndis_activation_fault(a,"ndis-irda-connect-submit");
        }
        if(r==1) d->state=IRDA_UA_TX;else ndm(d);return r<0?-1:1;
    }
    if(d->state==IRDA_SETUP && ctrl==0x63 && !command && (p[0]&0xfe)==d->caddr && n>=10 &&
       u32(p+2)==d->peer && u32(p+6)==d->address) {
        if(!qos_read(d,p+10,n-10)) { ndm(d);return 1; }
        d->state=IRDA_SPEED_WAIT;d->speed_requested=false;d->retry_bytes=0;d->last_rx=now;return 1;
    }
    if(d->state!=IRDA_PRIMARY && d->state!=IRDA_SECONDARY && d->state!=IRDA_CLOSING) return 0;
    if((p[0]&0xfe)!=d->caddr || command==d->primary) return 1;
    d->last_rx=now;
    if(ctrl==0x0f || (ctrl==0x63 && d->state==IRDA_CLOSING)) { ndm(d);return 1; }
    if(ctrl==0x43 && command) {
        p[0]=d->caddr;p[1]=0x73;int r=lap_tx(d,c,p,2,now);
        if(r==1) { d->state=IRDA_CLOSING;d->caddr=0; }return r<0?-1:1;
    }
    if(ctrl==0x43 && d->primary && pf) {
        /* A secondary's RD requests the primary's DISC/UA close exchange. */
        d->retry[0]=d->caddr|1;d->retry[1]=0x53;d->retry_bytes=2;
        int r=lap_tx(d,c,d->retry,2,now);
        if(r==1) { d->state=IRDA_CLOSING;d->turn=false; }return r<0?-1:1;
    }
    if(ctrl==0x03) {
        if(d->data_ready) d->dropped++;
        else { d->bytes=n-2;if(d->bytes) memcpy(d->data,p+2,d->bytes);d->data_ready=true; }
        if(pf) {
            d->turn=true;d->deadline=now+d->max_turn;
            if(!d->primary) {
                p[0]=d->caddr;p[1]=(uint8_t)((d->vr<<5)|0x15);
                int r=lap_tx(d,c,p,2,now);if(r==1) d->turn=false;return r<0?-1:1;
            }
        }
        return 1;
    }
    if(!(ctrl&1) || (ctrl&3)==1) {
        unsigned nr=ctrl>>5;
        if(d->unacked && nr==d->vs) { d->va=d->vs;d->unacked=false;d->retry_bytes=0; }
        else if(nr!=d->va) { d->dropped++;return 1; }
        uint8_t response=0x01;
        if(!(ctrl&1)) {
            unsigned ns=(ctrl>>1)&7;
            if(ns==d->vr && !d->data_ready) {
                d->bytes=n-2;if(d->bytes) memcpy(d->data,p+2,d->bytes);d->data_ready=true;d->vr=(d->vr+1)&7;
            } else if(ns!=((d->vr+7)&7)) response=0x09;
        } else {
            d->remote_busy=(ctrl&15)==5;
            if((ctrl&15)==9 || (ctrl&15)==13) d->deadline=now;
        }
        if(d->data_ready) response=5;
        if(pf) {
            d->turn=true;d->deadline=now+d->max_turn;
            if(!d->primary) {
                if(d->state==IRDA_CLOSING) {
                    int r=lap_tx(d,c,d->retry,d->retry_bytes,now);if(r==1) d->turn=false;return r<0?-1:1;
                }
                if(!d->remote_busy && (d->unacked || d->tx_queued)) {
                    d->retry[1]=(uint8_t)((d->retry[1]&0x1f)|(d->vr<<5));
                    int r=lap_tx(d,c,d->retry,d->retry_bytes,now);
                    if(r==1) { if(d->tx_queued) { d->vs=(d->vs+1)&7;d->unacked=true;d->tx_queued=false; }d->turn=false; }
                    return r<0?-1:1;
                }
                p[0]=d->caddr;p[1]=(uint8_t)((d->vr<<5)|response|0x10);
                int r=lap_tx(d,c,p,2,now);if(r==1) d->turn=false;return r<0?-1:1;
            }
        }
        return 1;
    }
    return 0;
}
int ndis_irda_poll(struct ndis_irda *d,struct ndis_channel *c,struct ndis_activation *a,uint64_t now,uint32_t *probe)
{
    uint32_t ignored=0;
    if(!d || !c || !c->rx.irda || (a && !probe)) return -1;
    if(!probe) probe=&ignored;
    int progress=lap_progress(d,c,now);if(progress<0) return progress;
    uint8_t *p=d->scratch;unsigned n=0;int r=ndis_channel_receive(c,p,&n);
    if(r<=0) return r;
    if(!ndis_irda_frame_valid(p,n)) { d->dropped++;return 0; }
    d->received++;
    int handled=lap_input(d,c,p,n,now,a,probe);if(handled) return handled;
    uint8_t control=p[1]&~0x10u;
    if(control==0x2f || control==0xaf) {
        uint32_t source=u32(p+3),destination=u32(p+7);
        /* IrLAP device addresses are random protocol IDs, never Ethernet
         * MACs. Resolve a peer collision instead of dropping that peer for
         * the rest of the boot. Half-duplex transceivers do not receive
         * their own transmitted discovery frame. */
        if(source==d->address) {
            uint32_t id=random_word(d,now);d->address=id && id!=UINT32_MAX?id:1;return 0;
        }
        if(destination!=d->address && destination!=UINT32_MAX) return 0;
        if(d->state!=IRDA_NDM) return 0;
        peer_info(d,p,n);
        static const uint8_t slots[]={1,6,8,16};
        if(control!=0x2f) return 0;
        if(p[12]==0xff) { d->discovery_source=0;return 0; }
        if(!p[12] || d->discovery_source!=source) {
            d->discovery_source=source;
            /* New choice each sequence, including when its first slot
             * was missed (Linux irlap_generate_rand_time_slot(S,s)). */
            d->discovery_slot=(uint8_t)(p[12]+random_word(d,now)%(slots[p[11]]-p[12]));
        }
        if(p[12]!=d->discovery_slot) return 0;
        unsigned bytes=ndis_irda_xid(d,p,false,source,p[12],p[11]);
        bool testing=a && a->state==NDIS_ACT_TESTING;
        if(testing && (a->attempt || !ndis_activation_probe(a,now))) return 0;
        if(testing) ndis_activation_packet(a,false,true);
        uint32_t token=0;r=ndis_channel_send(c,p,bytes,&token);
        if(r!=1) { if(testing) ndis_activation_fault(a,"ndis-irda-probe-submit");return r<0?-1:0; }
        d->transmitted++;if(testing) *probe=token;return 1;
    }
    if(control==0x03 && (p[0]&0xfe)==0xfe) {
        if(d->data_ready) { d->dropped++;return 0; }
        d->bytes=n-2;if(d->bytes) memcpy(d->data,p+2,d->bytes);d->data_ready=true;return 1;
    }
    return 0;
}
int ndis_irda_send(struct ndis_irda *d,struct ndis_channel *c,const uint8_t *data,unsigned bytes,uint32_t *token)
{
    if(!d || !c || !c->tx.irda || !data || !token || bytes>NDIS_RING_FRAME-2) return -1;
    if(d->state==IRDA_PRIMARY || d->state==IRDA_SECONDARY) {
        if(d->unacked || d->tx_queued || d->remote_busy || d->tx_token || (d->primary && !d->turn)) return 0;
        if(bytes>d->tx_max) return -1;
        d->retry[0]=d->caddr|(d->primary?1:0);d->retry[1]=(uint8_t)((d->vr<<5)|(d->vs<<1)|0x10);
        memcpy(d->retry+2,data,bytes);d->retry_bytes=bytes+2;
        if(!d->primary && !d->turn) { d->tx_queued=true;*token=0;return 1; }
        uint64_t now=d->miniport?d->miniport->nt->ops.now(d->miniport->nt->ops.context)/10:d->last_rx;
        int r=lap_tx(d,c,d->retry,d->retry_bytes,now);
        if(r==1) { *token=d->tx_token;d->vs=(d->vs+1)&7;d->unacked=true;d->turn=false; }return r;
    }
    if(d->state!=IRDA_NDM) return 0;
    uint8_t *p=d->scratch;p[0]=0xff;p[1]=0x03;if(bytes) memcpy(p+2,data,bytes);
    int r=ndis_channel_send(c,p,bytes+2,token);if(r==1) d->transmitted++;return r;
}
int ndis_irda_receive(struct ndis_irda *d,uint8_t *out,unsigned capacity,unsigned *bytes)
{
    if(!d || !out || !bytes) return -1;*bytes=d->bytes;
    if(!d->data_ready) { *bytes=0;return 0; }
    if(capacity<d->bytes) return -1;
    if(d->bytes) memcpy(out,d->data,d->bytes);d->data_ready=false;d->bytes=0;return 1;
}
