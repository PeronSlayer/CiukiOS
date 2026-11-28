/* SPDX-License-Identifier: MIT
 * The Run dialog and ciuki-run share Windows-style word parsing. Backslashes
 * are literal except before double quotes; unmatched quotes are refused.
 * See docs/design/ssh-admin.md (fx-sshrun). Modifies text in place. */
#ifndef CIUKI_LAUNCH_ARGUMENTS_H
#define CIUKI_LAUNCH_ARGUMENTS_H
#include <errno.h>
static inline int fm_command_arguments(char *text,char **argv,unsigned cap)
{
    char *read=text,*write=text;unsigned count=0;
    while(*read){
        while(*read==' ' || *read=='\t')read++;
        if(!*read)break;
        if(count==cap)return -E2BIG;
        argv[count++]=write;int quoted=0;
        while(*read && (quoted || (*read!=' ' && *read!='\t'))){
            unsigned slashes=0;while(*read=='\\'){slashes++;read++;}
            if(*read=='"'){
                for(unsigned j=0;j<slashes/2;j++)*write++='\\';
                if(slashes%2)*write++='"';else quoted=!quoted;
                read++;
            }else{
                while(slashes--)*write++='\\';
                if(*read && (quoted || (*read!=' ' && *read!='\t'))) *write++=*read++;
            }
        }
        if(quoted)return -EINVAL;
        while(*read==' ' || *read=='\t')read++;
        *write++=0;
    }
    return (int)count;
}

#endif
