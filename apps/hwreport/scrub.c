/* SPDX-License-Identifier: MIT
 * fx-testerlogs privacy filter (bundle.h).
 *
 * Round 2 (design-conformance review, build/codex/review-testerlogs-1.md):
 * an allow-list, not a deny-list. Every line keeps its structure (record
 * tags, key names, prose of the kernel's own format strings) but a VALUE
 * stays only when it has a diagnostic shape in a record whose format is
 * known:
 *   numbers, hex registers, versions, sizes, ratios, times, PCI ids    kept
 *   code literals (savage, bound, FAT32, en0, fpu_cw(37f), hl.exe)      kept
 *   vendor/product/model strings of hardware records                    kept verbatim
 *   anything else (capitalised words, spaces, non-ASCII, punctuation)   <text>
 * and whatever identifies the person, the machine's name, its network or
 * what was typed is replaced wherever it appears:
 *   known names (users, profile folders, computer, workgroup, shares)   <user> <computer> <network>
 *   the account and every file component after a profile root          Users\<user>\Documents\<name>.ext
 *   IPv4, IPv6 (also with an IPv4 tail), MAC (colon, dash, dot forms)   <lan-ip> <ip> <ipv6> <mac>
 *   e-mail (quoted local parts, any domain), IRC, Telegram, @handles    <email> <handle>
 *   URLs and host names of any top-level domain                        http://<url> <host>
 *   program output ([console] lines that are not our own records)      <program output, N bytes>
 *   window titles and classes, typed text, passwords                   title=<text> class=<text>
 *   input events (USB usage, scan codes, key bytes)                     usage=<input>
 *   program names not shaped like a code identifier, or holding a name   Executable: <program>.exe
 * Loopback, unspecified and netmask addresses stay: they are not personal. */
#include "bundle.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

/* MANIFEST.TXT counter keys. */
const char *const hr_scrub_names[HR_SCRUB_KINDS]={"names","user_paths","ip_addresses","mac_addresses","email_addresses",
    "urls","host_names","irc_telegram_ids","free_text","input_events","program_names","control_bytes"};

static int lower(int c) { return c>='A' && c<='Z' ? c+32 : c; }
static int digit(int c) { return c>='0' && c<='9'; }
static int upper_c(int c) { return c>='A' && c<='Z'; }
static int lower_c(int c) { return c>='a' && c<='z'; }
static int alpha(int c) { return upper_c(c) || lower_c(c); }
static int alnum(int c) { return digit(c) || alpha(c); }
static int hexd(int c) { return digit(c) || (c>='a' && c<='f') || (c>='A' && c<='F'); }
/* Word bytes: letters, digits, '_' and every UTF-8 byte (names in any script). */
static int wordc(int c) { return alnum(c) || c=='_' || (unsigned char)c>=0x80; }
static int sep(int c) { return c=='/' || c=='\\'; }
static int ieq(const char *a,const char *b,size_t n)
{
    for (size_t i=0;i<n;i++) {
        int x=lower((unsigned char)a[i]),y=lower((unsigned char)b[i]);
        if (sep(x) && sep(y)) continue;
        if (x!=y) return 0;
    }
    return 1;
}
static int in_list(const char *s,size_t n,const char *const *list)
{
    for (unsigned i=0;list[i];i++) if (strlen(list[i])==n && ieq(s,list[i],n)) return 1;
    return 0;
}

/* ---- identity ---- */
static const char *const generic_names[]={"default","default user","all users","public","shared","guest","administrator", /* l10n-ignore: folder names matched in English log text */
    "admin","system","root","user","users","ciuki","ciukios","localhost","workgroup","mshome","none","unknown","everyone",0};
static size_t trimmed(const char **text)
{
    while (**text==' ') (*text)++;
    size_t n=strlen(*text); while (n && ((*text)[n-1]==' ' || (*text)[n-1]=='\r' || (*text)[n-1]=='\n')) n--;
    return n;
}
int hr_identity_add(struct hr_identity *id,unsigned kind,const char *text)
{
    if (!id || kind>=HR_ID_KINDS || !text) return -EINVAL;
    size_t n=trimmed(&text);
    if (n<2 || n>=HR_ID_LEN || in_list(text,n,generic_names)) return 0;
    int letters=0;
    for (size_t i=0;i<n;i++) {
        unsigned char c=(unsigned char)text[i];
        if (c<32 || c==127) return -EINVAL;
        letters|=!digit(c);
    }
    if (!letters) return 0; /* a bare number would erase counters */
    for (unsigned i=0;i<id->count;i++) if (id->words[i].length==n && ieq(id->words[i].text,text,n)) return 0;
    if (id->count==HR_ID_WORDS) return -ENOSPC;
    id->words[id->count].kind=(uint8_t)kind; id->words[id->count].length=(uint8_t)n;
    memcpy(id->words[id->count].text,text,n); id->words[id->count].text[n]=0; id->count++;
    return 0;
}
int hr_identity_protect(struct hr_identity *id,const char *text)
{
    if (!id || !text) return -EINVAL;
    size_t n=trimmed(&text);
    if (!n || n>=HR_ID_LEN) return 0;
    for (size_t i=0;i<n;i++) if ((unsigned char)text[i]<32 || text[i]==127) return -EINVAL;
    for (unsigned i=0;i<id->hardware_count;i++) if (id->hardware[i].length==n && !memcmp(id->hardware[i].text,text,n)) return 0;
    if (id->hardware_count==HR_ID_HARDWARE) return -ENOSPC;
    id->hardware[id->hardware_count].length=(uint8_t)n;
    memcpy(id->hardware[id->hardware_count].text,text,n); id->hardware[id->hardware_count].text[n]=0; id->hardware_count++;
    return 0;
}

/* ---- output ---- */
struct out { char *p; size_t n,cap; int full; };
static void put(struct out *o,const char *s,size_t n)
{
    if (o->full) return;
    if (n>o->cap-o->n) { o->full=1; return; }
    memcpy(o->p+o->n,s,n); o->n+=n;
}
static void puts_(struct out *o,const char *s) { put(o,s,strlen(s)); }
static void putc_(struct out *o,char c) { put(o,&c,1); }
struct st {
    const struct hr_identity *id;
    struct out o;
    struct hr_scrub_counts *c;
    unsigned record;      /* REC_* of the record being scanned */
};
enum { REC_INPUT=1, REC_SYSTEM=2, REC_DEVICE=4 };

/* ---- shapes ---- */
/* A code word: ASCII letters, digits and '_' only; lower-case led
 * (savage, en0, mainMenu), all capitals (FAT32, PANIC, C), or with a digit
 * (AD1881A, Q3A, 37f). Not a capitalised word (Mario, Savage) and no
 * non-ASCII byte: those are names or prose a program or a user wrote. */
static int code_word(const char *s,size_t n)
{
    unsigned up=0,low=0,digits=0;
    for (size_t i=0;i<n;i++) {
        unsigned char c=(unsigned char)s[i];
        if (digit(c)) digits++; else if (upper_c(c)) up++; else if (lower_c(c)) low++; else if (c!='_') return 0;
    }
    if (digits || !up || !low || lower_c((unsigned char)s[0])) return 1;
    return n<=2;
}
/* A token of code words joined by the punctuation of code literals. */
static int code_token(const char *s,size_t n)
{
    if (!n) return 1;
    for (size_t i=0;i<n;) {
        if (wordc(s[i])) {
            size_t k=i; while (k<n && wordc(s[k])) k++;
            if (!code_word(s+i,k-i)) return 0;
            i=k;
        } else if (strchr(".-:+,()#/=x%",s[i]) && s[i]) i++;
        else return 0;
    }
    return 1;
}
static size_t ipv4_at(const char *,size_t,unsigned [4]);
static size_t mac_at(const char *,size_t);
/* A number a register key may keep: decimal (signed, "3/12", "1024x768",
 * "12.5"), 0x-prefixed hex, or (hex_words) a hex word with a digit
 * ("4bcc8000", "01e"). Addresses are not numbers. */
