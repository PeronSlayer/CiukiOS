/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "registry.h"
#include <w32/dxlevel.h>
#include <stdio.h>
#include <string.h>
#include "wsh_defaults.inc"
#include "ole_defaults.inc"
#include "shell_defaults.inc"
#include "help_defaults.inc"
#include "msi_defaults.inc"
#include "stockapps_defaults.inc"
#include "dx81_defaults.inc"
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
/* A component's generated table, written once per table version under its
 * marker (fx-bc-oleoop: a newer table reaches an existing hive; values
 * already present are kept, so a rerun only adds rows). PREFIX is prepended
 * to each key: "Software\\Classes\\" for an HKCR table, "" for HKLM paths
 * (fx-bc-w32q round 4). */
#define COMPONENT_INSTALL_AT(function, marker_path, table, prefix, table_version) \
static int function(struct wr_server *s) \
{ \
    static const char marker[]=marker_path; \
    struct wr_key *installed=wr_walk(s,0,marker); \
    if(installed)for(struct wr_value *v=installed->values;v;v=v->next) \
        if(wr_equal(v->name,"Installed")&&v->type==4&&v->bytes==4&&v->data[0]==(table_version)&&!v->data[1]&&!v->data[2]&&!v->data[3])return 1; \
    for(unsigned i=0;i<sizeof(table)/sizeof(*table);i++) { \
        char path[512];int n=snprintf(path,sizeof(path),"%s%s",prefix,table[i].key); \
        if(n<0||(size_t)n>=sizeof(path))return 0; \
        struct wr_key *key=component_key(s,path); \
        if(!key||(table[i].value&&!component_string(s,key,table[i].name,table[i].value)))return 0; \
    } \
    installed=component_key(s,marker);const uint8_t version[4]={(table_version),0,0,0}; \
    return installed&&!wr_put(s,installed,"Installed",4,version,sizeof(version)); \
}
#define COMPONENT_INSTALL(function, marker_path, table, table_version) \
    COMPONENT_INSTALL_AT(function, marker_path, table, "Software\\Classes\\", table_version)
/* fx-zipopen: seed on existing hives too, without overwriting an installer or
 * recreating a registration the user subsequently removed. */
static const struct { const char *key, *name, *value; } zip_defaults[] = {
    {".zip", "", "CompressedFolder"},
    {"CompressedFolder", "", "Compressed (zipped) Folder"},
    {"CompressedFolder\\shell", "", "open"},
    {"CompressedFolder\\shell\\open\\command", "", "\"/Programs/files\" \"zip:%1|\""}};
COMPONENT_INSTALL(zip_install,"Software\\CiukiOS\\Components\\CompressedFolder",zip_defaults,1)
static const struct { const char *key, *name, *value; } iso_defaults[] = {
    {".iso", "", "CiukiOS.IsoFile"},
    {"CiukiOS.IsoFile", "", "Disc Image File"},
    {"CiukiOS.IsoFile\\shell", "", "mount"},
    {"CiukiOS.IsoFile\\shell\\mount", "", "&Mount"},
    {"CiukiOS.IsoFile\\shell\\mount\\command", "", "\"/Programs/files\" \"--mount=%1\""},
    {"CiukiOS.IsoFile\\shell\\open\\command", "", "\"/Programs/files\" \"--mount=%1\""}};
COMPONENT_INSTALL(iso_install,"Software\\CiukiOS\\Components\\IsoMount",iso_defaults,1)
/* fx-explorerperf round 5: File > New > Compressed (zipped) Folder, as Windows XP's New menu offers it. Microsoft's
 * "Extending the New Submenu" (Platform SDK): a ShellNew subkey under the file extension key; its REG_BINARY Data
 * value is the new file's content ("Creates a file containing specified data"). The content is an empty archive: one
 * end of central directory record (PKWARE APPNOTE.TXT 4.3.16: "PK\5\6", zero counts, sizes and offset, no
 * comment), which Files opens as an empty compressed folder and writes into. Its own marker: a hive whose
 * CompressedFolder component is already installed gets it once, and a removed value does not come back. */
