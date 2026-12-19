/* Windows PCMCIA identifiers and installed-package socket enumerator.
 * Sources and comparison: ndis-fullmac-host.md, part 15.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "pccard.h"
#include "isa_kernel.h"
#include "bus.h"
#include "installed.h"
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/kpages.h>
#include <ciuki/cpu.h>
static struct ndis_pccard *cards;
static void hex(char *out,unsigned v,unsigned digits)
{ for(unsigned i=0;i<digits;i++) out[i]="0123456789ABCDEF"[(v>>((digits-1u-i)*4u))&15u];out[digits]=0; }
/* One byte of the name: PCCARD.VXD keeps 0x20-0x7E (a signed compare, so
 * 0x80-0xFF go too); CONFIGMG _FixUpNameInPlace then uppercases a-z and
 * turns blanks and commas into '_'. A backslash, kept by Windows, is dropped
 * here: it would split the enumerator path (part 18, deviations). */
static bool name_byte(char *out,unsigned *at,unsigned char c)
{
    if(c<0x20 || c>0x7e || c=='\\') return false;
    out[(*at)++]=c>='a' && c<='z'?(char)(c-32):c==' ' || c==','?'_':(char)c;return true;
}
/* _CreateDeviceID's name part from the raw VERS_1 body (data[length]=0):
 * UNKNOWN_MANUFACTURER when there is no VERS_1, it has two bytes or fewer,
 * or the first string is empty. One counter starts at 7 and counts every
 * source byte, kept or not: the manufacturer is copied while it is below
 * 116, the product (its raw bytes cut to 63 first) while it is below 120;
 * the '-' between them is not counted. A raw product that is empty, or that
 * starts at the manufacturer's end of data, gives no '-'. */
