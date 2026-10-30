/* fx-filedlg: a Win32 program that uses the common Open and Save As boxes
 * the way 1998-era programs do (Win32 SDK OPENFILENAME, 76-byte Windows 98
 * size). Each case calls GetOpenFileName or GetSaveFileName on the reused
 * Wine 10.0 COMDLG32 and answers the box with posted messages, as a user
 * types a name and presses Open/Save or Yes: a thread timer (dispatched by
 * the dialog's own modal loop) or the application's hook procedure finds
 * the box, sets its File name text and posts WM_COMMAND IDOK. The returned
 * OPENFILENAME is checked against the OPENFILENAME documentation. First the
 * program changes one of its own resources in place through LockResource,
 * as Windows 95/98 programs do (the upstream filedlg test edits a dialog
 * template the same way). One line per case is written to standard output:
 *   FILEDLG case=<name> result=PASS|FAIL ... [reason=...]
 *   FILEDLG done errors=<n>
 * Test-only; never part of an image.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stddef.h>
#include <stdint.h>
#define WINAPI __attribute__((stdcall))
typedef uint16_t WCHAR;
typedef uint32_t DWORD, UINT;
typedef int32_t BOOL, LONG;
typedef uint16_t WORD;
typedef void *HANDLE, *HWND;
typedef uintptr_t WPARAM, UINT_PTR;
typedef intptr_t LPARAM, LRESULT;
typedef UINT_PTR(WINAPI *HOOKPROC)(HWND, UINT, WPARAM, LPARAM);
typedef void(WINAPI *TIMERPROC)(HWND, UINT, UINT_PTR, DWORD);
typedef BOOL(WINAPI *ENUMPROC)(HWND, LPARAM);

typedef struct {
    DWORD lStructSize;
    HWND hwndOwner;
    HANDLE hInstance;
    const void *lpstrFilter;
    void *lpstrCustomFilter;
    DWORD nMaxCustFilter, nFilterIndex;
    void *lpstrFile;
    DWORD nMaxFile;
    void *lpstrFileTitle;
    DWORD nMaxFileTitle;
    const void *lpstrInitialDir, *lpstrTitle;
    DWORD Flags;
    WORD nFileOffset, nFileExtension;
    const void *lpstrDefExt;
    LPARAM lCustData;
    HOOKPROC lpfnHook;
    const void *lpTemplateName;
} OPENFILENAME; /* OPENFILENAME_SIZE_VERSION_400: the A and W layouts are the same */
_Static_assert(sizeof(OPENFILENAME) == 76, "Windows 98 OPENFILENAME size");
typedef struct {
    HWND hwndFrom;
    UINT_PTR idFrom;
    UINT code;
    OPENFILENAME *lpOFN;
    void *pszFile;
} OFNOTIFY;

#define OFN_OVERWRITEPROMPT 0x2u
#define OFN_HIDEREADONLY 0x4u
#define OFN_NOCHANGEDIR 0x8u
#define OFN_ENABLEHOOK 0x20u
#define OFN_ENABLETEMPLATE 0x40u
#define OFN_ALLOWMULTISELECT 0x200u
#define OFN_PATHMUSTEXIST 0x800u
#define OFN_FILEMUSTEXIST 0x1000u
#define OFN_EXPLORER 0x80000u
#define WM_INITDIALOG 0x110u
#define WM_NOTIFY 0x4eu
#define WM_COMMAND 0x111u
#define WM_NEXTDLGCTL 0x28u
#define CDN_INITDONE ((UINT)-601)
#define CDN_FOLDERCHANGE ((UINT)-603)
#define CDN_FILEOK ((UINT)-606)
#define CDM_GETFILEPATH 0x465u
#define CDM_GETFOLDERPATH 0x466u
#define CDM_SETCONTROLTEXT 0x468u
#define IDOK 1
#define IDCANCEL 2
#define IDYES 6
#define EDT1 0x480
#define LST1 0x460
#define LB_SETSEL 0x185
#define LB_FINDSTRINGEXACT 0x1a2
#define LBN_SELCHANGE 1
#define FNERR_BUFFERTOOSMALL 0x3003u
#define CBEM_GETITEMW 0x40du
#define CMB13 0x47c
#define GW_OWNER 4
#define EXTRA_CONTROL 1234

