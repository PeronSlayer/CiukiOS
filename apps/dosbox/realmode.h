/* Physical DOS startup transaction. Microsoft Q138996 / Win98 RK ch.25.
 * Private loader configuration; no public syscall or guest disk handover.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_REALMODE_H
#define CIUKI_DOSBOX_REALMODE_H
#include "program.h"
#include "../desktop/profile.h" /* fx-layout L5: the session's layout */
#include <sys/stat.h>
#include <stdarg.h>
#include <time.h>
#ifdef __i386__
#include <ciuki/recovery.h>
#include <ciuki/dosvm.h>   /* fx-gap61: CIUKI_DOSVM_DRIVE_EXPORT/ABSORB */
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
#include "oem.h"
/* fx-gap61 DOS-9: the user's CiukiDOS drive (the DOS Box C:) in CiukiDOS
 * mode. The native system exported it (CIUKI_DOSVM_DRIVE_EXPORT) and named
 * its physical sectors; CIUKIDSK.SYS serves it as the next drive letter,
 * which REALDOS.COM passes to AUTOEXEC.BAT as %1 (CIUKIDRV). C: stays the
 * computer's disk, the one the machine's own drivers and DOSSTART.BAT name. */
struct dosbox_real_drive { int present; uint32_t lba, nonce[2]; };
#define DOSBOX_REAL_DRIVER "C:\\SYSTEM\\DOS\\CIUKIDSK.SYS"   /* l10n-ignore */
#define DOSBOX_REAL_DRIVE_VAR "%CIUKIDRV%"                  /* l10n-ignore */
/* EXPORT and ABSORB of one namespace (game 0: the DOS Box drive) through
 * the kernel's own-store operation; host tests supply the hook. */
int dosbox_real_drive_host(uint32_t op,struct ciuki_dosvm_drive_image *) __attribute__((weak));
static inline int dosbox_real_drive_call(uint32_t op,struct ciuki_dosvm_drive_image *r)
{
#ifdef __i386__
    struct ciuki_dosvm_command c={0};
    c.version=CIUKI_DOSVM_VERSION;c.size=sizeof(c);
    c.text.buffer=(uint32_t)(uintptr_t)r;c.text.capacity=sizeof(*r);
    return ciuki_dosvm(op,&c);
#else
    if(!dosbox_real_drive_host){errno=ENOSYS;return -1;}
    return dosbox_real_drive_host(op,r);
#endif
}
/* The namespace's drive, exported for the next boot. A DOS window that
 * has just closed may still be leaving its VM: EBUSY is retried briefly. */
static inline int dosbox_real_drive_export(unsigned game,struct dosbox_real_drive *out)
{
    memset(out,0,sizeof(*out));
    for(unsigned attempt=0;;attempt++){
        struct ciuki_dosvm_drive_image r={.version=1,.size=sizeof(r),.game=game};
        if(!dosbox_real_drive_call(CIUKI_DOSVM_DRIVE_EXPORT,&r)){
            out->present=1;out->lba=r.header_lba;out->nonce[0]=r.nonce[0];out->nonce[1]=r.nonce[1];
            return 0;
        }
        if(errno!=EBUSY || attempt>=50)return -1;
        struct timespec pause;memset(&pause,0,sizeof(pause));pause.tv_nsec=200000000;nanosleep(&pause,NULL);
    }
}
/* A restart that will not happen: drop the image unread. */
static inline int dosbox_real_drive_discard(unsigned game)
{
    struct ciuki_dosvm_drive_image r={.version=1,.size=sizeof(r),.game=game,.flags=CIUKI_DOSVM_DRIVE_DISCARD};
    return dosbox_real_drive_call(CIUKI_DOSVM_DRIVE_ABSORB,&r) && errno!=ENOENT ? -1 : 0;
}
/* A DOS-window path in CiukiDOS mode terms: the window's C: is the CiukiDOS
 * drive, its D: is this computer's C:, a relative path stays relative.
 * Any other drive (removable media E:) has no fixed letter there. */
static inline int dosbox_real_guest_path(const char *in,char *out,size_t size)
{
    int n;
    if(in[0] && in[1]==':'){
        char letter=(char)(in[0]>='a' && in[0]<='z' ? in[0]-32 : in[0]);
        if(letter=='C')n=snprintf(out,size,"%s%s",DOSBOX_REAL_DRIVE_VAR,in+2);
        else if(letter=='D')n=snprintf(out,size,"C:%s",in+2);
        else {errno=EXDEV;return -1;}
    }else n=snprintf(out,size,"%s",in);
    if(n<0 || (size_t)n>=size){errno=ENAMETOOLONG;return -1;}
    return 0;
}
/* ECHO of a UI sentence in the session's code page 437 (unmappable: ?),
 * batch-safe; "%s" in the sentence becomes the CiukiDOS drive's letter. */
