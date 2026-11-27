/* Enumerate installed Windows 98 TWAIN sources, not just Wine's Unix sources.
 * Private inclusion after twain_add_onedriver. Authored, LGPL-2.1-or-later. */
static void ciuki_twain_discover(const WCHAR *relative,unsigned depth)
{
    WCHAR pattern[MAX_PATH],child[MAX_PATH];WIN32_FIND_DATAW item;
    int n=_snwprintf(pattern,ARRAY_SIZE(pattern),L"C:\\WINDOWS\\twain_32\\%s*",relative);
    if(n<0||(unsigned)n>=ARRAY_SIZE(pattern))return;
    HANDLE search=FindFirstFileW(pattern,&item);if(search==INVALID_HANDLE_VALUE)return;
    do {
        if(!wcscmp(item.cFileName,L".")||!wcscmp(item.cFileName,L".."))continue;
        n=_snwprintf(child,ARRAY_SIZE(child),L"%s%s%s",relative,item.cFileName,
            item.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY?L"\\":L"");
        if(n<0||(unsigned)n>=ARRAY_SIZE(child))continue;
        if(item.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY){if(depth<4)ciuki_twain_discover(child,depth+1);}
        else {const WCHAR *ext=wcsrchr(child,L'.');if(ext&&!wcsicmp(ext,L".ds")&&nrdevices<256)twain_add_onedriver(child);}
    }while(FindNextFileW(search,&item));
    FindClose(search);
}