static int numeric(const char *v,size_t n,int hex_words)
{
    unsigned octets[4];
    if (!n || n>24 || ipv4_at(v,n,octets)==n || mac_at(v,n)==n) return 0;
    if (n>2 && v[0]=='0' && (v[1]=='x' || v[1]=='X')) {
        for (size_t i=2;i<n;i++) if (!hexd(v[i])) return 0;
        return 1;
    }
    size_t i=0, digits=0; int ok=1;
    if (v[0]=='-' || v[0]=='+') i++;
    if (i<n && !digit(v[i])) ok=0;
    for (size_t k=i;ok && k<n;k++) {
        if (digit(v[k])) digits++;
        else if (lower_c((unsigned char)v[k]) && k && digit(v[k-1])) {   /* a unit: 12ms, 48khz, 3fps, 640x480 */
            size_t u=k; while (u<n && lower_c((unsigned char)v[u])) u++;
            if (u-k>4) ok=0;
            k=u-1;
        }
        else if (!strchr("./:x",v[k])) ok=0;
    }
    if (ok && digits) return 1;
    if (!hex_words || n<2) return 0;
    /* Hex groups: "4bcc8000", "01:01:8a" (PCI class), "3f8-3ff" (I/O range). */
    digits=0; size_t run=0;
    for (size_t k=0;k<n;k++) {
        if (hexd(v[k])) { digits+=digit(v[k]); if (++run>16) return 0; }
        else if (strchr(":.-/",v[k]) && k && k+1<n) run=0;
        else return 0;
    }
    return digits>0;
}
/* A version: digits first, then digits, letters, '.', '-' and '_'
 * ("1.2.3.4", "6.13.10.1290", "2.0b"): a dotted quad here is no address. */
static int version_like(const char *v,size_t n)
{
    if (!n || n>32 || !digit((unsigned char)v[0])) return 0;
    for (size_t k=0;k<n;k++) if (!alnum(v[k]) && v[k]!='.' && v[k]!='-' && v[k]!='_') return 0;
    return 1;
}
/* "-", "0", "none", "unknown": an absent value is not personal. */
static int absent(const char *v,size_t n)
{
    static const char *const words[]={"-","0","none","unknown","n/a","null","(null)","?",0};
    return !n || in_list(v,n,words);
}

/* ---- recognisers: each returns the length matched at s (0: none) ---- */
/* "[ata]", "[usb-storage]": a record tag, a code literal. */
static size_t tag_at(const char *s,size_t n)
{
    if (n<3 || s[0]!='[') return 0;
    size_t i=1;
    while (i<n && i<34 && ((s[i]>='a' && s[i]<='z') || digit(s[i]) || s[i]=='-' || s[i]=='_')) i++;
    return i>1 && i<n && s[i]==']' ? i+1 : 0;
}
/* "key=" with a code-literal key name. */
static size_t key_at(const char *s,size_t n,size_t *key_length)
{
    if (!n || !(alpha(s[0]) || s[0]=='_')) return 0;
    size_t i=1;
    while (i<n && i<33 && (alnum(s[i]) || s[i]=='_' || s[i]=='-' || s[i]=='.')) i++;
    if (i<n && s[i]=='=' && s[i-1]!='.' && s[i-1]!='-') { *key_length=i; return i+1; }
    return 0;
}
/* Records of input events: every per-event field is a keystroke. */
static const char *const input_tags[]={"input","kbd","keyboard","ps2","fwdelivery","fwinput","fwinput-adapter",
    "pointer","usb-hid","joystick","joystick-settings",0};
/* Identified records (the tags of the kernel's and the system programs' own
 * format strings, src/kernel/{drivers,usb,net,core,fs,vm,proc} and
 * apps/desktop): a number in their register-like keys (command, token,
 * key, class, serial, report, input, ...) comes from an integer conversion,
 * never from typed text. Device records also keep their hardware
 * identification strings (vendor, product, model, codec, name) verbatim. */
static const char *const device_tags[]={"3d","accel","agp","ata","audio","ac97","sb16","emu10k1","cmipci","maestro","es1968",
    "backlight","com","display","ec","floppy","gameport","lpt","mach64","mach64-drm","net","ndis","en0","en1","optical","pci",
    "s3virge","savage","savage-ddx","smbios","tdfx","usb","usb-storage","hid","acpi","apm","cpu","irq","serial","vesa","i8042",
    "render3d","drm","opengl","apic","pic","pit","hpet","pnp","battery","thermal","sound","radeon","nouveau","i915","voodoo","vga",0};
static const char *const system_tags[]={"kernel","mem","mm","pager","power","sched","storage","vm-audio","biosvm","v86","dpmi",
    "exfat","ntfs","format","disk","scandisk","owner","sysvc","registry","hangdiag","hungtask","bootstat","asd","bootlog","entropy",
    "hwcheck","init","records","cache","probe","selftest","dosvm","dosvm-window","work","desktop","win32","win16","user32","files",
    "control","logview","layout","launch","launch-stage","launch-detail","launch-image","launch-io","proc","update","setup",
    "settings","time","security","supervisor","fault","areatest","gl",0};
