/* Synthetic native sidecar fixtures shared by the shell, Files and Tasks
 * host tests. No application or third-party artwork. SPDX-License-Identifier: MIT */
#ifndef TEST_PROGRAM_ICON_FIXTURE_H
#define TEST_PROGRAM_ICON_FIXTURE_H
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>

#define PROGRAM_ICON_COLOR 0xff2878e6u
static void program_icon_put32(uint8_t *p,uint32_t v)
{ for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(i*8)); }
static void program_icon_file(const char *root,const char *name,const void *data,size_t size)
{
    char path[1024]; snprintf(path,sizeof(path),"%s/%s",root,name);
    FILE *f=fopen(path,"wb"); assert(f);
    assert(fwrite(data,1,size,f)==size && !fclose(f));
}
static void program_icon_fixture(const char *root)
{
    char path[1024];
    snprintf(path,sizeof(path),"%s/Programs",root); assert(!mkdir(path,0700));
    snprintf(path,sizeof(path),"%s/Programs/Suite",root); assert(!mkdir(path,0700));
    const char *names[]={"custom","missing","bad","huge","calc","Suite/custom","Suite/app.elf"};
    for (unsigned i=0;i<sizeof(names)/sizeof(*names);i++) {
        snprintf(path,sizeof(path),"Programs/%s",names[i]);
        program_icon_file(root,path,"\177ELF",4);
    }
    uint8_t ico[22+40+16*16*4+16*4]={0};
    ico[2]=1; ico[4]=1; ico[6]=ico[7]=16; ico[10]=1; ico[12]=32;
    program_icon_put32(ico+14,sizeof(ico)-22); program_icon_put32(ico+18,22);
    program_icon_put32(ico+22,40); program_icon_put32(ico+26,16); program_icon_put32(ico+30,32);
    ico[34]=1; ico[36]=32;
    for (unsigned i=0;i<256;i++) program_icon_put32(ico+62+4*i,PROGRAM_ICON_COLOR);
    const char *icons[]={"custom","calc","Suite/custom","Suite/app.elf"};
    for (unsigned i=0;i<sizeof(icons)/sizeof(*icons);i++) {
        snprintf(path,sizeof(path),"Programs/%s.ico",icons[i]);
        program_icon_file(root,path,ico,sizeof(ico));
    }
    program_icon_file(root,"Programs/bad.ico","broken",6);
    snprintf(path,sizeof(path),"%s/Programs/huge.ico",root);
    FILE *f=fopen(path,"wb"); assert(f);
    assert(!fseek(f,4<<20,SEEK_SET) && fputc(0,f)==0 && !fclose(f));
}
#endif
