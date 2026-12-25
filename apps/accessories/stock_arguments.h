/* Private Windows stock-launcher grammar. No CRT imports (PE /nodefaultlib).
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_STOCK_ARGUMENTS_H
#define CIUKI_STOCK_ARGUMENTS_H
#ifndef STOCK_MODE
#define STOCK_MODE 0
#endif
static int stock_equal(const char *a,const char *b)
{
    while (*a && *b) {
        char x=*a++,y=*b++;
        if(x>='A'&&x<='Z')x+=32;
        if(y>='A'&&y<='Z')y+=32;
        if(x!=y)return 0;
    }
    return !*a && !*b;
}
static char stock_words[32767];
static char *stock_argv[32];
static int stock_split(const char *s)
{
    unsigned at=0,n=0;
    while (*s) {
        while(*s==' '||*s=='\t')s++;
        if(!*s)break;
        if(n==32)return -1;
        stock_argv[n++]=stock_words+at;
        int quote=0;
        while(*s && (quote || (*s!=' '&&*s!='\t'))) {
            unsigned slashes=0;
            while(*s=='\\'){slashes++;s++;}
            if(*s=='"') {
                for(unsigned i=0;i<slashes/2;i++)stock_words[at++]='\\';
                if(slashes&1)stock_words[at++]='"';
                else if(quote && s[1]=='"'){stock_words[at++]='"';s++;}
                else quote=!quote;
                s++;
            } else {
                while(slashes--)stock_words[at++]='\\';
                if(*s && (quote || (*s!=' '&&*s!='\t')))stock_words[at++]=*s++;
            }
        }
        if(quote)return -1;
        stock_words[at++]=0;
    }
    return (int)n;
}
/* Quote one decoded argument by the CRT backslash/quote rules. */
static int stock_quote(unsigned *at,const char *word)
{
    if(!append(at," \""))return 0;
    while(*word) {
        unsigned n=0;
        while(*word=='\\'){n++;word++;}
        unsigned count=(*word=='"'||!*word)?n*2:n;
        while(count--)if(!append(at,"\\"))return 0;
        if(*word=='"' && !append(at,"\\"))return 0; /* l10n-ignore: CRT quote/backslash syntax, no UI text */
        if(*word){char c[2]={*word++,0};if(!append(at,c))return 0;}
    }
    return append(at,"\"");
}
static char stock_path[32767], stock_selection[32767];
static const char *stock_native(const char *s)
{
    unsigned at=0;
    char d=(char)(s[0]|32);
    if(d>='a'&&d<='z'&&s[1]==':' && (!s[2]||s[2]=='\\'||s[2]=='/')) {
        if(d!='c') {
            const char *prefix="/mnt/";
            while(*prefix)stock_path[at++]=*prefix++;
            stock_path[at++]=d;
        }
        stock_path[at++]='/';s+=2;
        while(*s=='/'||*s=='\\')s++;
    } else if(s[0]!='/' || s[1]=='/') return 0;
    /* Clamp parent components at this drive's root, as du_native_path does.
     * This launcher has no CRT, so keep the bounded byte operations local. */
    unsigned root=at;
    if(!root){stock_path[at++]='/';root=at;}
    while(*s) {
        while(*s=='/'||*s=='\\')s++;
        const char *part=s;
        while(*s&&*s!='/'&&*s!='\\')s++;
        unsigned n=(unsigned)(s-part);
        if(!n||(n==1&&part[0]=='.'))continue;
        if(n==2&&part[0]=='.'&&part[1]=='.') {
            while(at>root&&stock_path[at-1]!='/')at--;
            if(at>root)at--;
            continue;
        }
        if(at>root){if(at+1>=sizeof(stock_path))return 0;stock_path[at++]='/';}
        if(n>=sizeof(stock_path)-at)return 0;
        while(n--)stock_path[at++]=*part++;
    }
    stock_path[at]=0;
    return stock_path;
}
/* 0 success, Win32 error otherwise. Custom grammars never pass unknown
 * switches as native paths. Generic document launchers preserve the tail. */
