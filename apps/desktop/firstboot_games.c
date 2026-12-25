/* SPDX-License-Identifier: MIT -- same catalogue keys as Setup configuration. */
#include "firstboot_games.h"
#include "l10n.h"   /* fx-l10n */
#include "catalog.h"
#include "../../sdk/sysroot-overlay/include/ciuki/registry.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
int fb_register_games(const char *directory,int (*query)(void *,unsigned,int,uint32_t *),void *ctx,char *text,size_t cap)
{return desk_register_games(directory,query,ctx,NULL,text,cap);}
int desk_register_games(const char *directory,int (*query)(void *,unsigned,int,uint32_t *),void *ctx,unsigned *removed,char *text,size_t cap)
{
    static const char *const ids[]={"wolf3d-shareware","doom-shareware","quake-shareware","war2-demo","duke3d-shareware"};
    struct reg_root *root=NULL;unsigned registered=0;int error=0;
    int states[DESK_GAME_COUNT];
    /* Query before writing: an initial desktop scan owns the same kernel
     * reader. Yield on contention; fb_tick bounds the retry by its deadline. */
    for(unsigned i=0;i<DESK_GAME_COUNT;i++){
        uint32_t bytes=0;int present=query(ctx,i+1,0,&bytes);
        if(present<0){
            if(present==-EBUSY){snprintf(text,cap,_("Waiting for the bundled games catalogue..."));return FB_GAMES_BUSY;}
            snprintf(text,cap,_("Bundled game %u query failed (error %d)."),i+1,-present);
            return present;
        }
        states[i]=present;
    }
    if(removed)for(unsigned i=0;i<DESK_GAME_COUNT;i++){
        if(states[i]==1)*removed&=~(1u<<i);else *removed|=1u<<i;
    }
    for(unsigned i=0;i<DESK_GAME_COUNT;i++){
        int present=states[i];
        if(present!=1)continue; /* absent and pending removal stay absent */
        if(!root){root=reg_open_root_at("Programs",directory);if(!root){error=-(errno?errno:EIO);
            snprintf(text,cap,_("Cannot open the games registry (error %d)."),-error);break;}}
        char key[96],command[128],name[96],image[64];int32_t installed=0;
        snprintf(key,sizeof(key),"Programs\\BundledGames\\%s",ids[i]);
        size_t nc=sizeof(command),nn=sizeof(name),ni=sizeof(image);
        /* fx-animfluid round 5: the four reads from one snapshot (reg_hold;
         * unheld, each refreshed the whole root file). A refused hold reads
         * unheld, as before. Writes stay outside the hold. */
        int held=!reg_hold(root);
        int same=!reg_get_int32(root,key,"Installed",&installed) && installed==1 &&
           !reg_get_string(root,key,"Name",name,&nn) && !strcmp(name,desk_games[i].label) &&
           !reg_get_string(root,key,"Command",command,&nc) && !strcmp(command,desk_games[i].command) &&
           !reg_get_string(root,key,"Image",image,&ni) && !strcmp(image,"C:\\Games\\CIUKIGAM.IMG");
        if(held)reg_release(root);
        if(same){registered++;continue;}
        if(reg_create_key(root,key) || reg_set_string(root,key,"Name",desk_games[i].label) ||
           reg_set_string(root,key,"Command",desk_games[i].command) ||
           reg_set_string(root,key,"Image","C:\\Games\\CIUKIGAM.IMG") || reg_set_int32(root,key,"Installed",1)){error=-(errno?errno:EIO);
            snprintf(text,cap,_("Cannot register bundled game %u (error %d)."),i+1,-error);break;}
        registered++;
    }
    if(root)reg_close_root(root);
    if(error)return error;
    if(registered)snprintf(text,cap,_("%u bundled games registered in Programs > Games and Add/Remove Programs."),registered);
    else snprintf(text,cap,_("No bundled games are installed; game registration was skipped."));
    return registered?0:1;
}