static inline int dr_echo(struct dosbox_real_text *out,const char *text)
{
    if(dr_puts("ECHO ",out)==EOF)return -1;   /* l10n-ignore */
    for(const unsigned char *s=(const unsigned char *)text;*s;){
        if(s[0]=='%' && s[1]=='s'){if(dr_puts(DOSBOX_REAL_DRIVE_VAR,out)==EOF)return -1;s+=2;continue;}
        unsigned c=*s++,extra=0;
        if(c>=0xf0){c&=7;extra=3;}else if(c>=0xe0){c&=15;extra=2;}else if(c>=0xc0){c&=31;extra=1;}else if(c>=0x80)c='?';
        while(extra-- && (*s&0xc0)==0x80)c=(c<<6)|(*s++&63);
        unsigned b='?';
        if(c<128)b=c;else for(unsigned j=0;j<128;j++)if(db_cp437[j]==c){b=j+128;break;}
        if(b<32 || b=='%' || b=='<' || b=='>' || b=='|')b=b=='%' ? '%' : '?';
        if(b=='%' && dr_putc('%',out)==EOF)return -1;
        if(dr_putc((int)b,out)==EOF)return -1;
    }
    return dr_puts("\r\n",out)==EOF ? -1 : 0;
}
/* Build the actual files, not a whitelist translated into typed SETs. DEVICE,
 * INSTALL, DOS, buffers and menus are interpreted by the real DOS kernel.
 * The owned primary wrapper always makes EXIT return to the GUI. */
/* guest: command, Start in and batch are DOS-window paths (the profile of a
 * program typed or kept in a DOS window), mapped to the CiukiDOS drive.
 * drive: the exported CiukiDOS drive, or NULL/absent (none in the session). */