static unsigned tag_record(const char *s,size_t m)
{
    if (m<3) return 0;
    if (in_list(s+1,m-2,input_tags)) return REC_INPUT;
    if (in_list(s+1,m-2,device_tags)) return REC_SYSTEM|REC_DEVICE;
    if (in_list(s+1,m-2,system_tags)) return REC_SYSTEM;
    return 0;
}
enum { K_PLAIN, K_TEXT, K_USER, K_HOST, K_URL, K_NETWORK, K_MAC, K_INPUT, K_REGISTER, K_HWID, K_VERSION, K_COUNT, K_SYMBOL };
static unsigned key_class(const char *k,size_t n,unsigned record)
{
    static const char *const text[]={"title","caption","text","typed","query","search","cmdline","commandline","args","argv",
        "arg","argument","arguments","subject","body","password","passwd","pass","pwd","passcode","passphrase","secret",
        "cookie","comment","description","label","clipboard","selection","document","window_title","wintitle","window_class",
        "classname","wndclass","caption_text","prompt","answer","note","notes","line","content","contents","payload",0};
    static const char *const user[]={"user","username","user_name","login","account","nick","nickname","realname","fullname",
        "sender","recipient","email","mail","from_user","owner_name","logon",0};
    static const char *const host[]={"host","hostname","server","domain","computer","computername","workgroup","fqdn","dnsname",
        "peer_name",0};
    static const char *const url[]={"url","uri","href","referer","referrer",0};
    static const char *const network[]={"ssid","essid","wlan","wifi","share","sharename",0};
    static const char *const mac[]={"mac","hwaddr","ether","lladdr","bssid",0};
    static const char *const input[]={"usage","set1","set2","scancode","scan_code","keycode","key_code","vk","vkey",
        "virtual_key","char","chars","ascii","unicode","codepoint",0};
    static const char *const input_record[]={"byte","last_byte","held","key","keys","value","code","make","break","data",
        "report","bytes","down","up","pressed","released",0};
    static const char *const reg[]={"command","cmd","token","desc","input","volume","key","keys","string","serial","class",
        "report","msg","message","scan","data","pin",0};
    static const char *const hwid[]={"vendor","product","model","manufacturer","maker","board","family","chip","chipset",
        "codec","brand","rev","revision","sku",0};
    static const char *const version[]={"version","ver","build","release","firmware","bios","vbe",0};
    /* Names a binary's import table or the loader chose (CreateWindowExA,
     * opengl32.dll, NtWaitForSingleObject): code, of any letter case. */
    static const char *const symbol[]={"symbol","api","dll","fn","func","function","import","export","entry","thunk","method",
        "longest","ordinal",0};
    if (in_list(k,n,input) || ((record&REC_INPUT) && in_list(k,n,input_record))) return K_INPUT;
    if (in_list(k,n,text)) return K_TEXT;
    if (in_list(k,n,user)) return K_USER;
    if (in_list(k,n,host)) return K_HOST;
    if (in_list(k,n,url)) return K_URL;
    if (in_list(k,n,network)) return K_NETWORK;
    if (in_list(k,n,mac)) return K_MAC;
    if (n==5 && ieq(k,"bytes",5)) return K_COUNT;
    if (in_list(k,n,reg)) return K_REGISTER;
    if (in_list(k,n,hwid) || ((record&REC_DEVICE) && n==4 && ieq(k,"name",4))) return K_HWID;
    if (in_list(k,n,symbol)) return K_SYMBOL;
    if (in_list(k,n,version)) return K_VERSION;
    return K_PLAIN;
}
/* Extent of a value that may hold spaces: up to the next " key=" or
 * "[tag", or the end (a window title, a path with spaces is taken whole). */
static size_t value_extent(const char *s,size_t n)
{
    for (size_t i=0;i<n;i++) {
        if (s[i]!=' ') continue;
        size_t j=i; while (j<n && s[j]==' ') j++;
        size_t kl=0;
        if (j==n || key_at(s+j,n-j,&kl) || tag_at(s+j,n-j)) return i;
    }
    return n;
}
static size_t url_at(const char *s,size_t n,size_t *scheme)
{
    static const char *const schemes[]={"https://","http://","ftp://","ftps://","irc://","ircs://","file://","smb://","telnet://",
        "ssh://","news://","nntp://","tg://","gopher://","ws://","wss://","mailto:",0};
    static const char *const bare[]={"www.","t.me/","telegram.me/","telegram.dog/",0};
    size_t start=0;
    for (unsigned i=0;schemes[i] && !start;i++) { size_t k=strlen(schemes[i]); if (n>k && ieq(s,schemes[i],k)) start=k; }
    *scheme=start;
    for (unsigned i=0;bare[i] && !start;i++) { size_t k=strlen(bare[i]); if (n>k && ieq(s,bare[i],k) && alnum(s[k])) start=k; }
    if (!start) return 0;
    size_t i=start;
    while (i<n && s[i]!=' ' && s[i]!='"' && s[i]!='\'' && s[i]!='<' && s[i]!='>' && s[i]!=')' && s[i]!=']' && s[i]!='|') i++;
    return i>start ? i : 0;
}
/* RFC 5322 atext plus '.': the unquoted local part of an address. */
static int local_c(int c) { return alnum(c) || (unsigned char)c>=0x80 || (c && strchr("!#$%&'*+-/=?^_`{|}~.",c)); }
/* File extensions of the files CiukiOS logs about: "quake3.exe",
 * "BOOT.LOG" and "opengl32.dll" are file names, not host names. */
static const char *const extensions[]={"exe","dll","sys","drv","vxd","bat","pif","scr","cpl","ocx","ax","acm","tlb","386","log",
    "txt","cfg","ini","inf","dat","bin","img","iso","zip","cab","cup","tmp","bak","sav","wad","pak","pk3","pk4","bsp","mdl","wav",
    "mid","midi","mp3","ogg","mod","s3m","xm","voc","bmp","png","jpg","jpeg","gif","pcx","tga","ico","cur","ani","ttf","fon",
    "fnt","hlp","chm","htm","html","css","js","json","xml","doc","rtf","pdf","lnk","sh","py","c","h","o","a","so","elf","sts",
    "state","reg","pol","dmp","wlg","grp","lst","map","pal","lmp","cue","toc","mpg","avi","mov","mkv","mp4","fli","flc","smk",
    "bik","lha","lzh","arj","rar","gz","bz2","xz","tar","7z","md","csv","conf","cnf","dsk","vhd","qcow2","ovl","ovr","drv16",
    "nls","fot","tsk","grx","efi","cat","manifest","mui","msc","msi","msp","nt","old","new","sfn","run","req","ack","cancel",0};
/* A domain name: labels of letters, digits, '-' and UTF-8 bytes (IDN),
 * a last label of two or more letters (any top-level domain). */
static size_t domain_at(const char *s,size_t n,size_t *labels_out,size_t *last_out)
{
    size_t i=0,labels=0,last=0;
    for (;;) {
        size_t start=i;
        while (i<n && (alnum(s[i]) || s[i]=='-' || (unsigned char)s[i]>=0x80)) i++;
        if (i==start || i-start>63) return 0;
        labels++; last=start;
        if (i+1<n && s[i]=='.' && (alnum(s[i+1]) || (unsigned char)s[i+1]>=0x80)) { i++; continue; }
        break;
    }
    if (labels<2) return 0;
    size_t tl=i-last;
    if (tl<2) return 0;
    for (size_t k=last;k<i;k++) if (!alpha(s[k]) && (unsigned char)s[k]<0x80 && !(k>last+1 && s[last]=='x' && s[last+1]=='n')) return 0;
    if (i<n && (wordc(s[i]) || s[i]=='@')) return 0;
    if (labels_out) *labels_out=labels;
    if (last_out) *last_out=last;
    return i;
}
/* A host name outside an address: any top-level domain, except a file name
 * ("name.ext" with a known extension; ".com" only in capitals, the MS-DOS
 * spelling, since COMMAND.COM and example.com look alike). Two labels
 * count only where_two is set: the system programs' own records use dotted
 * identifiers ("games.worms", "q3.timedemo" of the area self-test), while
 * the network records print host names in prose ("[net] resolver %s"). */
