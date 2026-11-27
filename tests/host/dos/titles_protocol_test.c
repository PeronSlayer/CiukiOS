/* Exercise the production TITLE_LIST serializer, with linker collection of
 * the unused storage entrypoints. No replacement formatting implementation. */
#include "../../../src/kernel/vm/dosvm_titles.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void)
{
    struct dos_title titles[9]={0};char text[4096];uint32_t bytes,count;
    for(unsigned i=0;i<9;i++){
        snprintf(titles[i].name,sizeof(titles[i].name),"GAME%u",i);
        titles[i].kib=i+1;snprintf(titles[i].location,sizeof(titles[i].location),"C:\\GAME\\GAME%u",i);
    }
    assert(!titles_text(titles,9,text,sizeof(text),&bytes,&count,false) && count==9);
    text[bytes]=0;
    assert(!strcmp(text,"GAME0\t1\nGAME1\t2\nGAME2\t3\nGAME3\t4\nGAME4\t5\nGAME5\t6\nGAME6\t7\nGAME7\t8\nGAME8\t9\n"));
    assert(!titles_text(titles,8,text,sizeof(text),&bytes,&count,true) && count==8);
    text[bytes]=0;assert(strstr(text,"GAME7\t8\tC:\\GAME\\GAME7\n") && !strstr(text,"GAME8"));
    assert(titles_text(titles,9,text,16,&bytes,&count,false)==-FS_ENOSPC);
    puts("PASS TITLE_LIST serializers: complete nine-entry v1 NAME/KiB rows; v2 actual roots; capacity refusal");
    fflush(stdout);
    return 0;
}
