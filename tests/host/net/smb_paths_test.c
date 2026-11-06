/* Narrow before/after UNC regression; no transport or heap allocation.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/files/model.h"
#include <stdio.h>
#include <string.h>
int main(void)
{
    char p[FM_PATH];
    if(fm_posix_path(p,"\\\\server\\share\\folder")||strcmp(p,"//server/share/folder")) { puts("UNC input missing");return 17; }
    if(fm_display_path(p,p)||strcmp(p,"\\\\server\\share\\folder"))return 18;
    if(fm_parent(p,"//server/share")||strcmp(p,"//server/share"))return 19;
    puts("PASS UNC presentation and share-root parent");return 0;
}