static int zip_shellnew_install(struct wr_server *s)
{
    static const char marker[]="Software\\CiukiOS\\Components\\CompressedFolderNew";
    struct wr_key *installed=wr_walk(s,0,marker);
    if(installed)for(struct wr_value *v=installed->values;v;v=v->next)if(wr_equal(v->name,"Installed"))return 1;
    struct wr_key *key=component_key(s,"Software\\Classes\\.zip\\ShellNew");if(!key)return 0;
    int present=0;for(struct wr_value *v=key->values;v;v=v->next)if(wr_equal(v->name,"Data"))present=1;
    static const uint8_t empty_archive[22]={0x50,0x4b,0x05,0x06};
    if(!present&&wr_put(s,key,"Data",3,empty_archive,sizeof(empty_archive)))return 0;
    installed=component_key(s,marker);const uint8_t version[4]={1,0,0,0};
    return installed&&!wr_put(s,installed,"Installed",4,version,sizeof(version));
}
/* Version 2 (fx-bc-net7): adds the .wsh/WSHFile settings-file rows.
 * Version 3 (fx-bc-net7 round 4): adds the .wsf/WSFFile Windows Script File rows. */
COMPONENT_INSTALL(wsh_install,"Software\\CiukiOS\\Components\\WSH",wsh_defaults,3)
/* fx-bc-w32q round 3: the OLE system registration (ole32 proxy/stub
 * interfaces, OLE automation, the Text Object Model), generated from the
 * DLLs' own WINE_REGISTRY resources by scripts/win32/wsh_registration.py
 * render_ole; Windows 98 Setup writes the same keys. */
/* Version 2 (fx-bc-oleoop): adds the ACTXPRXY proxy/stub rows.
 * Version 3 (fx-inst-ikernel): adds the OLE Automation type libraries 1.0
 * and 2.0 (STDOLE32.TLB, STDOLE2.TLB) and the stdole2 interface rows. */
COMPONENT_INSTALL(ole_install,"Software\\CiukiOS\\Components\\OLE",ole_defaults,3)
/* fx-bc-w32q round 4: SHELL32's own registration (the Shell type library
 * and automation interfaces, the shell classes with InprocServer32, the
 * Explorer desktop and My Computer namespaces), generated by
 * scripts/win32/wsh_registration.py render_shell; keys are HKLM paths.
 * Before it only the Shortcut class was registered (by hand, below), so
 * CoCreateInstance of Shell.Application, the drag-and-drop helper,
 * AutoComplete and the shell folders reported REGDB_E_CLASSNOTREG. Values a
 * hive already has are kept. Windows 98 Setup writes the same keys. */
COMPONENT_INSTALL_AT(shell_install,"Software\\CiukiOS\\Components\\Shell",shell_defaults,"",1)
/* fx-bc-net7 round 4: programs find wab32.dll through WAB_DLL_PATH_KEY
 * (mingw-w64 wabapi.h) and LoadLibrary its default value; Windows 98 and
 * Internet Explorer Setup write %CommonProgramFiles%\System\wab32.dll
 * (Mozilla bug 464704). The loader binds the builtin by its base name. */
static const struct { const char *key, *name, *value; } wab_defaults[] = {
    {"Software\\Microsoft\\WAB\\DLLPath", "", "C:\\Program Files\\Common Files\\System\\wab32.dll"}};
COMPONENT_INSTALL_AT(wab_install,"Software\\CiukiOS\\Components\\WAB",wab_defaults,"",1)
/* fx-wormsauto: the Internet Explorer identity of Windows 98 Second Edition,
 * which ships Internet Explorer 5 integrated (Microsoft KB 164539, "How to
 * determine which version of Internet Explorer is installed": the "Version"
 * string under HKLM\Software\Microsoft\Internet Explorer exists from
 * Internet Explorer 4.0 on, 5.00.2614.3500 is "Internet Explorer 5 (Windows
 * 98 Second Edition)"; "Build" is the five-digit major+build form, e.g.
 * "52014.0216" for 5.00.2014.0216; "IVer" stays "103" for the programs that
 * still test the Internet Explorer 3 value). Wine 10.0
 * programs/iexplore/iexplore.inf writes the same three-value key for its own
 * version. Period autoruns read it before anything else: the Sold Out
 * "Setup.Now" PreLoad of the Worms Armageddon CD compares Val(Version) with
 * 4.71 and stops with "Setup could not detect Microsoft Internet Explorer"
 * without it. Values a hive already has are kept (a later Internet Explorer
 * setup writes its own). */
