/* FAT metadata fixture: deliberately non-~1 aliases prove the launcher
 * consumes the filesystem's answer rather than making up an alias. */
#include <ciuki/abi.h>
#include <errno.h>
#include <string.h>
#include <ctype.h>
int ciuki_file_info_get(const char *name,struct ciuki_file_info *out)
{
#ifdef DOS_ALIAS_BEFORE_LOOKUP
    DOS_ALIAS_BEFORE_LOOKUP(name);
#endif
    memset(out,0,sizeof(*out));
    if(strstr(name,"missing")){errno=ENOENT;return -1;}
    if(strstr(name,"denied")){errno=EACCES;return -1;}
    if(strstr(name,"not-directory")){out->attributes=0;return 0;}
    out->mask=CIUKI_FILE_INFO_SHORT_NAME;
    const char *base=strrchr(name,'/');base=base ? base+1 : name;
    if(!strchr(base,'.') || !*base)out->attributes=CIUKI_ATTR_DIRECTORY;
    const char *alias=!strcmp(base,"Program Files") ? "PROGRA~7" : !strcmp(base,"Working Directory") ? "WORKIN~3" :
        !strcmp(base,"long application.exe") ? "LONGAP~9.EXE" : !strcmp(base,"LongFolder") ? "LONGFO~4" :
        /* fx-doslongpath: the owner's Documents folder (Duke Nukem 3D, 2026-11-28) */
        !strcmp(base,"CiukiUser") ? "CIUKIU~1" : !strcmp(base,"Documents") ? "DOCUME~1" :
        !strcmp(base,"RetroRobaCiuki") || !strcmp(base,"RetroRoba Ciuki") ? "RETROR~1" :
        !strcmp(base,"a b") ? "AB~1" : base;   /* fx-doslongpath round 2: an alias longer than its name */
    if(strlen(alias)>=sizeof(out->short_name)){errno=EOPNOTSUPP;return -1;}
    for(unsigned i=0;i<=strlen(alias);i++)out->short_name[i]=(char)toupper((unsigned char)alias[i]);
    return 0;
}

int desk_w32_dos_media(void) { return 3; } /* D: is the first mounted removable volume */
