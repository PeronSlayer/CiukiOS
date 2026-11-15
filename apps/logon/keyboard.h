/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_LOGON_KEYBOARD_H
#define CIUKI_LOGON_KEYBOARD_H
#include "../libdeskui/keymap.h"
#include <stdlib.h>
#include <string.h>
/* Streaming subset of desktop.cfg: an explicit default wins regardless of
 * record order. Old files containing only keyboard= retain their selection. */
struct logon_keyboard { int active, preferred; };
static inline void logon_keyboard_line(struct logon_keyboard *k,const char *line)
{
    while(*line==' ' || *line=='\t')line++;
    const char *eq=strchr(line,'=');if(!eq)return;
    size_t n=(size_t)(eq-line);
    while(n && (line[n-1]==' ' || line[n-1]=='\t'))n--;
    const char *value=eq+1;while(*value==' ' || *value=='\t')value++;
    if(n==16 && !memcmp(line,"keyboard_default",16)) {
        char *end;long id=strtol(value,&end,10);
        int parsed=end!=value;
        while(*end==' ' || *end=='\t' || *end=='\r' || *end=='\n')end++;
        if(parsed && !*end && id>=0 && id<DU_LAYOUT_COUNT)k->preferred=(int)id;
    } else if(n==8 && !memcmp(line,"keyboard",8)) {
        char code[32];size_t bytes=strcspn(value,"\r\n");
        while(bytes && (value[bytes-1]==' ' || value[bytes-1]=='\t'))bytes--;
        if(bytes>=sizeof(code))return;
        memcpy(code,value,bytes);code[bytes]=0;
        int id=du_layout_find(code);if(id>=0)k->active=id;
    }
}
static inline int logon_keyboard_layout(const struct logon_keyboard *k)
{ return k->preferred>=0 ? k->preferred : k->active; }
#endif