static const struct { const char *key, *name, *value; } ie_defaults[] = {
    {"Software\\Microsoft\\Internet Explorer", "Version", "5.00.2614.3500"},
    {"Software\\Microsoft\\Internet Explorer", "Build", "52614.3500"},
    {"Software\\Microsoft\\Internet Explorer", "IVer", "103"}};
COMPONENT_INSTALL_AT(ie_install,"Software\\CiukiOS\\Components\\IE",ie_defaults,"",1)
/* fx-rtfm round 4: registration files (.reg). Windows 98 associates them
 * with the Registry Editor ("You can also just double-click a filename.reg
 * file. The extension is associated with Regedit", Windows 98 Resource Kit
 * ch. 31); the default verb "open", displayed Mer&ge, runs REGEDIT "%1",
 * which asks before merging (KB 310516); Edit opens the file as text. The
 * keys are those of ReactOS boot/bootdata/hivecls.inf (.reg = regfile, open
 * = MERGE "regedit.exe "%1"", edit = Notepad) with CiukiOS's own programs.
 * Values a hive already has (a user's own association) are kept. */
static const struct { const char *key, *name, *value; } regfile_defaults[] = {
    {".reg", "", "regfile"},
    {"regfile", "", "Registration Entries"},
    {"regfile\\shell", "", "open"},
    {"regfile\\shell\\open", "", "Mer&ge"},
    {"regfile\\shell\\open\\command", "", "\"/Programs/regedit\" \"%1\""},
    {"regfile\\shell\\edit\\command", "", "\"/Programs/ciuknote\" \"%1\""}};
COMPONENT_INSTALL(regfile_install,"Software\\CiukiOS\\Components\\RegFile",regfile_defaults,1)
/* fx-updatedist: a CiukiOS update package (.cup) opens in CiukiOS Update with
 * the package selected, as a Windows Installer package opens in its installer
 * (HKCR\.msi = Msi.Package, open = msiexec /i "%1"). Once on fresh and
 * existing hives: a computer updated from ciukios.com keeps its hive. No
 * DefaultIcon (CiukiOS Update has no icon file); Files draws "type:.cup"
 * (libdeskui icon_map.c). A user's own association is kept. */
static const struct { const char *key, *name, *value; } update_defaults[] = {
    {".cup", "", "CiukiOS.Update"},
    {"CiukiOS.Update", "", "CiukiOS Update Package"},
    {"CiukiOS.Update\\shell\\open\\command", "", "\"/Programs/update\" \"%1\""}};
COMPONENT_INSTALL(update_install,"Software\\CiukiOS\\Components\\UpdatePackage",update_defaults,1)
/* fx-winhelp: install the original ITSS/HHCTRL COM classes and file verbs
 * once on fresh and existing hives; never overwrite a user's association. */
COMPONENT_INSTALL(help_install,"Software\\CiukiOS\\Components\\Help",help_defaults,1)
/* fx-inst-msi: Windows Installer 2.0 (the reused Wine 10.0 MSI.DLL and
 * MSIEXEC.EXE in C:\\WINDOWS\\SYSTEM): MSI.DLL's own COM and type library
 * registration, the .msi/.msp verbs and the Installer key, generated by
 * scripts/win32/msi.py; keys are HKLM paths. Values a hive already has (a
 * user's own association) are kept. */
COMPONENT_INSTALL_AT(msi_install,"Software\\CiukiOS\\Components\\MSI",msi_defaults,"",1)
/* fx-d3d89 round 2: the DirectX 8.1 runtime lane (DirectPlay 8, DirectMusic,
 * the DirectSound effect DMOs, Direct3D Retained Mode, DirectDraw Ex and
 * DxDiag from the pinned Wine 10.0, in C:\\WINDOWS\\SYSTEM): the classes their
 * DllRegisterServer writes (the PEs' WINE_REGISTRY resources) and Wine's
 * wine.inf DirectMusic defaults, generated by scripts/win32/wine_dx81.py;
 * keys are HKLM paths. The DirectX 8.1 redistributable registers the same
 * DLLs (dxdllreg.inf). Values a hive already has are kept. */
COMPONENT_INSTALL_AT(dx81_install,"Software\\CiukiOS\\Components\\DirectX81",dx81_defaults,"",1)
/* fx-dxextras: the DirectMusic default GM collection (w32/dxlevel.h
 * W32_DX_GM_COLLECTION_PATH), the free FluidR3 DLS conversion. Wine 10.0
 * dlls/dmloader/loader.c get_default_gm_path reads this value for
 * GUID_DefaultGMCollection; the DirectX redistributable writes it for its
 * gm.dls (directx.inf [add98.reg]). A value a hive already has is kept. */