static inline int dosbox_real_prepare_request(const char *command,const char *key,const char *explicit_directory,
                                              int guest,const struct dosbox_real_drive *drive)
{
    int has_drive=drive && drive->present;
    if(guest && command[0] && !has_drive){errno=ENXIO;return -1;}
    /* Validate caller fields before disarming or publishing any file. Saved
     * defaults apply only when the launch did not supply its own Start in. */
    char lines[DOSBOX_LINES_MAX][DOSBOX_COMMAND_MAX+4];
    if((command[0] && dosbox_command_lines(command,lines)<0) ||
       (explicit_directory && *explicit_directory &&
        (!command[0] || !dosbox_real_directory_valid(explicit_directory)))){errno=EINVAL;return -1;}
    if(guest && command[0]){
        /* The program's own path must name a drive CiukiDOS mode has. */
        char program[DOSBOX_COMMAND_MAX+16],first[DOSBOX_COMMAND_MAX+1];
        size_t token=strcspn(command," \t");
        if(token>=sizeof(first)){errno=EINVAL;return -1;}
        memcpy(first,command,token);first[token]=0;
        if(dosbox_real_guest_path(first,program,sizeof(program)))return -1;
        if(explicit_directory && *explicit_directory && dosbox_real_guest_path(explicit_directory,program,sizeof(program)))return -1;
    }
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
        /* fx-gap61 DOS-9: before every custom driver, so the CiukiDOS
         * drive takes the first letter after the computer's own disks. */
        if(!error && has_drive){
            if(dr_printf(cfg,"DEVICE=%s %X ",DOSBOX_REAL_DRIVER,(unsigned)drive->lba)<0)error=EIO;   /* l10n-ignore */
            for(unsigned i=0;!error && i<8;i++)
                if(dr_printf(cfg,"%02X",(unsigned)(drive->nonce[i/4]>>(8u*(i%4u)))&255u)<0)error=EIO;
            if(!error && dr_puts("\r\n",cfg)==EOF)error=EIO;
        }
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
        if(!error && has_drive && dr_puts("SET CIUKIDRV=%1\r\n",bat)==EOF)error=EIO;   /* l10n-ignore: REALDOS.COM's argument */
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
            /* fx-gap61 DOS-9: a DOS-window program runs from the CiukiDOS
             * drive; without it there is nothing to start. */
            if(!error && guest && dr_puts("IF \"%CIUKIDRV%\"==\"\" GOTO CIUKI_NODRIVE\r\n",bat)==EOF)error=EIO;   /* l10n-ignore */
            if(directory[0]) {
                /* CD alone does not change the current DOS drive. Do both,
                 * and return to the GUI if Start in cannot be selected. */
                if(strpbrk(directory,"\t\r\n;&|><\"%"))error=EINVAL;
                char mapped[DOSBOX_COMMAND_MAX+16];
                if(!error && guest && dosbox_real_guest_path(directory,mapped,sizeof(mapped)))error=errno;
                if(!error && !guest)snprintf(mapped,sizeof(mapped),"%s",directory);
                if(!error && directory[1]==':'){
                    if(guest && (directory[0]=='C' || directory[0]=='c')){if(dr_puts(DOSBOX_REAL_DRIVE_VAR "\r\n",bat)==EOF)error=EIO;}
                    else if(dr_printf(bat,"%c:\r\n",mapped[0])<0)error=EIO;
                }
                if(!error && dr_printf(bat,"CD %s\r\nIF ERRORLEVEL 1 GOTO CIUKI_RETURN\r\n",mapped)<0)error=EIO;   /* l10n-ignore */
            }
            if(!error && p->batch[0]){
                char batch[DOSBOX_COMMAND_MAX+16];
                if(guest && dosbox_real_guest_path(p->batch,batch,sizeof(batch)))error=errno;
                else if(!guest)snprintf(batch,sizeof(batch),"%s",p->batch);
                if(!error && dr_printf(bat,"CALL %s\r\n",batch)<0)error=EIO;   /* l10n-ignore */
            }
            char lines[DOSBOX_LINES_MAX][DOSBOX_COMMAND_MAX+4];
            int n=dosbox_command_lines(command,lines);
            if(n<0)error=EINVAL;
            if(!error && guest){
                size_t token=strcspn(command," \t");char first[DOSBOX_COMMAND_MAX+1],program[DOSBOX_COMMAND_MAX+16];
                memcpy(first,command,token);first[token]=0;
                if(dosbox_real_guest_path(first,program,sizeof(program)))error=errno;
                else if(dr_printf(bat,"CALL %s%s\r\nGOTO CIUKI_RETURN\r\n:CIUKI_NODRIVE\r\n",program,command+token)<0)error=EIO;   /* l10n-ignore */
                if(!error && (dr_echo(bat,D_("dosbox",N_("Your CiukiDOS drive is not available in CiukiDOS mode, so the program cannot start.")))||
                              dr_echo(bat,D_("dosbox",N_("Press a key to return to CiukiOS.")))||
                              dr_puts("PAUSE >NUL\r\n",bat)==EOF))error=EIO;   /* l10n-ignore */
            }
            else if(n>=0 && dr_printf(bat,"CALL %s\r\n",command)<0)error=EIO;   /* l10n-ignore */
            if(dr_puts(":CIUKI_RETURN\r\nC:\\SYSTEM\\DOS\\WIN.COM\r\n",bat)==EOF)error=EIO;
        }else if(!error && has_drive){
            /* Restart in CiukiDOS mode: the prompt opens on the CiukiDOS
             * drive, where the DOS Box programs are. */
            if(dr_puts("IF \"%CIUKIDRV%\"==\"\" GOTO CIUKI_PROMPT\r\n",bat)==EOF ||   /* l10n-ignore */
               dr_echo(bat,D_("dosbox",N_("%s is your CiukiDOS drive (drive C: in DOS windows). C: is this computer's disk.")))||
               dr_echo(bat,D_("dosbox",N_("Type EXIT to return to CiukiOS.")))||
               dr_puts(DOSBOX_REAL_DRIVE_VAR "\r\n:CIUKI_PROMPT\r\n",bat)==EOF)error=EIO;
        }
    }
    if(!error && (dosbox_real_write(DOSBOX_REAL_DIR "/CONFIG.SYS",config,strlen(config)) ||
                  dosbox_real_write(DOSBOX_REAL_DIR "/AUTOEXEC.BAT",autoexec,strlen(autoexec)) ||
                  dosbox_real_selection(1)))error=errno;
    free(config);free(autoexec);free(p);
    if(error){(void)dosbox_real_selection(0);errno=error;return -1;}return 0;
}
static inline int dosbox_real_prepare_startup(const char *command,const char *key,const char *explicit_directory)
{ return dosbox_real_prepare_request(command,key,explicit_directory,0,NULL); }
static inline int dosbox_real_prepare_profile(const char *command,const char *key)
{ return dosbox_real_prepare_startup(command,key,NULL); }
static inline int dosbox_real_prepare(const char *command)
{ return dosbox_real_prepare_profile(command,NULL); }
#endif
