/* fx-bc-net7 (AX-14): production WSH .url/.wsh files, host switches, //H,
 * usage and the Settings dialog template, with deterministic Win32 fakes.
 * Built with -fshort-wchar (WCHAR literals are UTF-16). MIT */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
typedef uint16_t WCHAR;typedef int32_t LONG,HRESULT;typedef uint32_t DWORD,UINT;typedef int BOOL;typedef uint16_t WORD,LANGID;
typedef void *HKEY,*HANDLE;typedef uint8_t BYTE;typedef short VARIANT_BOOL;typedef intptr_t INT_PTR;
#define CIUKI_WSH_OPTIONS_HOST
#define CIUKI_WSH_SETTINGS_HOST
#define CSCRIPT_BUILD
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define TRUE 1
#define FALSE 0
#define VARIANT_TRUE -1
#define VARIANT_FALSE 0
#define S_OK 0
#define E_INVALIDARG ((HRESULT)0x80070057)
#define HKEY_CURRENT_USER ((HKEY)1)
#define HKEY_CLASSES_ROOT ((HKEY)3)
#define KEY_QUERY_VALUE 1
#define KEY_SET_VALUE 2
#define REG_SZ 1
#define REG_DWORD 4
#define MAX_PATH 260
#define CP_ACP 0
#define GENERIC_READ 0x80000000u
#define FILE_SHARE_READ 1
#define OPEN_EXISTING 3
#define FILE_ATTRIBUTE_NORMAL 0x80
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define INVALID_FILE_ATTRIBUTES 0xffffffffu
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define STD_ERROR_HANDLE ((DWORD)-12)
#define LOWORD(l) ((WORD)((DWORD)(l) & 0xffff))
#define HIWORD(l) ((WORD)((DWORD)(l) >> 16))
#define DS_MODALFRAME 0x80L
#define DS_SETFONT 0x40L
#define DS_CENTER 0x800L
#define WS_POPUP 0x80000000L
#define WS_CAPTION 0x00C00000L
#define WS_SYSMENU 0x00080000L
#define WS_CHILD 0x40000000L
#define WS_VISIBLE 0x10000000L
#define WS_TABSTOP 0x00010000L
#define WS_BORDER 0x00800000L
#define BS_PUSHBUTTON 0
#define BS_DEFPUSHBUTTON 1
#define BS_AUTOCHECKBOX 3
#define SS_LEFT 0
#define ES_LEFT 0
#define ES_NUMBER 0x2000
#define IDOK 1
#define IDCANCEL 2
static VARIANT_BOOL wshInteractive=VARIANT_TRUE;
static WCHAR scriptFullName[MAX_PATH];
static LANGID language=0x409;
static LANGID GetUserDefaultUILanguage(void){return language;}
static size_t wcslen(const WCHAR *s){size_t n=0;while(s[n])n++;return n;}
static int wcsicmp(const WCHAR *a,const WCHAR *b){for(;;a++,b++){unsigned x=*a,y=*b;if(x>='A'&&x<='Z')x+=32;if(y>='A'&&y<='Z')y+=32;if(x!=y||!x)return (int)x-(int)y;}}
static WCHAR *wcscpy(WCHAR *d,const WCHAR *s){WCHAR *r=d;while((*d++=*s++)){}return r;}
static WCHAR *wcsrchr(const WCHAR *s,WCHAR c){const WCHAR *r=NULL;for(;*s;s++)if(*s==c)r=s;return (WCHAR *)r;}
static LONG InterlockedExchange(LONG *p,LONG v){LONG old=*p;*p=v;return old;}
/* Minimal swprintf: %ls %ld %%. */
static int swprintf(WCHAR *out,size_t cap,const WCHAR *format,...)
{
    va_list a;va_start(a,format);size_t n=0;
    for(;*format;format++){
        if(*format!='%'){if(n+1<cap)out[n++]=*format;continue;}
        format++;
        if(*format=='l'&&format[1]=='s'){format++;const WCHAR *s=va_arg(a,const WCHAR *);while(*s&&n+1<cap)out[n++]=*s++;}
        else if(*format=='l'&&format[1]=='d'){format++;char t[24];snprintf(t,sizeof(t),"%ld",va_arg(a,long));for(char *p=t;*p&&n+1<cap;p++)out[n++]=(WCHAR)*p;}
        else if(n+1<cap)out[n++]='%';
    }
    out[n]=0;va_end(a);return (int)n;
}
/* ASCII-only code page fakes. */
static int WideCharToMultiByte(UINT cp,DWORD f,const WCHAR *in,int n,char *out,int cap,const char *d,BOOL *u)
{(void)cp;(void)f;(void)d;(void)u;assert(n==-1);int len=(int)wcslen(in)+1;if(!cap)return len;assert(cap>=len);for(int i=0;i<len;i++)out[i]=(char)in[i];return len;}
static int MultiByteToWideChar(UINT cp,DWORD f,const char *in,int n,WCHAR *out,int cap)
{(void)cp;(void)f;assert(n==-1);int len=(int)strlen(in)+1;if(len>cap)return 0;for(int i=0;i<len;i++)out[i]=(uint8_t)in[i];return len;}
static char console[4096];static size_t console_used;static int console_error;
static HANDLE GetStdHandle(DWORD which){return (HANDLE)(uintptr_t)which;}
static BOOL WriteFile(HANDLE h,const void *data,DWORD n,DWORD *wrote,void *o)
{(void)o;console_error=h==(HANDLE)(uintptr_t)STD_ERROR_HANDLE;assert(console_used+n<sizeof(console));memcpy(console+console_used,data,n);console_used+=n;console[console_used]=0;*wrote=n;return TRUE;}
/* Registry: HKCU WSH settings (wsh_options.inc) and HKCR verbs (//H). */
static WCHAR verbs[4][128];static char verb_keys[4][64];static unsigned verb_count,reg_fail;
static LONG RegOpenKeyExW(HKEY root,const WCHAR *name,DWORD z,DWORD access,HKEY *key){(void)root;(void)name;(void)z;(void)access;*key=NULL;return 2;}
static LONG RegQueryValueExW(HKEY key,const WCHAR *name,void *z,DWORD *type,BYTE *data,DWORD *bytes){(void)key;(void)name;(void)z;(void)type;(void)data;(void)bytes;return 2;}
static LONG RegCreateKeyExW(HKEY root,const WCHAR *name,DWORD z,WCHAR *cls,DWORD opt,DWORD access,void *sec,HKEY *key,DWORD *disp)
{
    (void)z;(void)cls;(void)opt;(void)sec;(void)disp;assert(access==KEY_SET_VALUE);
    if(root!=HKEY_CLASSES_ROOT){*key=(HKEY)2;return 0;}
    if(reg_fail)return 5;
    assert(verb_count<4);size_t i=0;for(;name[i];i++)verb_keys[verb_count][i]=(char)name[i];verb_keys[verb_count][i]=0;
    *key=(HKEY)(uintptr_t)(16+verb_count);return 0;
}
static LONG RegSetValueExW(HKEY key,const WCHAR *name,DWORD z,DWORD type,const BYTE *data,DWORD bytes)
{
    (void)z;if((uintptr_t)key<16)return 0;
    assert(!name&&type==REG_SZ&&bytes%2==0&&bytes<=sizeof(verbs[0]));memcpy(verbs[verb_count++],data,bytes);return 0;
}
static LONG RegCloseKey(HKEY key){(void)key;return 0;}
/* Files: one in-memory directory. */
struct file { const char *name; const char *text; };
static struct file files[4];
static int same_name(const WCHAR *a,const char *b){while(*a&&*b&&*a==(uint8_t)*b)a++,b++;return !*a&&!*b;}
static const struct file *find(const WCHAR *name){for(unsigned i=0;i<4;i++)if(files[i].name&&same_name(name,files[i].name))return &files[i];return NULL;}
static HANDLE CreateFileW(const WCHAR *name,DWORD a,DWORD s,void *sec,DWORD how,DWORD attr,HANDLE t)
{(void)a;(void)s;(void)sec;(void)how;(void)attr;(void)t;const struct file *f=find(name);return f?(HANDLE)f:INVALID_HANDLE_VALUE;}
static BOOL ReadFile(HANDLE h,void *out,DWORD cap,DWORD *got,void *o)
{(void)o;const struct file *f=h;size_t n=strlen(f->text);if(n>cap)n=cap;memcpy(out,f->text,n);*got=(DWORD)n;return TRUE;}
static BOOL CloseHandle(HANDLE h){(void)h;return TRUE;}
static DWORD GetFileAttributesW(const WCHAR *name){return find(name)?FILE_ATTRIBUTE_NORMAL:INVALID_FILE_ATTRIBUTES;}
/* Resolves "." and ".." components of a C:\ path. */
static DWORD GetFullPathNameW(const WCHAR *in,DWORD cap,WCHAR *out,WCHAR **part)
{
    WCHAR t[MAX_PATH];size_t n=0;
    for(size_t i=0;in[i];){
        if(in[i]=='\\'&&in[i+1]=='.'&&in[i+2]=='.'&&(in[i+3]=='\\'||!in[i+3])){while(n&&t[n-1]!='\\')n--;if(n)n--;i+=3;continue;}
        if(in[i]=='\\'&&in[i+1]=='.'&&(in[i+2]=='\\'||!in[i+2])){i+=2;continue;}
        t[n++]=in[i++];
    }
    t[n]=0;if(n+1>cap)return (DWORD)n+1;wcscpy(out,t);if(part)*part=wcsrchr(out,'\\')+1;return (DWORD)n;
}
#include "../../../sdk/win32/wsh_options.inc"
#include "../../../sdk/win32/wsh_settings.inc"
#define CIUKI_WSH_WSF_HOST
#include "../../../sdk/win32/wsh_wsf.inc"
#define CIUKI_WSH_ARGS_HOST
#include "../../../sdk/win32/wsh_arguments.inc"

