/* Authored Windows 98 WSH Automation additions to the pinned Wine host.
 * Private source inclusion, no external symbols. SPDX-License-Identifier: LGPL-2.1-or-later */
static HRESULT ciuki_wsh_environment_set(const WCHAR *name,const WCHAR *value)
{
    if(!name)return E_POINTER;
    if(!*name)return E_INVALIDARG;
    for(const WCHAR *p=name;*p;p++)if(*p=='=')return E_INVALIDARG;
    return SetEnvironmentVariableW(name,value)?S_OK:HRESULT_FROM_WIN32(GetLastError());
}
static HRESULT ciuki_wsh_environment_count(LONG *count)
{
    if(!count)return E_POINTER;
    WCHAR *block=GetEnvironmentStringsW();if(!block)return HRESULT_FROM_WIN32(GetLastError());
    LONG n=0;
    for(WCHAR *p=block;*p;) {
        /* =C: entries are drive state, not named environment variables. */
        if(*p!='=')n++;
        while(*p)p++;
        p++;
    }
    FreeEnvironmentStringsW(block);*count=n;return S_OK;
}
static HRESULT ciuki_wsh_registry_remove(const WCHAR *name)
{
    static const struct {const WCHAR *full,*short_name;HKEY key;} roots[]={
        {L"HKEY_CURRENT_USER",L"HKCU",HKEY_CURRENT_USER},
        {L"HKEY_LOCAL_MACHINE",L"HKLM",HKEY_LOCAL_MACHINE},
        {L"HKEY_CLASSES_ROOT",L"HKCR",HKEY_CLASSES_ROOT},
        {L"HKEY_USERS",L"HKU",HKEY_USERS},
        {L"HKEY_CURRENT_CONFIG",L"HKCC",HKEY_CURRENT_CONFIG}};
    if(!name)return E_POINTER;
    size_t root=0;while(name[root]&&name[root]!='\\')root++;
    HKEY key=0;
    for(unsigned i=0;i<sizeof(roots)/sizeof(roots[0])&&!key;i++)for(unsigned form=0;form<2;form++) {
        const WCHAR *s=form?roots[i].short_name:roots[i].full;size_t j=0;
        while(j<root&&s[j]) { WCHAR c=name[j];if(c>='a'&&c<='z')c-=32;if(c!=s[j])break;j++; }
        if(j==root&&!s[j]){key=roots[i].key;break;}
    }
    if(!key||name[root]!='\\'||!name[root+1])return HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND);
    const WCHAR *path=name+root+1;size_t n=0;while(path[n])n++;
    WCHAR *copy=malloc((n+1)*sizeof(*copy));if(!copy)return E_OUTOFMEMORY;
    memcpy(copy,path,(n+1)*sizeof(*copy));LONG error;
    if(copy[n-1]=='\\') {
        copy[n-1]=0;
        error=*copy?RegDeleteKeyW(key,copy):ERROR_ACCESS_DENIED;
    } else {
        size_t last=n;while(last&&copy[last-1]!='\\')last--;
        HKEY opened=key;
        if(last) { copy[last-1]=0;error=RegOpenKeyExW(key,copy,0,KEY_SET_VALUE,&opened); }
        else error=ERROR_SUCCESS;
        if(!error) { error=RegDeleteValueW(opened,copy+last);if(last)RegCloseKey(opened); }
    }
    free(copy);return HRESULT_FROM_WIN32(error);
}
