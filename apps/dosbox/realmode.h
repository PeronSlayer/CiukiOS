/* Physical DOS startup transaction. Microsoft Q138996 / Win98 RK ch.25.
 * Private loader configuration; no public syscall or guest disk handover.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_REALMODE_H
#define CIUKI_DOSBOX_REALMODE_H
#include "program.h"
#include "../desktop/profile.h" /* fx-layout L5: the session's layout */
#include <sys/stat.h>
#include <stdarg.h>
#ifdef __i386__
#include <ciuki/recovery.h>
#endif
#include "../../sdk/libciuki/intl_runtime.h" /* fx-l10n: ciuki_intl_dos_country */
#ifndef DOSBOX_REAL_ROOT
#define DOSBOX_REAL_ROOT ""
#endif
#define DOSBOX_REAL_SELECT DOSBOX_REAL_ROOT "/system/DOSBOOT.CFG"
#define DOSBOX_REAL_DIR DOSBOX_REAL_ROOT "/system/dos"
#define DOSBOX_REAL_TEXT_MAX 16384u

/* Fixed extent gives the loader a single-sector in-place consume, without
 * changing FAT chains or directory entries. Rename publishes native writes. */
static inline int dosbox_real_write(const char *path,const void *bytes,size_t size)
{
#ifdef __i386__
    /* Sealed boot inputs are written by the existing typed SYSTEM service,
     * under its administrator policy, without lending a SYSTEM descriptor. */
    if(!strcmp(path,DOSBOX_REAL_DIR "/CONFIG.SYS"))
        return ciuki_system_setting_set(CIUKI_SYSTEM_SETTING_DOS_CONFIG,bytes,size);
    if(!strcmp(path,DOSBOX_REAL_DIR "/AUTOEXEC.BAT"))
        return ciuki_system_setting_set(CIUKI_SYSTEM_SETTING_DOS_AUTOEXEC,bytes,size);
    if(!strcmp(path,DOSBOX_REAL_SELECT)){
        if(size!=512){errno=EINVAL;return -1;}
        return ciuki_system_setting_set(CIUKI_SYSTEM_SETTING_DOS_BOOT,(const char *)bytes+8,1);
    }
#endif
    char temp[256];
    int n=snprintf(temp,sizeof(temp),"%s.tmp",path);
    if(n<0 || (size_t)n>=sizeof(temp)){errno=ENAMETOOLONG;return -1;}
    int fd=open(temp,O_WRONLY|O_CREAT|O_TRUNC,0600);if(fd<0)return -1;
    size_t at=0;int error=0;
    while(at<size){ssize_t done=write(fd,(const char *)bytes+at,size-at);
        if(done<0 && errno==EINTR)continue;
        if(done<=0){error=done<0 ? errno : EIO;break;}at+=(size_t)done;}
    if(!error && fsync(fd))error=errno;
    if(close(fd) && !error)error=errno;
    if(!error && rename(temp,path))error=errno;
    if(error){unlink(temp);errno=error;return -1;}return 0;
}
static inline int dosbox_real_selection(int armed)
{
    unsigned char sector[512]={0};memcpy(sector,"CDOSB0010DOSBOOT",16);
    if(armed)sector[8]='1';
    return dosbox_real_write(DOSBOX_REAL_SELECT,sector,sizeof(sector));
}
struct dosbox_real_text { char *data; size_t used, size; };
static inline int dr_putc(int c,struct dosbox_real_text *out)
{
    if(out->used+1>=out->size){errno=EOVERFLOW;return EOF;}
    out->data[out->used++]=(char)c;out->data[out->used]=0;return c;
}
static inline int dr_puts(const char *s,struct dosbox_real_text *out)
{ for(;*s;s++)if(dr_putc(*s,out)==EOF)return EOF;return 0; }
static inline int dr_printf(struct dosbox_real_text *out,const char *format,...)
{
    va_list args;va_start(args,format);int n=vsnprintf(out->data+out->used,out->size-out->used,format,args);va_end(args);
    if(n<0 || (size_t)n>=out->size-out->used){errno=EOVERFLOW;return -1;}
    out->used+=(size_t)n;return n;
}
static inline int dosbox_real_copy_text(struct dosbox_real_text *out,const char *path)
{
    FILE *in=fopen(path,"rb");if(!in)return errno==ENOENT ? 0 : -1;
    unsigned count=0;int c,last='\n',error=0;
    while((c=fgetc(in))!=EOF){
        if(++count>DOSBOX_REAL_TEXT_MAX || (!c)){error=EINVAL;break;}
        if(dr_putc(c,out)==EOF){error=EIO;break;}last=c;
    }
    if(ferror(in) && !error)error=EIO;
    if(fclose(in) && !error)error=errno;
    if(!error && last!='\n' && dr_puts("\r\n",out)==EOF)error=EIO;
    if(error){errno=error;return -1;}return 0;
}
static inline int dosbox_real_lines(struct dosbox_real_text *out,const char *text)
{
    for(;*text;text++){
        if(*text=='\n' && dr_putc('\r',out)==EOF)return -1;
        if(dr_putc(*text,out)==EOF)return -1;
    }
    return dr_puts("\r\n",out)==EOF ? -1 : 0;
}
#include "realmode_views.h"
/* Build the actual files, not a whitelist translated into typed SETs. DEVICE,
 * INSTALL, DOS, buffers and menus are interpreted by the real DOS kernel.
 * The owned primary wrapper always makes EXIT return to the GUI. */