static void set_name(const char *s){size_t i=0;for(;s[i];i++)scriptFullName[i]=(WCHAR)s[i];scriptFullName[i]=0;}
static int wide_is(const WCHAR *w,const char *s){return same_name(w,s);}
static void reset_options(void)
{ciuki_timeout=0;ciuki_logo=TRUE;ciuki_explicit=0;wshInteractive=VARIANT_TRUE;ciuki_default_host=0;ciuki_usage=ciuki_debug=FALSE;}

static void ini(void)
{
    char out[512],tmp[512];
    /* .url: new file, replacement, other sections kept, insertion order. */
    size_t n=ciuki_ini_set("",0,"InternetShortcut","URL","http://www.example.com/",out,sizeof(out));
    out[n]=0;assert(!strcmp(out,"[InternetShortcut]\r\nURL=http://www.example.com/\r\n"));
    const char *ie="[DEFAULT]\r\nBASEURL=http://a/\r\n[InternetShortcut]\r\nURL=http://a/\r\nIconIndex=1\r\n";
    n=ciuki_ini_set(ie,strlen(ie),"InternetShortcut","url","http://b/",out,sizeof(out));out[n]=0;
    assert(!strcmp(out,"[DEFAULT]\r\nBASEURL=http://a/\r\n[InternetShortcut]\r\nURL=http://b/\r\nIconIndex=1\r\n"));
    char value[64];
    assert(ciuki_ini_get(ie,strlen(ie),"internetshortcut","URL",value,sizeof(value))==1&&!strcmp(value,"http://a/"));
    assert(ciuki_ini_get(ie,strlen(ie),"DEFAULT","URL",value,sizeof(value))==0);
    assert(ciuki_ini_get(ie,strlen(ie),"InternetShortcut","URL",value,5)==-1);
    /* A key added to an existing section ends that section, before the gap. */
    const char *two="[InternetShortcut]\nIconIndex=1\n\n[Other]\nURL=x\n";
    n=ciuki_ini_set(two,strlen(two),"InternetShortcut","URL","http://c/",out,sizeof(out));out[n]=0;
    assert(!strcmp(out,"[InternetShortcut]\nIconIndex=1\nURL=http://c/\r\n\n[Other]\nURL=x\n"));
    /* Section at the end without a final line break. */
    n=ciuki_ini_set("[InternetShortcut]",18,"InternetShortcut","URL","u",out,sizeof(out));out[n]=0;
    assert(!strcmp(out,"[InternetShortcut]\r\nURL=u\r\n"));
    /* New section after text without a final line break. */
    n=ciuki_ini_set("[A]\r\nk=v",8,"InternetShortcut","URL","u",out,sizeof(out));out[n]=0;
    assert(!strcmp(out,"[A]\r\nk=v\r\n[InternetShortcut]\r\nURL=u\r\n"));
    /* Structure-changing values and full buffers are refused. */
    assert(!ciuki_ini_set("",0,"InternetShortcut","URL","http://a/\r\n[X]",out,sizeof(out)));
    assert(!ciuki_ini_set("",0,"InternetShortcut","U=RL","x",out,sizeof(out)));
    assert(!ciuki_ini_set("",0,"InternetShortcut","URL","x",out,10));
    /* .wsh: the documented sample, round trip, malformed options. */
    const char *sample="[ScriptFile]\r\nPath=C:\\WINNT\\Samples\\WSH\\showprop.vbs\r\n[Options]\r\nTimeout=0\r\nDisplayLogo=1\r\nBatchMode=0\r\n";
    struct ciuki_wsh_settings s;
    assert(!ciuki_wsh_parse(sample,strlen(sample),&s)&&!strcmp(s.path,"C:\\WINNT\\Samples\\WSH\\showprop.vbs"));
    assert(s.has_timeout&&!s.timeout&&s.has_logo&&s.logo&&s.has_batch&&!s.batch);
    s.timeout=30;s.logo=0;s.batch=1;
    n=ciuki_wsh_format(sample,strlen(sample),&s,out,tmp,sizeof(out));out[n]=0;
    assert(!strcmp(out,"[ScriptFile]\r\nPath=C:\\WINNT\\Samples\\WSH\\showprop.vbs\r\n[Options]\r\nTimeout=30\r\nDisplayLogo=0\r\nBatchMode=1\r\n"));
    n=ciuki_wsh_format("",0,&s,out,tmp,sizeof(out));out[n]=0;assert(!strcmp(out,
        "[ScriptFile]\r\nPath=C:\\WINNT\\Samples\\WSH\\showprop.vbs\r\n[Options]\r\nTimeout=30\r\nDisplayLogo=0\r\nBatchMode=1\r\n"));
    s.timeout=32768;assert(!ciuki_wsh_format("",0,&s,out,tmp,sizeof(out)));
    const char *bad="[Options]\r\nTimeout=5\r\n";assert(ciuki_wsh_parse(bad,strlen(bad),&s)==-1);
    const char *odd="[ScriptFile]\nPath = a.js \n[Options]\nTimeout=99999\nDisplayLogo=yes\n";
    assert(!ciuki_wsh_parse(odd,strlen(odd),&s)&&!strcmp(s.path,"a.js")&&!s.has_timeout&&!s.has_logo&&!s.has_batch);
    assert(ciuki_wsh_companion("/Docs/hello.vbs",value,sizeof(value))&&!strcmp(value,"/Docs/hello.wsh"));
    assert(ciuki_wsh_companion("C:\\A.B\\run.JS",value,sizeof(value))&&!strcmp(value,"C:\\A.B\\run.wsh"));
    assert(!ciuki_wsh_companion("C:\\A.B\\noext",value,sizeof(value))&&!ciuki_wsh_companion("x.vbs",value,5));
    puts("PASS WSH .url/.wsh files: InternetShortcut URL kept with other sections, documented .wsh sample, bounds");
}
static void switches(void)
{
    reset_options();
    assert(ciuki_option(L"//H:CScript")&&ciuki_default_host==2&&ciuki_option(L"//h:wscript")&&ciuki_default_host==1);
    assert(ciuki_option(L"//?")&&ciuki_usage&&ciuki_option(L"//D")&&ciuki_option(L"//X")&&ciuki_debug);
    assert(!ciuki_option(L"//H:other"));
    /* round 4: //Job:id selects a .wsf job; cscript //U (this build is CSCRIPT_BUILD) */
    assert(ciuki_option(L"//Job:second")&&wide_is(ciuki_job,"second")&&!ciuki_option(L"//Job:"));
    assert(!ciuki_unicode_output&&ciuki_option(L"//U")&&ciuki_unicode_output);
    assert(!ciuki_explicit&&ciuki_option(L"//T:5")&&ciuki_option(L"//B")&&ciuki_explicit==(CIUKI_SET_TIMEOUT|CIUKI_SET_INTERACTIVE));
    /* //H writes the Open verb of VBSFile, JSFile, WSHFile and WSFFile. */
    verb_count=0;console_used=0;
    assert(ciuki_host_register(2)&&verb_count==4);
    assert(!strcmp(verb_keys[0],"VBSFile\\shell\\Open\\command")&&!strcmp(verb_keys[2],"WSHFile\\shell\\Open\\command"));
    assert(!strcmp(verb_keys[3],"WSFFile\\shell\\Open\\command"));
    for(unsigned i=0;i<4;i++)assert(wide_is(verbs[i],"\"C:\\WINDOWS\\COMMAND\\CSCRIPT.EXE\" \"%1\" %*"));
    assert(strstr(console,"The default script host is now set to \"cscript.exe\".")&&!console_error);
    verb_count=0;console_used=0;language=0x410;
    assert(ciuki_host_register(1)&&wide_is(verbs[1],"\"C:\\WINDOWS\\WSCRIPT.EXE\" \"%1\" %*"));
    assert(strstr(console,"\"wscript.exe\""));
    reg_fail=1;verb_count=0;console_used=0;assert(!ciuki_host_register(2)&&console_error&&strstr(console,"errore 5"));reg_fail=0;
    /* Usage: every switch the parser accepts, in both languages. */
    language=0x409;console_used=0;ciuki_usage_show();
    static const char *const listed[]={"//B","//D","//E:engine","//H:CScript","//H:WScript","//I","//Logo","//Nologo","//S","//T:nn","//X","//?"};
    assert(strstr(console,"Usage: CScript scriptname.extension"));
    for(unsigned i=0;i<ARRAY_SIZE(listed);i++)assert(strstr(console,listed[i]));
    language=0x410;console_used=0;assert(!ciuki_no_script()&&strstr(console,"Uso: CScript"));language=0x409;
    puts("PASS WSH host switches: //H re-registers the default host, //? usage, //D //X accepted, explicit switches tracked");
}
static void wsh_files(void)
{
    WCHAR *filename=NULL,*part;
    files[0]=(struct file){"C:\\Scripts\\hello.wsh","[ScriptFile]\r\nPath=..\\Lib\\hello.vbs\r\n[Options]\r\nTimeout=7\r\nDisplayLogo=0\r\nBatchMode=1\r\n"};
    files[1]=(struct file){"C:\\Lib\\hello.vbs","WScript.Echo 1"};
    files[2]=(struct file){"C:\\Scripts\\loop.wsh","[ScriptFile]\r\nPath=hello.wsh\r\n"};
    files[3]=(struct file){"C:\\Scripts\\empty.wsh","[Options]\r\nTimeout=1\r\n"};
    reset_options();set_name("C:\\Scripts\\hello.wsh");part=scriptFullName+11;
    assert(ciuki_wsh_redirect(&filename,&part)&&filename==scriptFullName&&wide_is(scriptFullName,"C:\\Lib\\hello.vbs"));
    assert(wide_is(part,"hello.vbs")&&ciuki_timeout==7&&!ciuki_logo&&wshInteractive==VARIANT_FALSE);
    /* Command-line switches win over the file. */
    reset_options();assert(ciuki_option(L"//T:3")&&ciuki_option(L"//logo")&&ciuki_option(L"//I"));
    set_name("C:\\Scripts\\hello.wsh");part=scriptFullName+11;
    assert(ciuki_wsh_redirect(&filename,&part)&&ciuki_timeout==3&&ciuki_logo&&wshInteractive==VARIANT_TRUE);
    /* A .wsh naming a .wsh, no Path, or a missing script is refused. */
    reset_options();console_used=0;set_name("C:\\Scripts\\loop.wsh");part=scriptFullName+11;
    assert(!ciuki_wsh_redirect(&filename,&part)&&console_error&&strstr(console,"hello.wsh"));
    set_name("C:\\Scripts\\empty.wsh");part=scriptFullName+11;console_used=0;
    assert(!ciuki_wsh_redirect(&filename,&part)&&strstr(console,"[ScriptFile] Path="));
    set_name("C:\\Scripts\\absent.wsh");part=scriptFullName+11;assert(!ciuki_wsh_redirect(&filename,&part));
    puts("PASS WSH .wsh files: relative Path, Timeout/DisplayLogo/BatchMode applied unless given on the command line, refusals");
}
static void dialog(void)
{
    LONG timeout;BOOL logo;
    assert(ciuki_settings_values(TRUE,L"25",FALSE,&timeout,&logo)&&timeout==25&&!logo);
    assert(ciuki_settings_values(FALSE,L"abc",TRUE,&timeout,&logo)&&timeout==0&&logo);
    assert(!ciuki_settings_values(TRUE,L"0",TRUE,&timeout,&logo)&&!ciuki_settings_values(TRUE,L"32768",TRUE,&timeout,&logo)&&
           !ciuki_settings_values(TRUE,L"",TRUE,&timeout,&logo));
    for(int italian=0;italian<2;italian++){
        struct ciuki_dialog_item items[6];WORD buffer[1024];
        unsigned count=ciuki_settings_items(items,italian);
        size_t n=ciuki_dialog_template(buffer,ARRAY_SIZE(buffer),italian?L"Impostazioni di Windows Script Host":L"Windows Script Host Settings",items,count,252,92);
        assert(n&&buffer[4]==6&&(buffer[0]|((DWORD)buffer[1]<<16))==(DWORD)(DS_MODALFRAME|DS_SETFONT|DS_CENTER|WS_POPUP|WS_CAPTION|WS_SYSMENU));
        /* Walk the template as USER does: header, title, font, DWORD-aligned items. */
        size_t at=11;while(buffer[at++]){}assert(buffer[at++]==8);while(buffer[at++]){}
        WORD ids[6];
        for(unsigned i=0;i<6;i++){
            if(at&1)at++;
            DWORD style=buffer[at]|((DWORD)buffer[at+1]<<16);assert(style&WS_CHILD&&style&WS_VISIBLE);
            ids[i]=buffer[at+8];assert(buffer[at+9]==0xffff&&buffer[at+10]>=0x80&&buffer[at+10]<=0x82);
            at+=11;while(buffer[at++]){}assert(!buffer[at++]);
            /* Every control fits in the dialog. */
            assert((short)buffer[at-1]==0);
        }
        assert(at==n&&ids[0]==CIUKI_ID_STOP&&ids[2]==CIUKI_ID_SECONDS&&ids[3]==CIUKI_ID_LOGO&&ids[4]==IDOK&&ids[5]==IDCANCEL);
        for(unsigned i=0;i<6;i++)assert(items[i].x+items[i].cx<=252&&items[i].y+items[i].cy<=92);
        assert(!ciuki_dialog_template(buffer,40,L"Windows Script Host Settings",items,count,252,92));
    }
    puts("PASS WSH Settings dialog: seconds 1..32767 only while Stop is checked, in-memory DLGTEMPLATE walk in English and Italian");
}
/* round 4: Windows Script Files: package, jobs, script blocks (inline,
 * CDATA, src), objects, resources, references and their line numbers. */
