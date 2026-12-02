/* G22 CD front-end controller. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../apps/desktop/cdplayer_model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static char last[128]; static unsigned plays; static int failed;
static const char *fail_query;
static uint32_t command(void *ctx,const char *s,char *out,uint32_t cap)
{
    (void)ctx; snprintf(last,sizeof(last),"%s",s);
    if (failed) return 1;
    if (fail_query && !strcmp(s,fail_query)) return 257; /* MCIERR_HARDWARE */
    if (!strcmp(s,"info cd identity")) { snprintf(out,cap,"fixture-disc"); return 0; }
    if (!strcmp(s,"status cd number of tracks")) { snprintf(out,cap,"4"); return 0; }
    unsigned track=0;
    if (sscanf(s,"status cd position track %u",&track)==1) { snprintf(out,cap,"%02u:00:00",track*3); return 0; }
    if (sscanf(s,"status cd type track %u",&track)==1) {
        snprintf(out,cap,track==2 ? "other" : "audio"); return 0;
    }
    if (sscanf(s,"status cd length track %u",&track)==1) {
        snprintf(out,cap,"03:14:00"); return 0;
    }
    if (!strncmp(s,"play cd from ",13)) { plays++; return 0; }
    assert(0); return 1;
}
static char db_section[8192],db_key[24]; static int save_fail;
static int put(void *ctx,const char *key,const char *text) {
    (void)ctx; if (save_fail) return 0;
    snprintf(db_key,sizeof(db_key),"%s",key);
    char *out=db_section; do { size_t n=strlen(text)+1; memcpy(out,text,n); out+=n; text+=n; } while (*text); *out=0; return 1;
}
static void read_name(void *ctx,const char *key,const char *name,char *out,unsigned cap) {
    (void)ctx; out[0]=0; if (strcmp(key,db_key)) return;
    for (const char *s=db_section;*s;s+=strlen(s)+1) {
        if (!strncmp(s,name,strlen(name)) && s[strlen(name)]=='=') snprintf(out,cap,"%s",s+strlen(name)+1);
    }
}
int main(void)
{
    static struct cdp_player p={.command=command,.seed=1};
    assert(!cdp_load(&p) && p.tracks==4 && p.track==1 && !p.audio[2]);
    char display[160];
    cdp_display(display,1,"01:03:14:74");assert(!strcmp(display,"[01] 03:14"));
    cdp_display(display,12,"59:59:01");assert(!strcmp(display,"[12] 59:59"));
    cdp_display(display,99,"99:00:00:00");assert(!strcmp(display,"[99] 00:00"));
    cdp_display(display,3,"3:4:00");assert(!strcmp(display,"[03] 03:04"));
    cdp_display(display,3,"1234567890123456789012345678901");assert(!strcmp(display,"[03] 00:00"));
    char label[64]; cdp_label(&p,1,label); assert(!strcmp(label,"Track 01  03:14"));
    cdp_label(&p,2,label); assert(!strcmp(label,"Track 02  Data"));
    assert(!cdp_play(&p) && !strcmp(last,"play cd from 01 to 01:03:14:00 notify"));
    assert(cdp_advance(&p,1,1) && p.track==3);
    assert(cdp_advance(&p,1,1) && p.track==4);
    assert(!cdp_advance(&p,1,1) && p.track==4);
    p.repeat=1; assert(cdp_advance(&p,1,1) && p.track==1);
    assert(cdp_advance(&p,-1,0) && p.track==4);
    p.track=2; unsigned before=plays; assert(cdp_play(&p) && plays==before);
    assert(!cdp_load(&p)); p.repeat=0; p.random=1;
    assert(!cdp_play(&p));
    unsigned seen=1u<<1;
    while(cdp_advance(&p,1,1)) {
        assert(p.track!=2 && !(seen&(1u<<p.track))); seen|=1u<<p.track; assert(!cdp_play(&p));
    }
    assert(seen==((1u<<1)|(1u<<3)|(1u<<4)));
    p.repeat=1; assert(cdp_advance(&p,1,1) && p.audio[p.track]);
    const struct cdp_database db={0,read_name,put}; static char section[8192];
    strcpy(p.names[1],"Ciuki's song"); strcpy(p.artist,"Ciuki"); strcpy(p.title,"A day in the park");
    char key[24]; strcpy(key,p.disc_key);
    assert(cdp_database_save(&p,&db,section,sizeof(section)));
    assert(!cdp_load(&p) && !p.names[1][0] && !strcmp(key,p.disc_key));
    cdp_database_load(&p,&db); assert(!strcmp(p.names[1],"Ciuki's song") && !strcmp(p.artist,"Ciuki"));
    cdp_label(&p,1,label); assert(strstr(label,"Ciuki's song"));
    save_fail=1; strcpy(p.title,"Retained edit"); assert(!cdp_database_save(&p,&db,section,sizeof(section)) && !strcmp(p.title,"Retained edit"));
    strcpy(p.names[1],"bad\nname"); assert(!cdp_database_save(&p,&db,section,sizeof(section)));
    p.disc_key[4]^=1; cdp_database_load(&p,&db); assert(!p.artist[0]);
    /* Fail after track 1 was fully loaded: preserve each real MCI error and
     * erase all partial audio/length/title state, never a playable prefix. */
    const char *queries[]={"status cd position track 03","status cd type track 03","status cd length track 03"};
    for (unsigned i=0;i<3;i++) {
        fail_query=queries[i]; assert(cdp_load(&p)==257);
        assert(!p.tracks && !p.track && !p.audio[1] && !p.length[1][0] && !p.disc_key[0] && !p.media_id[0]);
        before=plays; assert(cdp_play(&p) && before==plays);
    }
    fail_query=0;
    failed=1; assert(cdp_load(&p) && !p.tracks && !p.track && cdp_play(&p));
    puts("cdplayer: PASS track list/time, data-track exclusion, bounded PLAY, next/previous, repeat, random without repeats, failed refresh");
    return 0;
}
