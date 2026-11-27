/* Native Files' actual MPR adapter; device transport boundary only.
 * SPDX-License-Identifier: MIT */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <errno.h>
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#undef CLOCKS_PER_SEC
#include <ciuki/abi.h>
#include "../../../apps/files/model.h"
/* Select the SDK device API; the kernel driver header shares its filename. */
#define CIUKI_NET_H 1
#include "../../../sdk/sysroot-overlay/include/ciuki/net.h"
static unsigned opened,closed,called,mode,busy,offline,exists,unc_live,unc_maps;
static unsigned last_flags;
static int fake_open(const char *name,int flags)
{ assert(!strcmp(name,"/dev/net") && flags==O_RDONLY);opened++;return 71; }
static int fake_close(int fd) { assert(fd==71);closed++;return 0; }
static int fake_control(int fd,uint32_t op,void *record,uint32_t size)
{
    struct ciuki_network_mapping *q=record;
    assert(fd==71 && op==NET_PROVIDER_CONTROL && size==1452 && q->size==1452 && q->version==1);called++;
    if(q->operation==CIUKI_NETWORK_QUERY) {
        if(q->index) { errno=ENOENT;return -1; }
        q->letter='Z';q->connected=!offline;q->flags=CIUKI_NETWORK_REMEMBER;
        strcpy(q->target,"\\\\server\\share");strcpy(q->user,"User");strcpy(q->domain,"Domain");return 0;
    }
    /* fx-bc-nw3: device-less connections and the unmapped-UNC prompt. */
    if(q->operation==CIUKI_NETWORK_ENUM) {
        if(q->index || !unc_live) { errno=ENOENT;return -1; }
        q->letter=0;q->connected=1;strcpy(q->target,"\\\\Server\\Locked");return 0;
    }
    if(q->operation==CIUKI_NETWORK_MAP && !q->letter) {
        assert(!strcmp(q->target,"\\\\server\\locked") && !strcmp(q->password,"Secret") && !strcmp(q->user,"Guest"));
        assert(q->flags==CIUKI_NETWORK_SAVE_PASSWORD);unc_maps++;return 0;
    }
    assert(q->letter=='Z' && (q->flags==CIUKI_NETWORK_REMEMBER || q->flags==(CIUKI_NETWORK_REMEMBER|CIUKI_NETWORK_SAVE_PASSWORD)));
    last_flags=q->flags;
    if(q->operation==CIUKI_NETWORK_MAP) {
        assert(!strcmp(q->target,"\\\\server\\share") && !strcmp(q->user,"User") &&
               !strcmp(q->password,"Secret") && !strcmp(q->domain,"Domain"));mode=1;
        if(exists) { errno=EEXIST;return -1; }return 0;
    }
    if(q->operation==CIUKI_NETWORK_RECONNECT) {
        assert(!strcmp(q->password,"Secret")&&!q->connected);mode=3;return 0;
    }
    assert(q->operation==CIUKI_NETWORK_DISCONNECT);mode=2;
    if(busy) { errno=EBUSY;return -1; }return 0;
}
#define open fake_open
#define close fake_close
#define ciuki_devctl fake_control
#include "../../../apps/files/network_shared.inc"
static int volume(void *unused,const char *name,const struct fm_meta *m)
{ (void)unused;assert(!strcmp(name,"z") && m->type==FM_DIR);return 0; }
/* fm_emit's public order is (name, metadata, context). */
static int emit_volume(const char *name,const struct fm_meta *m,void *ctx) { return volume(ctx,name,m); }
int main(void)
{
    struct files_network_request q={.remember=1,.drive="Z:",.unc="\\\\server\\share",.user="User",.password="Secret",.domain="Domain"};
    assert(!fm_network_action(&q) && mode==1 && !q.password[0]);
    q.save_password=1;strcpy(q.password,"Secret");
    assert(!fm_network_action(&q)&&last_flags==(CIUKI_NETWORK_REMEMBER|CIUKI_NETWORK_SAVE_PASSWORD));q.save_password=0;
    unsigned previous=called;fm_network_shutdown();assert(called==previous);
    assert(!net_volumes(emit_volume,0));
    char remote[FM_PATH]; assert(!fm_network_drive_target(25,remote) && !strcmp(remote,"\\\\server\\share"));
    assert(fm_network_drive_target(2,remote)==-ENOENT && !remote[0]);
    char targets[26][FM_PATH]; memset(targets,0xff,sizeof(targets)); previous=called;
    assert(!fm_network_drive_targets(targets) && called==previous+2);
    for (unsigned i=0;i<26;i++) assert(!strcmp(targets[i],i==25?"\\\\server\\share":""));
    q.query=1;strcpy(q.unc,"/mnt/z/folder");offline=1;
    assert(!fm_network_action(&q)&&q.reconnect&&!strcmp(q.retry,"/mnt/z/folder")&&
           !strcmp(q.unc,"\\\\server\\share")&&!strcmp(q.user,"User")&&!strcmp(q.domain,"Domain")&&q.remember);
    q.query=0;strcpy(q.password,"Secret");assert(!fm_network_action(&q)&&mode==3&&!q.password[0]&&(last_flags&CIUKI_NETWORK_SAVE_PASSWORD));
    q.reconnect=0;exists=1;strcpy(q.password,"Secret");assert(!fm_network_action(&q)&&mode==3&&(last_flags&CIUKI_NETWORK_SAVE_PASSWORD));exists=0;
    q.query=1;strcpy(q.unc,"/mnt/z/folder");offline=0;assert(fm_network_action(&q)==-EACCES);q.query=0;
    q.disconnect=1;busy=1;assert(fm_network_action(&q)==-EBUSY && mode==2);busy=0;assert(!fm_network_action(&q));
    /* An unmapped \\server\share that refuses access: prompt for its password
     * with "Save this password in your password list", then map it without a
     * drive letter and resume the original folder. */
    struct files_network_request u={.query=1,.unc="//server/locked/sub/dir"};
    assert(!fm_network_action(&u) && u.device_less && u.remember && !u.drive[0] && !u.reconnect);
    assert(!strcmp(u.unc,"\\\\server\\locked") && !strcmp(u.retry,"//server/locked/sub/dir"));
    u.query=0;strcpy(u.user,"Guest");strcpy(u.password,"Secret");
    assert(!fm_network_action(&u) && unc_maps==1 && !u.password[0]);
    struct files_network_request backslash={.query=1,.unc="\\\\server\\locked"};
    assert(!fm_network_action(&backslash) && backslash.device_less);
    unc_live=1;struct files_network_request acl={.query=1,.unc="//server/locked/private"};
    assert(fm_network_action(&acl)==-EACCES); /* connected share: an ACL refusal, no prompt */
    struct files_network_request bad={.query=1,.unc="//server"};assert(fm_network_action(&bad)==-ENOENT);
    int handled=1;assert(!net_stat(q.unc,0,&handled) && !handled);handled=1;
    assert(!net_list(q.unc,0,0,&handled) && !handled);handled=1;
    assert(!net_mutate(q.unc,0,0,&handled) && !handled);handled=1;
    assert(!net_open(q.unc,0,&handled) && !handled);handled=1;
    assert(!net_io(3,0,0,0,&handled) && !handled);assert(opened==closed);
    puts("PASS native Files Map/Disconnect/drive enumeration/reconnect query use shared MPR; file I/O delegates to ordinary descriptors, ACL refusals do not request credentials, and closing Files preserves session maps");return 0;
}