/* KERNEL32 */
HANDLE WINAPI GetStdHandle(DWORD);
BOOL WINAPI WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
void WINAPI ExitProcess(UINT);
DWORD WINAPI GetCurrentThreadId(void);
BOOL WINAPI SetCurrentDirectoryA(const char *);
HANDLE WINAPI GetModuleHandleA(const char *);
HANDLE WINAPI FindResourceA(HANDLE, const char *, const char *);
HANDLE WINAPI LoadResource(HANDLE, HANDLE);
void *WINAPI LockResource(HANDLE);
DWORD WINAPI SizeofResource(HANDLE, HANDLE);
BOOL WINAPI VirtualProtect(void *, DWORD, DWORD, DWORD *);
typedef struct {
    DWORD base, allocation_base, allocation_protect, region_size, state, protect, type;
} MEMORY_INFO;
DWORD WINAPI VirtualQuery(const void *, MEMORY_INFO *, DWORD);
typedef struct exception_record {
    DWORD code, flags;
    struct exception_record *record;
    void *address;
    DWORD count, info[15];
} EXCEPTION_RECORD;
typedef struct { EXCEPTION_RECORD *record; void *context; } EXCEPTION_POINTERS;
typedef LONG(WINAPI *TOP_FILTER)(EXCEPTION_POINTERS *);
TOP_FILTER WINAPI SetUnhandledExceptionFilter(TOP_FILTER);
/* ADVAPI32: verify that the dialog history is in the user hive. */
LONG WINAPI RegOpenKeyExA(HANDLE, const char *, DWORD, DWORD, HANDLE *);
LONG WINAPI RegQueryValueExA(HANDLE, const char *, DWORD *, DWORD *, void *, DWORD *);
LONG WINAPI RegCloseKey(HANDLE);
/* USER32 */
UINT_PTR WINAPI SetTimer(HWND, UINT_PTR, UINT, TIMERPROC);
BOOL WINAPI KillTimer(HWND, UINT_PTR);
BOOL WINAPI PostMessageW(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI SendMessageW(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI SendMessageA(HWND, UINT, WPARAM, LPARAM);
HWND WINAPI GetDlgItem(HWND, int);
BOOL WINAPI SetDlgItemTextW(HWND, int, const WCHAR *);
HWND WINAPI GetParent(HWND);
HWND WINAPI GetWindow(HWND, UINT);
BOOL WINAPI EnumWindows(ENUMPROC, LPARAM);
DWORD WINAPI GetWindowThreadProcessId(HWND, DWORD *);
int WINAPI GetClassNameA(HWND, char *, int);
BOOL WINAPI IsWindowVisible(HWND);
UINT WINAPI GetDlgItemTextA(HWND, int, char *, int);
/* COMDLG32 */
BOOL WINAPI GetOpenFileNameW(OPENFILENAME *);
BOOL WINAPI GetSaveFileNameW(OPENFILENAME *);
BOOL WINAPI GetOpenFileNameA(OPENFILENAME *);
BOOL WINAPI GetSaveFileNameA(OPENFILENAME *);
DWORD WINAPI CommDlgExtendedError(void);

/* The compiler may emit these for structure initialisation. */
void *memset(void *d, int c, size_t n) {
    volatile uint8_t *p = d;
    while (n--)
        *p++ = (uint8_t)c;
    return d;
}
void *memcpy(void *d, const void *s, size_t n) {
    volatile uint8_t *p = d;
    const uint8_t *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}

static HANDLE out;
static char line[1024];
static unsigned used;
static void put(const char *s) {
    for (; *s && used < sizeof(line) - 2; s++)
        line[used++] = (uint8_t)*s < ' ' ? ' ' : *s;
}
static void put_w(const WCHAR *s, unsigned n) {
    for (unsigned i = 0; i < n && used < sizeof(line) - 2; i++)
        line[used++] = s[i] == 0 ? '|' : s[i] < 0x80 ? (char)s[i] : '?';
}
static void put_n(DWORD v) {
    char t[12];
    unsigned k = 0;
    do
        t[k++] = (char)('0' + v % 10);
    while ((v /= 10) && k < sizeof(t));
    while (k)
        line[used < sizeof(line) - 2 ? used++ : used] = t[--k];
}
static void flush(void) {
    DWORD wrote;
    line[used++] = '\n';
    WriteFile(out, line, used, &wrote, 0);
    used = 0;
}

static unsigned wlen(const WCHAR *s) {
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}
/* The double-NUL-terminated length of a multiple-selection buffer. */
static unsigned wlen_list(const WCHAR *s) {
    unsigned n = 0;
    while (s[n] || s[n + 1])
        n++;
    return n + 2;
}
static int wsame(const WCHAR *a, const char *b, unsigned n) {
    for (unsigned i = 0; i < n; i++)
        if (a[i] != (WCHAR)(uint8_t)b[i])
            return 0;
    return 1;
}
static void widen(WCHAR *d, const char *s, unsigned n) {
    for (unsigned i = 0; i < n; i++)
        d[i] = (WCHAR)(uint8_t)s[i];
}

/* One case: the box, its flags and what the user types and answers. */
struct dialog_case {
    const char *name;
    int save, ansi, hook_types;
    DWORD flags;
    const char *filter; /* NUL-separated pairs, double-NUL terminated */
    unsigned filter_bytes;
    DWORD filter_index;
    const char *defext, *typed;
    int answer;                /* to an overwrite prompt */
    const char *expect;        /* lpstrFile; NULs as '|' for a list */
    unsigned expect_bytes;     /* with its terminating NUL(s) */
    WORD offset, extension;    /* nFileOffset, nFileExtension (NOT_USED: unchecked) */
    const char *title;         /* lpstrFileTitle, or 0 */
    int prompts;               /* overwrite prompts answered */
    int custom;                /* OFN_ENABLETEMPLATE: the FILEDLGEXTRA child */
    int list_select;           /* select two actual list items instead of typing */
    DWORD max_file;            /* nonzero: expect FNERR_BUFFERTOOSMALL */
    int mru;                   /* no initial dir; recall supplies a bare name */
};
/* OPENFILENAME: with several files selected nFileExtension "is not used". */
#define NOT_USED 0xffffu
#define TEXT_FILTER "Text Documents (*.txt)\0*.txt\0All Files (*.*)\0*.*\0"
#define S(x) x, sizeof(x)
static const struct dialog_case cases[] = {
    /* Explorer-style Open without a hook (Windows 98 Notepad-like). */
    {"open-explorer", 0, 0, 0, OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY, S(TEXT_FILTER), 1, "txt",
     "letter.txt", 0, S("C:\\TEST\\DOCS\\letter.txt"), 13, 20, "letter.txt", 0, 0, 0, 0, 0},
    /* The same through the ANSI entry, as most 1998 programs call it. */
    {"open-explorer-ansi", 0, 1, 0, OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY, S(TEXT_FILTER), 1, "txt",
     "notes.txt", 0, S("C:\\TEST\\DOCS\\notes.txt"), 13, 19, "notes.txt", 0, 0, 0, 0, 0},
    /* Explorer-style with a hook procedure: the hook gets WM_INITDIALOG
     * with the OPENFILENAME, CDN_INITDONE, CDN_FOLDERCHANGE and CDN_FILEOK,
     * and the hook itself fills File name and presses Open. */
    {"open-explorer-hook", 0, 0, 1, OFN_EXPLORER | OFN_ENABLEHOOK | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY,
     S(TEXT_FILTER), 1, 0, "notes.txt", 0, S("C:\\TEST\\DOCS\\notes.txt"), 13, 19, 0, 0, 0, 0, 0, 0},
    /* A hook with the application's own child template (a preview area). */
    {"open-explorer-template", 0, 1, 1,
     OFN_EXPLORER | OFN_ENABLEHOOK | OFN_ENABLETEMPLATE | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY, S(TEXT_FILTER), 1, 0,
     "letter.txt", 0, S("C:\\TEST\\DOCS\\letter.txt"), 13, 20, 0, 0, 1, 0, 0, 0},
    /* Multiple selection: the folder, then each name, NUL separated. */
    {"open-multiselect", 0, 0, 0, OFN_EXPLORER | OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY,
     S(TEXT_FILTER), 1, 0, "\"letter.txt\" \"notes.txt\"", 0, S("C:\\TEST\\DOCS\0letter.txt\0notes.txt\0"),
     13, NOT_USED, 0, 0, 0, 0, 0, 0},
    /* Save As over an existing file: the replace prompt is answered Yes. */
    {"save-overwrite", 1, 0, 0, OFN_EXPLORER | OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY,
     S(TEXT_FILTER), 1, "txt", "letter.txt", IDYES, S("C:\\TEST\\DOCS\\letter.txt"), 13, 20, 0, 1, 0, 0, 0, 0},
    /* Save As with a type filter and a default extension: none typed. */
    {"save-defext", 1, 0, 0, OFN_EXPLORER | OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY,
     S(TEXT_FILTER), 1, "txt", "report", 0, S("C:\\TEST\\DOCS\\report.txt"), 13, 20, "report.txt", 0, 0, 0, 0, 0},
    /* Old-style (Windows 3.1 look) boxes: a hook without OFN_EXPLORER. */
    {"open-oldstyle-hook", 0, 0, 0, OFN_ENABLEHOOK | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY, S(TEXT_FILTER), 1, 0,
     "letter.txt", 0, S("C:\\TEST\\DOCS\\letter.txt"), 13, 20, 0, 0, 0, 0, 0, 0},
    {"save-oldstyle-ansi", 1, 1, 0, OFN_ENABLEHOOK | OFN_HIDEREADONLY, S(TEXT_FILTER), 1, "txt", "draft.txt", 0,
     S("C:\\TEST\\DOCS\\draft.txt"), 13, 19, 0, 0, 0, 0, 0, 0},
    {"open-old-multi-w", 0, 0, 0, OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY,
     S(TEXT_FILTER), 1, 0, "letter.txt notes.txt", 0,
     S("C:\\TEST\\DOCS letter.txt notes.txt"), 13, NOT_USED, 0, 0, 0, 0, 0, 0},
    {"open-old-multi-a", 0, 1, 0, OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY,
     S(TEXT_FILTER), 1, 0, "letter.txt notes.txt", 0,
     S("C:\\TEST\\DOCS letter.txt notes.txt"), 13, NOT_USED, 0, 0, 0, 0, 0, 0},
    {"open-old-multi-long", 0, 0, 0, OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY,
     S(TEXT_FILTER), 1, 0, "\"long letter.txt\" \"notes.txt\"", 0,
     S("C:\\TEST\\DOCS LONGLE~1.TXT notes.txt"), 13, NOT_USED, 0, 0, 0, 0, 0, 0},
    {"open-old-multi-list", 0, 1, 0, OFN_ALLOWMULTISELECT | OFN_ENABLEHOOK | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY,
     S(TEXT_FILTER), 1, 0, "", 0,
     S("C:\\TEST\\DOCS LONGLE~1.TXT notes.txt"), 13, NOT_USED, .list_select = 1},
    {"open-old-multi-small-w", 0, 0, 0, OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY,
     S(TEXT_FILTER), 1, 0, "letter.txt notes.txt", 0,
     S("C:\\TEST\\DOCS letter.txt notes.txt"), 13, NOT_USED, .max_file = 16},
    {"open-old-multi-small-a", 0, 1, 0, OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY,
     S(TEXT_FILTER), 1, 0, "letter.txt notes.txt", 0,
     S("C:\\TEST\\DOCS letter.txt notes.txt"), 13, NOT_USED, .max_file = 16},
    {"mru-teach", 0, 1, 0, OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY,
     S(TEXT_FILTER), 1, "txt", "C:\\TEST\\MRU\\recent.txt", 0,
     S("C:\\TEST\\MRU\\recent.txt"), 12, 19, .mru = 1},
    {"mru-recall", 0, 0, 0, OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY,
     S(TEXT_FILTER), 1, "txt", "recent.txt", 0,
     S("C:\\TEST\\MRU\\recent.txt"), 12, 19, .mru = 2},

};

/* The running case's automation state (one box at a time, one thread). */
static const struct dialog_case *running;
static HWND box, answered;
static int typed, prompts, ticks, gave_up, hook_init, hook_initdone, hook_folder, hook_fileok, hook_custom,
    hook_extra;
static WCHAR hook_path[260], hook_folder_path[260];
static int history_visible;
static char prompt_text[96]; /* the last prompt's message, for the result line */

struct search {
    HWND found;
    HWND owner;
};
/* A visible #32770 window of this thread: the box, or a prompt it owns. */
static BOOL WINAPI find(HWND h, LPARAM l) {
    struct search *s = (struct search *)l;
    char name[16];
    if (GetWindowThreadProcessId(h, 0) != GetCurrentThreadId() || !IsWindowVisible(h) ||
        GetClassNameA(h, name, sizeof(name)) != 6 || name[0] != '#' || name[1] != '3' || name[5] != '0')
        return 1;
    if ((s->owner ? GetWindow(h, GW_OWNER) == s->owner : !GetWindow(h, GW_OWNER))) {
        s->found = h;
        return 0;
    }
    return 1;
}
static void type_name(HWND dlg) {
    WCHAR text[128];
    unsigned n = 0;
    while (running->typed[n] && n < 127)
        n++;
    widen(text, running->typed, n);
    text[n] = 0;
    if (running->mru == 2) {
        struct {
            UINT mask;
            int item;
            WCHAR *text;
            int text_max, image, selected_image, overlay, indent;
            LPARAM param;
        } entry = {1, 0, text, 128, 0, 0, 0, 0, 0};
        history_visible = SendMessageW(GetDlgItem(dlg, CMB13), CBEM_GETITEMW, 0, (LPARAM)&entry) &&
                          wsame(text, "C:\\TEST\\MRU\\recent.txt", 23);
        widen(text, running->typed, n);
        text[n] = 0;
    }
    /* File name is edt1 in the classic and hooked boxes, the cmb13
     * combo box in the Explorer box without a hook. The user clicks into
     * it first, so the focus is in File name when the box closes. */
    int field = GetDlgItem(dlg, EDT1) ? EDT1 : CMB13;
    SendMessageW(dlg, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(dlg, field), 1);
    if (running->list_select) {
        static const WCHAR long_name[] = {'l','o','n','g',' ','l','e','t','t','e','r','.','t','x','t',0};
        static const WCHAR notes[] = {'n','o','t','e','s','.','t','x','t',0};
        HWND list = GetDlgItem(dlg, LST1);
        LRESULT a = SendMessageW(list, LB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)long_name);
        LRESULT b = SendMessageW(list, LB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)notes);
        if (a < 0 || b < 0) return;
        SendMessageW(list, LB_SETSEL, 0, -1);
        SendMessageW(list, LB_SETSEL, 1, a);
        SendMessageW(list, LB_SETSEL, 1, b);
        SendMessageW(dlg, WM_COMMAND, LST1 | (LBN_SELCHANGE << 16), (LPARAM)list);
    } else if (!SetDlgItemTextW(dlg, field, text))
        return;
    typed = 1;
    PostMessageW(dlg, WM_COMMAND, IDOK, (LPARAM)GetDlgItem(dlg, IDOK));
}
static void WINAPI tick(HWND h, UINT m, UINT_PTR id, DWORD time) {
    (void)h, (void)m, (void)id, (void)time;
    if (!running)
        return;
    ticks++;
    if (!box) {
        struct search s = {0, 0};
        EnumWindows(find, (LPARAM)&s);
        box = s.found;
    }
    if (!box)
        return;
    struct search s = {0, box};
    EnumWindows(find, (LPARAM)&s);
    if (s.found && s.found != answered) {
        answered = s.found;
        prompts++;
        /* The message text is the box's static control 0xffff (Windows). */
        if (!GetDlgItemTextA(s.found, 0xffff, prompt_text, sizeof(prompt_text)))
            prompt_text[0] = 0;
        PostMessageW(s.found, WM_COMMAND, running->answer ? (WPARAM)running->answer : IDCANCEL, 0);
        return;
    }
    if (!typed && !running->hook_types && ticks >= 2)
        type_name(box);
    else if (ticks > 200 && !gave_up) {
        gave_up = 1;
        PostMessageW(box, WM_COMMAND, IDCANCEL, 0);
    }
}
static UINT_PTR WINAPI hook(HWND dlg, UINT m, WPARAM wp, LPARAM lp) {
    (void)wp;
    if (m == WM_INITDIALOG) {
        hook_init++;
        hook_custom = ((OPENFILENAME *)lp)->lCustData == 0x5eed;
        /* With OFN_ENABLETEMPLATE the hook's window is the template child. */
        hook_extra = GetDlgItem(dlg, EXTRA_CONTROL) != 0;
    }
    if (m != WM_NOTIFY)
        return 0;
    OFNOTIFY *n = (OFNOTIFY *)lp;
    HWND parent = GetParent(dlg);
    /* The CDM_* texts use the character set of the box: ANSI for
     * GetOpenFileNameA/GetSaveFileNameA, Unicode for the W functions. */
    int ansi = running && running->ansi;
    if (n->code == CDN_INITDONE) {
        hook_initdone++;
        if (running && running->hook_types) {
            WCHAR text[64];
            unsigned k = 0;
            while (running->typed[k] && k < 63)
                k++;
            widen(text, running->typed, k);
            text[k] = 0;
            /* CDM_SETCONTROLTEXT on the box, as an application's hook
             * does, with the focus in File name. */
            SendMessageW(parent, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(parent, EDT1), 1);
            if (ansi)
                SendMessageA(parent, CDM_SETCONTROLTEXT, EDT1, (LPARAM)running->typed);
            else
                SendMessageW(parent, CDM_SETCONTROLTEXT, EDT1, (LPARAM)text);
            typed = 1;
            PostMessageW(parent, WM_COMMAND, IDOK, 0);
        }
    } else if (n->code == CDN_FOLDERCHANGE || n->code == CDN_FILEOK) {
        UINT query = n->code == CDN_FILEOK ? CDM_GETFILEPATH : CDM_GETFOLDERPATH;
        WCHAR *target = n->code == CDN_FILEOK ? hook_path : hook_folder_path;
        *(n->code == CDN_FILEOK ? &hook_fileok : &hook_folder) += 1;
        if (ansi) {
            char text[260];
            LRESULT k = SendMessageA(parent, query, sizeof(text), (LPARAM)text);
            unsigned at = 0;
            for (; k > 0 && at < 259 && text[at]; at++)
                target[at] = (WCHAR)(uint8_t)text[at];
            target[at] = 0;
        } else
            SendMessageW(parent, query, 260, (LPARAM)target);
    }
    return 0;
}

