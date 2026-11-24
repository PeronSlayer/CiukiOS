/* Feed real record spellings to the production slice evaluator.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/areatest/model.h"
#include <stdio.h>
#include <string.h>
static struct at_manifest manifest;
static struct at_slice slice;
int main(int argc,char **argv)
{
    if(argc!=3)return 2;
    FILE *file=fopen(argv[1],"rb");if(!file)return 2;
    static char text[1<<20];size_t size=fread(text,1,sizeof(text)-1,file);fclose(file);
    char error[160];if(at_manifest_parse(&manifest,text,size,error,sizeof(error))) {puts(error);return 2;}
    int index=at_manifest_check_index(&manifest,argv[2]);if(index<0)return 2;
    manifest.checks[index].status=AT_PASS;
    at_slice_begin(&slice,"0badc0de");
    while(fgets(text,sizeof(text),stdin))at_slice_line(&slice,&manifest,text,strlen(text));
    at_slice_apply(&slice,&manifest);
    printf("%s %s\n",at_status_name(manifest.checks[index].status),manifest.checks[index].reason);
}
