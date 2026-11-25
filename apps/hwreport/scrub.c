/* SPDX-License-Identifier: MIT
 * fx-testerlogs privacy filter (bundle.h). A redaction filter, not the
 * whitelist of CIUKIREP.TXT (report.c log_text): the tester's logs must stay
 * diagnostic, so every record is kept and only what identifies the person,
 * the machine's name, its network or what was typed is replaced:
 *   known names (users, profile folders, computer, workgroup, shares)  <user> <computer> <network>
 *   profile paths and names of files under user folders                Users\<user>\<name>.ext
 *   IPv4 (private and public), IPv6 and MAC addresses                   <lan-ip> <ip> <ipv6> <mac>
 *   e-mail, IRC prefixes, Telegram/@ handles                            <email> <handle>
 *   URLs and Internet host names                                        http://<url> <host>
 *   values of keys that carry typed or personal text                    title=<text> label=<text>
 * Loopback, unspecified and netmask addresses, record tags ([ata]) and key
 * names stay: they are not personal and the records stay readable. */
#include "bundle.h"
#include <errno.h>
#include <string.h>

/* MANIFEST.TXT counter keys. */
const char *const hr_scrub_names[HR_SCRUB_KINDS]={"names","user_paths","ip_addresses","mac_addresses","email_addresses",
    "urls","host_names","irc_telegram_ids","typed_text","control_bytes"};