static const struct { const char *key, *name, *value; } dmusic_gm_defaults[] = {
    {"Software\\Microsoft\\DirectMusic", "GMFilePath", W32_DX_GM_COLLECTION_PATH}};
COMPONENT_INSTALL_AT(dmusic_gm_install,"Software\\CiukiOS\\Components\\DirectMusicGM",dmusic_gm_defaults,"",1)
/* fx-inst-sysfacts: the Windows 98 SE facts installers read, delivered as a
 * component so that an installed hive gets them too (ensure() seeds only a
 * new hive: a fact added later never reached an existing system). Values a
 * hive already has are kept. The Internet Explorer and Shockwave facts are
 * fx-wormsauto's and are not in this table. Sources: the values of
 * wr_defaults below (GetVersionEx 4.10.2222 " A ", fx-installers), DirectX
 * 7.0a (KB 179113; the level CiukiOS implements, w32/dxlevel.h),
 * DevicePath %windir%\INF (Windows 9x SETUPX INF search path), the Windows
 * 9x RunServices/RunServicesOnce keys (KB 179365). */
static const struct { const char *key, *name, *value; } facts_defaults[] = {
    {"Software\\Microsoft\\Windows\\CurrentVersion", "Version", "Windows 98"},
    {"Software\\Microsoft\\Windows\\CurrentVersion", "VersionNumber", "4.10.2222"},
    {"Software\\Microsoft\\Windows\\CurrentVersion", "SubVersionNumber", " A "},
    {"Software\\Microsoft\\Windows\\CurrentVersion", "ProductName", "Microsoft Windows 98"},
    {"Software\\Microsoft\\Windows\\CurrentVersion", "ProgramFilesDir", "C:\\Program Files"},
    {"Software\\Microsoft\\Windows\\CurrentVersion", "CommonFilesDir", "C:\\Program Files\\Common Files"},
    {"Software\\Microsoft\\Windows\\CurrentVersion", "MediaPath", "C:\\WINDOWS\\MEDIA"},
    {"Software\\Microsoft\\Windows\\CurrentVersion", "DevicePath", "C:\\WINDOWS\\INF"},
    {"Software\\Microsoft\\Windows\\CurrentVersion\\RunServices", NULL, NULL},
    {"Software\\Microsoft\\Windows\\CurrentVersion\\RunServicesOnce", NULL, NULL},
    {"Software\\Microsoft\\Windows\\CurrentVersion\\SharedDLLs", NULL, NULL},
    {"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths", NULL, NULL},
    {"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", NULL, NULL},
    {"Software\\Microsoft\\DirectX", "Version", W32_DX_VERSION_STRING}};
COMPONENT_INSTALL_AT(facts_install,"Software\\CiukiOS\\Components\\Win98Facts",facts_defaults,"",1)
/* fx-stockapps: installed updates acquire the stock executable App Paths
 * once; an existing value or a later user deletion is preserved. */
COMPONENT_INSTALL_AT(stockapps_install,"Software\\CiukiOS\\Components\\StockApps",stockapps_defaults,"",1)
/* fx-gap61 (W32-2): the CryptoAPI 1.0 provider registration of Windows 98
 * (docs/validation/fx-gap61-w32r3-crypt.md). ADVAPI32's CryptAcquireContext (the
 * reused Wine advapi32 client, ADVCRYPT.DLL) reads, under
 * HKLM\Software\Microsoft\Cryptography\Defaults, Provider\<name> "Image Path"
 * (the provider DLL, loaded with LoadLibrary) and "Type" (REG_DWORD), and
 * "Provider Types\Type NNN" "Name" for the machine default of a type. The
 * Microsoft Base Cryptographic Provider (RSABASE.DLL of Windows 95/98; its
 * image here is the reused Wine RSAENH.DLL) is the Type 001 default as on
 * Windows 98; the Enhanced provider (RSAENH.DLL of the 128-bit upgrade) is
 * registered as well. Values a hive already has are kept; run once per
 * table version under the marker, like the other components. */