static void wsf_files(void)
{
    static const WCHAR text[]=
        L"<?xml version=\"1.0\"?>\r\n"
        L"<package>\r\n"
        L"<!-- a comment with <job id=\"fake\"> inside -->\r\n"
        L"<job id=\"first\">\r\n"
        L"  <?job error=\"true\"?>\r\n"
        L"  <object id=\"fso\" progid=\"Scripting.FileSystemObject\"/>\r\n"
        L"  <reference object=\"Scripting.FileSystemObject\"/>\r\n"
        L"  <resource id=\"greeting\">Ciao, Ciuki!</resource>\r\n"
        L"  <script language=\"VBScript\" src=\"lib.vbs\"/>\r\n"
        L"  <script language=\"JScript\">\r\n"
        L"  <![CDATA[\r\n"
        L"if (1 < 2) WScript.Echo(getResource(\"greeting\"));\r\n"
        L"  ]]>\r\n"
        L"  </script>\r\n"
        L"</job>\r\n"
        L"<job id='Second'>\r\n"
        L"  <script language=\"VBScript\">\r\n"
        L"WScript.Echo \"two\"\r\n"
        L"  </script>\r\n"
        L"</job>\r\n"
        L"</package>\r\n";
    struct ciuki_wsf *w=calloc(1,sizeof(*w));
    assert(w&&!ciuki_wsf_parse(text,w)&&w->jobs==2&&w->items==6);
    assert(wide_is(w->job[0].id,"first")&&wide_is(w->job[1].id,"Second"));
    assert(w->item[0].kind==CIUKI_WSF_OBJECT&&wide_is(w->item[0].id,"fso")&&wide_is(w->item[0].progid,"Scripting.FileSystemObject"));
    assert(w->item[1].kind==CIUKI_WSF_REFERENCE&&wide_is(w->item[1].progid,"Scripting.FileSystemObject"));
    assert(w->item[2].kind==CIUKI_WSF_RESOURCE&&w->item[2].length==12&&!memcmp(w->item[2].text,L"Ciao, Ciuki!",24));
    assert(w->item[3].kind==CIUKI_WSF_SCRIPT&&wide_is(w->item[3].src,"lib.vbs")&&!w->item[3].text);
    assert(w->item[4].kind==CIUKI_WSF_SCRIPT&&wide_is(w->item[4].language,"JScript")&&w->item[4].line==11);
    assert(w->item[4].text[0]=='\r'&&!memcmp(w->item[4].text+2,L"if (1 < 2)",20)&&w->item[4].text[w->item[4].length-3]=='\n');   /* the CDATA body, "<" kept */
    assert(w->item[5].job==1&&w->item[5].line==17&&wide_is(w->item[5].language,"VBScript"));
    /* //Job:id (case-insensitive), the first job by default, unknown jobs refused */
    assert(ciuki_wsf_job_find(w,NULL)==0&&ciuki_wsf_job_find(w,L"second")==1&&ciuki_wsf_job_find(w,L"third")==-1);
    assert(wide_is(ciuki_wsf_engine_progid(L"JavaScript"),"JScript")&&wide_is(ciuki_wsf_engine_progid(L"vbs"),"VBScript"));
    /* a single job without a package; a script block outside any job, an unterminated block */
    static const WCHAR single[]=L"<job><script language=\"VBScript\">x = 1</script></job>";
    assert(!ciuki_wsf_parse(single,w)&&w->jobs==1&&w->items==1&&w->item[0].length==5);
    assert(ciuki_wsf_parse(L"\r\n<script>x</script>",w)==2);
    assert(ciuki_wsf_parse(L"<job>\r\n\r\n<script>never closed",w)==3);
    assert(ciuki_wsf_parse(L"plain text",w)==1);
    /* type library constants in each language */
    WCHAR line[64];
    assert(ciuki_wsf_constant_text(FALSE,L"ForReading",L"1",FALSE,line,64)&&wide_is(line,"var ForReading = 1;\r\n"));
    assert(ciuki_wsf_constant_text(TRUE,L"Name",L"say \"hi\"",TRUE,line,64)&&wide_is(line,"Const Name = \"say \"\"hi\"\"\"\r\n"));
    assert(ciuki_wsf_constant_text(FALSE,L"Path",L"a\\b",TRUE,line,64)&&wide_is(line,"var Path = \"a\\\\b\";\r\n"));
    assert(!ciuki_wsf_constant_text(FALSE,L"Long",L"123456789",FALSE,line,8));
    free(w);
    puts("PASS Windows Script Files: package, jobs, //Job selection, script blocks, objects, resources, references");
}

