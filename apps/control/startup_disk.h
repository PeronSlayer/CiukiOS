/* Runtime rescue disk formatter. Reuses the qualified unified CiukiDOS kernel
 * and the pinned FreeDOS FAT12 bootstrap, never the retired floppy profile.
 * Private to the applet; no syscall or SDK ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_STARTUP_DISK_H
#define CIUKI_STARTUP_DISK_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "../../sdk/libciuki/intl_runtime.h" /* fx-l10n: Italian startup disk */
static inline void cp_sd16(uint8_t *p,unsigned n) { p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8); }
static inline void cp_sd32(uint8_t *p,uint32_t n) { cp_sd16(p,n);cp_sd16(p+2,n>>16); }
static inline void cp_sd_fat(uint8_t *fat,unsigned cluster,unsigned next)
{
    unsigned at=cluster+cluster/2;
    if(cluster&1) { fat[at]=(uint8_t)((fat[at]&15)|(next<<4));fat[at+1]=(uint8_t)(next>>4); }
    else { fat[at]=(uint8_t)next;fat[at+1]=(uint8_t)((fat[at+1]&240)|(next>>8)); }
}
static inline int cp_sd_read(const char *root,const char *name,uint8_t **data,size_t *size,size_t limit)
{
    char path[512];int n=snprintf(path,sizeof(path),"%s/%s",root,name);
    if(n<0 || (size_t)n>=sizeof(path))return -ENAMETOOLONG;
    FILE *f=fopen(path,"rb");if(!f)return -errno;
    int error=0;
    if(fseek(f,0,SEEK_END))error=EIO;
    long length=error ? -1 : ftell(f);
    if(length<=0 || (unsigned long)length>limit)error=EINVAL;
    uint8_t *bytes=error ? NULL : malloc((size_t)length);
    if(!error && !bytes)error=ENOMEM;
    if(!error && (fseek(f,0,SEEK_SET) || fread(bytes,1,(size_t)length,f)!=(size_t)length))error=EIO;
    if(fclose(f) && !error)error=EIO;
    if(error) { free(bytes);return -error; }
    *data=bytes;*size=(size_t)length;return 0;
}
static inline int cp_startup_disk(const char *root,unsigned sectors,uint8_t **out)
{
    *out=NULL;
    unsigned spc=1,fats=9,entries=224,spt=18,media=0xf0;
    switch(sectors) {
    case 720:spc=2;fats=2;entries=112;spt=9;media=0xfd;break;
    case 1440:spc=2;fats=3;entries=112;spt=9;media=0xf9;break;
    case 2400:fats=7;spt=15;media=0xf9;break;
    case 2880:break;
    case 5760:spc=2;entries=240;spt=36;break;
    default:return -EINVAL;
    }
    unsigned root_lba=1+2*fats,data_lba=root_lba+(entries*32+511)/512;
    unsigned clusters=(sectors-data_lba)/spc;
    if(clusters>=4085 || (clusters+2)*3/2>fats*512)return -EINVAL;
    uint8_t *boot=NULL,*kernel=NULL,*shell=NULL,*license=NULL,*cd=NULL,*redirector=NULL,*cd_license=NULL;
    size_t boot_n=0,kernel_n=0,shell_n=0,license_n=0,cd_n=0,redirector_n=0,cd_license_n=0;
    int e=cp_sd_read(root,"BOOT12.BIN",&boot,&boot_n,512);
    if(!e && (boot_n!=512 || boot[510]!=0x55 || boot[511]!=0xaa))e=-EINVAL;
    if(!e)e=cp_sd_read(root,"KERNEL.SYS",&kernel,&kernel_n,256*1024);
    int italian=ciuki_intl_language()==CIUKI_LANG_IT;
    if(!e && italian && cp_sd_read(root,"IT/COMMAND.COM",&shell,&shell_n,512*1024))italian=0;   /* fx-l10n: English if absent */
    if(!e && !italian)e=cp_sd_read(root,"COMMAND.COM",&shell,&shell_n,512*1024);
    if(!e)e=cp_sd_read(root,"COPYING.TXT",&license,&license_n,128*1024);
    if(!e)e=cp_sd_read(root,"XCDROM.SYS",&cd,&cd_n,64*1024);
    if(!e)e=cp_sd_read(root,"SHSUCDX.COM",&redirector,&redirector_n,64*1024);
    if(!e)e=cp_sd_read(root,"CDNOTICE.TXT",&cd_license,&cd_license_n,64*1024);
    static const char *const tool_names[]={"FDISK.EXE","FDISK.INI","FDISKPT.INI","FORMAT.EXE","CHKDSK.EXE","SYS.COM","TOOLS.TXT","DOSFSCK.EXE"};
    uint8_t *tools[8]={0};size_t tool_sizes[8]={0};
    for(unsigned i=0;!e && i<8;i++)e=cp_sd_read(root,tool_names[i],&tools[i],&tool_sizes[i],512*1024);
    uint8_t *image=e ? NULL : calloc(sectors,512);
    if(!e && !image)e=-ENOMEM;
    if(!e) {
        memcpy(image,boot,512);memcpy(image+3,"CIUKIOS ",8);
        cp_sd16(image+11,512);image[13]=(uint8_t)spc;cp_sd16(image+14,1);image[16]=2;
        cp_sd16(image+17,entries);cp_sd16(image+19,sectors);image[21]=(uint8_t)media;
        cp_sd16(image+22,fats);cp_sd16(image+24,spt);cp_sd16(image+26,2);
        cp_sd32(image+28,0);cp_sd32(image+32,0);image[36]=0;image[38]=0x29;
        cp_sd32(image+39,0x43525343);memcpy(image+43,"CIUKIRESCUE",11);memcpy(image+54,"FAT12   ",8);
        uint8_t *fat=image+512,*directory=image+root_lba*512;
        fat[0]=(uint8_t)media;fat[1]=fat[2]=255;
        memcpy(directory,"CIUKIRESCUE",11);directory[11]=8;
        /* No VMM-only drivers, UMB assumptions or C: shell paths on physical
         * startup media. DOS remains low and uses BIOS disks until binding. */
        static const char config[]="MENUCOLOR=7,0\r\nMENU CiukiOS Startup Disk\r\nMENU 1 - Start with IDE CD-ROM support\r\nMENU 2 - Start without CD-ROM support\r\nMENU 3 - View recovery help\r\nMENUDEFAULT=1,10\r\nDOS=LOW\r\nFILES=30\r\nBUFFERS=10\r\nLASTDRIVE=Z\r\n1?DEVICE=A:\\XCDROM.SYS /D:CIUKICD\r\nSHELL=A:\\COMMAND.COM A:\\ /P=A:\\FDAUTO.BAT /E:1024\r\n"; /* l10n-ignore: DOS startup floppy files (CP437) */
        static const char autoexec[]="@ECHO OFF\r\nPATH A:\\;C:\\SYSTEM\r\nIF \"%CONFIG%\"==\"1\" A:\\SHSUCDX.COM /D:CIUKICD\r\nIF \"%CONFIG%\"==\"3\" TYPE A:\\README.TXT\r\nECHO CiukiOS Startup Disk - unified CiukiDOS\r\nECHO Type HELP for recovery commands.\r\n"; /* l10n-ignore: DOS startup floppy files (CP437) */
        static const char help[]="@ECHO OFF\r\nTYPE A:\\README.TXT\r\n"; /* l10n-ignore: DOS startup floppy files (CP437) */
        static const char readme[]="CiukiOS Startup Disk\r\nClassic computing, one woof at a time.\r\n\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Uses the same unified CiukiDOS kernel as the installed OS.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "DIR C:\\SYSTEM\\LOGS lists boot and crash logs.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "TYPE C:\\SYSTEM\\LOGS\\BOOT.LOG displays the boot log.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "COPY C:\\SYSTEM\\LOGS\\*.TXT A:\\ copies text logs for support.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "COPY, DIR, TYPE, REN, MD and CD are available at this prompt.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Start with CD-ROM support to read IDE/ATAPI data discs.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "SHSUCDX prints each assigned CD drive letter during startup.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "If no drive appears, restart without CD-ROM support.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "CD hardware and redirector notices are in CDNOTICE.TXT.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "DOSFSCK -n C: checks the installed FAT32 volume without writing.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "DOSFSCK -avV C: repairs and verifies FAT12/16/32 consistency.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Back up readable files before repair; review messages before reboot.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "CHKDSK C: is retained for FAT12/16 only.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "FDISK displays/changes partitions; FORMAT erases a selected volume.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "SYS A: C: transfers this disk's kernel and shell to a DOS volume.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Read TOOLS.TXT before using destructive repair commands.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Native hardware reports and account recovery use Setup CD Rescue.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Do not edit the account database with DOS tools.\r\n\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Kernel and shell: FreeDOS contributors, GPL; see COPYING.TXT.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Corresponding source: the matching CiukiOS distribution bundle\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "ciukidos-unified-source.zip (also named in COPYING.TXT).\r\n"; /* l10n-ignore: DOS startup floppy files (CP437) */
        /* fx-l10n: an Italian UI language writes the disk in Italian: FreeCOM's
         * Italian build, COUNTRY=039 (FreeDOS hard-coded entry) and the menu,
         * messages and help in code page 437 (lower-case accents only,
         * docs/design/localization.md section 9). */
        static const char config_it[]="MENUCOLOR=7,0\r\nMENU Disco di avvio di CiukiOS\r\nMENU 1 - Avvia con supporto CD-ROM IDE\r\nMENU 2 - Avvia senza supporto CD-ROM\r\nMENU 3 - Visualizza la guida al ripristino\r\nMENUDEFAULT=1,10\r\nCOUNTRY=039\r\nDOS=LOW\r\nFILES=30\r\nBUFFERS=10\r\nLASTDRIVE=Z\r\n1?DEVICE=A:\\XCDROM.SYS /D:CIUKICD\r\nSHELL=A:\\COMMAND.COM A:\\ /P=A:\\FDAUTO.BAT /E:1024\r\n"; /* l10n-ignore: DOS startup floppy files (CP437) */
        static const char autoexec_it[]="@ECHO OFF\r\nPATH A:\\;C:\\SYSTEM\r\nIF \"%CONFIG%\"==\"1\" A:\\SHSUCDX.COM /D:CIUKICD\r\nIF \"%CONFIG%\"==\"3\" TYPE A:\\README.TXT\r\nECHO Disco di avvio di CiukiOS - CiukiDOS unificato\r\nECHO Digitare HELP per i comandi di ripristino.\r\n"; /* l10n-ignore: DOS startup floppy files (CP437) */
        static const char readme_it[]=            "Disco di avvio di CiukiOS\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Classic computing, one woof at a time.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Usa lo stesso kernel CiukiDOS unificato del sistema installato.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "DIR C:\\SYSTEM\\LOGS elenca i registri di avvio e di arresto anomalo.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "TYPE C:\\SYSTEM\\LOGS\\BOOT.LOG visualizza il registro di avvio.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "COPY C:\\SYSTEM\\LOGS\\*.TXT A:\\ copia i registri di testo per l'assistenza.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Al prompt sono disponibili COPY, DIR, TYPE, REN, MD e CD.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Avviare con il supporto CD-ROM per leggere i dischi dati IDE/ATAPI.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "SHSUCDX mostra all'avvio la lettera assegnata a ogni unit\x85" " CD.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Se non compare alcuna unit\x85" ", riavviare senza supporto CD-ROM.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Le note sull'hardware CD e sul redirector sono in CDNOTICE.TXT.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "DOSFSCK -n C: controlla il volume FAT32 installato senza scrivere.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "DOSFSCK -avV C: ripara e verifica la coerenza di FAT12/16/32.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Prima di riparare, copiare i file leggibili; leggere i messaggi prima di riavviare.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "CHKDSK C: resta disponibile solo per FAT12/16.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "FDISK mostra e modifica le partizioni; FORMAT cancella il volume scelto.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "SYS A: C: trasferisce kernel e shell di questo disco su un volume DOS.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Leggere TOOLS.TXT prima di usare comandi di riparazione distruttivi.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Rapporti hardware e ripristino degli account: console di ripristino del CD.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Non modificare il database degli account con strumenti DOS.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Kernel e shell: collaboratori di FreeDOS, GPL; vedere COPYING.TXT.\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "Sorgenti corrispondenti: il pacchetto di distribuzione CiukiOS\r\n" /* l10n-ignore: DOS startup floppy files (CP437) */
            "ciukidos-unified-source.zip (citato anche in COPYING.TXT).\r\n"; /* l10n-ignore: DOS startup floppy files (CP437) */
        const char *config_text=italian ? config_it : config,*autoexec_text=italian ? autoexec_it : autoexec,*readme_text=italian ? readme_it : readme;
        const struct { const char *name;const void *data;size_t size; } files[]={
            {"KERNEL  SYS",kernel,kernel_n},{"COMMAND COM",shell,shell_n}, /* l10n-ignore: DOS startup floppy files (CP437) */
            {"FDCONFIGSYS",config_text,strlen(config_text)},{"FDAUTO  BAT",autoexec_text,strlen(autoexec_text)}, /* l10n-ignore: DOS startup floppy files (CP437) */
            {"HELP    BAT",help,sizeof(help)-1},{"README  TXT",readme_text,strlen(readme_text)}, /* l10n-ignore: DOS startup floppy files (CP437) */
            {"COPYING TXT",license,license_n},{"XCDROM  SYS",cd,cd_n}, /* l10n-ignore: DOS startup floppy files (CP437) */
            {"SHSUCDX COM",redirector,redirector_n},{"CDNOTICETXT",cd_license,cd_license_n}, /* l10n-ignore: DOS startup floppy files (CP437) */
            {"FDISK   EXE",tools[0],tool_sizes[0]},{"FDISK   INI",tools[1],tool_sizes[1]}, /* l10n-ignore: DOS startup floppy files (CP437) */
            {"FDISKPT INI",tools[2],tool_sizes[2]},{"FORMAT  EXE",tools[3],tool_sizes[3]}, /* l10n-ignore: DOS startup floppy files (CP437) */
            {"CHKDSK  EXE",tools[4],tool_sizes[4]},{"SYS     COM",tools[5],tool_sizes[5]}, /* l10n-ignore: DOS startup floppy files (CP437) */
            {"TOOLS   TXT",tools[6],tool_sizes[6]},{"DOSFSCK EXE",tools[7],tool_sizes[7]}}; /* l10n-ignore: DOS startup floppy files (CP437) */
        unsigned next=2;
        for(unsigned i=0;!e && i<sizeof(files)/sizeof(*files);i++) {
            unsigned need=(unsigned)((files[i].size+spc*512-1)/(spc*512));
            if(need>clusters+2-next) { e=-ENOSPC;break; }
            uint8_t *entry=directory+(i+1)*32;
            memcpy(entry,files[i].name,11);entry[11]=i ? 0x20 : 0x27;
            cp_sd16(entry+26,next);cp_sd32(entry+28,(uint32_t)files[i].size);
            memcpy(image+(data_lba+(next-2)*spc)*512,files[i].data,files[i].size);
            for(unsigned j=0;j<need;j++)cp_sd_fat(fat,next+j,j+1==need ? 0xfff : next+j+1);
            next+=need;
        }
        memcpy(image+(1+fats)*512,fat,fats*512);
    }
    free(boot);free(kernel);free(shell);free(license);free(cd);free(redirector);free(cd_license);
    for(unsigned i=0;i<8;i++)free(tools[i]);
    if(e)free(image);else *out=image;
    return e;
}
#endif