static inline int dosbox_real_prepare_startup(const char *command,const char *key,const char *explicit_directory)
{
    /* Validate caller fields before disarming or publishing any file. Saved
     * defaults apply only when the launch did not supply its own Start in. */
    char lines[DOSBOX_LINES_MAX][DOSBOX_COMMAND_MAX+4];
    if((command[0] && dosbox_command_lines(command,lines)<0) ||
       (explicit_directory && *explicit_directory &&
        (!command[0] || !dosbox_real_directory_valid(explicit_directory)))){errno=EINVAL;return -1;}
    struct dosbox_profile *p=calloc(1,sizeof(*p));if(!p){errno=ENOMEM;return -1;}
    dosbox_profile_default(p,command);
    if(key && *key && dosbox_profile_default_key(p,key)){free(p);return -1;}
    if(command[0] && dosbox_profile_load(p)<0){free(p);return -1;}
    /* Refuse a partial installation before changing its boot selection. */
    static const char *const payloads[]={DOSBOX_REAL_DIR "/KERNEL.SYS",DOSBOX_REAL_DIR "/COMMAND.COM",
                                       DOSBOX_REAL_DIR "/REALDOS.COM",DOSBOX_REAL_DIR "/WIN.COM"};
    for(unsigned i=0;i<sizeof(payloads)/sizeof(*payloads);i++){
        struct stat st;if(stat(payloads[i],&st) || !S_ISREG(st.st_mode) || st.st_size<=0){free(p);errno=ENOENT;return -1;}
    }
    if(dosbox_real_selection(0)){free(p);return -1;}
    char *config=calloc(1,DOSBOX_REAL_TEXT_MAX+4096),*autoexec=calloc(1,DOSBOX_REAL_TEXT_MAX+4096);
    if(!config || !autoexec){free(config);free(autoexec);free(p);errno=ENOMEM;return -1;}
    struct dosbox_real_text cf={config,0,DOSBOX_REAL_TEXT_MAX+4096},ba={autoexec,0,DOSBOX_REAL_TEXT_MAX+4096};
    struct dosbox_real_text *cfg=&cf,*bat=&ba;
    int error=0,italian=0;
    if(!error){
        int custom=command[0] && p->dosmode.custom;
        int native=error?0:dosbox_real_views(cfg);
        if(native<0)error=errno;
        if(!error && (custom ? dosbox_real_lines(cfg,p->dosmode.config) : dosbox_real_copy_text(cfg,DOSBOX_REAL_ROOT "/CONFIG.SYS")))error=errno;
        /* fx-l10n: an Italian UI language boots CiukiDOS mode with country
         * 039 (FreeDOS hard-coded entry, code page 437) and FreeCOM's Italian
         * build (REALDOS.COM /IT -> C:\SYSTEM\DOS\IT\COMMAND.COM). */
        unsigned country=1,code_page=437;
        ciuki_intl_dos_country(&country,&code_page);
        italian=country==39;
        if(!error && italian && dr_puts("\r\nCOUNTRY=039",cfg)==EOF)error=EIO;   /* l10n-ignore */
        if(!error && dr_puts(italian ? "\r\nSHELL=C:\\SYSTEM\\DOS\\REALDOS.COM /IT\r\n" : "\r\nSHELL=C:\\SYSTEM\\DOS\\REALDOS.COM\r\n",cfg)==EOF)error=EIO;   /* l10n-ignore */
        if(dr_puts(italian ? "@ECHO OFF\r\nSET COMSPEC=C:\\SYSTEM\\DOS\\IT\\COMMAND.COM\r\nPATH C:\\SYSTEM\\DOS;%PATH%\r\n"   /* l10n-ignore */
                           : "@ECHO OFF\r\nSET COMSPEC=C:\\SYSTEM\\DOS\\COMMAND.COM\r\nPATH C:\\SYSTEM\\DOS;%PATH%\r\n",bat)==EOF)error=EIO;   /* l10n-ignore */
        if(!error && native>0 && dr_puts("SET windir=C:\\WINDOWS\r\nSET SystemRoot=C:\\WINDOWS\r\nSET winbootdir=C:\\WINDOWS\r\n"   /* l10n-ignore */
                                        "SET TEMP=C:\\WINDOWS\\TEMP\r\nSET TMP=C:\\WINDOWS\\TEMP\r\n",bat)==EOF)error=EIO;   /* l10n-ignore */
        if(!error && custom && dosbox_real_lines(bat,p->dosmode.autoexec))error=errno;
        /* fx-layout L5: real mode sees the volume's physical names, never
         * the kernel's C:\WINDOWS view. On a native session the Windows
         * directory's backing folder is the contract's COMPAT_WINDOWS (77),
         * C:\CIUKIOS\SYSTEM\COMPAT\WINDOWS, every component an 8.3 name. */
        if(!custom && native>0){
            char windows[80];const char *backing=nl_name_machine_path(77,true);size_t n=0;
            for(;backing[n] && n+1<sizeof(windows);n++)windows[n]=backing[n]=='/'?'\\':backing[n]>='a'&&backing[n]<='z'?(char)(backing[n]-32):backing[n];
            windows[n]=0;
            if(dr_printf(bat,"IF EXIST C:%s\\DOSSTART.BAT CALL C:%s\\DOSSTART.BAT\r\n"   /* l10n-ignore */
                             "IF NOT EXIST C:%s\\DOSSTART.BAT IF EXIST C:\\DOSSTART.BAT CALL C:\\DOSSTART.BAT\r\n",windows,windows,windows)<0)error=EIO;   /* l10n-ignore */
        }else
        if(!custom && dr_puts("IF EXIST C:\\WINDOWS\\DOSSTART.BAT CALL C:\\WINDOWS\\DOSSTART.BAT\r\n"   /* l10n-ignore */
                            "IF NOT EXIST C:\\WINDOWS\\DOSSTART.BAT IF EXIST C:\\DOSSTART.BAT CALL C:\\DOSSTART.BAT\r\n",bat)==EOF)error=EIO;   /* l10n-ignore */
        if(dr_puts("PATH C:\\SYSTEM\\DOS;%PATH%\r\n",bat)==EOF)error=EIO;   /* l10n-ignore */
        if(command[0]){
            char directory[97];snprintf(directory,sizeof(directory),"%s",
                explicit_directory && *explicit_directory ? explicit_directory : p->directory);
            if(!directory[0]){
                size_t token=strcspn(command," \t"),cut=0;
                for(size_t i=0;i<token;i++)if(command[i]=='\\')cut=i+1;
                if(cut){memcpy(directory,command,cut);directory[cut]=0;}
            }
            if(directory[0]) {
                /* CD alone does not change the current DOS drive. Do both,
                 * and return to the GUI if Start in cannot be selected. */
                if(strpbrk(directory,"\t\r\n;&|><\"%"))error=EINVAL;
                if(!error && directory[1]==':' && dr_printf(bat,"%c:\r\n",directory[0])<0)error=EIO;
                if(!error && dr_printf(bat,"CD %s\r\nIF ERRORLEVEL 1 GOTO CIUKI_RETURN\r\n",directory)<0)error=EIO;   /* l10n-ignore */
            }
            if(p->batch[0] && dr_printf(bat,"CALL %s\r\n",p->batch)<0)error=EIO;   /* l10n-ignore */
            char lines[DOSBOX_LINES_MAX][DOSBOX_COMMAND_MAX+4];
            int n=dosbox_command_lines(command,lines);
            if(n<0)error=EINVAL;
            if(n>=0 && dr_printf(bat,"CALL %s\r\n",command)<0)error=EIO;   /* l10n-ignore */
            if(dr_puts(":CIUKI_RETURN\r\nC:\\SYSTEM\\DOS\\WIN.COM\r\n",bat)==EOF)error=EIO;
        }
    }
    if(!error && (dosbox_real_write(DOSBOX_REAL_DIR "/CONFIG.SYS",config,strlen(config)) ||
                  dosbox_real_write(DOSBOX_REAL_DIR "/AUTOEXEC.BAT",autoexec,strlen(autoexec)) ||
                  dosbox_real_selection(1)))error=errno;
    free(config);free(autoexec);free(p);
    if(error){(void)dosbox_real_selection(0);errno=error;return -1;}return 0;
}
static inline int dosbox_real_prepare_profile(const char *command,const char *key)
{ return dosbox_real_prepare_startup(command,key,NULL); }
static inline int dosbox_real_prepare(const char *command)
{ return dosbox_real_prepare_profile(command,NULL); }
#endif
