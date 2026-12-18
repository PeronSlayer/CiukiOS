#!/usr/bin/env python3
"""Build and audit the pinned Wine ActiveScript hosts without an OS image.

No component is admitted to the runtime by this command. imports.json records
actual linked imports, including forwarded exports; missing imports block
staging. Source/changes/notices remain with the build for reproducibility.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from scripts.win32 import census, upper_dlls, wine_upper
from scripts.win32 import wsh_registration

MODULES = ('dlls/jscript', 'dlls/vbscript', 'dlls/scrrun', 'dlls/wshom.ocx',
           'programs/wscript', 'programs/cscript', 'programs/regsvr32', 'programs/hostname',
           'dlls/twain_32','programs/whoami')
CACHE = ROOT / 'build/win32/wsh'


def output_path(output):
    output=Path(output).resolve()
    build_root=ROOT/'build'
    if output==build_root or not output.is_relative_to(build_root):
        raise ValueError('WSH output must be a separate directory below build/')
    return output


def owned_output(output):
    try:
        if json.loads((output/'wsh-output.json').read_text())=={'recipe':'ciuki-wsh','root':str(ROOT)}:
            return True
    except (OSError,ValueError):pass
    # Earlier WSH candidates predate the marker. Recognize their specific
    # completed manifest, never a generic Wine/core/SDK build directory.
    try:
        record=json.loads((output/'build.json').read_text())
        return ('dlls/wshom.ocx/shell.c' in record['changes'] and
                'dlls/jscript/number.c' in record['changes'] and
                (output/'source/dlls/wshom.ocx/shell.c').is_file() and
                (output/'objects').is_dir())
    except (OSError,ValueError,KeyError,TypeError):return False


def replace_function(source, name, body, stub=True, prefix='static HRESULT WINAPI '):
    marker = prefix + name + '('
    if source.count(marker) != 1:
        raise ValueError('unexpected pinned function: ' + name)
    start = source.index('{', source.index(marker))
    end, depth = start + 1, 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    if stub and 'return E_NOTIMPL;' not in source[start:end]:
        raise ValueError('pinned function no longer a stub: ' + name)
    return source[:start] + '{\n' + body + '\n}' + source[end:]


def adapt_automation(source):
    """Replace pinned upstream E_NOTIMPL paths with tested native adapters."""
    path = source / 'dlls/wshom.ocx/shell.c'
    before = path.read_text()
    marker = '#include "wshom.h"\n'
    if before.count(marker) != 1:
        raise ValueError('unexpected WSH Automation includes')
    after = before.replace(marker, marker + '#include "ciuki_automation.inc"\n')
    bodies = {
        'WshEnvironment_put_Item': '(void)iface; return ciuki_wsh_environment_set(name,value);',
        'WshEnvironment_Count': '(void)iface; return ciuki_wsh_environment_count(count);',
        'WshEnvironment_get_length': 'return WshEnvironment_Count(iface,len);',
        'WshEnvironment_Remove': '(void)iface; return ciuki_wsh_environment_set(name,NULL);',
        'WshShell3_RegDelete': '(void)iface; return ciuki_wsh_registry_remove(Name);',
        'WshEnvironment__NewEnum': '(void)iface; return ciuki_environment_enum(penum);',
        'WshCollection_Item': '(void)iface; return ciuki_folder_item(index,value);',
        'WshCollection_Count': '(void)iface; if(!count)return E_POINTER; *count=ARRAY_SIZE(ciuki_folders); return S_OK;',
        'WshCollection_get_length': 'return WshCollection_Count(iface,count);',
        'WshCollection__NewEnum': '(void)iface; return ciuki_folders_enum(Enum);',
        'WshShortcut_get_FullName': '''WshShortcut *This=impl_from_IWshShortcut(iface);
    if(!name)return E_POINTER;
    *name=SysAllocString(This->path_link); return *name?S_OK:E_OUTOFMEMORY;''',
        'WshShortcut_get_Description': '''WshShortcut *This=impl_from_IWshShortcut(iface); WCHAR text[INFOTIPSIZE];
    if(!Description)return E_POINTER; *Description=NULL;
    HRESULT hr=IShellLinkW_GetDescription(This->link,text,ARRAY_SIZE(text));
    if(FAILED(hr))return hr; *Description=SysAllocString(text); return *Description?S_OK:E_OUTOFMEMORY;''',
        'WshShortcut_get_TargetPath': '''WshShortcut *This=impl_from_IWshShortcut(iface); WCHAR text[MAX_PATH];
    if(!Path)return E_POINTER; *Path=NULL;
    HRESULT hr=IShellLinkW_GetPath(This->link,text,ARRAY_SIZE(text),NULL,SLGP_RAWPATH);
    if(FAILED(hr))return hr; *Path=SysAllocString(text); return *Path?S_OK:E_OUTOFMEMORY;''',
        'WshShortcut_put_RelativePath': '''WshShortcut *This=impl_from_IWshShortcut(iface);
    return rhs?IShellLinkW_SetRelativePath(This->link,rhs,0):E_POINTER;''',
        'WshShortcut_Load': '''WshShortcut *This=impl_from_IWshShortcut(iface); IPersistFile *file;
    if(!PathLink)return E_POINTER;
    WCHAR *name=wcsdup(PathLink); if(!name)return E_OUTOFMEMORY;
    HRESULT hr=IShellLinkW_QueryInterface(This->link,&IID_IPersistFile,(void**)&file);
    if(SUCCEEDED(hr)){hr=IPersistFile_Load(file,PathLink,STGM_READ);IPersistFile_Release(file);}
    if(SUCCEEDED(hr)){free(This->path_link);This->path_link=name;}else free(name); return hr;''',
        'WshShortcut_get_Hotkey': '''WshShortcut *This=impl_from_IWshShortcut(iface);WORD value=0;
    HRESULT hr=IShellLinkW_GetHotkey(This->link,&value);return FAILED(hr)?hr:ciuki_hotkey_format(value,Hotkey);''',
        'WshShortcut_put_Hotkey': '''WshShortcut *This=impl_from_IWshShortcut(iface);WORD value;
    HRESULT hr=ciuki_hotkey_parse(Hotkey,&value);return FAILED(hr)?hr:IShellLinkW_SetHotkey(This->link,value);''',
        'WshExec_get_ExitCode': '''WshExecImpl *This=impl_from_IWshExec(iface); DWORD value;
    if(!code)return E_POINTER;
    if(!GetExitCodeProcess(This->info.hProcess,&value))return HRESULT_FROM_WIN32(GetLastError());
    *code=value==STILL_ACTIVE?0:(int)value; return S_OK;''',
    }
    for name, body in bodies.items():
        after = replace_function(after, name, body)
    after = after.replace('#include "wine/debug.h"', '#include "wine/debug.h"\n#include "ciuki_collections.inc"')
    after = after.replace('} WshCollection;', '    BSTR *items; ULONG count; BOOL is_list;\n} WshCollection;')
    start = after.index('static ULONG WINAPI WshCollection_Release(')
    end = after.index('static HRESULT WINAPI', start)
    release = after[start:end].replace('free(This);', '''{
        for(ULONG i=0;i<This->count;i++)SysFreeString(This->items[i]);
        free(This->items); free(This);
    }''')
    after = after[:start] + release + after[end:]
    after = replace_function(after, 'WshCollection_Item', '''WshCollection *This=impl_from_IWshCollection(iface);
    if(!This->is_list)return ciuki_folder_item(index,value);
    if(!index||!value)return E_POINTER;
    VARIANT v;VariantInit(&v);HRESULT hr=VariantChangeType(&v,index,0,VT_I4);
    if(FAILED(hr))return hr;LONG n=V_I4(&v);VariantClear(&v);
    if(n<0||(ULONG)n>=This->count)return DISP_E_BADINDEX;
    VariantInit(value);V_BSTR(value)=SysAllocString(This->items[n]);
    if(!V_BSTR(value))return E_OUTOFMEMORY;V_VT(value)=VT_BSTR;return S_OK;''', False)
    after = replace_function(after, 'WshCollection_Count', '''WshCollection *This=impl_from_IWshCollection(iface);
    if(!count)return E_POINTER;*count=This->is_list?This->count:ARRAY_SIZE(ciuki_folders);return S_OK;''', False)
    after = replace_function(after, 'WshCollection__NewEnum', '''WshCollection *This=impl_from_IWshCollection(iface);
    return This->is_list?ciuki_enum_create(This->items,This->count,0,Enum):ciuki_folders_enum(Enum);''', False)
    after += '''
/* Private cross-unit factory: network collections own their snapshot. */
HRESULT ciuki_wsh_collection(BSTR *items,ULONG count,IWshCollection **out)
{
    if(!out)return E_POINTER;*out=NULL;IWshCollection *iface;
    HRESULT hr=WshCollection_Create(&iface);if(FAILED(hr))return hr;
    WshCollection *object=impl_from_IWshCollection(iface);object->is_list=TRUE;
    if(count && !(object->items=calloc(count,sizeof(*items)))){IWshCollection_Release(iface);return E_OUTOFMEMORY;}
    for(;object->count<count;object->count++) {
        object->items[object->count]=SysAllocString(items[object->count]);
        if(!object->items[object->count]){IWshCollection_Release(iface);return E_OUTOFMEMORY;}
    }
    *out=iface;return S_OK;
}
'''
    after = replace_function(after, 'WshShell3_get_Environment', '''(void)iface;
    /* Windows 98 exposes the process environment; NT hive types are absent. */
    if(type && V_VT(type)!=VT_EMPTY && V_VT(type)!=VT_ERROR &&
       (V_VT(type)!=VT_BSTR || !V_BSTR(type) || wcsicmp(V_BSTR(type),L"PROCESS")))return E_INVALIDARG;
    if(!env)return E_POINTER; return WshEnvironment_Create(env);''', stub=False)
    # fx-bc-axq: ExpandEnvironmentStringsW counts the terminator, so the
    # pinned upstream BSTR was one character too long ("woof\0" != "woof" in
    # JScript). The result length excludes it; a growing environment retries.
    after = replace_function(after, 'WshShell3_ExpandEnvironmentStrings', '''(void)iface;
    if(!Src||!Dst)return E_POINTER; *Dst=NULL;
    for(DWORD size=ExpandEnvironmentStringsW(Src,NULL,0);;) {
        if(!size)return HRESULT_FROM_WIN32(GetLastError());
        BSTR text=SysAllocStringLen(NULL,size-1); if(!text)return E_OUTOFMEMORY;
        DWORD used=ExpandEnvironmentStringsW(Src,text,size);
        if(!used){HRESULT hr=HRESULT_FROM_WIN32(GetLastError());SysFreeString(text);return hr;}
        if(used<=size) {
            if(used<size){BSTR exact=SysAllocStringLen(text,used-1);SysFreeString(text);
                if(!exact)return E_OUTOFMEMORY;text=exact;}
            *Dst=text; return S_OK;
        }
        SysFreeString(text); size=used;
    }''', stub=False)
    # fx-bc-net7: a ".url" path is a WshUrlShortcut (sdk/win32/wsh_url.inc).
    after = after.replace('#include "ciuki_automation.inc"\n', '#include "ciuki_automation.inc"\n#include "ciuki_url.inc"\n')
    after = replace_function(after, 'WshShell3_CreateShortcut', '''(void)iface;
    if(!Shortcut)return E_POINTER;
    if(ciuki_url_path(PathLink))return ciuki_url_shortcut_create(PathLink,Shortcut);
    return WshShortcut_Create(PathLink,Shortcut);''', stub=False)
    # CreateShortcut opens an existing .lnk as Windows 98 does.
    after = after.replace('init_classinfo(&IID_IWshShortcut,',
        '''if(GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES) {
        IPersistFile *file;
        hr=IShellLinkW_QueryInterface(object->link,&IID_IPersistFile,(void**)&file);
        if(SUCCEEDED(hr)){hr=IPersistFile_Load(file,path,STGM_READ);IPersistFile_Release(file);}
        if(FAILED(hr)){IShellLinkW_Release(object->link);free(object->path_link);free(object);return hr;}
    }
    init_classinfo(&IID_IWshShortcut,''')
    # fx-gap61 G3 (AX-14): WshShell.Exec starts the process with STARTF_USESTDHANDLES, which needs
    # bInheritHandles TRUE (Microsoft CreateProcess: the handles named by hStdInput/Output/Error are inherited only then);
    # the pinned call passes FALSE, so the child never saw the pipes and StdOut.ReadAll found a pipe with no writer.
    exec_call = 'CreateProcessW(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &si, &object->info)'
    if after.count(exec_call) != 1:
        raise ValueError('unexpected pinned WshShell.Exec CreateProcess call')
    after = after.replace(exec_call, exec_call.replace('FALSE', 'TRUE'))
    path.write_text(after)
    helper = ROOT / 'sdk/win32/wsh_automation.inc'
    shutil.copyfile(helper, path.with_name('ciuki_automation.inc'))
    collections = ROOT / 'sdk/win32/wsh_collections.inc'
    shutil.copyfile(collections, path.with_name('ciuki_collections.inc'))
    url = ROOT / 'sdk/win32/wsh_url.inc'
    shutil.copyfile(url, path.with_name('ciuki_url.inc'))
    shutil.copyfile(ROOT / 'sdk/win32/wsh_ini.h', path.with_name('ciuki_wsh_ini.h'))
    return {'before': hashlib.sha256(before.encode()).hexdigest(),
            'after': hashlib.sha256(after.encode()).hexdigest(),
            'helper_sha256': upper_dlls.sha(helper), 'collections_sha256': upper_dlls.sha(collections),
            'url_sha256': upper_dlls.sha(url), 'ini_sha256': upper_dlls.sha(ROOT / 'sdk/win32/wsh_ini.h'),
            'functions': sorted([*bodies, 'WshShell3_ExpandEnvironmentStrings', 'WshShell3_CreateShortcut']),
            'exec_inherits_handles': True}


def adapt_jscript(source):
    """JScript assignment to a call result (fx-bc-axq).

    Microsoft's WshEnvironment sample assigns `WshEnv("TestVar") = value`
    (https://learn.microsoft.com/en-us/previous-versions/218yba97(v=vs.85)).
    Pinned Wine 10.0 routes OP_assign_call through exprval_call: a variable
    on the stack reached disp_call_value, whose assertion admits only
    METHOD/CONSTRUCT (abort), and a global or JScript-object member reached
    disp_call's "propput on builtin object" FIXME (E_FAIL). The value held by
    the reference is now the callee: an external IDispatch receives
    DISPATCH_PROPERTYPUT on DISPID_VALUE with the DISPID_PROPERTYPUT named
    argument (disp_call), as for the member form `env.Item(name) = value`.
    A JScript function or a primitive is not assignable (JS_E_ILLEGAL_ASSIGN).
    """
    path = source / 'dlls/jscript/engine.c'
    before = path.read_text()
    marker = ('static HRESULT exprval_call(script_ctx_t *ctx, exprval_t *ref, WORD flags, '
              'unsigned argc, jsval_t *argv, jsval_t *r)\n{\n    jsdisp_t *jsdisp;\n    HRESULT hres;\n    jsval_t v;\n')
    if before.count(marker) != 1:
        raise ValueError('unexpected pinned JScript exprval_call')
    after = before.replace(marker, marker + '''
    /* CiukiOS: assignment to a call result puts the callee's default member. */
    if(flags & DISPATCH_PROPERTYPUT) {
        jsval_t owned = jsval_undefined();

        switch(ref->type) {
        case EXPRVAL_STACK_REF:
            v = ctx->stack[ref->u.off];
            break;
        case EXPRVAL_IDREF:
            if(!(jsdisp = to_jsdisp(ref->u.idref.disp)) || jsdisp->ctx != ctx)
                return disp_call(ctx, ref->u.idref.disp, ref->u.idref.id, flags, argc, argv, r);
            hres = disp_propget(ctx, ref->u.idref.disp, ref->u.idref.id, &owned);
            if(FAILED(hres))
                return hres;
            v = owned;
            break;
        case EXPRVAL_JSVAL:
            v = ref->u.val;
            break;
        default:
            return JS_E_ILLEGAL_ASSIGN;
        }
        if(!is_object_instance(v) || ((jsdisp = to_jsdisp(get_object(v))) && jsdisp->ctx == ctx))
            hres = JS_E_ILLEGAL_ASSIGN;
        else
            hres = disp_call(ctx, get_object(v), DISPID_VALUE, flags, argc, argv, r);
        jsval_release(owned);
        return hres;
    }
''')
    path.write_text(after)
    return {'before': hashlib.sha256(before.encode()).hexdigest(),
            'after': hashlib.sha256(after.encode()).hexdigest(),
            'change': 'assignment to a call result puts DISPID_VALUE of an external callee'}


def adapt_scrrun(source):
    """Folder objects keep their full path without the counted terminator.

    GetFullPathNameW(path, 0, ...) returns the size including the NUL; the
    pinned create_folder allocated a BSTR of that length, so build_path saw
    the terminator as the last character (Folder.CreateTextFile on a root
    folder produced a doubled separator and an overlong BSTR).
    """
    path = source / 'dlls/scrrun/filesystem.c'
    before = path.read_text()
    old = ('    object->path = SysAllocStringLen(NULL, len);\n    if(!object->path)\n'
           '    {\n        free(object);\n        return E_OUTOFMEMORY;\n    }\n\n'
           '    if (!GetFullPathNameW(path, len, object->path, NULL))\n')
    if before.count(old) != 1:
        raise ValueError('unexpected pinned scrrun create_folder')
    after = before.replace(old, old.replace('SysAllocStringLen(NULL, len);', 'SysAllocStringLen(NULL, len - 1);')
                           .replace('if (!GetFullPathNameW(path, len, object->path, NULL))',
                                    'if (GetFullPathNameW(path, len, object->path, NULL) != len - 1)'))
    after = adapt_textstream(after)
    path.write_text(after)
    return {'before': hashlib.sha256(before.encode()).hexdigest(),
            'after': hashlib.sha256(after.encode()).hexdigest(),
            'change': 'Folder path BSTR excludes the GetFullPathNameW terminator; complete TextStream and standard streams'}


def _replace_exact(text, old, new, count=1):
    if text.count(old) != count:
        raise ValueError('unexpected pinned text: ' + old[:60])
    return text.replace(old, new)


def adapt_textstream(after):
    """The complete FSO TextStream and the standard streams (fx-gap61 G3, AX-14).

    Pinned Wine 10.0 scrrun leaves TextStream.Line/Column/AtEndOfLine/
    WriteBlankLines/Skip/SkipLine and every method of its pipe streams but Write
    as E_NOTIMPL, and FileSystemObject.GetStandardStream fails, so
    WScript.StdIn/StdOut/StdErr (which the wscript host reaches through it) and
    WshExec.StdOut.ReadLine/ReadAll/AtEndOfStream could not work.
    Microsoft: TextStream Object members (Line and Column start at 1; Skip and
    SkipLine; WriteBlankLines; AtEndOfLine is true when the next character is a
    newline), GetStandardStream (0 StdIn, 1 StdOut, 2 StdErr). The console and
    pipe streams use the OEM code page and block in ReadFile until data or the
    end of the pipe; closing a standard stream does not close the process handle.
    """
    after = _replace_exact(after, '    BOOL eof;\n    WCHAR *read_buf;\n    size_t read_buf_size;\n};',
        '    BOOL eof;\n    WCHAR *read_buf;\n    size_t read_buf_size;\n'
        '    LONG line, column;\n    UINT codepage;\n    BOOL pipe, borrowed, has_carry;\n    BYTE carry;\n};')
    # Code pages: files keep the ANSI code page (zero), pipes and consoles use the OEM one.
    after = _replace_exact(after, 'len = MultiByteToWideChar(CP_ACP, 0, buf, buf_size, NULL, 0);',
                           'len = MultiByteToWideChar(stream->codepage, 0, buf, buf_size, NULL, 0);')
    after = _replace_exact(after, 'MultiByteToWideChar(CP_ACP, 0, buf, buf_size, new_buf + stream->read_buf_size, len);',
                           'MultiByteToWideChar(stream->codepage, 0, buf, buf_size, new_buf + stream->read_buf_size, len);')
    after = _replace_exact(after, 'DWORD len = WideCharToMultiByte(CP_ACP, 0, text, SysStringLen(text), NULL, 0, NULL, NULL);',
                           'DWORD len = WideCharToMultiByte(stream->codepage, 0, text, SysStringLen(text), NULL, 0, NULL, NULL);')
    after = _replace_exact(after, 'WideCharToMultiByte(CP_ACP, 0, text, SysStringLen(text), buffA, len, NULL, NULL);',
                           'WideCharToMultiByte(stream->codepage, 0, text, SysStringLen(text), buffA, len, NULL, NULL);')
    after = _replace_exact(after, '    stream->ITextStream_iface.lpVtbl = &textstreamvtbl;\n    stream->ref = 1;',
                           '    stream->ITextStream_iface.lpVtbl = &textstreamvtbl;\n    stream->ref = 1;\n    stream->line = stream->column = 1;')
    after = _replace_exact(after, '    stream->ITextStream_iface.lpVtbl = &pipestreamvtbl;\n    stream->ref = 1;',
                           '    stream->ITextStream_iface.lpVtbl = &pipestreamvtbl;\n    stream->ref = 1;\n'
                           '    stream->line = stream->column = 1; stream->pipe = TRUE; stream->codepage = GetOEMCP();')
    # Release and Close: a borrowed (standard) handle belongs to the process.
    after = _replace_exact(after, '        CloseHandle(stream->file);\n        free(stream);',
                           '        if (!stream->borrowed && stream->file) CloseHandle(stream->file);\n        free(stream);')
    after = replace_function(after, 'textstream_Close', '''    struct textstream *stream = impl_from_ITextStream(iface);
    HRESULT hr = S_OK;
    TRACE("%p.\\n", iface);
    if (stream->file && !stream->borrowed && !CloseHandle(stream->file)) hr = S_FALSE;
    stream->file = NULL;
    return hr;''', stub=False)
    # Line and column bookkeeping for reads and writes.
    after = _replace_exact(after, 'static BOOL read_from_buffer(struct textstream *stream, size_t len, BSTR *ret, size_t skip)',
        '''static void textstream_advance(struct textstream *stream, const WCHAR *text, size_t length)
{
    for (size_t i = 0; i < length; i++)
    {
        if (text[i] == '\\n') { stream->line++; stream->column = 1; }
        else if (text[i] != '\\r') stream->column++;
    }
}

static BOOL read_from_buffer(struct textstream *stream, size_t len, BSTR *ret, size_t skip)''')
    after = _replace_exact(after, '    if (!(*ret = SysAllocStringLen(stream->read_buf, len))) return FALSE;\n\n    len += skip;',
        '    if (!(*ret = SysAllocStringLen(stream->read_buf, len))) return FALSE;\n\n    textstream_advance(stream, stream->read_buf, len + skip);\n    len += skip;')
    # Pipes: a short read is not the end; the end is a broken pipe or a zero-length read.
    after = replace_function(after, 'read_more_data', '''    char buf[256];
    DWORD read = 0, held = stream->has_carry ? 1 : 0;

    if (stream->eof) return S_OK;

    if (stream->pipe)
    {
        if (held) buf[0] = (char)stream->carry;
        stream->has_carry = FALSE;
        if (!ReadFile(stream->file, buf + held, sizeof(buf) - held, &read, NULL))
        {
            DWORD error = GetLastError();
            if (error != ERROR_BROKEN_PIPE && error != ERROR_HANDLE_EOF) return create_error(error);
            read = 0;
        }
        if (!read) stream->eof = TRUE;
        read += held;
        /* an incomplete character waits for its other byte */
        if (!stream->eof && read)
        {
            if (stream->unicode ? (read & 1) : IsDBCSLeadByte(buf[read - 1]))
            {
                stream->carry = (BYTE)buf[read - 1]; stream->has_carry = TRUE; read--;
            }
        }
        return append_read_data(stream, buf, read);
    }

    if (!ReadFile(stream->file, buf, sizeof(buf), &read, NULL))
        return create_error(GetLastError());

    stream->eof = read != sizeof(buf);
    return append_read_data(stream, buf, read);''', stub=False, prefix='static HRESULT ')
    after = _replace_exact(after, '    return (ret && written == len) ? S_OK : create_error(GetLastError());\n}\n\nstatic HRESULT WINAPI textstream_WriteLine',
        '    ret = ret && written == len;\n    if (ret) { stream->line++; stream->column = 1; }\n    return ret ? S_OK : create_error(GetLastError());\n}\n\nstatic HRESULT WINAPI textstream_WriteLine')
    # textstream_write: column/line advance after a successful write of either encoding.
    after = _replace_exact(after, '        return (ret && written == SysStringByteLen(text)) ? S_OK : create_error(GetLastError());\n    } else {',
        '        if (ret && written == SysStringByteLen(text)) { textstream_advance(stream, text, SysStringLen(text)); return S_OK; }\n        return create_error(GetLastError());\n    } else {')
    after = _replace_exact(after, '        hr = (ret && written == len) ? S_OK : create_error(GetLastError());\n        free(buffA);',
        '        hr = (ret && written == len) ? S_OK : create_error(GetLastError());\n        if (SUCCEEDED(hr)) textstream_advance(stream, text, SysStringLen(text));\n        free(buffA);')
    # advance must be declared before textstream_write; it is (defined with read_from_buffer, earlier in the file).
    bodies = {
        'textstream_get_Line': 'struct textstream *This = impl_from_ITextStream(iface);\n    if (!line) return E_POINTER;\n    *line = This->line; return S_OK;',
        'textstream_get_Column': 'struct textstream *This = impl_from_ITextStream(iface);\n    if (!column) return E_POINTER;\n    *column = This->column; return S_OK;',
        'textstream_get_AtEndOfLine': '''    struct textstream *This = impl_from_ITextStream(iface);
    if (!eol) return E_POINTER;
    if (textstream_check_iomode(This, IORead)) { *eol = VARIANT_TRUE; return CTL_E_BADFILEMODE; }
    while (!This->read_buf_size && !This->eof)
    {
        HRESULT hr = read_more_data(This);
        if (FAILED(hr)) return hr;
    }
    *eol = (!This->read_buf_size || This->read_buf[0] == '\\r' || This->read_buf[0] == '\\n') ? VARIANT_TRUE : VARIANT_FALSE;
    return S_OK;''',
        'textstream_WriteBlankLines': '''    struct textstream *This = impl_from_ITextStream(iface);
    TRACE("%p, %ld.\\n", iface, lines);
    if (textstream_check_iomode(This, IOWrite)) return CTL_E_BADFILEMODE;
    if (lines < 0) return E_INVALIDARG;
    while (lines--)
    {
        HRESULT hr = textstream_writecrlf(This);
        if (FAILED(hr)) return hr;
    }
    return S_OK;''',
        'textstream_Skip': '''    struct textstream *This = impl_from_ITextStream(iface);
    TRACE("%p, %ld.\\n", iface, count);
    if (textstream_check_iomode(This, IORead)) return CTL_E_BADFILEMODE;
    if (count < 0) return E_INVALIDARG;
    while (count > 0)
    {
        BSTR dropped;
        LONG n;
        while (!This->read_buf_size && !This->eof)
        {
            HRESULT hr = read_more_data(This);
            if (FAILED(hr)) return hr;
        }
        if (!This->read_buf_size) return CTL_E_ENDOFFILE;
        n = count < (LONG)This->read_buf_size ? count : (LONG)This->read_buf_size;
        if (!read_from_buffer(This, n, &dropped, 0)) return E_OUTOFMEMORY;
        SysFreeString(dropped);
        count -= n;
    }
    return S_OK;''',
        'textstream_SkipLine': '''    BSTR dropped;
    HRESULT hr;
    TRACE("%p.\\n", iface);
    hr = textstream_ReadLine(iface, &dropped);
    if (SUCCEEDED(hr)) { SysFreeString(dropped); hr = S_OK; }
    return hr;''',
    }
    for name, body in bodies.items():
        after = replace_function(after, name, body)
    # AtEndOfStream waits for data on a pipe or console.
    after = replace_function(after, 'textstream_get_AtEndOfStream', '''    struct textstream *This = impl_from_ITextStream(iface);
    TRACE("(%p)->(%p)\\n", This, eos);
    if (!eos) return E_POINTER;
    if (textstream_check_iomode(This, IORead)) { *eos = VARIANT_TRUE; return CTL_E_BADFILEMODE; }
    while (!This->read_buf_size && !This->eof)
    {
        HRESULT hr = read_more_data(This);
        if (FAILED(hr)) { *eos = VARIANT_TRUE; return hr; }
    }
    *eos = (This->eof && !This->read_buf_size) ? VARIANT_TRUE : VARIANT_FALSE;
    return S_OK;''', stub=False)
    # The pipe stream is the same stream: every method delegates.
    delegates = {
        'pipestream_get_Line': 'return textstream_get_Line(iface, line);',
        'pipestream_get_Column': 'return textstream_get_Column(iface, column);',
        'pipestream_get_AtEndOfStream': 'return textstream_get_AtEndOfStream(iface, eos);',
        'pipestream_get_AtEndOfLine': 'return textstream_get_AtEndOfLine(iface, eol);',
        'pipestream_Read': 'return textstream_Read(iface, len, text);',
        'pipestream_ReadLine': 'return textstream_ReadLine(iface, text);',
        'pipestream_ReadAll': 'return textstream_ReadAll(iface, text);',
        'pipestream_WriteLine': 'return textstream_WriteLine(iface, text);',
        'pipestream_WriteBlankLines': 'return textstream_WriteBlankLines(iface, lines);',
        'pipestream_Skip': 'return textstream_Skip(iface, count);',
        'pipestream_SkipLine': 'return textstream_SkipLine(iface);',
    }
    for name, body in delegates.items():
        after = replace_function(after, name, body)
    after = _replace_exact(after, 'static HRESULT WINAPI textstream_get_Line(',
        'static HRESULT read_more_data(struct textstream *stream);\n\nstatic HRESULT WINAPI textstream_get_Line(')
    after = replace_function(after, 'filesys_GetStandardStream', '''    DWORD which;
    IOMode mode;
    HANDLE handle;
    struct textstream *stream;
    HRESULT hr;
    TRACE("%p %d %d %p\\n", iface, StandardStreamType, Unicode, ppts);
    if (!ppts) return E_POINTER;
    *ppts = NULL;
    switch (StandardStreamType)
    {
    case StdIn: which = STD_INPUT_HANDLE; mode = ForReading; break;
    case StdOut: which = STD_OUTPUT_HANDLE; mode = ForWriting; break;
    case StdErr: which = STD_ERROR_HANDLE; mode = ForWriting; break;
    default: return E_INVALIDARG;
    }
    handle = GetStdHandle(which);
    if (!handle || handle == INVALID_HANDLE_VALUE) return create_error(ERROR_INVALID_HANDLE);
    if (FAILED(hr = DoOpenPipeStream(handle, mode, ppts))) return hr;
    stream = impl_from_ITextStream(*ppts);
    stream->borrowed = TRUE;
    stream->unicode = Unicode == VARIANT_TRUE;
    if (stream->unicode) stream->codepage = CP_ACP;
    return S_OK;''')
    return after


def adapt_network(source):
    path=source/'dlls/wshom.ocx/network.c'
    before=path.read_text()
    after=before.replace('#include "wine/debug.h"','#include "wine/debug.h"\n#include "ciuki_network.inc"')
    bodies={
        'WshNetwork2_get_UserProfile': '(void)iface;if(!user_profile)return E_POINTER;return get_env_var(L"USERPROFILE",user_profile);',
        'WshNetwork2_get_Organization': '''(void)iface;if(!name)return E_POINTER;*name=NULL;HKEY key;
    LONG error=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"Software\\\\Microsoft\\\\Windows\\\\CurrentVersion",0,KEY_QUERY_VALUE,&key);
    if(error)return HRESULT_FROM_WIN32(error);WCHAR text[256]={0};DWORD n=sizeof(text),type;
    error=RegQueryValueExW(key,L"RegisteredOrganization",NULL,&type,(BYTE*)text,&n);RegCloseKey(key);
    if(error)return HRESULT_FROM_WIN32(error);if(type!=REG_SZ||n<2||n>sizeof(text)||text[n/2-1])return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    *name=SysAllocString(text);return *name?S_OK:E_OUTOFMEMORY;''',
        'WshNetwork2_get_Site': '(void)iface;if(!name)return E_POINTER;*name=SysAllocString(L"");return *name?S_OK:E_OUTOFMEMORY;',
        'WshNetwork2_MapNetworkDrive': '(void)iface;return ciuki_map(RESOURCETYPE_DISK,local_name,remote_name,update_profile,user_name,password);',
        'WshNetwork2_RemoveNetworkDrive': '(void)iface;return ciuki_unmap(name,force,update_profile);',
        'WshNetwork2_EnumNetworkDrives': '(void)iface;return ciuki_connections(RESOURCETYPE_DISK,ret);',
        'WshNetwork2_AddPrinterConnection': '(void)iface;return ciuki_map(RESOURCETYPE_PRINT,local_name,remote_name,update_profile,user_name,password);',
        'WshNetwork2_RemovePrinterConnection': '(void)iface;return ciuki_unmap(name,force,update_profile);',
        'WshNetwork2_EnumPrinterConnections': '(void)iface;return ciuki_connections(RESOURCETYPE_PRINT,ret);',
        'WshNetwork2_SetDefaultPrinter': '(void)iface;return ciuki_printer(name,"SetDefaultPrinterW");',
        # fx-bc-net7: the Windows 9x/Me form (driver name required, printer named after it).
        'WshNetwork2_AddWindowsPrinterConnection': '(void)iface;return ciuki_windows_printer(printer_name,driver_name,port);',
    }
    for name,body in bodies.items():after=replace_function(after,name,body)
    path.write_text(after)
    helper=ROOT/'sdk/win32/wsh_network.inc'
    shutil.copyfile(helper,path.with_name('ciuki_network.inc'))
    return {'before':hashlib.sha256(before.encode()).hexdigest(),
            'after':hashlib.sha256(after.encode()).hexdigest(),'helper_sha256':upper_dlls.sha(helper),
            'functions':sorted(bodies)}


def adapt_arguments(source):
    """WScript.Arguments.Named, .Unnamed and .ShowUsage (WSH 5.6).

    The pinned IArguments2 has Item, Count and length only. The extra members
    are answered before the pinned type information, so the compiled type
    library and the vtable do not change (sdk/win32/wsh_arguments.inc).
    """
    path = source / 'programs/wscript/arguments.c'
    before = path.read_text()
    marker = '#include "wscript.h"\n'
    if before.count(marker) != 1:
        raise ValueError('unexpected pinned arguments includes')
    after = before.replace(marker, marker + '#include <stdlib.h>\n#include <wchar.h>\n')
    after = after.replace('#include <wine/debug.h>', '#include <wine/debug.h>\n#include "ciuki_arguments.inc"', 1)
    after = replace_function(after, 'Arguments2_GetIDsOfNames', '''(void)iface;(void)riid;
    if(cNames==1){HRESULT ciuki_hr=ciuki_arguments_ids(rgszNames[0],rgDispId);if(ciuki_hr==S_OK)return S_OK;}
    return ITypeInfo_GetIDsOfNames(arguments_ti, rgszNames, cNames, rgDispId);''', stub=False)
    after = replace_function(after, 'Arguments2_Invoke', '''(void)riid;(void)lcid;
    if(dispIdMember>=3&&dispIdMember<=5)return ciuki_arguments_invoke(dispIdMember,wFlags,pDispParams,pVarResult);
    return ITypeInfo_Invoke(arguments_ti, iface, dispIdMember, wFlags, pDispParams,
            pVarResult, pExcepInfo, puArgErr);''', stub=False)
    path.write_text(after)
    helper = ROOT / 'sdk/win32/wsh_arguments.inc'
    shutil.copyfile(helper, path.with_name('ciuki_arguments.inc'))
    return {'before': hashlib.sha256(before.encode()).hexdigest(),
            'after': hashlib.sha256(after.encode()).hexdigest(),
            'arguments_sha256': upper_dlls.sha(helper),
            'functions': ['Arguments2_GetIDsOfNames', 'Arguments2_Invoke']}


def adapt_host(source):
    path=source/'programs/wscript/host.c'
    before=path.read_text()
    after=before.replace('buf = malloc(len);','buf = malloc(lena);')
    after=after.replace('#include <wine/debug.h>','#include <wine/debug.h>\n#include "ciuki_events.inc"')
    # fx-bc-net7 round 4: cscript //U writes redirected output as Unicode
    # (UTF-16LE), as WSH 5.6 documents the switch; the console keeps
    # WriteConsoleW. ciuki_unicode_output is set by ciuki_options.inc.
    marker='static void print_string(const WCHAR *string)'
    if after.count(marker)!=1:raise ValueError('unexpected pinned print_string')
    after=after.replace(marker,'extern BOOL ciuki_unicode_output;\n'+marker)
    old_tail='    lena = WideCharToMultiByte(GetOEMCP(), 0, string, len, NULL, 0, NULL, NULL);'
    if after.count(old_tail)!=1:raise ValueError('unexpected pinned print_string body')
    after=after.replace(old_tail,'    if(ciuki_unicode_output) {\n'
        '        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), string, len * sizeof(WCHAR), &count, FALSE);\n'
        '        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), L"\\r\\n", 2 * sizeof(WCHAR), &count, FALSE);\n'
        '        return;\n    }\n'+old_tail)
    after=replace_function(after,'Host_CreateObject','''(void)iface;
    if(!out_Dispatch)return E_POINTER;*out_Dispatch=NULL;
    GUID guid;HRESULT hr=CLSIDFromProgID(ProgID,&guid);
    if(SUCCEEDED(hr))hr=CoCreateInstance(&guid,NULL,CLSCTX_INPROC_SERVER|CLSCTX_LOCAL_SERVER,&IID_IDispatch,(void**)out_Dispatch);
    if(SUCCEEDED(hr)&&Prefix&&*Prefix)hr=ciuki_connect(*out_Dispatch,Prefix);
    if(FAILED(hr)&&*out_Dispatch){IDispatch_Release(*out_Dispatch);*out_Dispatch=NULL;}return hr;''')
    after=replace_function(after,'Host_GetObject','''(void)iface;
    if(!out_Dispatch)return E_POINTER;*out_Dispatch=NULL;
    if(Pathname && *Pathname) {
        IBindCtx *context=NULL;IMoniker *moniker=NULL;ULONG eaten=0;
        HRESULT hr=CreateBindCtx(0,&context);
        if(SUCCEEDED(hr))hr=MkParseDisplayName(context,Pathname,&eaten,&moniker);
        if(SUCCEEDED(hr))hr=IMoniker_BindToObject(moniker,context,NULL,&IID_IDispatch,(void**)out_Dispatch);
        if(moniker)IMoniker_Release(moniker);if(context)IBindCtx_Release(context);
        if(SUCCEEDED(hr)&&Prefix&&*Prefix)hr=ciuki_connect(*out_Dispatch,Prefix);
        if(FAILED(hr)&&*out_Dispatch){IDispatch_Release(*out_Dispatch);*out_Dispatch=NULL;}return hr;
    }
    if(!ProgID||!*ProgID)return E_INVALIDARG;
    CLSID cls;IUnknown *object=NULL;HRESULT hr=CLSIDFromProgID(ProgID,&cls);
    if(SUCCEEDED(hr))hr=GetActiveObject(&cls,NULL,&object);
    if(SUCCEEDED(hr)){hr=IUnknown_QueryInterface(object,&IID_IDispatch,(void**)out_Dispatch);IUnknown_Release(object);}
    if(SUCCEEDED(hr)&&Prefix&&*Prefix)hr=ciuki_connect(*out_Dispatch,Prefix);
    if(FAILED(hr)&&*out_Dispatch){IDispatch_Release(*out_Dispatch);*out_Dispatch=NULL;}return hr;''')
    after=replace_function(after,'Host_ConnectObject','(void)iface;return ciuki_connect(Object,Prefix);')
    after=replace_function(after,'Host_DisconnectObject','(void)iface;return ciuki_disconnect(Object);')
    # FSO owns the actual TextStream implementation, including redirected
    # standard handles. Invoke by Automation to avoid a private FSO ABI.
    marker='static HRESULT WINAPI Host_get_StdIn('
    at=after.index(marker)
    after=after[:at]+'''static HRESULT ciuki_standard_stream(LONG which,ITextStream **out)
{
    /* WScript.StdIn is one object: its read-ahead buffer must not be lost between calls. */
    static ITextStream *cache[3];
    if(!out)return E_POINTER;*out=NULL;
    if(which<0||which>2)return E_INVALIDARG;
    if(cache[which]){*out=cache[which];ITextStream_AddRef(*out);return S_OK;}
    CLSID cls;IDispatch *fso=NULL;HRESULT hr=CLSIDFromProgID(L"Scripting.FileSystemObject",&cls);
    if(SUCCEEDED(hr))hr=CoCreateInstance(&cls,NULL,CLSCTX_INPROC_SERVER,&IID_IDispatch,(void**)&fso);
    LPOLESTR name=L"GetStandardStream";DISPID id;
    if(SUCCEEDED(hr))hr=IDispatch_GetIDsOfNames(fso,&IID_NULL,&name,1,LOCALE_USER_DEFAULT,&id);
    VARIANT argument,result;VariantInit(&argument);VariantInit(&result);
    V_VT(&argument)=VT_I4;V_I4(&argument)=which;DISPPARAMS parameters={&argument,NULL,1,0};
    if(SUCCEEDED(hr))hr=IDispatch_Invoke(fso,id,&IID_NULL,LOCALE_USER_DEFAULT,DISPATCH_METHOD,&parameters,&result,NULL,NULL);
    if(SUCCEEDED(hr)) {
        if(V_VT(&result)!=VT_DISPATCH || !V_DISPATCH(&result))hr=E_UNEXPECTED;
        else hr=IDispatch_QueryInterface(V_DISPATCH(&result),&IID_ITextStream,(void**)out);
    }
    VariantClear(&result);if(fso)IDispatch_Release(fso);
    if(SUCCEEDED(hr)){cache[which]=*out;ITextStream_AddRef(*out);}
    return hr;
}
''' + after[at:]
    for name,which in (('Host_get_StdIn',0),('Host_get_StdOut',1),('Host_get_StdErr',2)):
        after=replace_function(after,name,f'(void)iface;return ciuki_standard_stream({which},ppts);')
    after=after.replace('static HRESULT WINAPI Host_get_Timeout',
        'extern LONG ciuki_wsh_get_timeout(void);\nextern HRESULT ciuki_wsh_set_timeout(LONG);\nstatic HRESULT WINAPI Host_get_Timeout')
    after=replace_function(after,'Host_get_Timeout','(void)iface;if(!out_Timeout)return E_POINTER;*out_Timeout=ciuki_wsh_get_timeout();return S_OK;')
    after=replace_function(after,'Host_put_Timeout','(void)iface;return ciuki_wsh_set_timeout(v);')
    path.write_text(after)
    events=ROOT/'sdk/win32/wsh_events.inc'
    shutil.copyfile(events,path.with_name('ciuki_events.inc'))
    main=source/'programs/wscript/main.c'
    original=main.read_text();changed=original.replace('static IActiveScriptSite script_site',
        'IActiveScript *ciuki_active_script;\nextern void ciuki_disconnect_all(void);\nextern HRESULT ciuki_connect(IDispatch *,BSTR);\nstatic int ciuki_script_failed;\nstatic IActiveScriptSite script_site')
    # Declare failure state before the site callbacks.
    changed=changed.replace('static int ciuki_script_failed;\n','')
    at=changed.index('static HRESULT WINAPI ActiveScriptSite_QueryInterface(')
    changed=changed[:at]+'static int ciuki_script_failed;\n'+changed[at:]
    # fx-bc-axq: Windows Script Host reports where a script failed (script,
    # line, character, error text and code), cscript as
    # "file(line, char) source: description"; the bare "Script error" of
    # descriptionless failures (E_FAIL, DISP_E_*) gave no location at all.
    changed=replace_function(changed,'ActiveScriptSite_OnScriptError','''(void)iface;
    ciuki_script_failed=1;EXCEPINFO info={0};DWORD context=0;ULONG line=0;LONG column=0;
    if(SUCCEEDED(IActiveScriptError_GetExceptionInfo(pscripterror,&info))) {
        WCHAR code[160]={0},text[1024];HRESULT scode=info.scode?info.scode:(info.wCode?MAKE_HRESULT(SEVERITY_ERROR,FACILITY_DISPATCH,info.wCode):E_FAIL);
        const WCHAR *description=info.bstrDescription&&*info.bstrDescription?info.bstrDescription:NULL;
        if(!description) {
            DWORD n=FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,NULL,scode,0,code,ARRAY_SIZE(code),NULL);
            while(n&&(code[n-1]=='\\r'||code[n-1]=='\\n'||code[n-1]==' '))code[--n]=0;
            if(!n)wcscpy(code,L"Error");
            description=code;
        }
        const WCHAR *source=info.bstrSource&&*info.bstrSource?info.bstrSource:L"Windows Script Host";
        if(FAILED(IActiveScriptError_GetSourcePosition(pscripterror,&context,&line,&column)))line=0,column=-1;
        /* run_script parses with ulStartingLineNumber 1: engine lines are
           already the script's 1-based lines; characters are zero-based. */
        if(column>=0)swprintf(text,ARRAY_SIZE(text),L"%ls(%lu, %ld) %ls: %ls (0x%08lX)",scriptFullName,
                              (unsigned long)line,(long)column+1,source,description,(unsigned long)scode);
        else swprintf(text,ARRAY_SIZE(text),L"%ls %ls: %ls (0x%08lX)",scriptFullName,source,description,(unsigned long)scode);
        if(wshInteractive)MessageBoxW(NULL,text,L"Windows Script Host",MB_OK|MB_ICONERROR);
        else {
            int n=WideCharToMultiByte(CP_UTF8,0,text,-1,NULL,0,NULL,NULL);
            char *bytes=n>0?malloc(n+2):NULL;DWORD wrote;
            if(bytes){WideCharToMultiByte(CP_UTF8,0,text,-1,bytes,n,NULL,NULL);bytes[n-1]='\\r';bytes[n]='\\n';
                WriteFile(GetStdHandle(STD_ERROR_HANDLE),bytes,n+1,&wrote,NULL);free(bytes);}
        }
        SysFreeString(info.bstrSource);SysFreeString(info.bstrDescription);SysFreeString(info.bstrHelpFile);
    }
    return S_OK;''')
    changed=changed.replace('if(init_engine(script, parser)) {','ciuki_active_script=script;\n    if(init_engine(script, parser)) {')
    changed=changed.replace('IActiveScript_Close(script);','ciuki_disconnect_all();\n        IActiveScript_Close(script);\n        ciuki_active_script=NULL;')
    # Native Files uses absolute native path arguments; actual existing files
    # take precedence over the legacy single-slash option spelling.
    changed=changed.replace("if(*argv[i] == '/' || *argv[i] == '-') {",
        "if((*argv[i] == '/' && GetFileAttributesW(argv[i]) == INVALID_FILE_ATTRIBUTES) || *argv[i] == '-') {")
    # The host must propagate parse/runtime failure to its caller.
    tail=changed.rfind('return 0;')
    if tail<0:raise ValueError('unexpected host exit')
    changed=changed[:tail]+changed[tail:].replace('return 0;','return ciuki_script_failed ? 1 : 0;',1)
    options=ROOT/'sdk/win32/wsh_options.inc'
    shutil.copyfile(options,main.with_name('ciuki_options.inc'))
    changed=changed.replace('static BOOL set_host_properties', '#include "ciuki_options.inc"\n#include "ciuki_settings.inc"\n\nstatic BOOL set_host_properties')
    settings=ROOT/'sdk/win32/wsh_settings.inc'
    shutil.copyfile(settings,main.with_name('ciuki_settings.inc'))
    shutil.copyfile(ROOT/'sdk/win32/wsh_ini.h',main.with_name('ciuki_wsh_ini.h'))
    # fx-regcase (review r5 finding 2): .wsh/.wsf dispatch compares the extension by the registry's rule
    # (sdk/libreg/extfold.h), the one HKCR\.wsh and HKCR\.wsf are resolved by.
    shutil.copyfile(ROOT/'sdk/libreg/extfold.h',main.with_name('ciuki_extfold.h'))
    changed=replace_function(changed,'set_host_properties','return ciuki_option(prop);',stub=False,prefix='static BOOL ')
    changed=changed.replace('argv = CommandLineToArgvW', 'ciuki_options_load();\n    argv = CommandLineToArgvW')
    # fx-bc-net7: //?, //H, the Settings dialog (wscript) or usage (cscript)
    # without a script, and .wsh settings files (sdk/win32/wsh_settings.inc).
    changed=changed.replace('    if(!filename) {',
        '    if(ciuki_usage){ciuki_usage_show();return 0;}\n'
        '    if(ciuki_save_options && !ciuki_options_save())return 1;\n'
        '    if(ciuki_default_host && !ciuki_host_register(ciuki_default_host))return 1;\n'
        '    if(!filename && (ciuki_save_options || ciuki_default_host))return 0;\n'
        '    if(!filename)return ciuki_no_script();\n    if(!filename) {')
    marker="    ext = wcsrchr(filepart, '.');\n"
    if changed.count(marker)!=1:raise ValueError('unexpected wscript extension lookup')
    changed=changed.replace(marker,marker+"    if(ext && ciuki_reg_name_is_u16((const uint16_t *)ext + 1, \"wsh\")) {\n"
        "        if(!ciuki_wsh_redirect(&filename, &filepart))return 1;\n        ext = wcsrchr(filepart, '.');\n    }\n"
        # fx-bc-net7 round 4: Windows Script Files run their job (sdk/win32/wsh_wsf.inc)
        "    if(ext && ciuki_reg_name_is_u16((const uint16_t *)ext + 1, \"wsf\")) {\n"
        "        CoInitialize(NULL);\n        int ciuki_result = ciuki_wsf_main(filename);\n        CoUninitialize();\n        return ciuki_result;\n    }\n")
    wsf=ROOT/'sdk/win32/wsh_wsf.inc'
    shutil.copyfile(wsf,main.with_name('ciuki_wsf.inc'))
    changed=changed.replace('#include "ciuki_settings.inc"\n','#include "ciuki_settings.inc"\n#include "ciuki_wsf.inc"\n',1)
    at=changed.index('static HRESULT WINAPI ActiveScriptSite_GetItemInfo(')
    changed=changed[:at]+'static HRESULT ciuki_wsf_item_info(LPCOLESTR,DWORD,IUnknown**,ITypeInfo**);\n'+changed[at:]
    changed=replace_function(changed,'ActiveScriptSite_GetItemInfo','''    HRESULT ciuki_hr=ciuki_wsf_item_info(pstrName,dwReturnMask,ppunkItem,ppti);
    if(ciuki_hr!=TYPE_E_ELEMENTNOTFOUND)return ciuki_hr;
    if(lstrcmpW(pstrName, L"WSH") && lstrcmpW(pstrName, L"WScript"))
        return E_FAIL;
    if(dwReturnMask & SCRIPTINFO_ITYPEINFO) {
        ITypeInfo_AddRef(host_ti);
        *ppti = host_ti;
    }
    if(dwReturnMask & SCRIPTINFO_IUNKNOWN) {
        IHost_AddRef(&host_obj);
        *ppunkItem = (IUnknown*)&host_obj;
    }
    return S_OK;''',stub=False)
    changed=changed.replace('if(!ext || !get_engine_clsid(ext, &clsid)) {',
        'if(ciuki_engine[0] ? FAILED(CLSIDFromProgID(ciuki_engine,&clsid)) : (!ext || !get_engine_clsid(ext, &clsid))) {')
    changed=changed.replace('        run_script(filename, script, parser);',
        '        HANDLE watch=ciuki_watch_begin();\n        if(watch){run_script(filename, script, parser);ciuki_watch_end(watch);}else ciuki_script_failed=1;')
    changed=changed.replace('        HANDLE watch=ciuki_watch_begin();',
        '        if(ciuki_logo){static const char banner[]="CiukiOS Windows Script Host\\r\\n";DWORD wrote;WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),banner,sizeof(banner)-1,&wrote,NULL);}\n        HANDLE watch=ciuki_watch_begin();')
    changed=changed.replace('WINE_FIXME("Script initialization failed', 'ciuki_script_failed=1;\n        WINE_FIXME("Script initialization failed')
    main.write_text(changed)
    return {'before':hashlib.sha256(before.encode()).hexdigest(),'after':hashlib.sha256(after.encode()).hexdigest(),
            'main_before':hashlib.sha256(original.encode()).hexdigest(),'main_after':hashlib.sha256(changed.encode()).hexdigest(),
            'events_sha256':upper_dlls.sha(events),'options_sha256':upper_dlls.sha(options),
            'settings_sha256':upper_dlls.sha(settings),'wsf_sha256':upper_dlls.sha(wsf),
            'changes':['GetObject activation/binding','connection point events','script error status',
                       'native absolute script paths','FSO standard streams','multibyte output allocation',
                       'Settings dialog without a script, //H, //?, //D, //X and .wsh settings files',
                       'Windows Script Files (.wsf) with //Job, cscript //U, <runtime> usage (/? and ShowUsage), <object events>']}


def run(command, cwd, log):
    wine_upper.run(command, cwd, log)


def verify_tools(pin):
    for name, info in pin['tools'].items():
        path = shutil.which(name)
        if not path or upper_dlls.sha(path) != info['sha256']:
            raise ValueError('missing or changed pinned tool: ' + name)


def audit(output, folders):
    index = {}
    for folder in folders:
        for name, (_, metadata) in upper_dlls.read_images(folder).items():
            # Production uses the authored IMM32 facade, not Wine IMM32.
            if name == 'imm32.dll' and name in index:
                continue
            index[name] = upper_dlls.export_index(metadata)
    for name, (_, metadata) in upper_dlls.read_images(output / 'pe').items():
        index[name] = upper_dlls.export_index(metadata)
    result = {}
    for path in sorted((output / 'pe').iterdir()):
        if path.suffix not in ('.exe', '.dll', '.ocx'):
            continue
        pe = census.PE(path.read_bytes())
        missing = []
        for delayed in (False, True):
            for item in pe.imports(delayed):
                for symbol in item['symbols']:
                    found = upper_dlls.resolve(index, item['dll'].lower(), symbol)
                    if found['error']:
                        missing.append({'dll': item['dll'], 'symbol': symbol,
                                        'delayed': delayed, **found})
        result[path.name] = {'sha256': upper_dlls.sha(path), 'base': pe.base,
                             'size': pe.size, 'subsystem': pe.subsystem,
                             'missing': missing}
    wine_upper.dump(output / 'imports.json', result)
    return result


def build(output, archive, folders):
    output = output_path(output)
    source, objects, pe_dir = output / 'source', output / 'objects', output / 'pe'
    if output.exists() and any(output.iterdir()):
        raise ValueError('use a fresh WSH output directory')
    output.mkdir(parents=True, exist_ok=True)
    wine_upper.dump(output/'wsh-output.json',{'recipe':'ciuki-wsh','root':str(ROOT)})
    pin = json.loads((ROOT / 'config/wine-pin.json').read_text())
    wine_upper.verify_archive(archive, pin)
    verify_tools(pin)
    for path in (source, objects, pe_dir):
        if path.exists():
            raise ValueError('use a fresh output directory: ' + str(path))
        path.mkdir()
    wine_upper.unpack(archive, source)
    changes = {}
    for module in MODULES:
        if module in ('programs/regsvr32','programs/hostname','programs/whoami'):
            continue  # authored worker recipes replace these module slots below
        # As for the upper DLL recipe, Windows 98 has one MSVCRT, not UCRT.
        # makedep also selects the corresponding CRT declarations from IMPORTS.
        path = source / module / 'Makefile.in'
        before = path.read_text()
        lines = before.splitlines(keepends=True)
        imports = [i for i, line in enumerate(lines) if line.startswith('IMPORTS ')]
        if len(imports) != 1 or 'msvcrt' in lines[imports[0]]:
            raise ValueError('unexpected pinned imports: ' + module)
        lines[imports[0]] = lines[imports[0]].rstrip('\n') + ' msvcrt\n'
        after = ''.join(lines)
        path.write_text(after)
        changes[module] = {'before': hashlib.sha256(before.encode()).hexdigest(),
                           'after': hashlib.sha256(after.encode()).hexdigest(),
                           'change': 'append msvcrt to IMPORTS'}
    path = source / 'dlls/jscript/number.c'
    before = path.read_text()
    marker = '#include "jscript.h"\n'
    if before.count(marker) != 1:
        raise ValueError('unexpected pinned JScript includes')
    after = before.replace(marker, marker + '\n/* CiukiOS: the single system MSVCRT uses this bounded spelling. */\n'
                           'int __cdecl _snwprintf_l(wchar_t *, size_t, const wchar_t *, _locale_t, ...);\n'
                           '#define _swprintf_l _snwprintf_l\n')
    path.write_text(after)
    changes['dlls/jscript/number.c'] = {'before': hashlib.sha256(before.encode()).hexdigest(),
                                      'after': hashlib.sha256(after.encode()).hexdigest(),
                                      'change': '_swprintf_l uses MSVCRT _snwprintf_l'}
    changes['dlls/wshom.ocx/shell.c'] = adapt_automation(source)
    changes['dlls/jscript/engine.c'] = adapt_jscript(source)
    changes['dlls/scrrun/filesystem.c'] = adapt_scrrun(source)
    changes['dlls/wshom.ocx/network.c'] = adapt_network(source)
    changes['programs/wscript/host.c'] = adapt_host(source)
    changes['programs/wscript/arguments.c'] = adapt_arguments(source)
    worker=ROOT/'sdk/win32/reconcile.c'
    shutil.copyfile(worker,source/'programs/regsvr32/regsvr32.c')
    makefile=source/'programs/regsvr32/Makefile.in'
    makefile.write_text('MODULE = regsvr32.exe\nIMPORTS = uuid ole32 shell32 advapi32 msvcrt\n'
                        'EXTRADLLFLAGS = -mwindows -municode\nSOURCES = regsvr32.c\n')
    changes['programs/regsvr32']={'source':'sdk/win32/reconcile.c','sha256':upper_dlls.sha(worker)}
    worker=ROOT/'sdk/win32/ole_object.c'
    shutil.copyfile(worker,source/'programs/hostname/hostname.c')
    shutil.copyfile(ROOT/'sdk/win32/ole_object_ops.inc',source/'programs/hostname/ciuki_ole_ops.inc')
    shutil.copyfile(ROOT/'sdk/win32/ole_object_edit.inc',source/'programs/hostname/ole_object_edit.inc')
    (source/'programs/hostname/Makefile.in').write_text('MODULE = hostname.exe\nIMPORTS = uuid ole32 shell32 gdi32 user32 advapi32 msvcrt\n'
                        'EXTRADLLFLAGS = -mwindows -municode\nSOURCES = hostname.c\n')
    changes['programs/hostname']={'source':'sdk/win32/ole_object.c','sha256':upper_dlls.sha(worker),'operations_sha256':upper_dlls.sha(ROOT/'sdk/win32/ole_object_ops.inc'),'edit_sha256':upper_dlls.sha(ROOT/'sdk/win32/ole_object_edit.inc')}
    worker=ROOT/'sdk/win32/twain_scan.c'
    shutil.copyfile(worker,source/'programs/whoami/whoami.c')
    shutil.copyfile(ROOT/'sdk/win32/twain_pixels.inc',source/'programs/whoami/twain_pixels.inc')
    (source/'programs/whoami/Makefile.in').write_text('MODULE = whoami.exe\nIMPORTS = shell32 user32 msvcrt\n'
                        'EXTRADLLFLAGS = -mwindows -municode\nSOURCES = whoami.c\n')
    changes['programs/whoami']={'source':'sdk/win32/twain_scan.c','sha256':upper_dlls.sha(worker),'pixels_sha256':upper_dlls.sha(ROOT/'sdk/win32/twain_pixels.inc')}
    path=source/'dlls/twain_32/dsm_ctrl.c';text=path.read_text();before=text
    text=text.replace('static BOOL detectionrun = FALSE;', '#include "ciuki_twain_discovery.inc"\nstatic BOOL detectionrun = FALSE;')
    text=text.replace('twain_add_onedriver(L"sane.ds");','ciuki_twain_discover(L"",0);\n\ttwain_add_onedriver(L"sane.ds");')
    text=text.replace('TW_IDENTITY\tfakeOrigin;', 'TW_IDENTITY\tfakeOrigin = {.ProtocolMajor=TWON_PROTOCOLMAJOR,.ProtocolMinor=TWON_PROTOCOLMINOR,.SupportedGroups=DG_CONTROL|DG_IMAGE,.Manufacturer="CiukiOS",.ProductName="CiukiOS Imaging"};')
    text=text.replace('} while (1);', '} while (nrdevices < 256);')
    text=text.replace('devices[nrdevices].identity = sourceId;', 'if(!devices[nrdevices].modname)break;\n\t\tdevices[nrdevices].identity = sourceId;')
    text=text.replace('ERR("Failed to find DS_Entry() in TWAIN DS %s\\n", debugstr_w(path));\n\t\treturn;',
                      'ERR("Failed to find DS_Entry() in TWAIN DS %s\\n", debugstr_w(path));\n\t\tFreeLibrary(hmod);return;')
    path.write_text(text)
    changes['dlls/twain_32/dsm_ctrl.c']={'before':hashlib.sha256(before.encode()).hexdigest(),'after':upper_dlls.sha(path),'discovery_sha256':upper_dlls.sha(ROOT/'sdk/win32/twain_discovery.inc')}
    shutil.copyfile(ROOT/'sdk/win32/twain_discovery.inc',path.with_name('ciuki_twain_discovery.inc'))
    base = wine_upper.UPPER_BASE
    for folder in folders:
        for pe, _ in upper_dlls.read_images(folder).values():
            if wine_upper.UPPER_BASE <= pe.base < wine_upper.UPPER_LIMIT:
                base = max(base, (pe.base + pe.size + 65535) & ~65535)
    with (output / 'build.log').open('w') as log:
        run(['../source/configure', '--enable-archs=i386', '--disable-win16',
             '--disable-tests', '--disable-build-id', '--with-mingw=clang',
             '--without-x', '--without-wayland', '--without-freetype',
             '--without-fontconfig', '--without-vulkan', '--without-opengl',
             '--without-gnutls', 'CC=clang', 'CXX=clang++',
             'i386_CFLAGS=' + wine_upper.CFLAGS,
             'i386_LDFLAGS=' + wine_upper.LDFLAGS], objects, log)
        for module in MODULES:
            name = module.split('/')[-1]
            filename = name + ('.exe' if module.startswith('programs/') else '' if name.endswith('.ocx') else '.dll')
            address = 0x400000 if filename.endswith('.exe') else base
            target = module + '/i386-windows/' + filename
            run(['make', '-j1', 'i386_LDFLAGS=' + wine_upper.LDFLAGS + f' -Wl,-base:{address:#x}', target], objects, log)
            deployed={'regsvr32':'reconcile.exe','hostname':'oleobject.exe','whoami':'twainscan.exe'}.get(name,filename)
            run(['llvm-objcopy', '--strip-all', objects / target, pe_dir / deployed], objects, log)
            pe = census.PE((pe_dir / deployed).read_bytes())
            if pe.base != address:
                raise ValueError('image base differs: ' + filename)
            if not filename.endswith('.exe'):
                base = (base + pe.size + 65535) & ~65535
                if base > wine_upper.UPPER_LIMIT:
                    raise ValueError('scripting DLLs exceed the reserved upper region')
            print('Built ' + filename, flush=True)
    for name in ('COPYING.LIB', 'LICENSE', 'AUTHORS'):
        if (ROOT / 'third_party/wine' / name).is_file():
            shutil.copyfile(ROOT / 'third_party/wine' / name, output / name)
    result = audit(output, folders)
    wine_upper.dump(output / 'build.json', {'archive_sha256': pin['archive_sha256'],
                    'wine_commit': pin['commit'], 'changes': changes,
                    'cflags': wine_upper.CFLAGS, 'ldflags': wine_upper.LDFLAGS,
                    'import_gate': not any(row['missing'] for row in result.values()),
                    'runtime_qualified': False, 'license': 'LGPL-2.1-or-later'})
    generated=wsh_registration.render(pe_dir)
    if generated != (ROOT/'apps/w32srv/wsh_defaults.inc').read_text():
        raise ValueError('WSH registry defaults differ from the built resources; regenerate and review wsh_defaults.inc')
    for name, row in result.items():
        print(f"{name}: {len(row['missing'])} unresolved imports")
    return result


def cache_key(archive, folders):
    helpers = ('scripts/win32/wsh.py','scripts/win32/wsh_registration.py',
               'sdk/win32/wsh_automation.inc','sdk/win32/wsh_collections.inc','sdk/win32/wsh_network.inc',
               'sdk/win32/reconcile.c','sdk/win32/ole_object_ops.inc','sdk/win32/ole_object_edit.inc',
               'sdk/win32/ole_object.c','sdk/win32/wsh_options.inc',
               'sdk/win32/twain_scan.c','sdk/win32/twain_pixels.inc','sdk/win32/twain_discovery.inc',
               'sdk/win32/wsh_events.inc','sdk/win32/wsh_url.inc','sdk/win32/wsh_settings.inc','sdk/win32/wsh_ini.h','sdk/win32/wsh_wsf.inc','sdk/win32/wsh_arguments.inc',
               'sdk/libreg/extfold.h',   # fx-regcase: copied as ciuki_extfold.h
               'apps/w32srv/wsh_defaults.inc','config/wine-pin.json')
    return {'inputs': {name:upper_dlls.sha(ROOT/name) for name in helpers},
            'archive':upper_dlls.sha(archive),
            'providers':{str(Path(folder).resolve()):{p.name:upper_dlls.sha(p)
                         for p in sorted(Path(folder).iterdir())
                         if p.is_file() and p.suffix.lower() in ('.dll','.drv','.acm','.ocx')}
                         for folder in folders}}


def cached_build(output, archive, folders):
    output=output_path(output)
    if output.exists() and any(output.iterdir()) and not owned_output(output):
        raise ValueError('refusing to remove an unowned WSH output directory')
    key=cache_key(archive,folders)
    try:
        if json.loads((output/'cache.json').read_text())==key:
            prior=json.loads((output/'imports.json').read_text())
            if all(upper_dlls.sha(output/'pe'/name)==row['sha256'] for name,row in prior.items()):
                result=audit(output,folders)
                if not any(row['missing'] for row in result.values()):return result
    except (OSError,ValueError,KeyError):pass
    if output.exists():shutil.rmtree(output)
    result=build(output,archive,folders)
    if not any(row['missing'] for row in result.values()):wine_upper.dump(output/'cache.json',key)
    return result


def stage(folder, store, candidate=CACHE):
    """Deploy audited hosts and DLLs, retaining hashes and runtime status.

    Called only after the reused upper-DLL stage. It extends that store's
    manifest, so the loader admits these fixed-base DLLs through its normal
    builtin path; the EXEs remain ordinary PE applications.
    """
    candidate=Path(candidate);folder=Path(folder)
    record=json.loads((candidate/'build.json').read_text())
    imports=json.loads((candidate/'imports.json').read_text())
    required={'jscript.dll','vbscript.dll','scrrun.dll','wshom.ocx','wscript.exe','cscript.exe','reconcile.exe','oleobject.exe','twainscan.exe','twain_32.dll'}
    if not record['import_gate'] or set(imports)!=required or any(r['missing'] for r in imports.values()):
        raise ValueError('WSH deployment requires every host/engine and zero missing imports')
    if wsh_registration.render(candidate/'pe')!=(ROOT/'apps/w32srv/wsh_defaults.inc').read_text():
        raise ValueError('WSH deployment registry does not match the candidate resources')
    dlls=list(store['dlls']);names={d['name'].lower() for d in dlls}
    for name in sorted(required):
        path=candidate/'pe'/name;raw=path.read_bytes();pe=census.PE(raw)
        if upper_dlls.sha(path)!=imports[name]['sha256']:raise ValueError('changed WSH candidate: '+name)
        if not name.endswith('.exe'):
            if name in names:raise ValueError('WSH provider shadows a builtin: '+name)
            if not wine_upper.UPPER_BASE<=pe.base<pe.base+pe.size<=wine_upper.UPPER_LIMIT:
                raise ValueError('WSH builtin outside reserved region: '+name)
            dlls.append({'name':name,'path':name,'base':pe.base,'size':pe.size,
                         'sha256':upper_dlls.sha(path),'version':upper_dlls.pe_version(raw),
                         'license':'LGPL-2.1-or-later','wine_wsh':True})
        shutil.copyfile(path,folder/name)
    spans=sorted((d['base'],d['base']+d['size'],d['name']) for d in dlls)
    if any(a[1]>b[0] for a,b in zip(spans,spans[1:])):raise ValueError('WSH builtin address overlap')
    merged=dict(store,dlls=dlls,wsh={'import_gate':True,'runtime_qualified':record['runtime_qualified'],
                                  'build_sha256':upper_dlls.sha(candidate/'build.json')})
    wine_upper.dump(folder/'builtin-store.json',merged)
    binary=struct.pack('<II',1,len(dlls))
    for d in dlls:
        binary+=struct.pack('<64s65s3xII4H',d['name'].encode(),d['sha256'].encode(),d['base'],d['size'],*d['version'])
    (folder/'BUILTIN.BIN').write_bytes(binary)
    return merged


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--archive', type=Path, default=wine_upper.ARCHIVE)
    parser.add_argument('--providers', type=Path, action='append', required=True)
    parser.add_argument('--cached', action='store_true')
    args = parser.parse_args()
    result = (cached_build if args.cached else build)(args.output, args.archive, args.providers)
    return 1 if any(row['missing'] for row in result.values()) else 0


if __name__ == '__main__':
    raise SystemExit(main())
