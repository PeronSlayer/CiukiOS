/* SPDX-License-Identifier: MIT -- included by transfer.c. */
#include "disk_tools.h"
static int defrag_settings_path(char *out)
{
    /* fx-layout L5: roaming application data by folder ID (profile.h). */
    if(profile_root_path()) return profile_appdata(out,FM_PATH,"CiukiOS/Files/defrag.dat",1) ? 0 : -ENAMETOOLONG;
    int n=snprintf(out,FM_PATH,"/system/settings/defrag.dat");
    return n<0 || n>=FM_PATH ? -ENAMETOOLONG : 0;
}
int fm_defrag_settings_load(const struct fm_vfs *fs,unsigned *flags)
{
    char path[FM_PATH]; unsigned char record[13]; unsigned used=0;
    int e=defrag_settings_path(path); if (e) return e;
    int fd=fs->open(fs->ctx,path,0); if (fd<0) return fd;
    while (used<sizeof(record)) {
        int n=fs->read(fs->ctx,fd,record+used,sizeof(record)-used);
        if (n==-EINTR) continue;
        if (n<0) { e=n; break; } if (!n) break;
        if ((unsigned)n>sizeof(record)-used) { e=-EIO; break; }
        used+=(unsigned)n;
    }
    int closed=fs->close(fs->ctx,fd); if (!e) e=closed;
    if (!e && (used!=12 || memcmp(record,"CIUKDF1",8) || (record[8]&~3u) ||
        record[9]!=(unsigned char)(record[8]^255u) || record[10] || record[11])) e=-EINVAL;
    if (!e) *flags=record[8];
    return e;
}
int fm_defrag_settings_save(const struct fm_vfs *fs,unsigned flags)
{
    if (flags&~3u) return -EINVAL;
    char path[FM_PATH],parent[FM_PATH],stage[FM_PATH+24];
    int e=defrag_settings_path(path); if (e) return e;
    strcpy(parent,path);
    for (char *p=parent+1;*p;p++) if (*p=='/') {
        *p=0; e=fs->mkdir(fs->ctx,parent); *p='/'; if (e && e!=-EEXIST) return e;
    }
    unsigned char record[12]="CIUKDF1"; record[8]=(unsigned char)flags; record[9]=(unsigned char)(flags^255u);
    e=-EEXIST;
    for (unsigned i=0;i<1000 && e==-EEXIST;i++) {
        snprintf(stage,sizeof(stage),"%s.%u.new",path,i);
        e=fm_write_new(fs,stage,record,sizeof(record));
    }
    if (!e) { e=fs->rename(fs->ctx,stage,path); if (e) (void)fs->unlink(fs->ctx,stage); }
    return e;
}
int fm_disk_tool_parse(const char *arg,int *tool,int *drive)
{
    static const char prefix[]="--disk-tool=";
    if (strncmp(arg,prefix,sizeof(prefix)-1)) return -EINVAL;
    const char *value=arg+sizeof(prefix)-1;
    for (unsigned i=0;i<FM_DISK_TOOL_COUNT;i++) {
        size_t n=strlen(fm_disk_tools[i].name);
        if (strncmp(value,fm_disk_tools[i].name,n)) continue;
        int d=-1;
        if (value[n]) {
            if (value[n]!=':' || value[n+1]<'C' || value[n+1]>'Z' || value[n+2]) return -EINVAL;
            d=value[n+1]-'A';
        }
        *tool=(int)i+1; *drive=d; return 0;
    }
    return -EINVAL;
}
int fm_format_parse(const char *arg,int *drive,unsigned *options)
{
    static const char prefix[]="--format=";
    if (strncmp(arg,prefix,sizeof(prefix)-1)) return -EINVAL;
    const char *value=arg+sizeof(prefix)-1;
    char letter=(char)(value[0]&~0x20);
    if (letter<'A' || letter>'Z' || value[1]!=':') return -EINVAL;
    unsigned chosen=0;
    for (const char *p=value+2;*p;) {
        if (*p!=',') return -EINVAL;
        p++;
        if (!strncmp(p,"full",4) && (!p[4] || p[4]==',') && !(chosen&FM_FORMAT_FULL)) { chosen|=FM_FORMAT_FULL; p+=4; }
        else if (!strncmp(p,"sysonly",7) && (!p[7] || p[7]==',') && !(chosen&FM_FORMAT_SYSONLY)) { chosen|=FM_FORMAT_SYSONLY; p+=7; }
        else return -EINVAL;
    }
    *drive=letter-'A'; *options=chosen; return 0;
}
