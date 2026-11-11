/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "registry.h"
#include <stdio.h>
#include <string.h>
#include "wsh_defaults.inc"
#include "ole_defaults.inc"
static struct wr_key *ensure(struct wr_server *s,unsigned root,const char *path)
{
    /* Persisted deletion of a default key/value is an application change.
     * Only an entirely new hive is seeded; HKCC is synthesized every boot. */
    if(root<2&&s->hive[root].sequence)return s->roots[root];
    struct wr_key *k=s->roots[root];char part[W32R_NAME];
    while(*path){const char *e=strchr(path,'\\');size_t n=e?(size_t)(e-path):strlen(path);if(n>=sizeof(part))return NULL;
        memcpy(part,path,n);part[n]=0;struct wr_key *c=wr_child(s,k,part);if(!c)c=wr_add_key(s,k,part,root);if(!c)return NULL;k=c;if(!e)break;path=e+1;}
    return k;
}
static int string(struct wr_server *s,struct wr_key *k,const char *name,const char *value,int replace)
{
    if(!k)return 0;
    if(k->hive<2&&s->hive[k->hive].sequence)return 1;
    for(struct wr_value *v=k->values;v;v=v->next)if(wr_equal(v->name,name)&&!replace)return 1;
    uint8_t utf16[1024];size_t n=strlen(value)+1;if(n*2>sizeof(utf16))return 0;
    for(size_t i=0;i<n;i++){utf16[i*2]=(uint8_t)value[i];utf16[i*2+1]=0;}
    return !wr_put(s,k,name,1,utf16,(uint32_t)n*2);
}
/* A component installation runs once even on an older persisted hive.
 * Its durable marker prevents deleted associations from reappearing at boot. */
static struct wr_key *component_key(struct wr_server *s,const char *path)
{
    struct wr_key *key=s->roots[0];char part[W32R_NAME];
    while(*path) {
        const char *end=strchr(path,'\\');size_t n=end?(size_t)(end-path):strlen(path);
        if(!n||n>=sizeof(part))return NULL;memcpy(part,path,n);part[n]=0;
        struct wr_key *next=wr_child(s,key,part);if(!next)next=wr_add_key(s,key,part,0);
        if(!next)return NULL;key=next;if(!end)break;path=end+1;
    }
    return key;
}
static int component_string(struct wr_server *s,struct wr_key *key,const char *name,const char *text)
{
    if(!key)return 0;
    for(struct wr_value *v=key->values;v;v=v->next)if(wr_equal(v->name,name))return 1;
    uint8_t data[1024];size_t bytes=strlen(text)+1;if(bytes>sizeof(data)/2)return 0;
    for(size_t i=0;i<bytes;i++){data[2*i]=(uint8_t)text[i];data[2*i+1]=0;}
    return !wr_put(s,key,name,1,data,(uint32_t)bytes*2);
}
/* A component's generated HKCR table, written once per table version under
 * its marker (fx-bc-oleoop: a newer table reaches an existing hive; values
 * already present are kept, so a rerun only adds rows). */
#define COMPONENT_INSTALL(function, marker_path, table, table_version) \
static int function(struct wr_server *s) \
{ \
    static const char marker[]=marker_path; \
    struct wr_key *installed=wr_walk(s,0,marker); \
    if(installed)for(struct wr_value *v=installed->values;v;v=v->next) \
        if(wr_equal(v->name,"Installed")&&v->type==4&&v->bytes==4&&v->data[0]==(table_version)&&!v->data[1]&&!v->data[2]&&!v->data[3])return 1; \
    for(unsigned i=0;i<sizeof(table)/sizeof(*table);i++) { \
        char path[512];int n=snprintf(path,sizeof(path),"Software\\Classes\\%s",table[i].key); \
        if(n<0||(size_t)n>=sizeof(path))return 0; \
        struct wr_key *key=component_key(s,path); \
        if(!key||(table[i].value&&!component_string(s,key,table[i].name,table[i].value)))return 0; \
    } \
    installed=component_key(s,marker);const uint8_t version[4]={(table_version),0,0,0}; \
    return installed&&!wr_put(s,installed,"Installed",4,version,sizeof(version)); \
}
COMPONENT_INSTALL(wsh_install,"Software\\CiukiOS\\Components\\WSH",wsh_defaults,1)
/* fx-bc-w32q round 3: the OLE system registration (ole32 proxy/stub
 * interfaces, OLE automation, the Text Object Model), generated from the
 * DLLs' own WINE_REGISTRY resources by scripts/win32/wsh_registration.py
 * render_ole; Windows 98 Setup writes the same keys. */