/* fx-gap61 G3 (AX-14): <runtime> and the text ShowUsage displays, against the documented outputs. */
static void wsf_usage(void)
{
    struct ciuki_wsf *w=calloc(1,sizeof(*w));WCHAR text[1024];assert(w);
    static const WCHAR named[]=
        L"<job><runtime>\r\n"
        L"<named name=\"server\" helpstring=\"Server to access\" type=\"string\" required=\"true\"/>\r\n"
        L"<named name=\"user\" helpstring=\"User account to use on server. Default is current account.\" type=\"string\" required=\"false\"/>\r\n"
        L"<named name=\"enable\" helpstring=\"If true (+), enables the action. A minus(-) disables.\" type=\"boolean\" required=\"true\"/>\r\n"
        L"<named name=\"verbose\" helpstring=\"If specified, output will be verbose.\" type=\"boolean\" required=\"false\"/>\r\n"
        L"</runtime><script language=\"JScript\">WScript.Arguments.ShowUsage();</script></job>";
    assert(!ciuki_wsf_parse(named,w)&&w->items==5&&ciuki_wsf_has_runtime(w,0));
    assert(ciuki_wsf_usage(w,0,L"C:\\scripts\\example.wsf",text,1024));
    /* Microsoft's <named> sample output, exactly (the third argument is a required boolean). */
    assert(wide_is(text,"Usage: example.wsf /server:value [/user:value] /enable[+|-] [/verbose]\r\n\r\nOptions:\r\n\r\n"
        "server    : Server to access\r\n"
        "user      : User account to use on server. Default is current account.\r\n"
        "enable    : If true (+), enables the action. A minus(-) disables.\r\n"
        "verbose   : If specified, output will be verbose.\r\n"));
    /* A "simple" named argument (the default type) is a bare switch. */
    static const WCHAR simple[]=L"<job><runtime><named name=\"verbose\" helpstring=\"v\"/><named name=\"all\" helpstring=\"a\" required=\"true\"></named></runtime></job>";
    assert(!ciuki_wsf_parse(simple,w)&&w->items==2&&wide_is(w->item[0].language,"simple")&&w->item[1].required==1);
    assert(ciuki_wsf_usage(w,0,L"s.wsf",text,1024)&&wide_is(text,"Usage: s.wsf [/verbose] /all\r\n\r\nOptions:\r\n\r\nverbose   : v\r\nall       : a\r\n"));
    /* <unnamed>: the three documented outputs. */
    static const WCHAR one[]=L"<job><runtime><unnamed name=\"filename\" many=\"false\" required=\"true\" helpstring=\"The file to process\"/></runtime></job>";
    assert(!ciuki_wsf_parse(one,w)&&ciuki_wsf_usage(w,0,L"example.wsf",text,1024));
    assert(wide_is(text,"Usage: example.wsf filename\r\n\r\nOptions:\r\n\r\nfilename : The file to process\r\n"));
    static const WCHAR three[]=L"<job><runtime><unnamed name=\"filename\" required=\"3\" helpstring=\"The files to process\"/></runtime></job>";
    assert(!ciuki_wsf_parse(three,w)&&ciuki_wsf_usage(w,0,L"example.wsf",text,1024));
    assert(wide_is(text,"Usage: example.wsf filename1 filename2 filename3\r\n\r\nOptions:\r\n\r\nfilename : The files to process\r\n"));
    static const WCHAR many[]=L"<job><runtime><unnamed name=\"filename\" many=\"true\" required=\"1\" helpstring=\"The file(s) to process\"/></runtime></job>";
    assert(!ciuki_wsf_parse(many,w)&&ciuki_wsf_usage(w,0,L"example.wsf",text,1024));
    assert(wide_is(text,"Usage: example.wsf filename1 [filename2...]\r\n\r\nOptions:\r\n\r\nfilename : The file(s) to process\r\n"));
    static const WCHAR optional[]=L"<job><runtime><unnamed name=\"file\" many=\"true\" required=\"false\" helpstring=\"f\"/></runtime></job>";
    assert(!ciuki_wsf_parse(optional,w)&&ciuki_wsf_usage(w,0,L"x.wsf",text,1024)&&wide_is(text,"Usage: x.wsf [file1...]\r\n\r\nOptions:\r\n\r\nfile : f\r\n"));
    /* <description> opens the text, <example> closes it (their surrounding white space is trimmed). */
    static const WCHAR described[]=L"<job><runtime>\r\n<description>\r\n  Copies things.\r\n</description>\r\n"
        L"<named name=\"to\" helpstring=\"Target\" type=\"string\" required=\"true\"/>\r\n<example>\r\nExample: copy.wsf /to:C:\\x\r\n</example></runtime></job>";
    assert(!ciuki_wsf_parse(described,w)&&w->items==3&&ciuki_wsf_usage(w,0,L"copy.wsf",text,1024));
    assert(wide_is(text,"Copies things.\r\n\r\nUsage: copy.wsf /to:value\r\n\r\nOptions:\r\n\r\nto        : Target\r\n\r\nExample: copy.wsf /to:C:\\x\r\n"));
    /* <usage> replaces everything else. */
    static const WCHAR override[]=L"<job><runtime><named name=\"arg1\" helpstring=\"the first arg\"/><usage>\r\nYour usage text goes here.\r\n</usage></runtime></job>";
    assert(!ciuki_wsf_parse(override,w)&&ciuki_wsf_usage(w,0,L"u.wsf",text,1024)&&wide_is(text,"Your usage text goes here."));
    /* Jobs have their own runtime; a job without one has no usage; a small buffer is refused. */
    static const WCHAR jobs[]=L"<package><job id=\"a\"><runtime><named name=\"x\" helpstring=\"h\"/></runtime></job><job id=\"b\"><script>1</script></job></package>";
    assert(!ciuki_wsf_parse(jobs,w)&&ciuki_wsf_has_runtime(w,0)&&!ciuki_wsf_has_runtime(w,1)&&!ciuki_wsf_usage(w,1,L"j.wsf",text,1024));
    assert(!ciuki_wsf_usage(w,0,L"j.wsf",text,12));
    /* A malformed runtime element names its line. */
    assert(ciuki_wsf_parse(L"<job>\r\n<runtime>\r\n<named helpstring=\"x\"/></runtime></job>",w)==3);
    /* <object events="true"> */
    static const WCHAR events[]=L"<job><object id=\"o\" progid=\"A.B\" events=\"true\"/><object id=\"p\" progid=\"C.D\"/></job>";
    assert(!ciuki_wsf_parse(events,w)&&w->items==2&&w->item[0].events==1&&w->item[1].events==0);
    free(w);
    puts("PASS WSF runtime: ShowUsage text for named, unnamed, description, example and usage elements; object events attribute");
}