static unsigned card_name(char *out,const struct pcc_windows_cis *w,bool *unknown)
{
    const uint8_t *v=w->vers1;const unsigned length=w->vers1_length;
    *unknown=!w->has_vers1 || length<=2 || !v[2];
    if(*unknown) { memcpy(out,"UNKNOWN_MANUFACTURER",20);return 20; }
    const char *maker=(const char *)v+2;const size_t made=strlen(maker);
    char raw[64];memset(raw,0,sizeof(raw));
    if(made<length-2u) { const char *from=maker+made+1;for(unsigned i=0;i<63 && from[i];i++) raw[i]=from[i]; }
    unsigned at=0,counter=7;
    for(const unsigned char *p=(const unsigned char *)maker;*p && counter<116;p++,counter++) name_byte(out,&at,*p);
    if(raw[0]) {
        out[at++]='-';
        for(const unsigned char *p=(const unsigned char *)raw;*p && counter<120;p++,counter++) name_byte(out,&at,*p);
    }
    return at;
}
int ndis_pccard_identity(const struct pcc_state *s,const struct pcc_windows_cis *w,struct ndis_isa_identity *id,struct ndp_device *key)
{
    if(!s || !w || !id || !key || s->socket>255 || s->func>255 || w->vers1_length>128) return -EINVAL;
    memset(id,0,sizeof(*id));id->origin=NDIS_ISA_PCCARD;
    /* PCMCIA\Name[-DEVn] (_CreateMfcDevID: every function of a card with
     * two or more, function 0 included), then -CRC: the Windows device ID
     * and first hardware ID (_SetupRegData, CONFIGMG_Add_ID). */
    char text[160];unsigned n=7;bool unknown;memcpy(text,"PCMCIA\\",7);
    n+=card_name(text+n,w,&unknown);
    if(s->functions>1 || s->func) {
        memcpy(text+n,"-DEV",4);n+=4;
        if(s->func>=100) text[n++]=(char)('0'+s->func/100);
        if(s->func>=10) text[n++]=(char)('0'+s->func/10%10);
        text[n++]=(char)('0'+s->func%10);
    }
    const unsigned prefix=n;
    text[n++]='-';hex(text+n,w->crc,4);n+=4;text[n]=0;
    memcpy(id->hardware_ids,text,n+1);
    /* The MANFID form replaces the CRC with the manufacturer and card codes
     * (Microsoft's "Identifiers for PCMCIA Devices"); PCCARD adds it only
     * for a known manufacturer whose code is not FFFF. It is dropped when
     * the list would pass NDIS_ISA_ID_BYTES (names over about 80 bytes). */
    if(!unknown && s->has_manf_id && s->has_card_id && s->manf_id<0xffffu && s->card_id<=0xffffu &&
       n+1+prefix+10+2<=sizeof(id->hardware_ids)) {
        char *second=id->hardware_ids+n+1;
        memcpy(second,text,prefix);
        second[prefix]='-';hex(second+prefix+1,s->manf_id,4);second[prefix+5]='-';hex(second+prefix+6,s->card_id,4);
    }
    /* The inventory's old 64-byte display ID can be abbreviated; ranking
     * and package identity always use the complete multi-sz, above. */
    unsigned shown=n<sizeof(id->device_id)?n:sizeof(id->device_id)-1;
    memcpy(id->device_id,text,shown);id->device_id[shown]=0;
    hex(id->instance,(s->socket<<8)|s->func,4);
    uint32_t words[8];if(!ndis_isa_device_key(id,words)) return -EINVAL;
    memcpy(key,words,sizeof(*key));return 0;
}
int ndis_pccard_package(const struct ndis_pccard *c,const struct ndis_nonpci_package *list,unsigned count)
{
    int best=-1;unsigned score=0;uint32_t date=0;uint64_t version=0;
    if(!c || !c->present) return -1;
    for(unsigned i=0;i<count;i++) {
        const struct ndp_manifest *m=list[i].package;
        if(!m || !m->enabled || m->tail.kind!=NDP_KIND_MINIPORT || memcmp(&m->device,&c->key,sizeof(c->key))) continue;
        unsigned rank=ndis_isa_id_rank(&c->identity,m->hardware_id);if(!rank) continue;
        uint32_t d=0;uint64_t v=0;ndis_bus_driver_ver(m->driver_version,&d,&v);
        if(best<0 || ndis_bus_better(~rank,d,v,~score,date,version)>0) { best=(int)i;score=rank;date=d;version=v; }
    }
    return best;
}
unsigned ndis_pccard_count(void)
{ uint32_t f=irq_save();unsigned n=0;for(struct ndis_pccard *c=cards;c;c=c->next) n++;irq_restore(f);return n; }
struct ndis_pccard *ndis_pccard_get(unsigned index)
{ struct ndis_pccard *c=cards;while(c && index--) c=c->next;return c; }
bool ndis_pccard_admit(unsigned index,const struct ndp_manifest *m)
{
    uint32_t flags=irq_save();struct ndis_pccard *c=ndis_pccard_get(index);
    bool ok=m && c && c->present && !c->retained && pcc_owned(c->device,c->generation) &&
        !memcmp(&c->key,&m->device,sizeof(c->key)) && ndis_isa_id_rank(&c->identity,m->hardware_id);
    irq_restore(flags);return ok;
}
static int pccard_probe(struct pcc_dev *d,const struct pcc_state *state)
{
    if(!state->has_func_id || state->func_id!=6) return -ENODEV;
    struct ndis_pccard *c=kpages_alloc_owner(sizeof(*c),MM_NET);if(!c) return -ENOMEM;
    memset(c,0,sizeof(*c));c->device=d;c->generation=pcc_generation(d);c->state=*state;
    struct pcc_windows_cis cis;
    if(pcc_windows_cis(d,c->generation,&cis) || ndis_pccard_identity(state,&cis,&c->identity,&c->key) || !pcc_retain(d,c->generation)) { kpages_free_owner(c,sizeof(*c),MM_NET);return -ENODEV; }
    c->present=true;
    /* Reuse a drained insertion's inventory position, never its leases or
     * callback state. A retained old host continues to block its own row. */
    struct ndis_pccard **at=&cards;
    while(*at) {
        struct ndis_pccard *old=*at;
        if(!old->present && !old->retained && !old->starting && !old->installed && !memcmp(&old->key,&c->key,sizeof(c->key))) {
            c->next=old->next;*at=c;pcc_release(old->device);kpages_free_owner(old,sizeof(*old),MM_NET);break;
        }
        at=&old->next;
    }
    if(!*at) *at=c;
    pcc_set_client(d,c);ndis_installed_schedule();return 0;
}
static void remove_card(struct pcc_dev *d)
{
    struct ndis_pccard *c=pcc_client(d);if(!c) return;
    c->present=false;
    int e=ndis_installed_pccard_remove(c);
    if(!e) e=ndis_pccard_cleanup(c);
    if(e) { c->retained=true;klog("[ndis] PC Card %s removal retains its host: %d",c->identity.device_id,e); }
    pcc_set_client(d,NULL);
}
/* fx-ndis round 2: standby with an installed card (PM_SUSPEND/PM_RESUME to
 * its Card Services clients); installed.c decides and may refuse. */
