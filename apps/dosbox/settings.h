/* Per-game launcher preferences under the existing system settings directory.
 * Exact catalog commands identify games; display titles and private paths never
 * become file names or evidence. SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_SETTINGS_H
#define CIUKI_DOSBOX_SETTINGS_H
#include <ciuki/abi.h>
#include "../desktop/catalog.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../sdk/private/machine_folders.h" /* fx-folderids */

#ifndef DOSBOX_SETTINGS_DIR
#define DOSBOX_SETTINGS_DIR "/system/settings"
#endif
/* fx-folderids: every DOS settings path is DOSBOX_SETTINGS_DIR/<leaf>, built
 * with snprintf and then spelled in this session's SETTINGS folder (folder
 * ID 50, sdk/private/machine_folders.h); a redirected host folder stays. */
static inline int dosbox_settings_spell(int n, char *out, size_t size)
{
    if (n < 0 || (size_t)n >= size) return n;
    const char *test=getenv("CIUKI_AREATEST_DOS_SETTINGS");
    static const char prefix[]=DOSBOX_SETTINGS_DIR "/";
    if(test && !strcmp(test,"/Documents/SelfTest/AreaTest/DOS") && !strncmp(out,prefix,sizeof(prefix)-1)) {
        char leaf[160];
        if(strlen(out+sizeof(prefix)-1)>=sizeof(leaf))return (int)size;
        strcpy(leaf,out+sizeof(prefix)-1);
        return snprintf(out,size,"%s/%s",test,leaf);
    }
    return ciuki_settings_respell(out, size) ? (int)size : n;
}
/* The folder itself (mkdir, opendir). */
static inline const char *dosbox_settings_dir(char *out, size_t size)
{
    const char *test=getenv("CIUKI_AREATEST_DOS_SETTINGS");
    if(test && !strcmp(test,"/Documents/SelfTest/AreaTest/DOS")) {
        if(strlen(test)>=size)return NULL;
        strcpy(out,test);return out;
    }
    return ciuki_settings_path(DOSBOX_SETTINGS_DIR,out,size);
}
static inline unsigned dosbox_game(const char *command)
{
    for (unsigned i=0;i<DESK_GAME_COUNT;i++)
        if (!strcmp(command,desk_games[i].command)) return i+1;
    return 0;
}
/* Retired ABI values and old configuration files never select another kernel. */
static inline unsigned dosbox_kernel_value(const char *value)
{ (void)value; return CIUKI_DOSVM_UNIFIED; }
static inline const char *dosbox_kernel_label(unsigned value)
{ (void)value; return "CiukiDOS unified";   /* l10n-ignore: stderr evidence */ }
static inline int dosbox_setting_path(unsigned game,char *out,size_t size)
{
    if (!game || game>DESK_GAME_COUNT) { errno=EINVAL; return -1; }
    int n=dosbox_settings_spell(snprintf(out,size,DOSBOX_SETTINGS_DIR "/dos-game-%u.cfg",game),out,size);
    if (n<0 || (size_t)n>=size) { errno=ENAMETOOLONG; return -1; }
    return 0;
}
static inline unsigned dosbox_memory_value(const char *value)
{ return value && !strcmp(value,"locked") ? CIUKI_DOSVM_MEMORY_LOCKED : CIUKI_DOSVM_MEMORY_PAGED; }
static inline const char *dosbox_memory_label(unsigned value)
{ return value==CIUKI_DOSVM_MEMORY_LOCKED ? "locked (compatibility)" : "paged (default)"; }   /* l10n-ignore: stderr evidence */
/* Exactly "DOS kernel=unified\n", optionally followed by "DOS memory=locked\n"
 * (f3-46, the Windows 98 PIF "XMS/EMS memory locked" role); any other
 * content is the default: the unified CiukiDOS kernel with the paged pool. */
static inline void dosbox_settings_load(unsigned game,unsigned *kernel,unsigned *memory)
{
    *kernel=CIUKI_DOSVM_UNIFIED; *memory=CIUKI_DOSVM_MEMORY_PAGED;
    char path[128],text[96];
    if (dosbox_setting_path(game,path,sizeof(path))) return;
    FILE *file=fopen(path,"rb"); if (!file) return;
    size_t n=fread(text,1,sizeof(text)-1,file);
    int error=ferror(file); fclose(file);
    if (error) return;
    text[n]=0;
    static const char unified[]="DOS kernel=unified\n";   /* l10n-ignore */
    static const char locked[]="DOS memory=locked\n";   /* l10n-ignore */
    /* Exact grammar, including EOF: malformed, embedded NUL, oversized or
     * retired kernel tokens fall back to the unified pageable profile. */
    size_t m=sizeof(unified)-1;
    if (n==m+sizeof(locked)-1 && !memcmp(text,unified,m) &&
        !memcmp(text+m,locked,sizeof(locked)-1)) *memory=CIUKI_DOSVM_MEMORY_LOCKED;
}
static inline unsigned dosbox_setting_load(unsigned game)
{ unsigned kernel,memory; dosbox_settings_load(game,&kernel,&memory); return kernel; }
static inline unsigned dosbox_memory_load(unsigned game)
{ unsigned kernel,memory; dosbox_settings_load(game,&kernel,&memory); return memory; }
#endif