static size_t host_at(const char *s,size_t n,int two_labels)
{
    size_t labels=0,last=0, m=domain_at(s,n,&labels,&last);
    if (!m || (labels==2 && !two_labels)) return 0;
    size_t tl=m-last;
    if (in_list(s+last,tl,extensions)) return 0;
    if (tl==3 && ieq(s+last,"com",3) && labels==2) {
        int caps=1; for (size_t k=0;k<m;k++) if (lower_c((unsigned char)s[k])) caps=0;
        if (caps) return 0;
    }
    return m;
}
static size_t email_at(const char *s,size_t n)
{
    size_t i=0;
    if (n && s[0]=='"') {                     /* quoted local part (RFC 5322 3.4.1) */
        i=1;
        while (i<n && s[i]!='"' && i<130) { if (s[i]=='\\' && i+1<n) i++; i++; }
        if (i>=n || s[i]!='"' || i==1) return 0;
        i++;
    } else {
        while (i<n && i<130 && local_c(s[i]) && s[i]!='@') i++;
        if (!i || s[0]=='.') return 0;
    }
    if (i>=n || s[i]!='@') return 0;
    if (i+1<n && s[i+1]=='[') {               /* domain literal: [192.0.2.1], [IPv6:...] */
        size_t k=i+2; while (k<n && s[k]!=']' && k-i<64) k++;
        return k<n && k>i+2 ? k+1 : 0;
    }
    size_t d=domain_at(s+i+1,n-i-1,NULL,NULL);
    return d ? i+1+d : 0;
}
/* IRC prefix "nick!user@host" (RFC 2812 section 2.3.1). */
static size_t irc_at(const char *s,size_t n)
{
    size_t i=0;
    while (i<n && i<31 && (alnum(s[i]) || strchr("-_[]\\`^{}|",s[i]))) i++;
    if (!i || i>=n || s[i]!='!') return 0;
    size_t j=i+1; while (j<n && j-i<64 && (local_c(s[j]) || s[j]=='~') && s[j]!='@') j++;
    if (j==i+1 || j>=n || s[j]!='@') return 0;
    size_t k=j+1; while (k<n && (alnum(s[k]) || s[k]=='.' || s[k]=='-' || s[k]==':')) k++;
    return k>j+1 ? k : 0;
}
static size_t handle_at(const char *s,size_t n)
{
    if (n<5 || s[0]!='@' || !alpha(s[1])) return 0;
    size_t i=2; while (i<n && i<33 && (alnum(s[i]) || s[i]=='_')) i++;
    if (i<5 || (i<n && (wordc(s[i]) || s[i]=='@' || s[i]=='.'))) return 0;
    return i;
}
/* IEEE 802 MAC: 00:0c:29:ab:cd:ef, 00-0C-29-AB-CD-EF and 000c.29ab.cdef. */
static size_t mac_at(const char *s,size_t n)
{
    if (n>=14 && s[4]=='.' && s[9]=='.') {
        for (unsigned k=0;k<14;k++) if (k!=4 && k!=9 && !hexd(s[k])) return 0;
        if (n>14 && (wordc(s[14]) || s[14]=='.')) return 0;
        return 14;
    }
    if (n<17) return 0;
    char separator=s[2];
    if (separator!=':' && separator!='-') return 0;
    for (unsigned g=0;g<6;g++) {
        if (!hexd(s[g*3]) || !hexd(s[g*3+1])) return 0;
        if (g<5 && s[g*3+2]!=separator) return 0;
    }
    if (n>17 && (hexd(s[17]) || s[17]==separator || wordc(s[17]))) return 0;
    return 17;
}
/* RFC 4291 section 2.2: eight groups, one "::", or six groups and a dotted
 * IPv4 tail ("::ffff:192.0.2.1", "2001:db8::192.0.2.1"). */
static size_t ipv6_at(const char *s,size_t n,int *keep)
{
    size_t i=0; unsigned groups=0; int pair=0;
    if (n>=2 && s[0]==':' && s[1]==':') { pair=1; i=2; }
    else if (n && s[0]==':') return 0;
    while (i<n) {
        size_t start=i;
        while (i<n && hexd(s[i]) && i-start<5) i++;
        size_t len=i-start;
        if (!len) break;
        if (i<n && s[i]=='.') {                 /* an IPv4 tail counts as two groups */
            unsigned octets[4]; size_t m=(pair || groups) ? ipv4_at(s+start,n-start,octets) : 0;
            if (!m) { i=start; break; }
            groups+=2; i=start+m; break;
        }
        if (len>4) return 0;
        groups++;
        if (i<n && s[i]==':') {
            if (i+1<n && s[i+1]==':') { if (pair) return 0; pair=1; i+=2; continue; }
            if (i+1<n && hexd(s[i+1])) { i++; continue; }
        }
        break;
    }
    if (groups>8 || (!pair && groups!=8) || (pair && groups>7)) return 0;
    if (i<n && (wordc(s[i]) || s[i]=='.')) return 0;
    *keep=i==2 || (i==3 && s[0]==':' && s[1]==':' && s[2]=='1');   /* "::" and the loopback "::1" */
    return i;
}
static size_t ipv4_at(const char *s,size_t n,unsigned octet[4])
{
    size_t i=0;
    for (unsigned g=0;g<4;g++) {
        size_t start=i; unsigned v=0;
        while (i<n && digit(s[i]) && i-start<3) v=v*10+(unsigned)(s[i++]-'0');
        if (i==start || v>255 || (i<n && digit(s[i]))) return 0;
        octet[g]=v;
        if (g<3) { if (i>=n || s[i]!='.') return 0; i++; }
    }
    if (i<n && (wordc(s[i]) || (s[i]=='.' && i+1<n && digit(s[i+1])))) return 0;
    return i;
}
static int netmask(const unsigned o[4])
{
    uint32_t v=(o[0]<<24)|(o[1]<<16)|(o[2]<<8)|o[3];
    return v && (((~v)+1u)&(~v))==0; /* ones then zeros */
}

/* ---- paths ---- */
/* Profile anchors: the next component is an account's folder. */
static const char *const user_anchors[]={"/ciukios/users/","/documents and settings/","/windows/profiles/","/profiles/","/users/","/home/",0};
/* Shared and personal data folders: what follows are the user's files. */
static const char *const data_anchors[]={"/ciukios/shared/documents/","/shared/documents/","/shared/desktop/","/my documents/","/documents/",0};
/* Folder names CiukiOS and Windows create inside a profile; never an
 * account (the component right after a profile root is always <user>). */
static const char *const kept_folders[]={"desktop","documents","my documents","pictures","my pictures","music","my music", /* l10n-ignore: folder names matched in English log text */
    "videos","my videos","downloads","appdata","application data","local","local settings","roaming","temp","start menu", /* l10n-ignore: folder names matched in English log text */
    "programs","startup","favorites","templates","settings","registry","restart","saves","selftest","shared","cookies",
    "history","recent","sendto","nethood","printhood","temporary internet files","ciukios","logs","crash","netsurf", /* l10n-ignore: folder names matched in English log text */
    "microsoft","windows","cache",0};
/* Bytes that cannot be part of a FAT long name (Microsoft FAT specification,
 * section 7): a path field ends there. Spaces, commas, apostrophes,
 * semicolons, brackets and '=' are valid name bytes. */
static int fat_invalid(int c) { return c=='"' || c=='*' || c==':' || c=='<' || c=='>' || c=='?' || c=='|' || (unsigned char)c<32 || c==127; }
static void put_extension(struct out *o,const char *s,size_t n)
{
    size_t dot=n; while (dot && s[dot-1]!='.') dot--;
    if (dot<2 || n-dot<1 || n-dot>4) return;
    for (size_t k=dot;k<n;k++) if (!alnum(s[k])) return;
    put(o,s+dot-1,n-dot+1);
}
/* At a separator: a profile or data-folder path, taken whole up to `end`
 * (its field's end) or the first byte no FAT name can hold. The account
 * component is <user> whatever its name (an account named "Downloads"
 * included); later components keep only the system folder names; the last
 * one keeps its extension. Returns the input consumed, 0 when no anchor. */
