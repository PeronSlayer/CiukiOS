#include "../../../apps/files/zip_command.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    const char *archive=NULL,*destination=NULL;
    char *direct[]={"files","--extract-zip","/test one.zip","/new folder",NULL};
    assert(files_zip_command(4,direct,&archive,&destination)==1);
    assert(archive==direct[2] && destination==direct[3]);
    char *desktop[]={"files","--channel-fd=3","--extract-zip","/a.zip","/new",NULL};
    assert(files_zip_command(5,desktop,&archive,&destination)==1);
    assert(archive==desktop[3] && destination==desktop[4]);
    assert(files_zip_command(4,desktop,&archive,&destination)==-1);
    desktop[1]="--channel-fd=invalid";
    assert(files_zip_command(5,desktop,&archive,&destination)==-1);
    desktop[1]="--channel-fd=3";desktop[2]="--areatest-undo";
    assert(files_zip_command(5,desktop,&archive,&destination)==0);
    direct[2]="";assert(files_zip_command(4,direct,&archive,&destination)==-1);
    puts("PASS fx-stfiles direct and desktop extraction arguments, spaces and refusals");
}