static int suspend_card(struct pcc_dev *d)
{ struct ndis_pccard *c=pcc_client(d);return c?ndis_installed_pccard_suspend(c):0; }
static void resumed_card(struct pcc_dev *d)
{ struct ndis_pccard *c=pcc_client(d);if(c) ndis_installed_pccard_resumed(c); }
/* Match functions in the fallback probe, rather than FUNC_ID matching,
 * which Linux deliberately disables until an administrator enables it. */
static const struct pcc_device_id_layout ids[]={
    {.match_flags=0x08,.function=0},{.match_flags=0x08,.function=1},
    {.match_flags=0x08,.function=2},{.match_flags=0x08,.function=3},
    {.match_flags=0x08,.function=4},{.match_flags=0x08,.function=5},
    {.match_flags=0x08,.function=6},{.match_flags=0x08,.function=7},{0}};
static struct pcc_driver driver={.name="ciuki-ndis",.id_table=ids,.probe=pccard_probe,.remove=remove_card,.suspend=suspend_card,
                                .resumed=resumed_card};
int ndis_pccard_register(void) { return pcc_driver_register(&driver); }
static int check_config(struct pcc_state *s,void *context)
{
    struct ndis_pccard *c=context;
    if(!pcc_owned(c->device,c->generation)) return -ENODEV;
    int e=pcc_request_io_owned(c->device,c->generation,s);if(!e) c->io=true;return e;
}
int ndis_pccard_configure(struct ndis_pccard *c)
{
    if(!c || !c->present || c->retained || !pcc_owned(c->device,c->generation)) return -ENODEV;
    if(c->configured) return 0;
    /* CONF_ENABLE_IRQ | CONF_AUTO_SET_IO: donor pcmcia_loop_config fills
     * the CIS windows and pcmcia_setup_irq picks the routed card IRQ. */
    c->state.config_flags|=0x01u|0x0800u;
    int e=pcc_loop_config_owned(c->device,c->generation,&c->state,check_config,c);
    if(!e) e=pcc_enable_device_owned(c->device,c->generation,&c->state);
    if(!e) { c->configured=true;if(!pcc_irq_gate(c->device,c->generation,true)) e=-EIO; }
    else if(ndis_pccard_cleanup(c)) c->retained=true;
    return e;
}
int ndis_pccard_cleanup(struct ndis_pccard *c)
{
    if(!c || c->retained) return -EIO;
    int e=0;
    if(c->configured || c->io) { e=pcc_release_configuration(c->device,c->generation,&c->state);if(!e) c->configured=false; }
    if(!e && c->io) { e=pcc_release_io(c->device,c->generation,&c->state);if(!e) c->io=false; }
    if(e) c->retained=true;
    return e;
}
int ndis_pccard_provider(struct ndis_pccard *c,struct ndis_native *n,uint32_t generation)
{
    struct ndis_vxd_card_owner owner;
    if(!c || !n || !generation || !c->present || c->retained) return 0;
    if(c->backend.provider.generation) return c->backend.provider.generation==generation;
    return ndis_card_services_native(&c->services,n,c->device,&owner) &&
        ndis_vxd_backend_open(&c->backend,generation,NULL,&owner);
}