static int crypto_install(struct wr_server *s)
{
    static const char marker[]="Software\\CiukiOS\\Components\\CryptoAPI";
    static const char *const providers[]={"Microsoft Base Cryptographic Provider v1.0",
        "Microsoft Enhanced Cryptographic Provider v1.0"};
    struct wr_key *installed=wr_walk(s,0,marker);
    if(installed)for(struct wr_value *v=installed->values;v;v=v->next)
        if(wr_equal(v->name,"Installed")&&v->type==4&&v->bytes==4&&v->data[0]==1&&!v->data[1]&&!v->data[2]&&!v->data[3])return 1;
    for(unsigned i=0;i<sizeof(providers)/sizeof(*providers);i++){
        char path[256];
        int n=snprintf(path,sizeof(path),"Software\\Microsoft\\Cryptography\\Defaults\\Provider\\%s",providers[i]);
        if(n<0||(size_t)n>=sizeof(path))return 0;
        struct wr_key *key=component_key(s,path);
        if(!key||!component_string(s,key,"Image Path","rsaenh.dll"))return 0;
        int has_type=0;
        for(struct wr_value *v=key->values;v;v=v->next)if(wr_equal(v->name,"Type"))has_type=1;
        const uint8_t type[4]={1,0,0,0};
        if(!has_type&&wr_put(s,key,"Type",4,type,sizeof(type)))return 0;
    }
    struct wr_key *type1=component_key(s,"Software\\Microsoft\\Cryptography\\Defaults\\Provider Types\\Type 001");
    if(!type1||!component_string(s,type1,"Name",providers[0])||
       !component_string(s,type1,"TypeName","RSA Full (Signature and Key Exchange)"))return 0;
    installed=component_key(s,marker);const uint8_t version[4]={1,0,0,0};
    return installed&&!wr_put(s,installed,"Installed",4,version,sizeof(version));
}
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
/* fx-d3d89: HKLM\\Software\\Microsoft\\DirectX names the DirectX level of the
 * running system (w32/dxlevel.h, the one definition) on every hive, a
 * persisted one included. Version (REG_SZ) and InstalledVersion (REG_BINARY)
 * are written once per level, as the DirectX runtime setup rewrites them when
 * it installs a level; the marker records the level they were written for,
 * so a hive installed at an older level follows a new one, and between level
 * changes a value set by someone else is kept. InstalledVersion holds the
 * major number in its fourth byte: DirectX 9.0c is 00 00 00 09 00 00 00 00
 * (Wine 10.0 loader/wine.inf.in section [DirectX], ReactOS's default hive
 * and the value Windows itself shows, Microsoft Q&A). The earlier
 * {0,0,0,0,7,0,0,0} put it in the fifth byte. No source gives the trailing
 * minor byte for another level, so it stays 0. */
