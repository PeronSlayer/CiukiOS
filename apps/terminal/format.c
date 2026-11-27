/* SPDX-License-Identifier: MIT
 * G27B: generation-checked G29 format service; no write before explicit YES.
 * fx-usbstick round 4: /FS:EXFAT (Windows FORMAT's /FS:filesystem names,
 * case-insensitive), offered by the kernel for USB media.
 * fx-usbstick round 5: the 104-byte record: /V:label travels in long_label
 * (CIUKI_FORMAT_LONG_LABEL; an exFAT label of 11 characters of any script,
 * the kernel applies the FAT or exFAT rule) and the capacity is total_sectors
 * (over 2 TiB). */
#include "terminal.h"
#include "l10n.h"
#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
int term_format_command(struct terminal *t,int n,char **a)
{
    if (n<2) {
        term_write(t,_("FORMAT drive: [/Q] [/FS:FAT12|FAT16|FAT32|EXFAT] [/V:label] YES\nOmit /Q for a full surface check. ALL data will be erased.\n")); return 0;
    }
    if (strlen(a[1])!=2 || a[1][1]!=':' || !isalpha((unsigned char)a[1][0])) return -EINVAL;
    unsigned drive=(unsigned)(toupper((unsigned char)a[1][0])-'A');
    unsigned flags=0,family=0; const char *label=NULL; int confirmed=0;
    for (int i=2;i<n;i++) {
        if (!strcasecmp(a[i],"/Q")) flags=CIUKI_FORMAT_QUICK;
        else if (!strcasecmp(a[i],"/FS:EXFAT")) family=CIUKI_FORMAT_FS_EXFAT;
        else if (!strncasecmp(a[i],"/FS:FAT",7)) {
            char *end; unsigned long value=strtoul(a[i]+7,&end,10);
            if (!a[i][7] || *end || (value!=12 && value!=16 && value!=32)) return -EINVAL;
            family=(unsigned)value;
        } else if (!strncasecmp(a[i],"/V:",3)) label=a[i]+3;
        else if (!strcmp(a[i],"YES")) confirmed=1;
        else return -EINVAL;
    }
    if (drive>=26 || drive==2 || (label && strlen(label)>=sizeof(((struct ciuki_media_format *)0)->long_label))) return -EINVAL;
    struct ciuki_media_format f={.version=CIUKI_MEDIA_VERSION,.size=sizeof(f),.drive=drive};
    int e=t->host.format ? t->host.format(t->host.ctx,0,&f) : -ENOSYS;
    if (e) return e;
    if (f.version!=CIUKI_MEDIA_VERSION || f.size!=sizeof(f) || f.drive!=drive || !f.total_sectors) return -EIO;
    if (family) f.filesystem=family;
    unsigned bit=f.filesystem==12 ? CIUKI_FORMAT_FAT12 : f.filesystem==16 ? CIUKI_FORMAT_FAT16 : f.filesystem==32 ? CIUKI_FORMAT_FAT32 :
        f.filesystem==CIUKI_FORMAT_FS_EXFAT ? CIUKI_FORMAT_EXFAT : 0;
    if (!bit || !(f.supported_filesystems & bit)) return -EINVAL;
    if (f.filesystem==CIUKI_FORMAT_FS_EXFAT)
        term_printf(t,_("Drive %c:  %llu bytes  exFAT\nWARNING: Formatting erases ALL data on this drive.\n"),'A'+drive,(unsigned long long)f.total_sectors*512);
    else term_printf(t,_("Drive %c:  %llu bytes  FAT%u\nWARNING: Formatting erases ALL data on this drive.\n"),'A'+drive,(unsigned long long)f.total_sectors*512,f.filesystem);
    if (!confirmed || t->capture) { term_write(t,_("No changes written. Repeat at the prompt with YES to confirm.\n")); return -ECANCELED; }
    if (t->interrupted || t->quit) return -ECANCELED;
    f.flags=flags ? flags : drive<2 ? CIUKI_FORMAT_LOW_LEVEL : 0;
    /* Without /V: the volume's own label, whole, as GET returned it. */
    if (label) { memset(f.long_label,0,sizeof(f.long_label)); memcpy(f.long_label,label,strlen(label)+1); }
    f.flags|=CIUKI_FORMAT_LONG_LABEL;
    e=t->host.format(t->host.ctx,1,&f);
    if (!e && f.cluster_bytes) term_printf(t,_("Format complete. %llu bytes, %u bytes per allocation unit. Label: %s\n"),(unsigned long long)f.total_sectors*512,f.cluster_bytes,f.long_label);
    else if (!e) term_printf(t,_("Format complete. %llu bytes. Label: %s\n"),(unsigned long long)f.total_sectors*512,f.long_label);
    return e;
}