static size_t path_at(struct st *x,const char *s,size_t end)
{
    size_t anchor=0; int user=0;
    for (unsigned i=0;user_anchors[i] && !anchor;i++) { size_t k=strlen(user_anchors[i]); if (end>k && ieq(s,user_anchors[i],k)) { anchor=k; user=1; } }
    for (unsigned i=0;data_anchors[i] && !anchor;i++) { size_t k=strlen(data_anchors[i]); if (end>k && ieq(s,data_anchors[i],k)) anchor=k; }
    if (!anchor) return 0;
    size_t stop=anchor; while (stop<end && !fat_invalid(s[stop])) stop++;
    while (stop>anchor && s[stop-1]==' ') stop--;
    if (stop==anchor || sep(s[anchor])) return 0;
    put(&x->o,s,anchor);
    int first=1, changed=0;
    for (size_t i=anchor;i<stop;) {
        size_t start=i; while (i<stop && !sep(s[i])) i++;
        size_t length=i-start;
        if (length) {
            if (first && user) { puts_(&x->o,"<user>"); changed=1; }
            else if (in_list(s+start,length,kept_folders)) put(&x->o,s+start,length);
            else { puts_(&x->o,"<name>"); changed=1; if (i>=stop) put_extension(&x->o,s+start,length); }
            first=0;
        }
        if (i<stop) { putc_(&x->o,s[i]); i++; }
    }
    if (changed) x->c->kind[HR_SCRUB_PATH]++;
    return stop;
}
/* Installed programs and system files (native-layout-contract.md machine
 * folders: PROGRAM_FILES /Programs and /Program Files, SYSTEM, the
 * C:\WINDOWS compatibility layer, /Games): their folder and file names
 * are the programs', not the user's, and are kept as they are, unless a
 * known name appears in them. Profile roots inside them (/Windows/Profiles)
 * are matched first by path_at. */
static int has_identity(const struct hr_identity *,const char *,size_t);
static const char *const program_roots[]={"/program files/","/programs/","/windows/","/system/","/ciukios/system/",
    "/ciukios/programs/","/games/",0};
static size_t program_path_at(struct st *x,const char *s,size_t end)
{
    size_t anchor=0;
    for (unsigned i=0;program_roots[i] && !anchor;i++) { size_t k=strlen(program_roots[i]); if (end>k && ieq(s,program_roots[i],k)) anchor=k; }
    if (!anchor) return 0;
    size_t stop=anchor; while (stop<end && !fat_invalid(s[stop])) stop++;
    while (stop>anchor && s[stop-1]==' ') stop--;
    if (has_identity(x->id,s,stop)) return 0;
    put(&x->o,s,stop); return stop;
}
/* Where a path in prose ends: the end, a byte no FAT name holds, or the
 * next " key=" or " [tag". */
static size_t prose_path_end(const char *s,size_t n)
{
    for (size_t i=0;i<n;i++) {
        if (fat_invalid(s[i])) return i;
        if (s[i]!=' ') continue;
        size_t kl=0;
        if (i+1<n && (key_at(s+i+1,n-i-1,&kl) || tag_at(s+i+1,n-i-1))) return i;
    }
    return n;
}
static size_t identity_at(const struct hr_identity *id,const char *s,size_t n,unsigned *kind)
{
    size_t best=0;
    for (unsigned i=0;id && i<id->count;i++) {
        size_t k=id->words[i].length;
        if (k>best && k<=n && ieq(s,id->words[i].text,k) && (k==n || !wordc(s[k]))) { best=k; *kind=id->words[i].kind; }
    }
    return best;
}

/* No control byte (the output never holds one, bundle.h). */
static int printable(const char *s,size_t n)
{
    for (size_t i=0;i<n;i++) if ((unsigned char)s[i]<32 || s[i]==127) return 0;
    return 1;
}
/* A known one-word name inside a word, at its start or end or at a change
 * of case, '_' or a digit: "MarioGame", "SuperMario64", "mario_rossi"; not
 * "marker" for an account "Mark". */
static int name_in_word(const struct hr_identity *id,const char *s,size_t n,unsigned *kind)
{
    for (unsigned i=0;id && i<id->count;i++) {
        size_t k=id->words[i].length;
        if (k>n || memchr(id->words[i].text,' ',k)) continue;
        for (size_t at=0;at+k<=n;at++) {
            if (!ieq(s+at,id->words[i].text,k)) continue;
            int start=!at || s[at-1]=='_' || digit(s[at-1]) || (lower_c((unsigned char)s[at-1]) && upper_c((unsigned char)s[at]));
            int end=at+k==n || s[at+k]=='_' || digit(s[at+k]) || (lower_c((unsigned char)s[at+k-1]) && upper_c((unsigned char)s[at+k]));
            if (start && end) { *kind=id->words[i].kind; return 1; }
        }
    }
    return 0;
}
/* A symbol of a binary: ASCII letters, digits and _ . @ ? $ : # - only. */
static int symbol_token(const char *s,size_t n)
{
    if (!n || n>96) return 0;
    for (size_t i=0;i<n;i++) if (!alnum(s[i]) && !strchr("_.@?$:#-",s[i])) return 0;
    return 1;
}
/* A known name inside a token ("LetteraMario", "mario_rossi"): anywhere
 * for names of four bytes or more, as a whole word for shorter ones (an
 * account "Ed" must not hide every symbol containing "ed"). */
static int has_identity(const struct hr_identity *id,const char *s,size_t n)
{
    for (unsigned i=0;id && i<id->count;i++) {
        size_t k=id->words[i].length;
        for (size_t at=0;at+k<=n;at++) {
            if (!ieq(s+at,id->words[i].text,k)) continue;
            if (k>=4 || ((!at || !alnum(s[at-1])) && (at+k==n || !alnum(s[at+k])))) return 1;
        }
    }
    return 0;
}

/* ---- scanning ---- */
static void value(struct st *x,const char *in,size_t n,size_t *at,unsigned kc,const char *key,size_t kl);
/* Scans in[from,to). Prose (value_mode 0) keeps its words; a value
 * (value_mode 1) keeps only code words, anything else is <text>. */