static unsigned stock_arguments(unsigned *at,const char *tail)
{
    if(!STOCK_MODE || STOCK_MODE==5) {
        if(STOCK_MODE==5 && !append(at," --windows"))return 206;
        return !*tail || (append(at," ")&&append(at,tail)) ? 0 : 206;
    }
    int n=stock_split(tail);
    if(n<0)return 87;
    if(STOCK_MODE==1) {
        if(!n)return 0;
        if(n!=1)return 87;
        static const struct {const char *name,*panel;} panels[]={
            {"desk.cpl","display"},{"desktop","display"},{"color","display"},
            {"sysdm.cpl","system"},{"timedate.cpl","datetime"},{"date/time","datetime"},
            {"intl.cpl","regional"},{"international","regional"},
            {"main.cpl","mouse"},{"mouse","mouse"},{"keyboard","keyboard"},
            {"printers","printers"},{"mmsys.cpl","multimedia"},{"joy.cpl","joystick"},
            {"inetcpl.cpl","internet"},{"appwiz.cpl","programs"},{"powercfg.cpl","power"},
            {"access.cpl","access"},{"netcpl.cpl","network"},{"telephon.cpl","telephony"}
        };
        const char *name=stock_argv[0];
        /* Alias names can contain '/', notably DATE/TIME. */
        for(unsigned i=0;i<sizeof(panels)/sizeof(*panels);i++)if(stock_equal(name,panels[i].name))
            return append(at," --panel=")&&append(at,panels[i].panel)?0:206;
        /* An absolute CPL path still selects its basename. */
        for(const char *p=name;*p;p++)if(*p=='/'||*p=='\\')name=p+1;
        for(unsigned i=0;i<sizeof(panels)/sizeof(*panels);i++)if(stock_equal(name,panels[i].name))
            return append(at," --panel=")&&append(at,panels[i].panel)?0:206;
        return 87;
    }
    if(STOCK_MODE==2) {
        int explore=0,select=0;const char *path=0;
        /* Commas separate Explorer switches, but commas inside the final
         * path are file-name characters. Quoting was decoded only once. */
        for(int i=0;i<n;i++) {
            const char *p=stock_argv[i];
            while(*p=='/') {
                const char *end=p;while(*end && *end!=',')end++;
                unsigned len=(unsigned)(end-p);
                if(len==2 && (p[1]=='e'||p[1]=='E'))explore=1;
                else if(len==2 && (p[1]=='n'||p[1]=='N'))explore=-1;
                else if(len==7 && (p[1]=='s'||p[1]=='S') &&
                        (p[2]=='e'||p[2]=='E') && (p[3]=='l'||p[3]=='L') &&
                        (p[4]=='e'||p[4]=='E') && (p[5]=='c'||p[5]=='C') &&
                        (p[6]=='t'||p[6]=='T'))select=1;
                else return 87;
                p=*end?end+1:end;
            }
            if(*p){if(path)return 87;path=p;}
        }
        if(select&&!path)return 87;
        if(explore&&!append(at,explore>0?" --explore":" --open"))return 206;
        if(path) {
            const char *native=stock_native(path);if(!native)return 87;
            if(select) {
                const char *prefix="--select=";unsigned k=0;
                while(*prefix)stock_selection[k++]=*prefix++;
                while(*native){if(k+1>=sizeof(stock_selection))return 206;stock_selection[k++]=*native++;}
                stock_selection[k]=0;
                if(!stock_quote(at,stock_selection))return 206;
            } else if(!stock_quote(at,native))return 206;
        }
        return 0;
    }
#if STOCK_MODE==3
    /* fx-win16beta round 3: "scandskw [drive:] [/A] [/N] [/P]" (Windows 98 Resource Kit chapter 10): one or more
     * drives, /A or /All for every local nonremovable hard disk (GetDriveType DRIVE_FIXED), /N or /NonInteractive,
     * /P or /Preview, each switch once. Windows 98 SE's SCANDSKW.EXE also takes /SILENT, which only suppresses its
     * own FAh/FBh message boxes; this launcher shows none. Its OLDFS, SAGESET:n and SAGERUN:n stay invalid (FFh):
     * SHELL.401 refuses the System Agent settings sets too. A: and B: go to ScanDisk, which answers FDh for a drive it
     * cannot check. Drives are a mask, as SHCheckDrive's, so a repeated drive is checked once. */
    unsigned drives=0;int all=0,noninteractive=0,preview=0,silent=0;
    for(int i=0;i<n;i++) {
        const char *p=stock_argv[i];char d=(char)(p[0]|32);
        if(d>='a'&&d<='z'&&p[1]==':'&&!p[2])drives|=1u<<(d-'a');
        else if(!all && (stock_equal(p,"/a")||stock_equal(p,"/all")))all=1;
        else if(!noninteractive && (stock_equal(p,"/n")||stock_equal(p,"/noninteractive")))noninteractive=1;
        else if(!preview && (stock_equal(p,"/p")||stock_equal(p,"/preview")))preview=1;
        else if(!silent && stock_equal(p,"/silent"))silent=1;
        else return 87;
    }
    if(all) {
        DWORD present=GetLogicalDrives();
        for(unsigned d=0;d<26;d++) {
            char root[4]={(char)('A'+d),':','\\',0};
            if((present&(1u<<d)) && GetDriveTypeA(root)==3)drives|=1u<<d;
        }
    }
    if(preview&&!append(at," --preview"))return 206;
    if(noninteractive&&!append(at," --noninteractive"))return 206;
    for(unsigned d=0;d<26;d++) {
        char root[8]={'/','m','n','t','/',(char)('a'+d),'/',0};
        if((drives&(1u<<d)) && !stock_quote(at,d==2?"/":root))return 206;
    }
#else
    char drive=0;
    for(int i=0;i<n;i++) {
        const char *p=stock_argv[i];char d=(char)(p[0]|32);
        if(d>='c'&&d<='z'&&p[1]==':'&&!p[2]&&!drive)drive=d;
        else return 87;
    }
    if(!append(at," --disk-tool=defrag"))return 206;
    if(drive){char d[3]={':',(char)(drive-32),0};if(!append(at,d))return 206;}
#endif
    return 0;
}
#endif