static int utf16_value(struct wr_server *s,struct wr_key *k,const char *name,const char *text)
{
    uint8_t data[64];size_t n=strlen(text)+1;if(!k||n*2>sizeof(data))return 0;
    for(size_t i=0;i<n;i++){data[2*i]=(uint8_t)text[i];data[2*i+1]=0;}
    return !wr_put(s,k,name,1,data,(uint32_t)n*2);
}
static int directx_level_install(struct wr_server *s)
{
    static const char marker_path[]="Software\\CiukiOS\\Components\\DirectX",level[]=W32_DX_VERSION_STRING;
    struct wr_key *marker=wr_walk(s,0,marker_path);
    if(marker)for(struct wr_value *v=marker->values;v;v=v->next) {
        if(!wr_equal(v->name,"Level")||v->type!=1||v->bytes!=2*sizeof(level))continue;
        size_t i=0;while(i<sizeof(level)&&v->data[2*i]==(uint8_t)level[i]&&!v->data[2*i+1])i++;
        if(i==sizeof(level))return 1;
    }
    struct wr_key *dx=component_key(s,"Software\\Microsoft\\DirectX");
    const uint8_t installed[8]={0,0,0,W32_DX_INSTALLED_LEVEL,0,0,0,0};
    if(!utf16_value(s,dx,"Version",level)||wr_put(s,dx,"InstalledVersion",3,installed,sizeof(installed)))return 0;
    return utf16_value(s,component_key(s,marker_path),"Level",level);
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
    if(!directx_level_install(s))return 0;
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
        /* Windows DirectDraw COM classes (Wine ddraw_classes.idl). */
        {"CLSID\\{D7B70EE0-4340-11CF-B063-0020AFC2CD35}","DirectDraw Object"},
        {"CLSID\\{3C305196-50DB-11D3-9CFE-00C04FD930C5}","DirectDraw 7 Object"},
        {"CLSID\\{593817A0-7DB3-11CF-A2DE-00AA00B93356}","DirectDraw Clipper Object"},
        {"CLSID\\{D7B70EE0-4340-11CF-B063-0020AFC2CD35}\\InprocServer32","ddraw.dll"},
        {"CLSID\\{3C305196-50DB-11D3-9CFE-00C04FD930C5}\\InprocServer32","ddraw.dll"},
        {"CLSID\\{593817A0-7DB3-11CF-A2DE-00AA00B93356}\\InprocServer32","ddraw.dll"},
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
    if(!iso_install(s)||!zip_install(s)||!zip_shellnew_install(s)||!wsh_install(s)||!ole_install(s)||!shell_install(s)||!wab_install(s)||!help_install(s)||!regfile_install(s)||!update_install(s)||!ie_install(s)||!facts_install(s)||!stockapps_install(s)||!msi_install(s)||!crypto_install(s)||!dx81_install(s)||!dmusic_gm_install(s))return 0;
    static const char *const both_classes[]={
        "Software\\Classes\\CLSID\\{D7B70EE0-4340-11CF-B063-0020AFC2CD35}\\InprocServer32",
        "Software\\Classes\\CLSID\\{3C305196-50DB-11D3-9CFE-00C04FD930C5}\\InprocServer32",
        "Software\\Classes\\CLSID\\{593817A0-7DB3-11CF-A2DE-00AA00B93356}\\InprocServer32",
        "Software\\Classes\\CLSID\\{25E609E0-B259-11CF-BFC7-444553540000}\\InprocServer32",
        "Software\\Classes\\CLSID\\{25E609E4-B259-11CF-BFC7-444553540000}\\InprocServer32",
        /* fx-gtad3d round 4: CLSID_FilterGraph, threading(both) in Wine 10.0
         * dlls/quartz/quartz_strmif.idl; without a model combase hosts it in
         * the main STA for any other apartment (apartment.c
         * apartment_get_inproc_class_object). */
        "Software\\Classes\\CLSID\\{E436EBB3-524F-11CE-9F53-0020AF0BA770}\\InprocServer32"};
    for(unsigned i=0;i<sizeof(both_classes)/sizeof(*both_classes);i++)
        if(!string(s,ensure(s,0,both_classes[i]),"ThreadingModel","Both",0))return 0;
    if(!ensure(s,0,"Software\\Classes\\lnkfile")||!ensure(s,0,"Software\\CiukiOS\\Win32"))return 0;
    if(!string(s,ensure(s,0,"System\\CurrentControlSet\\Control\\MediaResources"),"Description","CiukiOS audio",0)||
       !string(s,ensure(s,0,"System\\CurrentControlSet\\Services\\Class\\Display"),"Description","CiukiOS display",0))return 0;
    struct wr_key *display=ensure(s,2,"Display\\Settings");char resolution[64];snprintf(resolution,sizeof(resolution),"%u,%u",width,height);
    uint8_t depth[4]={(uint8_t)bpp,0,0,0};
    if(!string(s,display,"Resolution",resolution,1)||wr_put(s,display,"BitsPerPixel",4,depth,4))return 0;
    static const char *const user[][3]={{"Desktop","Wallpaper",""},{"Desktop","ScreenSaveActive","0"},
        {"International","Locale","00000409"},{"International","sCountry","United States"},{"International","sLanguage","ENU"},
        {"International","sShortDate","M/d/yy"},{"International","sTimeFormat","h:mm:ss tt"},
        {"Mouse","MouseThreshold1","6"},{"Mouse","MouseThreshold2","10"},{"Mouse","MouseSpeed","1"},
        {"Mouse","MouseSensitivity","10"},{"Mouse","DoubleClickSpeed","500"},{"Mouse","SwapMouseButtons","0"}};
    for(unsigned i=0;i<sizeof(user)/sizeof(*user);i++){
        char path[256];snprintf(path,sizeof(path),".DEFAULT\\Control Panel\\%s",user[i][0]);if(!string(s,ensure(s,1,path),user[i][1],user[i][2],0))return 0;
    }
    return 1;
}
/* fx-safedisc round 2 (D3): the CD-ROM drives' Configuration Manager keys (uses string() above). */
#include "hardware.inc"