static int recent_registry(void) {
    const char *keys[] = {
        "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\ComDlg32\\OpenSaveMRU\\txt",
        "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\ComDlg32\\OpenSaveMRU\\*",
        "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\ComDlg32\\LastVisitedMRU"
    };
    for (unsigned i = 0; i < 3; i++) {
        HANDLE key = 0;
        char order[32], slot[2] = {0}, value[1024];
        DWORD size = sizeof(order), type = 0;
        if (RegOpenKeyExA((HANDLE)0x80000001u, keys[i], 0, 1, &key)) return 0;
        LONG error = RegQueryValueExA(key, "MRUList", 0, &type, order, &size);
        if (error || type != 1 || size < 2 || size > sizeof(order) || order[0] < 'a' || order[0] > 'y') {
            RegCloseKey(key);
            return 0;
        }
        slot[0] = order[0];
        size = sizeof(value);
        error = RegQueryValueExA(key, slot, 0, &type, value, &size);
        RegCloseKey(key);
        if (error) return 0;
        if (i < 2) {
            static const char expected[] = "C:\\TEST\\MRU\\recent.txt";
            if (type != 1 || size != sizeof(expected)) return 0;
            for (unsigned j = 0; j < size; j++) if (value[j] != expected[j]) return 0;
        } else {
            WCHAR *w = (WCHAR *)value;
            unsigned n = 0;
            if (type != 3 || size % 2) return 0;
            while (n < size / 2 && w[n]) n++;
            if (n != 11 || !wsame(w, "filedlg.exe", 12)) return 0;
            n++;
            if (size / 2 - n != 12 || !wsame(w + n, "C:\\TEST\\MRU", 12)) return 0;
        }
    }
    return 1;
}