static void scan(struct st *x,const char *in,size_t from,size_t to,int value_mode)
{
    struct out *o=&x->o; struct hr_scrub_counts *c=x->c;
    for (size_t i=from;i<to && !o->full;) {
        const char *s=in+i; size_t left=to-i;
        int boundary=!i || !wordc(in[i-1]);
        unsigned char ch=(unsigned char)s[0];
        if (ch<32 || ch==127) { putc_(o,ch=='\t' ? ' ' : '?'); if (ch!='\t') c->kind[HR_SCRUB_CONTROL]++; i++; continue; }
        size_t m,kl=0,scheme=0; unsigned o4[4]; int keep=0; unsigned kind=0;
        if (!value_mode && boundary && (m=tag_at(s,left))) { put(o,s,m); x->record=tag_record(s,m); i+=m; continue; }
        if (!value_mode && boundary && in[i>0 ? i-1 : 0]!='.' && (m=key_at(s,left,&kl))) {
            put(o,s,m); i+=m;
            value(x,in,to,&i,key_class(s,kl,x->record),s,kl);
            continue;
        }
        if (boundary && (m=url_at(s,left,&scheme))) {
            put(o,s,scheme); puts_(o,"<url>"); c->kind[HR_SCRUB_URL]++; i+=m; continue;
        }
        if (boundary && (m=irc_at(s,left))) { puts_(o,"<handle>"); c->kind[HR_SCRUB_HANDLE]++; i+=m; continue; }
        int quote=ch=='"';   /* a quoted local part: "alice.smith"@example.com */
        if ((boundary || quote) && (!i || !local_c(in[i-1]) || quote) && (m=email_at(s,left))) {
            puts_(o,"<email>"); c->kind[HR_SCRUB_EMAIL]++; i+=m; continue;
        }
        if ((!i || (!local_c(in[i-1]) && in[i-1]!='@')) && (m=handle_at(s,left))) { puts_(o,"@<handle>"); c->kind[HR_SCRUB_HANDLE]++; i+=m; continue; }
        if (sep(ch) && (m=path_at(x,s,value_mode ? left : prose_path_end(s,left)))) { i+=m; continue; }
        if (sep(ch) && (!i || !wordc(in[i-1]) || in[i-1]==':') && (m=program_path_at(x,s,value_mode ? left : prose_path_end(s,left)))) { i+=m; continue; }
        if (boundary && (!i || (in[i-1]!=':' && in[i-1]!='-' && in[i-1]!='.' && !hexd(in[i-1]))) && (m=mac_at(s,left))) {
            puts_(o,"<mac>"); c->kind[HR_SCRUB_MAC]++; i+=m; continue;
        }
        if ((boundary || ch==':') && (!i || (in[i-1]!=':' && in[i-1]!='.' && !hexd(in[i-1]))) && (m=ipv6_at(s,left,&keep))) {
            if (keep) put(o,s,m); else { puts_(o,"<ipv6>"); c->kind[HR_SCRUB_ADDRESS]++; }
            i+=m; continue;
        }
        if (boundary && (!i || (in[i-1]!='.' && !digit(in[i-1]))) && (m=ipv4_at(s,left,o4))) {
            int quiet=(!o4[0] && !o4[1] && !o4[2] && !o4[3]) || o4[0]==127 || netmask(o4);
            if (quiet) put(o,s,m);
            else {
                int lan=o4[0]==10 || (o4[0]==172 && o4[1]>=16 && o4[1]<32) || (o4[0]==192 && o4[1]==168) ||
                        (o4[0]==169 && o4[1]==254) || (o4[0]==100 && o4[1]>=64 && o4[1]<128);
                puts_(o,lan ? "<lan-ip>" : "<ip>"); c->kind[HR_SCRUB_ADDRESS]++;
            }
            i+=m; continue;
        }
        if (boundary && (m=identity_at(x->id,s,left,&kind))) {
            static const char *const names[HR_ID_KINDS]={"<user>","<computer>","<network>"};
            puts_(o,names[kind]); c->kind[HR_SCRUB_IDENTITY]++; i+=m; continue;
        }
        if (boundary && (!i || (in[i-1]!='/' && in[i-1]!='\\' && in[i-1]!='.')) && (m=host_at(s,left,x->record!=REC_SYSTEM))) {
            puts_(o,"<host>"); c->kind[HR_SCRUB_HOST]++; i+=m; continue;
        }
        /* The rest of a word at once: a match starts only at a boundary. */
        size_t k=1;
        if (wordc(ch)) while (k<left && wordc(s[k]) && s[k]!='@') k++;
        if (wordc(ch) && boundary && name_in_word(x->id,s,k,&kind)) {
            static const char *const names[HR_ID_KINDS]={"<user>","<computer>","<network>"};
            puts_(o,names[kind]); c->kind[HR_SCRUB_IDENTITY]++;
        }
        else if (value_mode && wordc(ch) && boundary && !code_word(s,k)) { puts_(o,"<text>"); c->kind[HR_SCRUB_TEXT]++; }
        else put(o,s,k);
        i+=k;
    }
}
/* The value at in[*at] of a key of class kc; advances *at. */
static void value(struct st *x,const char *in,size_t n,size_t *at,unsigned kc,const char *key,size_t kl)
{
    struct out *o=&x->o; struct hr_scrub_counts *c=x->c;
    const char *v=in+*at; size_t vl=n-*at;
    int quoted=vl && (v[0]=='"' || v[0]=='\'');
    size_t open=quoted ? 1 : 0, close=0, extent;
    if (quoted) { close=1; while (close<vl && v[close]!=v[0]) close++; extent=close<vl ? close+1 : vl; }
    else {
        /* One token, or (keys of text, a path) the field up to the next key. */
        int wide=kc==K_TEXT || kc==K_USER || kc==K_HOST || kc==K_URL || kc==K_NETWORK || kc==K_INPUT || kc==K_REGISTER || kc==K_COUNT ||
                 (vl && (sep(v[0]) || (vl>2 && alpha(v[0]) && v[1]==':' && sep(v[2]))));
        extent=wide ? value_extent(v,vl) : 0;
        if (!wide) while (extent<vl && v[extent]!=' ') extent++;
        close=extent;
    }
    const char *body=v+open; size_t bl=(quoted ? close : extent)-open;
    if (bl>vl) bl=0;
    static const char *const placeholder[]={"","<text>","<user>","<host>","<url>","<network>","<mac>","<input>","<text>","","","<text>"};
    static const unsigned counter[]={HR_SCRUB_TEXT,HR_SCRUB_TEXT,HR_SCRUB_IDENTITY,HR_SCRUB_HOST,HR_SCRUB_URL,HR_SCRUB_IDENTITY,
        HR_SCRUB_MAC,HR_SCRUB_INPUT,HR_SCRUB_TEXT,HR_SCRUB_TEXT,HR_SCRUB_TEXT,HR_SCRUB_TEXT};
    int keep_raw=0, replace=0;
    switch (kc) {
    case K_INPUT: replace=bl>0; break;                       /* a key, a scan code: always */
    case K_TEXT: replace=!absent(body,bl); break;            /* typed text, titles, passwords: always */
    case K_USER: case K_NETWORK: replace=!absent(body,bl) && !(!quoted && numeric(body,bl,0)); break;
    case K_HOST: case K_URL: case K_MAC: replace=!absent(body,bl); break;
    case K_REGISTER: replace=!absent(body,bl) && !(!quoted && (x->record&REC_SYSTEM) && numeric(body,bl,1)); break;
    case K_COUNT: replace=!absent(body,bl) && !(!quoted && numeric(body,bl,1)); break;
    case K_HWID: keep_raw=(x->record&REC_DEVICE) && printable(v,extent); break;
    case K_SYMBOL: keep_raw=symbol_token(body,bl) && !quoted && !has_identity(x->id,body,bl); break;
    case K_VERSION: keep_raw=version_like(body,bl); break;
    default: break;
    }
    (void)key; (void)kl;
    if (replace) {
        if (quoted) putc_(o,v[0]);
        puts_(o,placeholder[kc]); c->kind[counter[kc]]++;
        if (quoted && close<vl) putc_(o,v[0]);
        *at+=extent; return;
    }
    if (keep_raw) { put(o,v,extent); *at+=extent; return; }
    /* Allow-list: a code token stays (known names replaced inside it), a
     * path or an address is filtered field-wide, anything else is <text>
     * keeping a file extension. */
    if (quoted) putc_(o,v[0]);
    int addressy=0; unsigned kind=0;
    for (size_t k=0;k<bl;k++) if (sep(body[k]) || body[k]=='@' || body[k]==':' || body[k]=='.') addressy=1;
    if (!bl) {}
    else if (identity_at(x->id,body,bl,&kind)==bl) {     /* the whole value is a known name */
        static const char *const names[HR_ID_KINDS]={"<user>","<computer>","<network>"};
        puts_(o,names[kind]); c->kind[HR_SCRUB_IDENTITY]++;
    }
    else if (addressy || code_token(body,bl)) scan(x,in,(size_t)(body-in),(size_t)(body-in)+bl,1);
    else {
        puts_(o,"<text>"); c->kind[HR_SCRUB_TEXT]++;
        size_t dot=bl; while (dot && body[dot-1]!='.' && body[dot-1]!=' ') dot--;
        if (dot && body[dot-1]=='.') put_extension(o,body,bl);
    }
    if (quoted && close<vl) putc_(o,v[0]);
    *at+=extent;
}

