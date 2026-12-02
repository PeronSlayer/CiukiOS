/* SPDX-License-Identifier: MIT */
/* The actual display3d CLI function with a memory settings/service boundary. */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/abi.h>
#include <ciuki/system_settings.h>
static char current[128],written[128];
static unsigned writes;
static bool refused;
static FILE *settings_open(const char *path,const char *mode)
{ assert(!strcmp(path,"/settings") && !strcmp(mode,"r"));return fmemopen(current,strlen(current),"r"); }
static const char *ciuki_settings_path(const char *path,char *out,size_t cap)
{ (void)path;(void)out;(void)cap;return "/settings"; }
static int ciuki_system_setting_set(unsigned key,const char *text,size_t bytes)
{
    assert(key==CIUKI_SYSTEM_SETTING_DISPLAY3D && bytes<sizeof(written));
    if (refused) {errno=EPERM;return -1;}
    memcpy(written,text,bytes);written[bytes]=0;writes++;return 0;
}
#define fopen settings_open
#include "update_display3d.inc"
#undef fopen
int main(void)
{
    strcpy(current,"agp=1\npresent_overlap=1\nshadow=0\ncapture=7\n");
    char *args[]={"capture=2"};
    assert(!display3d(1,args) && writes==1);
    assert(!strcmp(written,"agp=1\npresent_overlap=1\nshadow=0\ncapture=2\n"));
    assert(!display3d(0,NULL) && strstr(written,"capture=7\n"));
    char *cancel[]={"capture=0"};assert(!display3d(1,cancel) && !strstr(written,"capture="));
    char *limit[]={"capture=120"};assert(!display3d(1,limit) && strstr(written,"capture=120\n"));
    unsigned before=writes;
    char *bad[]={"capture=121","capture=-1","capture=","capture=1x"};
    for (unsigned i=0;i<4;i++) assert(display3d(1,&bad[i])==2 && writes==before);
    refused=true;assert(display3d(1,args)==1 && writes==before);
    puts("display3d CLI capture: limits, cancel, preserved switches, partial update and service refusal PASS");
}
