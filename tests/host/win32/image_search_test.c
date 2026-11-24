/* fx-instacc round 4 (finding 4): the shared CreateProcess resolver
 * (src/shared/w32_image_search.h) yields exactly the candidates the
 * kernel's executable() opened before the move (src/kernel/proc/win32/
 * process.c at eee72e96a: native extension-less name, ".exe", explicit path
 * only, application directory, current directory, C:\WINDOWS\SYSTEM,
 * C:\WINDOWS, PATH entries with the CP1252 conversion), and kernel32's
 * module token with its word-by-word retry.
 * SPDX-License-Identifier: MIT */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/shared/w32_image_search.h"
static unsigned checks;
#define CHECK(x) do{checks++;if(!(x)){fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);exit(1);}}while(0)
static void expect(const char *image,const char *parent,const char *path,const char *const *want,unsigned n,int end)
{
    struct w32_image_search s;char out[W32_IMAGE_PATH_BYTES];
    CHECK(!w32_image_begin(&s,image,parent,path));
    for(unsigned i=0;i<n;i++){
        int r=w32_image_next(&s,out,sizeof(out));
        if(r!=1||strcmp(out,want[i])){fprintf(stderr,"image %s: candidate %u got %d '%s' want '%s'\n",image,i,r,r==1?out:"",want[i]);exit(1);}
    }
    CHECK(w32_image_next(&s,out,sizeof(out))==end);
}
int main(void)
{
    {   static const char *const w[]={"/System/Win32/notepad.exe","notepad.exe","C:\\WINDOWS\\SYSTEM\\notepad.exe","C:\\WINDOWS\\notepad.exe",
                                     "/Programs\\notepad.exe","notepad.exe","D:\\Tools\\notepad.exe"};
        expect("notepad","/System/Win32/runonce.exe","/Programs;;D:\\Tools",w,7,0);   /* empty PATH entry: the bare name */ }
    {   static const char *const w[]={"/Programs/ciuknote","/Programs/ciuknote.exe"};
        expect("/Programs/ciuknote","C:\\GAME\\SETUP.EXE","/Programs",w,2,0); }      /* native first, then the explicit .exe only */
    {   static const char *const w[]={"C:\\Program Files\\App\\Setup.exe"};
        expect("C:\\Program Files\\App\\Setup.exe",NULL,NULL,w,1,0); }
    {   static const char *const w[]={"C:\\GAME\\x.exe","x.exe","C:\\WINDOWS\\SYSTEM\\x.exe","C:\\WINDOWS\\x.exe"};
        expect("x.exe","C:\\GAME\\SETUP.EXE",NULL,w,4,0); }
    {   static const char *const w[]={"x.exe","C:\\WINDOWS\\SYSTEM\\x.exe","C:\\WINDOWS\\x.exe","x.exe","C:\\\xc3\xa9t\xc3\xa9\\x.exe"};
        expect("x.exe","noslash",";""C:\\\xe9t\xe9",w,5,0); }                     /* CP1252 "é" -> UTF-8; no application directory */
    {   static const char *const w[]={"C:\\a.b\\tool.exe"};
        expect("C:\\a.b\\tool",NULL,NULL,w,1,0); }                                /* a dot before the last separator is no extension */
    struct w32_image_search s;char out[W32_IMAGE_PATH_BYTES];
    CHECK(w32_image_begin(&s,"","x",NULL)==-ENOENT);
    char *longname=malloc(W32_IMAGE_PATH_BYTES+1);CHECK(longname);memset(longname,'a',W32_IMAGE_PATH_BYTES);longname[W32_IMAGE_PATH_BYTES]=0;
    CHECK(w32_image_begin(&s,longname,"x",NULL)==-ENOENT);
    longname[W32_IMAGE_PATH_BYTES-3]=0;   /* fits, but not with ".exe" */
    CHECK(!w32_image_begin(&s,longname,NULL,NULL)&&w32_image_next(&s,out,sizeof(out))==-ENAMETOOLONG);
    free(longname);
    /* kernel32's module token and retry */
    const char *a,*b;int q;
    CHECK(!w32_command_token("  \"C:\\Program Files\\x.exe\" /q",&a,&b,&q)&&q&&(size_t)(b-a)==22&&!strncmp(a,"C:\\Program Files\\x.exe",22));
    CHECK(!w32_command_extend(&b,q));
    CHECK(!w32_command_token("C:\\Program Files\\App\\Setup.exe /r",&a,&b,&q)&&!q&&!strncmp(a,"C:\\Program",(size_t)(b-a))&&b-a==10);
    CHECK(w32_command_extend(&b,q)&&!strncmp(a,"C:\\Program Files\\App\\Setup.exe",(size_t)(b-a))&&b-a==30);
    CHECK(w32_command_extend(&b,q)&&!strcmp(b,""));
    CHECK(!w32_command_extend(&b,q));
    CHECK(w32_command_token("   ",&a,&b,&q)==2&&w32_command_token("\"\" x",&a,&b,&q)==2);
    /* fx-instacc round 5 (D9): lpApplicationName: the name exactly, no extension, no search */
    CHECK(!w32_image_begin_exact(&s,"tool")&&w32_image_next(&s,out,sizeof(out))==1&&!strcmp(out,"tool")&&!w32_image_next(&s,out,sizeof(out)));
    CHECK(!w32_image_begin_exact(&s,"tool.exe")&&w32_image_next(&s,out,sizeof(out))==1&&!strcmp(out,"tool.exe")&&!w32_image_next(&s,out,sizeof(out)));
    CHECK(!w32_image_begin_exact(&s,"/Programs/ciuknote")&&w32_image_next(&s,out,sizeof(out))==1&&!strcmp(out,"/Programs/ciuknote")&&
          !w32_image_next(&s,out,sizeof(out)));
    CHECK(w32_image_begin_exact(&s,"")==-ENOENT);
    /* fx-instacc round 5 (D8): the NULL-application command line after a word split */
    char quoted[64];const char *cmd="C:\\Program Files\\App\\Setup.exe /resume";
    CHECK(!w32_command_token(cmd,&a,&b,&q)&&w32_command_extend(&b,q));   /* "C:\\Program" then "C:\\Program Files\\App\\Setup.exe" */
    CHECK(!w32_command_quote(a,(unsigned)(b-a),b,quoted,sizeof(quoted))&&!strcmp(quoted,"\"C:\\Program Files\\App\\Setup.exe\" /resume"));
    CHECK(w32_command_quote(a,(unsigned)(b-a),b,quoted,10)==-ENAMETOOLONG);
    printf("fx-instacc shared image resolver: kernel order, native names, explicit paths, PATH (CP1252), bounds, kernel32 token and retry, "
           "round 5 exact lpApplicationName and quoted command line PASS (%u checks)\n",checks);
    return 0;
}