/* ---- known line formats ---- */
static int starts(const char *s,size_t n,const char *prefix) { size_t k=strlen(prefix); return n>=k && !memcmp(s,prefix,k); }
/* A program name from a crash report (fault-reporting: win32_crash.c
 * "Executable: %.63s", fault_text.h "Program: %.63s (PID ...)"): the name
 * of a program the user ran, possibly from a user folder. Replaced, the
 * extension kept; the boot log's start record (exe=<full path>, filtered by
 * folder) and the PID identify the program. */
static void program_name(struct st *x,const char *s,size_t n)
{
    while (n && s[n-1]==' ') n--;
    if (absent(s,n)) { put(&x->o,s,n); return; }
    size_t base=n; while (base && !sep(s[base-1])) base--;
    /* The shape of a code identifier ("hl.exe", "quake3.exe", "WA.EXE"),
     * no known name inside: the same rule as a name= value of a record. */
    if (!base && code_token(s,n) && !memchr(s,' ',n) && !memchr(s,',',n) && !has_identity(x->id,s,n)) { put(&x->o,s,n); return; }
    puts_(&x->o,"<program>"); put_extension(&x->o,s+base,n-base); x->c->kind[HR_SCRUB_PROGRAM]++;
}
/* Modules of the system (DLL, driver) keep their name; a program module is a program name. */
static void module_name(struct st *x,const char *s,size_t n)
{
    static const char *const system[]={"dll","drv","sys","vxd","ocx","cpl","acm","ax","tlb","386","nls",0};
    size_t dot=n; while (dot && s[dot-1]!='.') dot--;
    if (dot && dot<n && in_list(s+dot,n-dot,system) && symbol_token(s,n) && !has_identity(x->id,s,n)) { put(&x->o,s,n); return; }
    program_name(x,s,n);
}
static int crash_line(struct st *x,const char *in,size_t n)
{
    if (starts(in,n,"Executable: ")) { puts_(&x->o,"Executable: "); program_name(x,in+12,n-12); return 1; }
    if (starts(in,n,"Program: ")) {
        size_t end=9; while (end+6<=n && memcmp(in+end," (PID ",6)) end++;
        if (end+6>n) end=n;
        puts_(&x->o,"Program: "); program_name(x,in+9,end-9); scan(x,in,end,n,0); return 1;
    }
    if (starts(in,n,"Module: ")) {
        size_t end=8; while (end+3<=n && memcmp(in+end," + ",3)) end++;
        if (end+3>n) end=n;
        puts_(&x->o,"Module: "); module_name(x,in+8,end-8); scan(x,in,end,n,0); return 1;
    }
    return 0;
}
/* Area self-test reports (docs/design/area-selftest.md grammar): the check
 * and row identifiers are the model's own, kept as they are. */
static size_t selftest_line(struct st *x,const char *in,size_t n)
{
    unsigned words=0;
    if (starts(in,n,"CHECK ") || starts(in,n,"ROW ")) words=3;
    else if (starts(in,n,"SHOT ") || starts(in,n,"RUNNING ")) words=2;
    if (!words) return 0;
    size_t i=0;
    for (unsigned w=0;w<words && i<n;w++) {
        size_t start=i; while (i<n && in[i]!=' ') i++;
        size_t kl=0;
        if (w && key_at(in+start,i-start,&kl)) { i=start; break; }   /* "ROW menu=1 ...": a key, scanned below */
        while (i<n && in[i]==' ') i++;
    }
    for (size_t k=0;k<i;k++) if ((unsigned char)in[k]<32) return 0;
    put(&x->o,in,i); return i;
}
/* "[areatest] begin|end|phase|pid|heartbeat <check id>" (apps/areatest
 * mark(), games.inc): the model's own lower-case dotted identifier, kept
 * as it is. */
static size_t areatest_id(struct st *x,const char *in,size_t n)
{
    static const char *const verbs[]={"[areatest] begin ","[areatest] end ","[areatest] phase ","[areatest] pid ","[areatest] heartbeat ",0};
    for (unsigned v=0;verbs[v];v++) {
        size_t k=strlen(verbs[v]);
        if (!starts(in,n,verbs[v])) continue;
        size_t e=k; while (e<n && (lower_c((unsigned char)in[e]) || digit(in[e]) || in[e]=='.' || in[e]=='_' || in[e]=='-')) e++;
        if (e==k || (e<n && in[e]!=' ')) return 0;
        put(&x->o,in,e); x->record=REC_SYSTEM; return e;
    }
    return 0;
}
/* "Vendor: IBM" in the hardware report: a hardware label (report.c, in
 * English or the Italian catalog apps/hwreport/po/it.po) whose whole value
 * is a hardware identity string of this computer stays, even when a known
 * name equals it. Any other label ("Owner: IBM") is filtered as usual. */
static int hardware_line(struct st *x,const char *in,size_t n)
{
    static const char *const labels[]={"Vendor","Brand","Product","BIOS vendor","BIOS version","BIOS date","Adapter","Name", /* l10n-ignore: report.c labels matched in archive text */
        "Driver","Produttore","Marchio","Prodotto","Produttore del BIOS","Versione del BIOS","Data del BIOS","Scheda","Nome",0}; /* l10n-ignore: report.c labels matched in archive text */
    if (!x->id || !x->id->hardware_count) return 0;
    size_t colon=0; while (colon+1<n && colon<48 && !(in[colon]==':' && in[colon+1]==' ')) colon++;
    if (colon+1>=n || colon>=48 || !colon) return 0;
    size_t indent=0; while (indent<colon && in[indent]==' ') indent++;
    if (!in_list(in+indent,colon-indent,labels)) return 0;
    const char *v=in+colon+2; size_t vl=n-colon-2;
    while (vl && v[0]==' ') { v++; vl--; }
    while (vl && v[vl-1]==' ') vl--;
    for (unsigned i=0;i<x->id->hardware_count;i++)
        if (x->id->hardware[i].length==vl && !memcmp(x->id->hardware[i].text,v,vl)) {
            for (size_t k=0;k<n;k++) if ((unsigned char)in[k]<32 || in[k]==127) return 0;
            put(&x->o,in,n); return 1;
        }
    return 0;
}
/* The manifest formatter emits one record per line, printable strings without
 * escapes (hwmanifest.c str()). Keep JSON keys/structure out of prose matching,
 * and apply the same hardware-record policy as [pci]/[smbios] to their values.
 * This is deliberately not a whole-line exemption: reasons and other text
 * still pass through value(), including known names, paths and addresses. */