/* fx-gap61 G3 (AX-14): the named/unnamed split of WScript.Arguments (WSH 5.6). */
static BOOL native_path(const WCHAR *arg){return wide_is(arg,"/Documents/a.txt");}
static void arguments_named_unnamed(void)
{
    const WCHAR *name,*value;size_t nl,vl;
    assert(ciuki_arg_split(L"/server:atl-dc-01",FALSE,&name,&nl,&value,&vl)==CIUKI_ARG_NAMED&&nl==6&&!memcmp(name,L"server",12)&&vl==9&&!memcmp(value,L"atl-dc-01",18));
    assert(ciuki_arg_split(L"/ab:cd",FALSE,&name,&nl,&value,&vl)==CIUKI_ARG_NAMED&&nl==2&&vl==2);
    assert(ciuki_arg_split(L"/c:",FALSE,&name,&nl,&value,&vl)==CIUKI_ARG_NAMED&&nl==1&&vl==0);                       /* an empty value */
    assert(ciuki_arg_split(L"/verbose",FALSE,&name,&nl,&value,&vl)==CIUKI_ARG_NAMED&&nl==7&&vl==0);               /* a simple switch */
    assert(ciuki_arg_split(L"/enable+",FALSE,&name,&nl,&value,&vl)==CIUKI_ARG_NAMED&&nl==6&&vl==1&&value[0]=='+'); /* booleans */
    assert(ciuki_arg_split(L"/enable-",FALSE,&name,&nl,&value,&vl)==CIUKI_ARG_NAMED&&nl==6&&value[0]=='-');
    assert(ciuki_arg_split(L"/a:b:c",FALSE,&name,&nl,&value,&vl)==CIUKI_ARG_NAMED&&nl==1&&vl==3);               /* the first colon splits */
    assert(ciuki_arg_split(L"-Server:atl-dc-01",FALSE,&name,&nl,&value,&vl)==CIUKI_ARG_UNNAMED);                  /* a hyphen does not start a named argument */
    assert(ciuki_arg_split(L"123",FALSE,&name,&nl,&value,&vl)==CIUKI_ARG_UNNAMED);
    assert(ciuki_arg_split(L"/",FALSE,&name,&nl,&value,&vl)==CIUKI_ARG_UNNAMED&&ciuki_arg_split(L"/:x",FALSE,&name,&nl,&value,&vl)==CIUKI_ARG_UNNAMED);
    assert(ciuki_arg_split(L"/Documents/a.txt",TRUE,&name,&nl,&value,&vl)==CIUKI_ARG_UNNAMED);                    /* an existing native path */
    /* Microsoft's WshNamed sample: ShowArgs /ab:cd 123 "scripts are wonderful" => 3 arguments, 2 unnamed, 1 named. */
    WCHAR *sample[]={(WCHAR*)L"/ab:cd",(WCHAR*)L"123",(WCHAR*)L"scripts are wonderful"};
    assert(ciuki_arg_count(sample,3,CIUKI_ARG_UNNAMED,NULL)==2&&ciuki_arg_count(sample,3,CIUKI_ARG_NAMED,NULL)==1);
    assert(ciuki_arg_nth(sample,3,CIUKI_ARG_UNNAMED,0,NULL)==1&&ciuki_arg_nth(sample,3,CIUKI_ARG_UNNAMED,1,NULL)==2&&ciuki_arg_nth(sample,3,CIUKI_ARG_UNNAMED,2,NULL)<0);
    assert(ciuki_arg_find(sample,3,L"ab",NULL)==0&&ciuki_arg_find(sample,3,L"AB",NULL)==0&&ciuki_arg_find(sample,3,L"a",NULL)<0&&ciuki_arg_find(sample,3,L"abc",NULL)<0);
    /* the last of two equal names wins; a native path is unnamed only when it exists */
    WCHAR *twice[]={(WCHAR*)L"/x:1",(WCHAR*)L"/X:2",(WCHAR*)L"/Documents/a.txt",(WCHAR*)L"/Other/b.txt"};
    assert(ciuki_arg_find(twice,4,L"x",NULL)==1&&ciuki_arg_count(twice,4,CIUKI_ARG_UNNAMED,native_path)==1&&ciuki_arg_count(twice,4,CIUKI_ARG_NAMED,native_path)==3);
    assert(ciuki_arg_nth(twice,4,CIUKI_ARG_UNNAMED,0,native_path)==2);
    puts("PASS WSH arguments: /name:value, /name+, /name-, /name, unnamed, native paths, case-insensitive lookup, counts");
}

int main(void)
{
    ini();switches();wsh_files();dialog();wsf_files();wsf_usage();arguments_named_unnamed();
    return 0;
}
