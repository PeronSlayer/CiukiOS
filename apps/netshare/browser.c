/* SPDX-License-Identifier: MIT
 * RFC 1002 NBNS and MS-BRWS mailslot announcements, independent of DNS. */
#include "share.h"
#include <string.h>
static uint16_t be16(const uint8_t *p) { return (uint16_t)((unsigned)p[0]<<8|p[1]); }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0]|(unsigned)p[1]<<8); }
static uint32_t le32(const uint8_t *p) { return le16(p)|(uint32_t)le16(p+2)<<16; }
static void wb16(uint8_t *p,unsigned v) { p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v; }
static void wl16(uint8_t *p,unsigned v) { p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8); }
static void wl32(uint8_t *p,uint32_t v) { wl16(p,v);wl16(p+2,v>>16); }
size_t ns_nb_name(uint8_t out[34],const char *name,unsigned suffix)
{
    size_t n=strlen(name);if (n>15 || suffix>255) return 0;out[0]=32;
    for (unsigned i=0;i<16;i++) { unsigned c=i==15 ? suffix : i<n ? (unsigned char)name[i] : ' ';if (i<15 && c>='a' && c<='z') c-=32;out[1+i*2]=(uint8_t)('A'+(c>>4));out[2+i*2]=(uint8_t)('A'+(c&15)); }out[33]=0;return 34;
}
int ns_nb_decode(const uint8_t *p,size_t n,char out[17])
{
    if (n<34 || p[0]!=32 || p[33]) return -1;
    for (unsigned i=0;i<16;i++) { unsigned hi=p[1+i*2],lo=p[2+i*2];if (hi<'A' || hi>'P' || lo<'A' || lo>'P') return -1;out[i]=(char)((hi-'A')*16+lo-'A'); }
    out[16]=0;return 0;
}
size_t ns_session_reply(const struct ns_config *c,const char called[16],uint32_t local,uint8_t out[10],int *good)
{
    char name[17];memcpy(name,called,16);name[16]=0;unsigned suffix=(unsigned char)name[15];name[15]=0;
    for (int i=14;i>=0 && name[i]==' ';i--) name[i]=0;
    *good=suffix==0x20 && (ns_equal(name,c->computer) || ns_equal(name,"*SMBSERVER"));
    memset(out,0,10);
    if (*good) { out[0]=0x82;return 4; }
    if (!local) { out[0]=0x83;out[3]=1;out[4]=0x82;return 5; }
    out[0]=0x84;out[3]=6;memcpy(out+4,&local,4);out[8]=(uint8_t)(NS_RETARGET_PORT>>8);out[9]=(uint8_t)NS_RETARGET_PORT;return 10;
}
static int owns(const struct ns_config *c,char name[17],int master)
{
    unsigned suffix=(unsigned char)name[15];name[15]=0;for (int i=14;i>=0 && name[i]==' ';i--) name[i]=0;
    return (ns_equal(name,c->computer) && (suffix==0 || (suffix==0x20 && (c->files || c->printers || c->browse || master)))) ||
           (ns_equal(name,c->workgroup) && (suffix==0 || (suffix==0x1d && master) || (suffix==0x1e && c->browse)));
}
size_t ns_nb_register(const struct ns_config *c,uint32_t address,unsigned suffix,uint16_t id,uint8_t out[80])
{
    memset(out,0,80);wb16(out,id);wb16(out+2,0x2910);wb16(out+4,1);wb16(out+10,1);
    ns_nb_name(out+12,suffix==0x1d || suffix==0x1e ? c->workgroup : c->computer,suffix);wb16(out+46,0x20);wb16(out+48,1);
    out[50]=0xc0;out[51]=12;wb16(out+52,0x20);wb16(out+54,1);out[58]=1;out[59]=44;wb16(out+60,6);memcpy(out+64,&address,4);return 68;
}
int ns_nb_reply(const struct ns_config *c,uint32_t address,int master,const uint8_t *p,size_t n,uint8_t *out,size_t cap)
{
    if (n<50 || cap<256 || be16(p+4)!=1 || be16(p+48)!=1 || (be16(p+2)&0x8000)) return 0;
    char name[17];if (ns_nb_decode(p+12,n-12,name)) return 0;unsigned type=be16(p+46),opcode=(be16(p+2)>>11)&15;
    int wildcard=(name[0]=='*' && type==0x21);
    unsigned suffix=(unsigned char)name[15];
    if (!wildcard && !owns(c,name,master)) return 0;
    if (opcode==5 || opcode==8) {
        if (n<68 || !memcmp(p+64,&address,4) || (be16(p+62)&0x8000)) return 0;
        memcpy(out,p,50);wb16(out+2,0xad86);wb16(out+4,0);wb16(out+6,1);wb16(out+10,0);
        /* Owner's negative registration answer includes NB RR, not a question. */
        memcpy(out+12,p+12,34);wb16(out+46,0x20);wb16(out+48,1);memset(out+50,0,4);wb16(out+54,6);wb16(out+56,0);memcpy(out+58,&address,4);return 62;
    }
    if (opcode || (type!=0x20 && type!=0x21)) return 0;
    memset(out,0,cap);memcpy(out,p,2);wb16(out+2,0x8500);wb16(out+6,1);memcpy(out+12,p+12,34);wb16(out+46,type);wb16(out+48,1);out[52]=1;out[53]=44;
    if (type==0x20) { wb16(out+54,6);wb16(out+56,ns_equal(name,c->workgroup) && suffix!=0x1d ? 0x8000 : 0);memcpy(out+58,&address,4);return 62; }
    wb16(out+54,1+18*3+46);out[56]=3;
    for (unsigned i=0;i<3;i++) {
        uint8_t *d=out+57+i*18;memset(d,' ',15);const char *text=i==2 ? c->workgroup : c->computer;memcpy(d,text,strlen(text));d[15]=(uint8_t)(i==1 ? 0x20 : 0);wb16(d+16,i==2 ? 0x8400 : 0x0400);
    }
    return 57+54+46;
}
int ns_browser_expire(struct ns_browser *b,uint64_t now)
{
    int removed=0;
    for (unsigned i=0;i<NS_PEERS;i++) {
        if (b->peers[i].name[0] && b->peers[i].expires<=now) { memset(&b->peers[i],0,sizeof(b->peers[i]));removed++; }
        if (b->groups[i].name[0] && b->groups[i].expires<=now) { memset(&b->groups[i],0,sizeof(b->groups[i]));removed++; }
    }
    return removed;
}
int ns_browser_data(const struct ns_config *config,const uint8_t *packet,size_t n,uint32_t from,const uint8_t **payload,size_t *length,char source[17])
{
    if (n<82+69 || (packet[0]!=0x11 && packet[0]!=0x10 && packet[0]!=0x12) || (packet[1]&3)!=2 || be16(packet+12) || be16(packet+10)!=n-14) return 0;
    char name[17];if (ns_nb_decode(packet+14,n-14,source) || ns_nb_decode(packet+48,n-48,name)) return 0;
    source[15]=0;for (int i=14;i>=0 && source[i]==' ';i--) source[i]=0;
    if (!ns_name_valid(source,15)) return 0;
    unsigned suffix=(unsigned char)name[15];name[15]=0;for (int i=14;i>=0 && name[i]==' ';i--) name[i]=0;
    if (!((ns_equal(name,config->workgroup) && (suffix==0 || suffix==0x1d || suffix==0x1e)) ||
          (ns_equal(name,config->computer) && !suffix) || (suffix==1 && !strcmp(name,"\1\2__MSBROWSE__\2")))) return 0;
    if (memcmp(packet+4,&from,4)) return 0;
    const uint8_t *s=packet+82;size_t bytes=n-82;
    if (memcmp(s,"\xffSMB",4) || s[4]!=0x25 || s[32]!=17 || s[59]!=3 || le16(s+61)!=1) return 0;
    unsigned count=le16(s+55),offset=le16(s+57);
    if (offset<69 || offset>bytes || count>bytes-offset || le16(s+35)!=count || le16(s+67)!=bytes-69 ||
        offset-69<17 || memcmp(s+69,"\\MAILSLOT\\BROWSE\0",17)) return 0;
    *payload=s+offset;*length=count;return 1;
}
int ns_announcement(struct ns_browser *b,const struct ns_config *config,const uint8_t *packet,size_t n,uint32_t from,uint64_t now)
{
    const uint8_t *p;size_t count;char source[17];if (!ns_browser_data(config,packet,n,from,&p,&count,source)) return 0;
    if (count<33 || (p[0]!=1 && p[0]!=0x0f && p[0]!=12) || !memchr(p+6,0,16) || !memchr(p+32,0,count-32) || le16(p+30)!=0xaa55) return 0;
    uint32_t period=le32(p+2),types=le32(p+24);
    if (!ns_name_valid((const char *)p+6,15) || strlen((const char *)p+32)>42 || period>3600000) return 0;
    struct ns_peer *peers=p[0]==12 ? b->groups : b->peers;
    struct ns_peer *slot=NULL;
    for (unsigned i=0;i<NS_PEERS;i++) if (ns_equal(peers[i].name,(const char *)p+6) && (p[0]==12 || ns_equal(peers[i].group,config->workgroup))) { slot=&peers[i];break; }
    if (!types || !period) { if (slot) memset(slot,0,sizeof(*slot));return 1; }
    if (!slot) for (unsigned i=0;i<NS_PEERS;i++) if (!peers[i].name[0]) { slot=&peers[i];break; }
    if (!slot) return 0;
    memset(slot,0,sizeof(*slot));strcpy(slot->name,(const char *)p+6);strcpy(slot->comment,(const char *)p+32);slot->address=from;slot->types=types;if (p[0]!=12) strcpy(slot->group,config->workgroup);slot->expires=now+(uint64_t)period*3;return 1;
}
size_t ns_browser_emit(const struct ns_config *c,uint32_t address,uint16_t id,const char *destination,unsigned suffix,const uint8_t *payload,size_t data,uint8_t *out,size_t cap,int unique)
{
    size_t smb=86+data,n=82+smb;
    if (data>1024 || cap<n || strlen(destination)>15) return 0;memset(out,0,n);out[0]=(uint8_t)(unique ? 0x10 : 0x11);out[1]=2;wb16(out+2,id);memcpy(out+4,&address,4);wb16(out+8,138);wb16(out+10,(unsigned)(n-14));
    ns_nb_name(out+14,c->computer,0);ns_nb_name(out+48,destination,suffix);
    uint8_t *s=out+82;memcpy(s,"\xffSMB",4);s[4]=0x25;s[32]=17;wl16(s+35,(unsigned)data);wl16(s+55,(unsigned)data);wl16(s+57,86);s[59]=3;wl16(s+61,1);wl16(s+63,1);wl16(s+65,2);wl16(s+67,(unsigned)(17+data));memcpy(s+69,"\\MAILSLOT\\BROWSE\0",17);
    memcpy(s+86,payload,data);return n;
}
size_t ns_announce(const struct ns_config *c,uint32_t address,uint16_t id,uint8_t *out,size_t cap,int request)
{
    uint8_t p[80]={0};p[0]=(uint8_t)(request ? 2 : 1);
    if (request) strcpy((char *)p+2,c->computer);
    else { wl32(p+2,60000);strcpy((char *)p+6,c->computer);p[22]=4;p[23]=10;wl32(p+24,1|(c->files || c->printers ? 2 : 0)|(c->printers ? 0x200 : 0));p[28]=15;p[29]=1;wl16(p+30,0xaa55);strcpy((char *)p+32,c->comment); }
    return ns_browser_emit(c,address,id,c->workgroup,request ? 0 : 0x1d,p,request ? 3+strlen(c->computer) : 33+strlen(c->comment),out,cap,0);
}
/* fx-netshare-io: published view of the in-memory browse list (share.h). */
void ns_browser_view(const struct ns_browser *b,struct ns_browser *out)
{
    memcpy(out,b,sizeof(*out));
    for (unsigned i=0;i<NS_PEERS;i++) {
        if (out->peers[i].name[0]) out->peers[i].expires=NS_HELD;
        if (out->groups[i].name[0]) out->groups[i].expires=NS_HELD;
    }
}
void ns_publish_init(struct ns_publish *p,const struct ns_browser *shown)
{ memset(p,0,sizeof(*p));if (shown) { memcpy(&p->shown,shown,sizeof(p->shown));p->valid=1; } }
void ns_publish_mark(struct ns_publish *p,uint64_t now)
{ if (!p->pending) { p->pending=1;p->due=now+NS_PUBLISH_DELAY_MS; } }
const struct ns_browser *ns_publish_due(struct ns_publish *p,const struct ns_browser *b,uint64_t now)
{
    if (!p->pending || now<p->due) return NULL;
    ns_browser_view(b,&p->view);
    if (p->valid && !memcmp(&p->view,&p->shown,sizeof(p->view))) { p->pending=0;return NULL; }
    return &p->view;
}
void ns_publish_done(struct ns_publish *p,int error,uint64_t now)
{
    if (error) { p->due=now+NS_PUBLISH_RETRY_MS;return; }
    memcpy(&p->shown,&p->view,sizeof(p->shown));p->valid=1;p->pending=0;p->writes++;
}
/* ---- fx-gap61 round 3: domain master browser (MS-BRWS 2.2.4, 2.2.5, 2.2.8, 3.1.6, 3.3.6; KB Q150800) ---- */
int ns_dmb_target(const struct ns_browser *b,const struct ns_config *c,const char *selected,int local_master,char group[16])
{
    group[0]=0;
    if (!selected || !ns_name_valid(selected,15)) return NS_DMB_NONE;
    if (ns_equal(selected,c->workgroup)) {
        if (!local_master) return NS_DMB_NONE;
        strcpy(group,c->workgroup);return NS_DMB_SEGMENT;
    }
    for (unsigned g=0;g<NS_PEERS;g++) if (ns_equal(b->groups[g].name,selected) && b->groups[g].address) return NS_DMB_NONE;
    strcpy(group,selected);return NS_DMB_REMOTE;
}
size_t ns_backup_request(const struct ns_config *c,uint32_t address,uint16_t id,const char *group,uint32_t token,uint8_t *out,size_t cap)
{
    if (!ns_name_valid(group,15)) return 0;
    uint8_t ask[6]={9,4};wl32(ask+2,token);
    return ns_browser_emit(c,address,id,group,0x1b,ask,sizeof(ask),out,cap,1);
}
int ns_backup_response(const uint8_t *p,size_t bytes,uint32_t token,const char *source,char chosen[16])
{
    chosen[0]=0;
    if (bytes<6 || p[0]!=0x0a || le32(p+2)!=token || !ns_name_valid(source,15)) return 0;
    size_t offset=6;char first[16]="";int listed=0;
    for (unsigned i=0;i<p[1];i++) {
        if (offset>=bytes) return 0;
        const uint8_t *end=memchr(p+offset,0,bytes-offset);
        if (!end || (size_t)(end-(p+offset))>15 || !ns_name_valid((const char *)p+offset,15)) return 0;
        if (!first[0]) strcpy(first,(const char *)p+offset);
        if (ns_equal((const char *)p+offset,source)) listed=1;
        offset=(size_t)(end-p)+1;
    }
    if (offset!=bytes || !first[0]) return 0;
    strcpy(chosen,listed ? source : first);return 1;
}
size_t ns_master_announcement(const struct ns_config *c,uint32_t address,uint16_t id,const char *pdc,uint8_t *out,size_t cap)
{
    if (!ns_name_valid(pdc,15)) return 0;
    uint8_t frame[17]={0x0d};size_t n=strlen(c->computer);memcpy(frame+1,c->computer,n+1);
    return ns_browser_emit(c,address,id,pdc,0,frame,n+2,out,cap,1);
}