static int run(const struct dialog_case *c) {
    static WCHAR file_w[512], title_w[64], filter_w[128], defext_w[8];
    static char file_a[512], title_a[64];
    OPENFILENAME o;
    memset(&o, 0, sizeof(o));
    memset(file_w, 0, sizeof(file_w));
    memset(file_a, 0, sizeof(file_a));
    memset(title_w, 0, sizeof(title_w));
    memset(title_a, 0, sizeof(title_a));
    running = c;
    box = answered = 0;
    typed = prompts = ticks = gave_up = history_visible = 0;
    hook_init = hook_initdone = hook_folder = hook_fileok = hook_custom = hook_extra = 0;
    hook_path[0] = hook_folder_path[0] = 0;
    prompt_text[0] = 0;
    SetCurrentDirectoryA("C:\\TEST"); /* MRU must work independently of CWD. */
    o.lStructSize = sizeof(o);
    o.nFilterIndex = c->filter_index;
    o.Flags = c->flags;
    o.lCustData = 0x5eed;
    o.lpfnHook = (c->flags & OFN_ENABLEHOOK) ? hook : 0;
    static const WCHAR extra_w[] = {'F', 'I', 'L', 'E', 'D', 'L', 'G', 'E', 'X', 'T', 'R', 'A', 0};
    if (c->custom) {
        o.hInstance = GetModuleHandleA(0);
        o.lpTemplateName = c->ansi ? (const void *)"FILEDLGEXTRA" : (const void *)extra_w;
    }
    if (c->ansi) {
        o.lpstrFilter = c->filter;
        o.lpstrFile = file_a;
        o.nMaxFile = sizeof(file_a);
        o.lpstrFileTitle = title_a;
        o.nMaxFileTitle = sizeof(title_a);
        o.lpstrInitialDir = "C:\\TEST\\DOCS";
        o.lpstrDefExt = c->defext;
    } else {
        widen(filter_w, c->filter, c->filter_bytes);
        o.lpstrFilter = filter_w;
        o.lpstrFile = file_w;
        o.nMaxFile = sizeof(file_w) / 2;
        o.lpstrFileTitle = title_w;
        o.nMaxFileTitle = sizeof(title_w) / 2;
        static const WCHAR dir[] = {'C', ':', '\\', 'T', 'E', 'S', 'T', '\\', 'D', 'O', 'C', 'S', 0};
        o.lpstrInitialDir = dir;
        if (c->defext) {
            unsigned k = 0;
            while (c->defext[k] && k < 7)
                k++;
            widen(defext_w, c->defext, k + 1);
            o.lpstrDefExt = defext_w;
        }
    }
    if (c->max_file) o.nMaxFile = c->max_file;
    if (c->mru) {
        o.lpstrInitialDir = 0;
        if (c->mru == 2) widen(file_w, "recent.txt", 11);
    }
    UINT_PTR timer = SetTimer(0, 0, 20, tick);
    BOOL ok = c->ansi ? (c->save ? GetSaveFileNameA(&o) : GetOpenFileNameA(&o))
                      : (c->save ? GetSaveFileNameW(&o) : GetOpenFileNameW(&o));
    DWORD error = CommDlgExtendedError();
    KillTimer(0, timer);
    running = 0;
    const char *reason = 0;
    unsigned got = 0;
    if (!timer)
        reason = "timer";
    else if (c->max_file) {
        if (ok || error != FNERR_BUFFERTOOSMALL || *(WORD *)o.lpstrFile != c->expect_bytes)
            reason = "small-buffer-result";
        else {
            const uint8_t *data = o.lpstrFile;
            unsigned cap = c->ansi ? c->max_file : c->max_file * 2;
            unsigned end = c->ansi ? sizeof(file_a) : sizeof(file_w);
            for (unsigned i = cap; i < end; i++) if (data[i]) reason = "small-buffer-overrun";
        }
    }
    else if (!ok)
        reason = gave_up ? "box-not-answered" : "returned-false";
    else if (error)
        reason = "extended-error";
    else if (c->ansi) {
        while (file_a[got])
            got++;
        got++;
        if (got != c->expect_bytes)
            reason = "path-length";
        else
            for (unsigned i = 0; i < got && !reason; i++)
                if (file_a[i] != c->expect[i])
                    reason = "path";
    } else {
        got = ((c->flags & (OFN_ALLOWMULTISELECT | OFN_EXPLORER)) == (OFN_ALLOWMULTISELECT | OFN_EXPLORER)) ? wlen_list(file_w) : wlen(file_w) + 1;
        if (got != c->expect_bytes || !wsame(file_w, c->expect, got))
            reason = got != c->expect_bytes ? "path-length" : "path";
    }
    if (!reason && !c->max_file && (o.nFileOffset != c->offset || (c->extension != NOT_USED && o.nFileExtension != c->extension)))
        reason = "offsets";
    if (!reason && c->title) {
        unsigned n = 0;
        while (c->title[n])
            n++;
        if (c->ansi) {
            for (unsigned i = 0; i <= n && !reason; i++)
                if (title_a[i] != c->title[i])
                    reason = "file-title";
        } else if (wlen(title_w) != n || !wsame(title_w, c->title, n))
            reason = "file-title";
    }
    if (!reason && prompts != c->prompts)
        reason = "prompts";
    if (!reason && o.nFilterIndex != c->filter_index)
        reason = "filter-index";
    if (!reason && (c->flags & OFN_ENABLEHOOK) && (c->flags & OFN_EXPLORER)) {
        /* Explorer hook protocol (OFNHookProc, CDN_* notifications). */
        unsigned n = c->expect_bytes - 1;
        if (hook_init != 1 || !hook_custom)
            reason = "hook-initdialog";
        else if (hook_initdone != 1 || hook_folder < 1 || hook_fileok != 1)
            reason = "hook-notifications";
        else if (wlen(hook_path) != n || !wsame(hook_path, c->expect, n))
            reason = "hook-getfilepath";
        else if (wlen(hook_folder_path) != 12 || !wsame(hook_folder_path, "C:\\TEST\\DOCS", 12))
            reason = "hook-getfolderpath";
        else if (hook_extra != c->custom)
            reason = "hook-template";
    } else if (!reason && (c->flags & OFN_ENABLEHOOK) && (hook_init != 1 || !hook_custom))
        reason = "hook-initdialog";
    if (!reason && c->mru && !recent_registry()) reason = "registry-history";
    if (!reason && c->mru == 2 && !history_visible) reason = "recent-name-combo";
    put("FILEDLG case=");
    put(c->name);
    put(reason ? " result=FAIL" : " result=PASS");
    put(" returned=");
    put_n((DWORD)ok);
    put(" error=");
    put_n(error);
    put(" prompts=");
    put_n((DWORD)prompts);
    put(" offset=");
    put_n(o.nFileOffset);
    put(" extension=");
    put_n(o.nFileExtension);
    put(" filter=");
    put_n(o.nFilterIndex);
    put(" file=");
    if (c->ansi)
        put(file_a);
    else
        put_w(file_w, ((c->flags & (OFN_ALLOWMULTISELECT | OFN_EXPLORER)) == (OFN_ALLOWMULTISELECT | OFN_EXPLORER)) ? wlen_list(file_w) : wlen(file_w));
    if (reason) {
        put(" reason=");
        put(reason);
    }
    if ((c->flags & OFN_ENABLEHOOK) && (c->flags & OFN_EXPLORER)) {
        put(" folder=");
        put_w(hook_folder_path, wlen(hook_folder_path));
    }
    if (prompt_text[0]) {
        put(" prompt=\"");
        put(prompt_text);
        put("\"");
    }
    flush();
    return reason != 0;
}

