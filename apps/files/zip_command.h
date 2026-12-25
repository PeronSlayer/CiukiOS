/* Headless Files command on direct and desktop launches. SPDX-License-Identifier: MIT */
#ifndef CIUKI_FILES_ZIP_COMMAND_H
#define CIUKI_FILES_ZIP_COMMAND_H
#include <string.h>
#include <stdlib.h>
/* 0: GUI invocation, 1: extraction (archive/destination returned), -1: usage. */
static inline int files_zip_command(int argc,char **argv,const char **archive,const char **destination)
{
    int at=1;
    if(argc>at && !strncmp(argv[at],"--channel-fd=",13))at++;
    if(argc<=at || strcmp(argv[at],"--extract-zip"))return 0;
    if(at==2) {
        char *end;long fd=strtol(argv[1]+13,&end,10);
        if(!argv[1][13] || *end || fd<3 || fd>=128)return -1;
    }
    if(argc!=at+3 || !argv[at+1][0] || !argv[at+2][0])return -1;
    *archive=argv[at+1];*destination=argv[at+2];return 1;
}
#endif
