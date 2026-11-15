/* Implemented GUID facades share CSIDL defaults/redirects and creation.
 * GUIDs: Microsoft KNOWNFOLDERID reference, linked in native-layout-fx.md.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
HRESULT W32API SHGetKnownFolderPath(const SHELL_GUID *id,DWORD flags,HANDLE token,WCHAR **out)
{
  if(!out)return (HRESULT)0x80070057u;*out=0;
  if(!id)return (HRESULT)0x80070057u;
  if(flags&~0xc400u)return (HRESULT)0x80004001u;
  static const struct {SHELL_GUID guid;int csidl;} known[]={
    {{0xb4bfcc3a,0xdb2c,0x424c,{0xb0,0x29,0x7f,0xe9,0x9a,0x87,0xc6,0x41}},16},
    {{0xfdd39ad0,0x238f,0x46af,{0xad,0xb4,0x6c,0x85,0x48,0x03,0x69,0xc7}},5},
    {{0x5e6c858f,0x0e22,0x4760,{0x9a,0xfe,0xea,0x33,0x17,0xb6,0x71,0x73}},40},
    {{0x3eb685db,0x65f9,0x4cf6,{0xa0,0x3a,0xe3,0xef,0x65,0x72,0x9f,0x3d}},26},
    {{0xf1b32785,0x6fba,0x4fcf,{0x9d,0x55,0x7b,0x8e,0x7f,0x15,0x70,0x91}},28},
    {{0x62ab5d82,0xfdc1,0x4dc3,{0xa9,0xdd,0x07,0x0d,0x1d,0x49,0x5d,0x97}},35},
    {{0x905e63b6,0xc1bf,0x494e,{0xb2,0x9c,0x65,0xb7,0x32,0xd3,0xd2,0x1a}},38},
    {{0x374de290,0x123f,0x4565,{0x91,0x64,0x39,0xc4,0x92,0x5e,0x46,0x7b}},-1}
  };
  int csidl=-2;
  for(unsigned i=0;i<sizeof(known)/sizeof(*known);i++) {
    const SHELL_GUID *g=&known[i].guid;int equal=g->a==id->a && g->b==id->b && g->c==id->c;
    for(unsigned j=0;j<8;j++)if(g->d[j]!=id->d[j])equal=0;
    if(equal){csidl=known[i].csidl;break;}
  }
  if(csidl==-2)return (HRESULT)0x80070057u;
  char path[260]; HRESULT result=SHGetFolderPathA(0,(csidl<0?40:csidl)|(int)(flags&0xc000),token,(flags&0x400)?1:0,path);
  if(result)return result==1?(HRESULT)0x80070002u:result;
  if(csidl<0){
    char native[64]={0};DWORD n=w32_strlen(path);
    if(n<3 || n-2>=sizeof(native))return (HRESULT)0x80004001u;
    for(unsigned i=2;path[i];i++)native[i-2]=path[i]=='\\'?'/':path[i];
    if(!nl_location_native_root(native))return (HRESULT)0x80004001u;
    char complete[260];if(!shell_join(complete,path,nl_name_profile_suffix(11,true)+1))return (HRESULT)0x800700ceu;
    if(!shell_copy(path,sizeof(path),complete))return (HRESULT)0x800700ceu;
    if((flags&0x8000) && !shell_mkdirs(path))return (HRESULT)(0x80070000u|GetLastError());
    if(!(flags&0xc000)){
      DWORD attributes=GetFileAttributesA(path);
      if(attributes==~0u)return (HRESULT)(0x80070000u|GetLastError());
      if(!(attributes&16))return (HRESULT)0x8007010bu;
    }
  }
  /* Use the COM task allocator required by the public API, never substitute
   * a private heap buffer for something the caller frees with CoTaskMemFree. */
  extern HANDLE W32API GetModuleHandleA(const char *);
  extern HANDLE W32API LoadLibraryA(const char *);
  HANDLE module=GetModuleHandleA("ole32.dll");
  if(!module)module=LoadLibraryA("ole32.dll");
  void *(W32API *allocate)(DWORD)=module?GetProcAddress(module,"CoTaskMemAlloc"):0;
  void(W32API *release)(void *)=module?GetProcAddress(module,"CoTaskMemFree"):0;
  if(!allocate || !release)return (HRESULT)0x80004001u;
  WCHAR *wide=allocate((w32_strlen(path)+1)*sizeof(WCHAR));
  if(!wide)return (HRESULT)0x8007000eu;
  /* ANSI paths may expand in Unicode on future code pages. Bound to the
   * actual allocated code-unit capacity, releasing on conversion failure. */
  if(!shell_wide(path,wide,w32_strlen(path)+1)){
    release(wide);
    return (HRESULT)0x80070057u;
  }
  *out=wide;return 0;
}
