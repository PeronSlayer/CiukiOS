/* fx-props: standalone Properties uses the same profile identity as launch.
 * Preparing a sheet never creates a VM or executes a command.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_PROPERTIES_H
#define CIUKI_DOSBOX_PROPERTIES_H
#include "pif.h"
static inline int dosbox_properties_prepare(struct dosbox_profile *p,const char *path,const char *command)
{
    char key[97]; uint8_t *pif=NULL; int bytes=0;
    if (command) {
        char lines[DOSBOX_LINES_MAX][DOSBOX_COMMAND_MAX+4];
        if (dosbox_command_lines(command,lines)<=0) { errno=EINVAL; return -1; }
        dosbox_profile_default(p,command);
        unsigned game=dosbox_game(command);
        p->memory=game ? dosbox_memory_load(game) : 0;
        if (game && desk_games[game-1].fullscreen) p->screen=DOSBOX_SCREEN_FULL;
    } else {
        size_t n=path ? strlen(path) : 0;
        if (n>=4 && !strcasecmp(path+n-4,".pif")) {
            pif=malloc(DOSBOX_PIF_MAX); if (!pif) { errno=ENOMEM; return -1; }
            bytes=dosbox_pif_read(path,pif,DOSBOX_PIF_MAX);
            struct dosbox_pif_doc *doc=malloc(sizeof(*doc));
            if (!doc) { free(pif); errno=ENOMEM; return -1; }
            int invalid=bytes<0 || dosbox_pif_parse(pif,(size_t)bytes,doc); free(doc);
            if (invalid) { free(pif); return -1; }
            char program[64],directory[65];
            dosbox_pif_text(pif+36,63,program,sizeof(program));
            dosbox_pif_text(pif+101,64,directory,sizeof(directory));
            if (!program[0]) { free(pif); errno=EINVAL; return -1; }
            if (program[0]=='\\') {
                char drive=directory[0] && directory[1]==':' ? directory[0] :
                    !strncmp(path,"/mnt/",5) && path[5]>='a' && path[5]<='z' && path[6]=='/' ? (char)(path[5]-'a'+'A') : 'C';
                char absolute[97]; int length=snprintf(absolute,sizeof(absolute),"%c:%s",drive,program);
                if (length<0 || (size_t)length>=sizeof(absolute) || dosbox_path_key(absolute,(size_t)length,key)) { free(pif); return -1; }
            } else if (program[1]==':' || program[0]=='/') {
                if (dosbox_path_key(program,strlen(program),key)) { free(pif); return -1; }
            } else {
                if (dosbox_native_key(path,key)) { free(pif); return -1; }
                char *slash=strrchr(key,'\\'); if (slash) slash[1]=0;
                if (directory[0]) {
                    size_t d=strlen(directory);
                    if (d+2>=sizeof(key)) { free(pif); errno=ENAMETOOLONG; return -1; }
                    memcpy(key,directory,d); if (key[d-1]!='\\') key[d++]='\\'; key[d]=0;
                }
                size_t used=strlen(key);
                if (strlen(program)>=sizeof(key)-used) { free(pif); errno=ENAMETOOLONG; return -1; }
                strcpy(key+used,program);
                char normalized[97];
                if (dosbox_path_key(key,strlen(key),normalized)) { free(pif); return -1; }
                strcpy(key,normalized);
            }
        } else if (!path || dosbox_native_key(path,key) || dosbox_dos_program(path)!=1) return -1;
        if (dosbox_profile_default_key(p,key)) { free(pif); return -1; }
    }
    int loaded=dosbox_profile_load(p);
    if (!loaded) {
        if (pif) { if (dosbox_pif_import(pif,(size_t)bytes,p)) { free(pif); return -1; } }
        else { char adopted[32]; (void)dosbox_pif_adopt(p,adopted,sizeof(adopted)); }
    }
    free(pif);
    return loaded<0 ? 1 : 0; /* corrupt saved profile: the caller can show defaults and a notice */
}
#endif
