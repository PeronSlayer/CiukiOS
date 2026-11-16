/* Scheme/instrument persistence through the production store. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include "../../../apps/desktop/midi_config.h"
/* The private publication helper uses native ABI constants after host libc. */
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include "../../../apps/desktop/midi_config_map.h"
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    assert(argc==2);char path[512];snprintf(path,sizeof(path),"%s/mapper",argv[1]);
    struct mc_config *c=calloc(1,sizeof(*c)),*d=calloc(1,sizeof(*d));assert(c && d);
    assert(!mc_load(path,c) && !c->present && c->count==1 && !c->custom);
    struct ciuki_midi_map map;
    mc_map(c,&map);assert(!map.enabled && map.version==1 && map.size==sizeof(map));
    for(unsigned i=0;i<16;i++)assert(map.channel[i]==CIUKI_MIDI_SYNTH);
    c->present=c->custom=1;c->count=2;c->selected=1;strcpy(c->schemes[1].name,"Orchestra");
    for(unsigned i=0;i<16;i++)c->schemes[1].channel[i]=i%3 ? i%2 : 100;
    mc_map(c,&map);assert(map.enabled);
    for(unsigned i=0;i<16;i++)assert(map.channel[i]==c->schemes[1].channel[i]);
    c->instruments=1;strcpy(c->instrument[0].name,"External synthesizer");c->instrument[0].endpoint=100;
    strcpy(c->instrument[0].definition,"/Documents/instrument.ins");
    assert(!mc_save(path,c) && !mc_load(path,d));assert(!memcmp(c,d,sizeof(*c)));
    /* Rename, channel edit, single instrument, delete and restart. */
    strcpy(c->schemes[1].name,"Piano and drums");c->schemes[1].channel[9]=200;c->single=1;c->custom=0;
    assert(!mc_save(path,c) && !mc_load(path,d));assert(d->single==1 && !d->custom && d->schemes[1].channel[9]==200);
    c->schemes[0]=c->schemes[1];c->count=1;c->selected=0;
    assert(!mc_save(path,c) && !mc_load(path,d) && d->count==1 && !strcmp(d->schemes[0].name,"Piano and drums"));
    /* Failed edits preserve the previous complete file. */
    c->selected=1;assert(mc_save(path,c)==-EINVAL);c->selected=0;
    c->count=2;c->schemes[1]=c->schemes[0];assert(mc_save(path,c)==-EINVAL);c->count=1;
    c->schemes[0].name[0]='\n';assert(mc_save(path,c)==-EINVAL);c->schemes[0]=d->schemes[0];
    c->schemes[0].channel[0]=UINT32_MAX;assert(mc_save(path,c)==-EINVAL);*c=*d;
    c->instrument[0].endpoint=1;assert(mc_save(path,c)==-EINVAL);*c=*d;
    assert(!mc_load(path,d) && d->count==1 && d->instrument[0].endpoint==100);
    FILE *f=fopen(path,"rb");assert(f);unsigned char bytes[8192];size_t n=fread(bytes,1,sizeof(bytes),f);assert(n>300 && !ferror(f));fclose(f);
    /* Every incomplete record and trailing data rejects atomically. */
    for(size_t i=0;i<n;i++) {
        f=fopen(path,"wb");assert(f && fwrite(bytes,1,i,f)==i && !fclose(f));
        assert(mc_load(path,d)==-EINVAL && !d->present && d->count==1);
    }
    f=fopen(path,"wb");assert(f && fwrite(bytes,1,n,f)==n);fputc(1,f);fclose(f);assert(mc_load(path,d)==-EINVAL);
    free(c);free(d);unlink(path);
    puts("PASS MIDI schemes: create/save/rename/delete/reload, sixteen channel assignments, single/FM, external instrument/optional definition, invalid edits preserve file, all truncations/trailing data reject");
}