static int lower(int c) { return c>='A' && c<='Z' ? c+32 : c; }
static int digit(int c) { return c>='0' && c<='9'; }
static int alpha(int c) { return (c>='a' && c<='z') || (c>='A' && c<='Z'); }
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
int hr_identity_add(struct hr_identity *id,unsigned kind,const char *text)
{
    if (!id || kind>=HR_ID_KINDS || !text) return -EINVAL;
    while (*text==' ') text++;
    size_t n=strlen(text); while (n && (text[n-1]==' ' || text[n-1]=='\r' || text[n-1]=='\n')) n--;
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
enum { V_KEEP, V_TEXT, V_USER, V_HOST, V_URL, V_NETWORK, V_DATA, V_VERSION };
static unsigned key_class(const char *k,size_t n)
{
    static const char *const text[]={"title","caption","text","typed","input","query","search","cmd","command","cmdline",
        "commandline","args","argv","arg","argument","arguments","subject","body","message","msg","password","passwd","pass",
        "pwd","secret","token","cookie","comment","description","desc","label","volume","serial","serialno","clipboard",
        "selection","document","window_title","wintitle","string",0};
    static const char *const user[]={"user","username","login","account","nick","nickname","realname","fullname",
        "sender","recipient","email","mail","from_user","owner_name","logon",0};
    static const char *const host[]={"host","hostname","server","domain","computer","computername","workgroup","fqdn","dnsname",0};
    static const char *const url[]={"url","uri","href","referer","referrer",0};
    static const char *const network[]={"ssid","essid","bssid","wlan","wifi","share","sharename",0};
    static const char *const data[]={"bytes","report","scancode","scan","set1","keycode","vk","char","chars","key","keys","ascii",0};
    static const char *const version[]={"version","ver","build","release","firmware","bios","vbe",0};
    if (in_list(k,n,text)) return V_TEXT;
    if (in_list(k,n,user)) return V_USER;
    if (in_list(k,n,host)) return V_HOST;
    if (in_list(k,n,url)) return V_URL;
    if (in_list(k,n,network)) return V_NETWORK;
    if (in_list(k,n,data)) return V_DATA;
    if (in_list(k,n,version)) return V_VERSION;
    return V_KEEP;
}
/* A value of a redacted key that is a hardware number, not text: decimal
 * (signed, "3/12", "1024x768", "12.5"), 0x-prefixed hex, or (text and data
 * keys only) a hex word with a digit ("4bcc8000"). [pci] command=0147,
 * [3d] token=12, [3d] user=40 and [ec] volume=7 stay diagnostic; a name
 * such as "Ada" never matches (no digit). Hex words only for register-like
 * keys: a title or a typed text keeps no exception but a plain number. */
static size_t ipv4_at(const char *,size_t,unsigned [4]);
static size_t mac_at(const char *,size_t);
static int code_like(const char *v,size_t n,int hex_words)
{
    unsigned octets[4];
    if (!n || n>24 || ipv4_at(v,n,octets)==n || mac_at(v,n)==n) return 0; /* addresses are not counters */
    if (n>2 && v[0]=='0' && (v[1]=='x' || v[1]=='X')) {
        for (size_t i=2;i<n;i++) if (!hexd(v[i])) return 0;
        return 1;
    }
    size_t i=0, digits=0; int numeric=1;
    if (v[0]=='-' || v[0]=='+') i++;
    if (i<n && !digit(v[i])) numeric=0;
    for (size_t k=i;numeric && k<n;k++) {
        if (digit(v[k])) digits++;
        else if (!strchr("./:x",v[k])) numeric=0;
    }
    if (numeric && digits) return 1;
    if (!hex_words || n<2 || n>16) return 0;
    digits=0;
    for (size_t k=0;k<n;k++) { if (!hexd(v[k])) return 0; digits+=digit(v[k]); }
    return digits>0;
}
/* Extent of a redacted unquoted value: up to the next " key=" or "[tag",
 * or the end (a value with spaces, such as a window title, is taken whole). */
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
static int local_c(int c) { return alnum(c) || c=='.' || c=='_' || c=='%' || c=='+' || c=='-'; }
static size_t domain_at(const char *s,size_t n,int need_tld)
{
    static const char *const tlds[]={"com","net","org","edu","gov","mil","int","info","biz","name","pro","io","me","co","tv",
        "cc","us","uk","de","it","fr","es","nl","eu","ch","at","be","pl","ru","jp","cn","br","au","ca","se","no","dk","fi",
        "pt","gr","cz","hu","ro","sk","ie","nz","za","in","mx","ar","kr","tw","hk","lan","local","home","arpa","onion","xyz",
        "online","site","top","dev","app","club","museum","coop","aero","mobi","asia","tel","travel","jobs","cat",0};
    size_t i=0,labels=0,last=0;
    for (;;) {
        size_t start=i;
        while (i<n && (alnum(s[i]) || s[i]=='-')) i++;
        if (i==start || i-start>63) return 0;
        labels++; last=start;
        if (i+1<n && s[i]=='.' && alnum(s[i+1])) { i++; continue; }
        break;
    }
    if (labels<2) return 0;
    size_t tl=i-last;
    for (size_t k=last;k<i;k++) if (!alpha(s[k])) return 0;
    if (tl<2) return 0;
    if (need_tld && !in_list(s+last,tl,tlds)) return 0;
    if (i<n && (wordc(s[i]) || s[i]=='@')) return 0;
    return i;
}
static size_t email_at(const char *s,size_t n)
{
    size_t i=0; while (i<n && i<65 && local_c(s[i])) i++;
    if (!i || i>=n || s[i]!='@' || s[0]=='.') return 0;
    size_t d=domain_at(s+i+1,n-i-1,0);
    return d ? i+1+d : 0;
}
/* IRC prefix "nick!user@host" (RFC 2812 section 2.3.1). */
static size_t irc_at(const char *s,size_t n)
{
    size_t i=0;
    while (i<n && i<31 && (alnum(s[i]) || strchr("-_[]\\`^{}|",s[i]))) i++;
    if (!i || i>=n || s[i]!='!') return 0;
    size_t j=i+1; while (j<n && j-i<64 && (local_c(s[j]) || s[j]=='~')) j++;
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
static size_t mac_at(const char *s,size_t n)
{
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
static size_t ipv6_at(const char *s,size_t n,int *keep)
{
    size_t i=0; unsigned colons=0,run=0,groups=0; int pair=0,any=0;
    while (i<n && (hexd(s[i]) || s[i]==':')) {
        if (s[i]==':') {
            colons++;
            if (i+1<n && s[i+1]==':') { if (pair) return 0; pair=1; }
            run=0;
        } else { if (++run>4) return 0; if (run==1) groups++; any=1; }
        i++;
    }
    if (!any || colons<2 || (!pair && colons!=7) || colons>7) return 0;
    if (i<n && (wordc(s[i]) || s[i]=='.')) return 0;
    *keep=(i==3 && s[0]==':' && s[1]==':' && s[2]=='1') || i==2;
    (void)groups; return i;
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
/* Profile anchors: the next component is an account's folder. */
static const char *const user_anchors[]={"/ciukios/users/","/documents and settings/","/windows/profiles/","/profiles/","/users/","/home/",0};
/* Shared and personal data folders: what follows are the user's files. */
static const char *const data_anchors[]={"/ciukios/shared/documents/","/shared/documents/","/shared/desktop/","/my documents/","/documents/",0};
static const char *const kept_folders[]={"desktop","documents","my documents","pictures","my pictures","music","my music", /* l10n-ignore: folder names matched in English log text */
    "videos","my videos","downloads","appdata","application data","local","local settings","roaming","temp","start menu", /* l10n-ignore: folder names matched in English log text */
    "programs","startup","favorites","templates","settings","registry","restart","saves","selftest","shared","cookies",
    "history","recent","sendto","nethood","printhood","temporary internet files","default","default user","all users","public",0}; /* l10n-ignore: folder names matched in English log text */
/* Where a path stops. Spaces belong to the name (My Documents, "letter to
 * Anna.doc") unless a "key=", a tag or a bracket follows, or the name before
 * the space already ends in an extension ("note.txt opened"). */
static int has_extension(const char *s,size_t from,size_t to)
{
    size_t dot=to; while (dot>from && s[dot-1]!='.' && !sep(s[dot-1])) dot--;
    if (dot<=from+1 || s[dot-1]!='.' || to-dot<1 || to-dot>4) return 0;
    for (size_t k=dot;k<to;k++) if (!alnum(s[k])) return 0;
    return 1;
}
static int path_end(const char *s,size_t n,size_t i,size_t component)
{
    if (i>=n) return 1;
    char c=s[i];
    if (c=='"' || c=='\'' || c=='<' || c=='>' || c=='|' || c=='*' || c=='?' || c==',' || c==';' || c==')' || c==']' ||
        c==':' || c=='=' || (unsigned char)c<32) return 1;
    if (c==' ') {
        if (has_extension(s,component,i)) return 1;
        size_t j=i; while (j<n && s[j]==' ') j++;
        size_t kl=0;
        return j==n || key_at(s+j,n-j,&kl) || tag_at(s+j,n-j) || s[j]=='(' || s[j]=='[';
    }
    return 0;
}
/* At a separator: a user-folder path. Writes the filtered path, returns the input consumed. */
static size_t path_at(const char *s,size_t n,struct out *o,struct hr_scrub_counts *c)
{
    size_t anchor=0; int user=0;
    for (unsigned i=0;user_anchors[i] && !anchor;i++) { size_t k=strlen(user_anchors[i]); if (n>k && ieq(s,user_anchors[i],k)) { anchor=k; user=1; } }
    for (unsigned i=0;data_anchors[i] && !anchor;i++) { size_t k=strlen(data_anchors[i]); if (n>k && ieq(s,data_anchors[i],k)) anchor=k; }
    if (!anchor || path_end(s,n,anchor,anchor) || sep(s[anchor])) return 0;
    put(o,s,anchor);
    size_t i=anchor; int first=1, changed=0;
    while (!path_end(s,n,i,i)) {
        size_t start=i;
        while (!path_end(s,n,i,start) && !sep(s[i])) i++;
        size_t length=i-start; int last=path_end(s,n,i,start) || (i+1<n && path_end(s,n,i+1,i+1));
        if (!length) { if (i<n && sep(s[i])) { putc_(o,s[i]); i++; continue; } break; }
        if (in_list(s+start,length,kept_folders)) put(o,s+start,length);
        else if (first && user) { puts_(o,"<user>"); changed=1; }
        else {
            puts_(o,"<name>"); changed=1;
            if (last && has_extension(s,start,start+length)) {
                size_t dot=start+length; while (s[dot-1]!='.') dot--;
                put(o,s+dot-1,start+length-dot+1);
            }
        }
        first=0;
        if (i>=n || !sep(s[i])) break;          /* the name ended the path */
        putc_(o,s[i]); i++;
        if (path_end(s,n,i,i)) break;           /* a trailing separator */
    }
    if (changed) c->kind[HR_SCRUB_PATH]++;
    return i;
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

int hr_scrub_line(const struct hr_identity *id,const char *in,size_t n,char *outp,size_t cap,size_t *written,struct hr_scrub_counts *c)
{
    struct hr_scrub_counts ignored; if (!c) { memset(&ignored,0,sizeof(ignored)); c=&ignored; }
    if (!written || (!outp && cap) || (n && !in)) return -EINVAL;
    struct out o={outp,0,cap,0};
    unsigned value_class=V_KEEP;   /* the key whose value is being scanned */
    for (size_t i=0;i<n && !o.full;) {
        const char *s=in+i; size_t left=n-i;
        int boundary=!i || !wordc(in[i-1]);
        unsigned char ch=(unsigned char)s[0];
        if (ch==' ') value_class=V_KEEP;
        if (ch<32 || ch==127) { putc_(&o,ch=='\t' ? ' ' : '?'); if (ch!='\t') c->kind[HR_SCRUB_CONTROL]++; i++; continue; }
        size_t m,kl=0,scheme=0; unsigned o4[4]; int keep=0; unsigned kind=0;
        if (boundary && (m=tag_at(s,left))) { put(&o,s,m); i+=m; continue; }
        if (boundary && in[i>0 ? i-1 : 0]!='.' && (m=key_at(s,left,&kl))) {
            put(&o,s,m); i+=m; value_class=key_class(s,kl);
            if (value_class==V_KEEP || value_class==V_VERSION) continue;
            const char *v=in+i; size_t vl=n-i, extent;
            static const char *const placeholder[]={"","<text>","<user>","<host>","<url>","<network>","<text>",""};
            static const unsigned counter[]={0,HR_SCRUB_TEXT,HR_SCRUB_IDENTITY,HR_SCRUB_HOST,HR_SCRUB_URL,HR_SCRUB_IDENTITY,HR_SCRUB_TEXT,0};
            if (vl && (v[0]=='"' || v[0]=='\'')) {
                size_t close=1; while (close<vl && v[close]!=v[0]) close++;
                extent=close<vl ? close+1 : vl;
                if (extent<=2) { put(&o,v,extent); i+=extent; continue; }
                putc_(&o,v[0]); puts_(&o,placeholder[value_class]); if (close<vl) putc_(&o,v[0]);
            } else {
                extent=value_extent(v,vl);
                /* A count (bytes=4096) or register value stays; report bytes ("00 00 04") do not. */
                static const char *const registers[]={"command","cmd","token","desc","report","input","serial","volume",
                    "key","keys","bytes","scancode","scan","set1","keycode","vk","char","chars","ascii","string",0};
                if (!memchr(v,' ',extent) && code_like(v,extent,in_list(in+i-kl-1,kl,registers))) {
                    put(&o,v,extent); i+=extent; value_class=V_KEEP; continue;
                }
                if (!extent) continue;
                if ((extent==1 && (v[0]=='-' || v[0]=='0')) || (extent==4 && ieq(v,"none",4)) || (extent==7 && ieq(v,"unknown",7))) {
                    put(&o,v,extent); i+=extent; continue; /* absent values are not personal */
                }
                puts_(&o,placeholder[value_class]);
            }
            c->kind[counter[value_class]]++; i+=extent; value_class=V_KEEP; continue;
        }
        if (boundary && (m=url_at(s,left,&scheme))) {
            put(&o,s,scheme); puts_(&o,"<url>"); c->kind[HR_SCRUB_URL]++; i+=m; continue;
        }
        if (boundary && (m=irc_at(s,left))) { puts_(&o,"<handle>"); c->kind[HR_SCRUB_HANDLE]++; i+=m; continue; }
        if (boundary && (!i || !local_c(in[i-1])) && (m=email_at(s,left))) { puts_(&o,"<email>"); c->kind[HR_SCRUB_EMAIL]++; i+=m; continue; }
        if ((!i || (!local_c(in[i-1]) && in[i-1]!='@')) && (m=handle_at(s,left))) { puts_(&o,"@<handle>"); c->kind[HR_SCRUB_HANDLE]++; i+=m; continue; }
        if (sep(ch) && (m=path_at(s,left,&o,c))) { i+=m; continue; }
        if (boundary && (!i || (in[i-1]!=':' && in[i-1]!='-' && !hexd(in[i-1]))) && (m=mac_at(s,left))) {
            puts_(&o,"<mac>"); c->kind[HR_SCRUB_MAC]++; i+=m; continue;
        }
        if ((boundary || ch==':') && (!i || (in[i-1]!=':' && in[i-1]!='.' && !hexd(in[i-1]))) && (m=ipv6_at(s,left,&keep))) {
            if (keep) put(&o,s,m); else { puts_(&o,"<ipv6>"); c->kind[HR_SCRUB_ADDRESS]++; }
            i+=m; continue;
        }
        if (boundary && value_class!=V_VERSION && (!i || (in[i-1]!='.' && !digit(in[i-1]))) && (m=ipv4_at(s,left,o4))) {
            int quiet=(!o4[0] && !o4[1] && !o4[2] && !o4[3]) || o4[0]==127 || netmask(o4);
            if (quiet) put(&o,s,m);
            else {
                int lan=o4[0]==10 || (o4[0]==172 && o4[1]>=16 && o4[1]<32) || (o4[0]==192 && o4[1]==168) ||
                        (o4[0]==169 && o4[1]==254) || (o4[0]==100 && o4[1]>=64 && o4[1]<128);
                puts_(&o,lan ? "<lan-ip>" : "<ip>"); c->kind[HR_SCRUB_ADDRESS]++;
            }
            i+=m; continue;
        }
        if (boundary && (m=identity_at(id,s,left,&kind))) {
            static const char *const names[HR_ID_KINDS]={"<user>","<computer>","<network>"};
            puts_(&o,names[kind]); c->kind[HR_SCRUB_IDENTITY]++; i+=m; continue;
        }
        if (boundary && (!i || (in[i-1]!='/' && in[i-1]!='\\' && in[i-1]!='.')) && (m=domain_at(s,left,1))) {
            puts_(&o,"<host>"); c->kind[HR_SCRUB_HOST]++; i+=m; continue;
        }
        /* Copy the rest of a word at once: a match starts only at a boundary. */
        size_t k=1;
        if (wordc(ch)) while (k<left && wordc(s[k]) && s[k]!='@') k++;
        put(&o,s,k); i+=k;
    }
    if (o.full) { *written=0; return -ENOSPC; }
    c->lines++; *written=o.n; return 0;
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
