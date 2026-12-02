/* WordPad's actual launch arguments, shared with the host witness.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_WORDPAD_ARGUMENTS_H
#define CIUKI_WORDPAD_ARGUMENTS_H
#include <stdlib.h>
#include <string.h>
#include "../libprint/areatest_root.h"
static inline int wp_arguments(int argc,char **argv,int *channel,const char **path)
{
    *channel=3;*path=NULL;
    for (int i=1;i<argc;i++) {
        if (!strncmp(argv[i],"--channel-fd=",13)) {
            char *end;long n=strtol(argv[i]+13,&end,10);
            if (!argv[i][13] || *end || n<3 || n>=128) return -1;
            *channel=(int)n;
        } else if (!strncmp(argv[i],"--areatest-print=",17)) {
            if (!cp_areatest_root_valid(argv[i]+17) || setenv("CIUKI_AREATEST_PRINT_ROOT",argv[i]+17,1)) return -1;
        } else if (argv[i][0]=='-' || *path) return -1;
        else *path=argv[i];
    }
    return 0;
}
#endif