/* Version 2 (fx-bc-oleoop): adds the ACTXPRXY proxy/stub rows. */
COMPONENT_INSTALL(ole_install,"Software\\CiukiOS\\Components\\OLE",ole_defaults,2)
static int directplay(struct wr_server *s)
{
    static const struct {
        const char *name;
        const char *guid;
        unsigned reserved;
    } providers[] = {
        {"Internet TCP/IP Connection For DirectPlay", "{36E95EE0-8577-11CF-960C-0080C7534E82}", 500},
        {"IPX Connection For DirectPlay", "{685BC400-9D2C-11CF-A9CD-00AA006886E3}", 50}
    };
    /* Match loader/wine.inf.in of the pinned Wine. Persisted hives belong to
     * the user: no provider is re-created after an explicit deletion. */
    if (s->hive[0].sequence) return 1;
    for (unsigned i = 0; i < sizeof(providers) / sizeof(*providers); ++i) {
        char path[256];
        snprintf(path, sizeof(path), "Software\\Microsoft\\DirectPlay\\Service Providers\\%s", providers[i].name);
        struct wr_key *key = ensure(s, 0, path);
        if (!string(s, key, "DescriptionA", providers[i].name, 0) ||
            !string(s, key, "DescriptionW", providers[i].name, 0) ||
            !string(s, key, "Guid", providers[i].guid, 0) ||
            !string(s, key, "Path", "dpwsockx.dll", 0)) return 0;
        uint8_t reserved[4] = {(uint8_t)providers[i].reserved, (uint8_t)(providers[i].reserved >> 8), 0, 0};
        const uint8_t zero[4] = {0};
        if (wr_put(s, key, "dwReserved1", 4, reserved, sizeof(reserved)) ||
            wr_put(s, key, "dwReserved2", 4, zero, sizeof(zero))) return 0;
    }
    return ensure(s, 0, "Software\\Microsoft\\DirectPlay\\Applications") != NULL;
}
int wr_defaults(struct wr_server *s,unsigned width,unsigned height,unsigned bpp)
{
    if (!directplay(s)) return 0;
    const char *cv="Software\\Microsoft\\Windows\\CurrentVersion";
    static const char *const settings[][2]={
        {"ProgramFilesDir","C:\\Program Files"},{"CommonFilesDir","C:\\Program Files\\Common Files"},
        {"Version","Windows 98"},{"VersionNumber","4.10.2222"},{"SubVersionNumber"," A "},
        {"ProductName","Microsoft Windows 98"},{"RegisteredOwner","Ciuki"},{"RegisteredOrganization","CiukiOS"},
        {"MediaPath","C:\\WINDOWS\\MEDIA"},{"SystemRoot","C:\\WINDOWS"}};
    struct wr_key *current=ensure(s,0,cv);if(!current)return 0;
    for(unsigned i=0;i<sizeof(settings)/sizeof(*settings);i++)if(!string(s,current,settings[i][0],settings[i][1],0))return 0;
    if(!ensure(s,1,".DEFAULT"))return 0;
    static const char *const containers[]={"App Paths","Uninstall","Run","RunOnce","SharedDLLs","Fonts","Explorer\\Shell Folders","Explorer\\User Shell Folders"};
    for(unsigned root=0;root<2;root++)for(unsigned i=0;i<sizeof(containers)/sizeof(*containers);i++){
        char path[256];snprintf(path,sizeof(path),"%s%s\\%s",root?".DEFAULT\\":"",cv,containers[i]);if(!ensure(s,root,path))return 0;
    }
    static const char *const folders[][2]={{"Desktop","C:\\WINDOWS\\Desktop"},{"Programs","C:\\WINDOWS\\Start Menu\\Programs"},
        {"Start Menu","C:\\WINDOWS\\Start Menu"},{"Startup","C:\\WINDOWS\\Start Menu\\Programs\\StartUp"},
        {"Personal","C:\\Documents"},{"Fonts","C:\\WINDOWS\\FONTS"},{"AppData","C:\\WINDOWS\\Application Data"},
        {"Recent","C:\\WINDOWS\\Recent"},{"SendTo","C:\\WINDOWS\\SendTo"},
        {"Favorites","C:\\WINDOWS\\Favorites"},{"Templates","C:\\WINDOWS\\Templates"},
        {"Cache","C:\\WINDOWS\\Temporary Internet Files"},{"Cookies","C:\\WINDOWS\\Cookies"},
        {"History","C:\\WINDOWS\\History"},
        {"Common Desktop","C:\\WINDOWS\\Desktop"},{"Common Programs","C:\\WINDOWS\\Start Menu\\Programs"}};
    for(unsigned root=0;root<2;root++)for(unsigned user=0;user<2;user++){
        char path[256];snprintf(path,sizeof(path),"%s%s\\Explorer\\%sShell Folders",root?".DEFAULT\\":"",cv,user?"User ":"");
        struct wr_key *k=ensure(s,root,path);for(unsigned i=0;i<sizeof(folders)/sizeof(*folders);i++)if(!string(s,k,folders[i][0],folders[i][1],0))return 0;
    }
    /* sec-user-04: the remaining Windows XP all-users values of HKLM
     * (CSIDL_COMMON_STARTMENU/STARTUP/APPDATA/DOCUMENTS, the same locations
     * sdk/win32/shell/folders.c answers); per-user values live in each
     * profile hive (storage.c profile_folders). Machine hive only. */
    static const char *const common[][2]={{"Common Start Menu","C:\\WINDOWS\\Start Menu"},
        {"Common Startup","C:\\WINDOWS\\Start Menu\\Programs\\StartUp"},
        {"Common AppData","C:\\WINDOWS\\Application Data"},{"Common Documents","C:\\Documents"}};
    for(unsigned user=0;user<2;user++){
        char path[256];snprintf(path,sizeof(path),"%s\\Explorer\\%sShell Folders",cv,user?"User ":"");
        struct wr_key *k=ensure(s,0,path);for(unsigned i=0;i<sizeof(common)/sizeof(*common);i++)if(!string(s,k,common[i][0],common[i][1],0))return 0;
    }
    /* --- end sec-user-04 --- */
    struct wr_key *dx=ensure(s,0,"Software\\Microsoft\\DirectX");
    if(!string(s,dx,"Version","4.07.00.0716",0))return 0;
    const uint8_t installed[]={0,0,0,0,7,0,0,0};
    int exists=0;for(struct wr_value *v=dx->values;v;v=v->next)if(wr_equal(v->name,"InstalledVersion"))exists=1;
    if(!s->hive[0].sequence&&!exists&&wr_put(s,dx,"InstalledVersion",3,installed,sizeof(installed)))return 0;
    static const char *const classes[][2]={
        {".lnk","lnkfile"},{".exe","exefile"},{".txt","txtfile"},
        {"txtfile","Text Document"},
        {".md","txtfile"},{".log","txtfile"},{".cfg","txtfile"},{".ini","txtfile"},{".conf","txtfile"},
        {".csv","txtfile"},{".json","txtfile"},{".c","txtfile"},{".h","txtfile"},{".asm","txtfile"},
        {".bmp","CiukiOS.Image"},{".png","CiukiOS.Image"},{".jpg","CiukiOS.Image"},{".jpeg","CiukiOS.Image"},
        {".jpe","CiukiOS.Image"},{".gif","CiukiOS.Image"},{".xrgb","CiukiOS.Image"},
        {"CiukiOS.Image","Image"},{"CiukiOS.Image\\shell\\open\\command","\"/Programs/viewer\" \"%1\""},
        {"CiukiOS.Image\\shell\\edit\\command","\"/Programs/paint\" \"%1\""},
        {".mid","CiukiOS.Media"},{".rmi","CiukiOS.Media"},{".avi","CiukiOS.Media"},
        {".mpg","CiukiOS.Media"},{".mpeg","CiukiOS.Media"},{".mov","CiukiOS.Media"},{".qt","CiukiOS.Media"},
        {".m1v","CiukiOS.Media"},{".mpa","CiukiOS.Media"},{".mp1","CiukiOS.Media"},{".mp2","CiukiOS.Media"},
        {".wav","CiukiOS.Audio"},{".mp3","CiukiOS.Audio"},{".ogg","CiukiOS.Audio"},{".m3u","CiukiOS.Audio"},
        {"CiukiOS.Media","Media clip"},{"CiukiOS.Media\\shell\\open\\command","\"/Programs/mplayer\" \"%1\""},
        {"CiukiOS.Audio","Audio"},{"CiukiOS.Audio\\shell\\open\\command","\"/Programs/music\" \"%1\""},
        {"exefile\\shell\\open\\command","\"%1\" %*"},{"txtfile\\shell\\open\\command","\"/Programs/ciuknote\" \"%1\""},
        {"CiukiOS.Media.1","Media Clip"},
        {"CiukiOS.Media.1\\CLSID","{30CA9421-2D40-4B8E-9123-4349554B494D}"},
        {"CLSID\\{30CA9421-2D40-4B8E-9123-4349554B494D}","Media Clip"},
        {"CLSID\\{30CA9421-2D40-4B8E-9123-4349554B494D}\\ProgID","CiukiOS.Media.1"},
        {"CLSID\\{30CA9421-2D40-4B8E-9123-4349554B494D}\\InprocServer32","mediaobj.dll"},
        {"CLSID\\{30CA9421-2D40-4B8E-9123-4349554B494D}\\Verb\\0","Play,0,2"},
        {"CLSID\\{E436EBB3-524F-11CE-9F53-0020AF0BA770}\\InprocServer32","quartz.dll"},
        {"CLSID\\{D7B70EE0-4340-11CF-B063-0020AFC2CD35}\\InprocServer32","ddraw.dll"},
        {"CLSID\\{47D4D946-62E8-11CF-93BC-444553540000}\\InprocServer32","dsound.dll"},
        {"CLSID\\{3901CC3F-84B5-4FA4-BA35-AA8172B8A09B}\\InprocServer32","dsound.dll"},
        {"CLSID\\{B0210780-89CD-11D0-AF08-00A0C925CD16}\\InprocServer32","dsound.dll"},
        {"CLSID\\{E4BCAC13-7F99-4908-9A8E-74E3BF24B6E1}\\InprocServer32","dsound.dll"},
        {"CLSID\\{25E609E0-B259-11CF-BFC7-444553540000}\\InprocServer32","dinput.dll"},
        {"CLSID\\{25E609E4-B259-11CF-BFC7-444553540000}\\InprocServer32","dinput8.dll"},
        {"CLSID\\{D1EB6D20-8923-11D0-9D97-00A0C90A43CB}\\InprocServer32","dplayx.dll"},
        {"CLSID\\{2FE8F810-B2A5-11D0-A787-0000F803ABFC}\\InprocServer32","dplayx.dll"},
        {"CLSID\\{00021401-0000-0000-C000-000000000046}\\InprocServer32","shell32.dll"}};
    for(unsigned i=0;i<sizeof(classes)/sizeof(*classes);i++){
        char path[512];snprintf(path,sizeof(path),"Software\\Classes\\%s",classes[i][0]);if(!string(s,ensure(s,0,path),"",classes[i][1],0))return 0;
    }
    if(!wsh_install(s)||!ole_install(s))return 0;
    static const char *const input_classes[]={
        "Software\\Classes\\CLSID\\{25E609E0-B259-11CF-BFC7-444553540000}\\InprocServer32",
        "Software\\Classes\\CLSID\\{25E609E4-B259-11CF-BFC7-444553540000}\\InprocServer32"};
    for(unsigned i=0;i<sizeof(input_classes)/sizeof(*input_classes);i++)
        if(!string(s,ensure(s,0,input_classes[i]),"ThreadingModel","Both",0))return 0;
    if(!ensure(s,0,"Software\\Classes\\lnkfile")||!ensure(s,0,"Software\\CiukiOS\\Win32"))return 0;
    if(!string(s,ensure(s,0,"System\\CurrentControlSet\\Control\\MediaResources"),"Description","CiukiOS audio",0)||
       !string(s,ensure(s,0,"System\\CurrentControlSet\\Services\\Class\\Display"),"Description","CiukiOS display",0))return 0;
    struct wr_key *display=ensure(s,2,"Display\\Settings");char resolution[64];snprintf(resolution,sizeof(resolution),"%u,%u",width,height);
    uint8_t depth[4]={(uint8_t)bpp,0,0,0};
    if(!string(s,display,"Resolution",resolution,1)||wr_put(s,display,"BitsPerPixel",4,depth,4))return 0;
    static const char *const user[][3]={{"Desktop","Wallpaper",""},{"Desktop","ScreenSaveActive","0"},
        {"International","Locale","00000409"},{"International","sCountry","United States"},{"International","sLanguage","ENU"},
        {"International","sShortDate","M/d/yy"},{"International","sTimeFormat","h:mm:ss tt"},
        {"Mouse","MouseSensitivity","10"},{"Mouse","DoubleClickSpeed","500"},{"Mouse","SwapMouseButtons","0"}};
    for(unsigned i=0;i<sizeof(user)/sizeof(*user);i++){
        char path[256];snprintf(path,sizeof(path),".DEFAULT\\Control Panel\\%s",user[i][0]);if(!string(s,ensure(s,1,path),user[i][1],user[i][2],0))return 0;
    }
    return 1;
}
