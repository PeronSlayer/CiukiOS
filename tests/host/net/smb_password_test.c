/* Independent MS-RAP byte fixture, including uncertain write completion.
 * SPDX-License-Identifier: MIT */
#include "smb_peer.h"
int main(void)
{
    for(unsigned scenario=0;scenario<4;scenario++) {
        struct peer *s=calloc(1,sizeof(*s));struct smb_client *c=calloc(1,sizeof(*c));assert(s && c);
        s->security=3;s->caps=4|8|16|64|512;
        struct smb_path p;assert(!smb_parse_unc("\\\\SERVER\\IPC$",&p));assert(!smb_session(c,(struct smb_io){s,send_bytes,recv_bytes},&p,"User","Password","Domain"));
        s->rap_status=scenario==1 ? 5 : 0;s->rap_bad_offset=scenario==2;
        if(scenario==3)s->fail=3;
        int e=smb_change_password(c,"User","Password","Next");
        assert(e==(scenario==0 ? 0 : scenario==1 ? -EACCES : scenario==2 ? -EPROTO : -ECONNRESET));
        assert(s->commands[0x25]==1 && s->rap_changes==(scenario==1 ? 0u : 1u));
        for(unsigned i=0;i<sizeof(c->wire);i++)assert(!c->wire[i]);
        assert(smb_change_password(c,"User","Password","long-password-too-long")==-EINVAL);
        free(c);free(s);
    }
    puts("PASS actual RAP: complete parameter/descriptor/length bytes, old-password refusal, malformed response, lost reply without replay and secret wiping");return 0;
}
