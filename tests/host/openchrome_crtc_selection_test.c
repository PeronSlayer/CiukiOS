/* Actual common function from via_kms.c; no modesetting provider is faked.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#include "via_driver.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    ScrnInfoRec scrn={0};DevUnion privates[8]={{0}};
    xf86CrtcConfigRec config={0};xf86CrtcRec first={0},second={0};
    xf86CrtcPtr crtcs[]={&first,&second};
    xf86CrtcConfigPrivateIndex=0;privates[0].ptr=&config;scrn.privates=privates;
    config.crtc=crtcs;config.num_crtc=2;
    first.enabled=second.enabled=TRUE;first.rotation=second.rotation=RR_Rotate_0;
    first.mode.HDisplay=second.mode.HDisplay=640;first.mode.VDisplay=second.mode.VDisplay=480;second.x=640;
    assert(!KMSCrtcInit(&scrn,NULL));
    assert(window_belongs_to_crtc(&scrn,0,0,100,100)==&first);
    assert(window_belongs_to_crtc(&scrn,600,0,100,100)==&second);
    assert(window_belongs_to_crtc(&scrn,580,0,100,100)==&first);
    assert(window_belongs_to_crtc(&scrn,590,0,100,100)==&first); /* equal area: first */
    assert(!window_belongs_to_crtc(&scrn,0,481,1280,100));
    first.enabled=FALSE;assert(!window_belongs_to_crtc(&scrn,0,0,100,100));
    first.enabled=TRUE;second.enabled=FALSE;
    assert(window_belongs_to_crtc(&scrn,600,0,100,100)==&first);
    puts("OpenChrome common CRTC selection: largest overlap, ties, disabled/disjoint outputs and absent KMS PASS");
}