static int manifest_line(struct st *x,const char *in,size_t n)
{
    static const char *const records[]={"{\"schema\":", "\"build\":", "\"cpu\":", "\"memory\":", "\"smbios\":",
        "\"display\":", "\"network\":", "\"power\":", "\"inventory\":", "\"devices\":", "\"drivers\":",
        "\"failures\":", "{\"id\":", "{\"name\":", 0};
    int matched=0;
    for (unsigned i=0;records[i];i++) if (starts(in,n,records[i])) { matched=1; break; }
    if (!matched) return 0;
    /* Reject escape/control syntax before emitting anything. The generated
     * format never needs it; unrecognised input takes the normal filter. */
    for (size_t i=0;i<n;i++) if (in[i]=='\\' || (unsigned char)in[i]<32 || in[i]==127) return 0;
    /* Outside strings the formatter writes only punctuation, integers and
     * JSON literals. Do not copy arbitrary unquoted text on a lookalike line. */
    for (size_t i=0;i<n;) {
        if (in[i]=='"') {
            size_t end=i+1; while (end<n && in[end]!='"') end++;
            if (end==n) return 0;
            i=end+1;
        } else if (strchr("{}[],: -0123456789",in[i])) i++;
        else if (starts(in+i,n-i,"null") || starts(in+i,n-i,"true")) i+=4;
        else if (starts(in+i,n-i,"false")) i+=5;
        else return 0;
    }
    int bus=0;
    for (size_t i=0;i<n;i++)
        if (starts(in+i,n-i,"\"bus\":\"pci\"") || starts(in+i,n-i,"\"bus\":\"usb\"") ||
            starts(in+i,n-i,"\"bus\":\"legacy\"") || starts(in+i,n-i,"\"bus\":\"loader\"")) bus=1;
    int hardware=starts(in,n,"\"cpu\":") || starts(in,n,"\"smbios\":") || starts(in,n,"\"display\":") ||
        (starts(in,n,"{\"id\":") && bus);
    static const char *const identity[]={"vendor","product","brand","oem","name","manufacturer",
        "bios_vendor","bios_version","bios_date",0};
    static const char *const numbers[]={"vendor","device","subsystem_vendor","subsystem_device","revision","class","location",
        "flags","signature","extended_max","features_edx","features_ecx","pci_vendor","pci_device","vbe_version",
        "capabilities","kernel_elf_sha256","build_manifest_id","source_commit",0};
    static const char *const buses[]={"legacy","pci","loader","usb","unknown",0};
    const char *key=""; size_t kl=0;
    x->record=REC_SYSTEM;
    for (size_t i=0;i<n;) {
        if (in[i]!='"') { putc_(&x->o,in[i++]); continue; }
        size_t end=i+1; while (end<n && in[end]!='"') end++;
        if (end+1<n && in[end+1]==':') {
            key=in+i+1; kl=end-i-1; put(&x->o,in+i,end-i+2); i=end+2; continue;
        }
        const char *body=in+i+1; size_t bl=end-i-1;
        int hex=bl>0 && bl<=64;
        for (size_t k=0;hex && k<bl;k++) if (!hexd(body[k])) hex=0;
        int location=kl==8 && !memcmp(key,"location",8) && bl==7 && hexd(body[0]) && hexd(body[1]) &&
            body[2]==':' && hexd(body[3]) && hexd(body[4]) && body[5]=='.' && digit(body[6]);
        int bus_value=kl==3 && !memcmp(key,"bus",3) && in_list(body,bl,buses);
        if ((hardware && in_list(key,kl,identity)) || location || bus_value ||
            (in_list(key,kl,numbers) && hex) ||
            (kl==6 && !memcmp(key,"schema",6) && bl==20 && !memcmp(body,"ciukios-hwmanifest/1",20))) {
            put(&x->o,in+i,end-i+1); i=end+1;
        } else value(x,in,n,&i,key_class(key,kl,x->record),key,kl);
    }
    return 1;
}
/* Program output: a [console] line (stdout/stderr, devnodes.c) or a
 * "[user N]" line (sys_debug_write, core/syscall.c) that is not one of our
 * own records ("[console] [desktop] ...", "[user 97] [areatest] ...",
 * "[console] sectest ...") is what a program printed, possibly what the
 * user typed. */
static int structured_console(const char *s,size_t n)
{
    static const char *const tools[]={"sectest ","ciuki-update ",0};
    if (tag_at(s,n)) return 1;
    for (unsigned i=0;tools[i];i++) if (starts(s,n,tools[i])) return 1;
    return 0;
}

/* "[user 97] " and "[user 97 report] " (probes.c): a process's debug write. */
static size_t user_wrapper(const char *s,size_t n)
{
    if (n<9 || memcmp(s,"[user ",6) || !digit(s[6])) return 0;
    size_t i=6; while (i<n && i<16 && digit(s[i])) i++;
    if (i+8<=n && !memcmp(s+i," report",7)) i+=7;
    return i+1<n && s[i]==']' && s[i+1]==' ' ? i+2 : 0;
}
int hr_scrub_line(const struct hr_identity *id,const char *in,size_t n,char *outp,size_t cap,size_t *written,struct hr_scrub_counts *c)
{
    struct hr_scrub_counts ignored; if (!c) { memset(&ignored,0,sizeof(ignored)); c=&ignored; }
    if (!written || (!outp && cap) || (n && !in)) return -EINVAL;
    struct st x={id,{outp,0,cap,0},c,0};
    size_t i=0;
    while (n-i>=11 && !memcmp(in+i,"[blackbox] ",11)) { put(&x.o,in+i,11); i+=11; }
    size_t wrapper=n-i>=10 && !memcmp(in+i,"[console] ",10) ? 10 : user_wrapper(in+i,n-i);
    if (wrapper) {
        put(&x.o,in+i,wrapper); i+=wrapper;
        if (!structured_console(in+i,n-i)) {
            char note[48]; snprintf(note,sizeof(note),"<program output, %zu bytes>",n-i);
            puts_(&x.o,note); c->kind[HR_SCRUB_TEXT]++;
            i=n;
        }
    }
    if (i==0 && !tag_at(in,n)) {
        if (crash_line(&x,in,n) || hardware_line(&x,in,n) || manifest_line(&x,in,n)) i=n;
        else i=selftest_line(&x,in,n);
    } else if (i<n) i+=areatest_id(&x,in+i,n-i);
    if (i<n) scan(&x,in,i,n,0);
    if (x.o.full) { *written=0; return -ENOSPC; }
    c->lines++; *written=x.o.n; return 0;
}

int hr_scrub_text(const struct hr_identity *id,const char *in,size_t n,char *out,size_t cap,size_t *written,struct hr_scrub_counts *c)
{
    if (!written || !out || cap<128 || (n && !in)) return -EINVAL;
    static const char marker[]="[... collection limit reached: the rest of this file is not included ...]\n"; /* l10n-ignore: archive text */
    size_t used=0, reserve=sizeof(marker);
    for (size_t at=0;at<n;) {
        size_t end=at; while (end<n && in[end]!='\n') end++;
        size_t stop=end; if (stop>at && in[stop-1]=='\r') stop--;
        size_t got=0;
        int e=cap-reserve>used+1 ? hr_scrub_line(id,in+at,stop-at,out+used,cap-reserve-used-1,&got,c) : -ENOSPC;
        if (e==-ENOSPC) {
            memcpy(out+used,marker,sizeof(marker)-1); used+=sizeof(marker)-1;
            *written=used; return -EFBIG;
        }
        if (e) { *written=used; return e; }
        used+=got; out[used++]='\n';
        at=end<n ? end+1 : end;
    }
    *written=used; return 0;
}