/* Petzold's POEPOEM pattern: LockResource, then change the bytes in place.
 * The resource section is read-only; Windows continues the write fault in
 * UnhandledExceptionFilter (no handler of the program is involved). */
static volatile uint8_t *protected_resource;
static unsigned noaccess_seen;
static LONG WINAPI resource_filter(EXCEPTION_POINTERS *p) {
    MEMORY_INFO info;
    DWORD old;
    if (p->record->code != 0xc0000005u || p->record->count < 2 || p->record->info[0] != 1 ||
        p->record->info[1] != (DWORD)(uintptr_t)protected_resource ||
        VirtualQuery((const void *)protected_resource, &info, sizeof(info)) != sizeof(info) ||
        info.state != 0x1000 || info.type != 0x1000000 || info.protect != 1)
        return 0;
    /* Only the program restores access. Recovery must not swallow the AV.
     * Continue the real store once it is writable, then test the ordinary
     * read-only resource recovery separately below. */
    if (!VirtualProtect((void *)protected_resource, 1, 4, &old) || old != 1)
        return 0;
    noaccess_seen++;
    return -1;
}
static int resource_write(void) {
    HANDLE module = GetModuleHandleA(0);
    HANDLE found = FindResourceA(module, (const char *)1, (const char *)10 /* RT_RCDATA */);
    HANDLE loaded = found ? LoadResource(module, found) : 0;
    volatile uint8_t *bytes = loaded ? LockResource(loaded) : 0;
    const char *reason = 0;
    if (!bytes || SizeofResource(module, found) != 6 || bytes[0] != 'C')
        reason = "resource";
    else {
        DWORD old;
        MEMORY_INFO info;
        protected_resource = bytes;
        TOP_FILTER previous = SetUnhandledExceptionFilter(resource_filter);
        if (!VirtualProtect((void *)bytes, 1, 1, &old) || old != 2)
            reason = "noaccess-protect";
        else {
            bytes[0] = 'C'; /* A real access violation must reach resource_filter. */
            if (noaccess_seen != 1)
                reason = "noaccess-filter";
        }
        SetUnhandledExceptionFilter(previous);
        if (!VirtualProtect((void *)bytes, 1, 2, &old))
            reason = "restore-readonly";
        put("FILEDLG protection=noaccess");
        put(reason ? " result=FAIL" : " result=PASS");
        flush();
        bytes[0] = 'c';
        bytes[5] = '!';
        if (bytes[0] != 'c' || bytes[5] != '!' || bytes[1] != 'i')
            reason = "write";
        if (VirtualQuery((const void *)bytes, &info, sizeof(info)) != sizeof(info) ||
            info.state != 0x1000 || info.type != 0x1000000 || info.protect != 4)
            reason = "recovered-protect";
    }
    put("FILEDLG case=resource-write");
    put(reason ? " result=FAIL reason=" : " result=PASS");
    if (reason)
        put(reason);
    flush();
    return reason != 0;
}

void WINAPI entry(void) {
    out = GetStdHandle((DWORD)-11);
    SetCurrentDirectoryA("C:\\TEST");
    unsigned errors = (unsigned)resource_write();
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        errors += (unsigned)run(&cases[i]);
    put("FILEDLG done errors=");
    put_n(errors);
    flush();
    ExitProcess(errors);
}
