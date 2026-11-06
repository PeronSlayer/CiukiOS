/* Windows 98 property sheets and Wizard97 ABI.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_W32_PROPSHEET_H
#define CIUKI_W32_PROPSHEET_H
#include <w32/controls.h>
typedef HANDLE HPROPSHEETPAGE;
typedef struct PROPSHEETPAGEA PROPSHEETPAGEA;
typedef struct PROPSHEETPAGEW PROPSHEETPAGEW;
typedef UINT(W32API *LPFNPSPCALLBACKA)(HWND, UINT, PROPSHEETPAGEA *);
typedef UINT(W32API *LPFNPSPCALLBACKW)(HWND, UINT, PROPSHEETPAGEW *);
typedef int(W32API *PFNPROPSHEETCALLBACK)(HWND, UINT, LPARAM);
struct PROPSHEETPAGEA {
  DWORD dwSize;
  DWORD dwFlags;
  HINSTANCE hInstance;
  union {
    const char *pszTemplate;
    const void *pResource;
  };
  union {
    HICON hIcon;
    const char *pszIcon;
  };
  const char *pszTitle;
  DLGPROC pfnDlgProc;
  LPARAM lParam;
  LPFNPSPCALLBACKA pfnCallback;
  UINT *pcRefParent;
  const char *pszHeaderTitle;
  const char *pszHeaderSubTitle;
};
struct PROPSHEETPAGEW {
  DWORD dwSize;
  DWORD dwFlags;
  HINSTANCE hInstance;
  union {
    const WCHAR *pszTemplate;
    const void *pResource;
  };
  union {
    HICON hIcon;
    const WCHAR *pszIcon;
  };
  const WCHAR *pszTitle;
  DLGPROC pfnDlgProc;
  LPARAM lParam;
  LPFNPSPCALLBACKW pfnCallback;
  UINT *pcRefParent;
  const WCHAR *pszHeaderTitle;
  const WCHAR *pszHeaderSubTitle;
};
typedef struct {
  DWORD dwSize;
  DWORD dwFlags;
  HWND hwndParent;
  HINSTANCE hInstance;
  union {
    HICON hIcon;
    const char *pszIcon;
  };
  const char *pszCaption;
  UINT nPages;
  union {
    UINT nStartPage;
    const char *pStartPage;
  };
  union {
    const PROPSHEETPAGEA *ppsp;
    HPROPSHEETPAGE *phpage;
  };
  PFNPROPSHEETCALLBACK pfnCallback;
  union {
    HANDLE hbmWatermark;
    const char *pszbmWatermark;
  };
  HANDLE hplWatermark;
  union {
    HANDLE hbmHeader;
    const char *pszbmHeader;
  };
} PROPSHEETHEADERA;
typedef struct {
  DWORD dwSize;
  DWORD dwFlags;
  HWND hwndParent;
  HINSTANCE hInstance;
  union {
    HICON hIcon;
    const WCHAR *pszIcon;
  };
  const WCHAR *pszCaption;
  UINT nPages;
  union {
    UINT nStartPage;
    const WCHAR *pStartPage;
  };
  union {
    const PROPSHEETPAGEW *ppsp;
    HPROPSHEETPAGE *phpage;
  };
  PFNPROPSHEETCALLBACK pfnCallback;
  union {
    HANDLE hbmWatermark;
    const WCHAR *pszbmWatermark;
  };
  HANDLE hplWatermark;
  union {
    HANDLE hbmHeader;
    const WCHAR *pszbmHeader;
  };
} PROPSHEETHEADERW;
typedef struct {
  NMHDR hdr;
  LPARAM lParam;
} PSHNOTIFY;
#define PSP_DEFAULT 0u
#define PSP_DLGINDIRECT 1u
#define PSP_USEHICON 2u
#define PSP_USEICONID 4u
#define PSP_USETITLE 8u
#define PSP_RTLREADING 0x10u
#define PSP_HASHELP 0x20u
#define PSP_USEREFPARENT 0x40u
#define PSP_USECALLBACK 0x80u
#define PSP_PREMATURE 0x400u
#define PSP_HIDEHEADER 0x800u
#define PSP_USEHEADERTITLE 0x1000u
#define PSP_USEHEADERSUBTITLE 0x2000u
#define PSPCB_ADDREF 0u
#define PSPCB_RELEASE 1u
#define PSPCB_CREATE 2u
#define PSH_DEFAULT 0u
#define PSH_PROPTITLE 1u
#define PSH_USEHICON 2u
#define PSH_USEICONID 4u
#define PSH_PROPSHEETPAGE 8u
#define PSH_WIZARDHASFINISH 0x10u
#define PSH_WIZARD 0x20u
#define PSH_USEPSTARTPAGE 0x40u
#define PSH_NOAPPLYNOW 0x80u
#define PSH_USECALLBACK 0x100u
#define PSH_HASHELP 0x200u
#define PSH_MODELESS 0x400u
#define PSH_RTLREADING 0x800u
#define PSH_WIZARDCONTEXTHELP 0x1000u
#define PSH_WIZARD97_OLD 0x2000u
#define PSH_WATERMARK 0x8000u
#define PSH_USEHBMWATERMARK 0x10000u
#define PSH_USEHPLWATERMARK 0x20000u
#define PSH_STRETCHWATERMARK 0x40000u
#define PSH_HEADER 0x80000u
#define PSH_USEHBMHEADER 0x100000u
#define PSH_USEPAGELANG 0x200000u
#define PSH_WIZARD97 0x1000000u
#define PSH_NOCONTEXTHELP 0x2000000u
#define PSCB_INITIALIZED 1u
#define PSCB_PRECREATE 2u
#define PSN_FIRST (0u - 200u)
#define PSN_SETACTIVE (PSN_FIRST - 0u)
#define PSN_KILLACTIVE (PSN_FIRST - 1u)
#define PSN_APPLY (PSN_FIRST - 2u)
#define PSN_RESET (PSN_FIRST - 3u)
#define PSN_HELP (PSN_FIRST - 5u)
#define PSN_WIZBACK (PSN_FIRST - 6u)
#define PSN_WIZNEXT (PSN_FIRST - 7u)
#define PSN_WIZFINISH (PSN_FIRST - 8u)
#define PSN_QUERYCANCEL (PSN_FIRST - 9u)
#define PSN_GETOBJECT (PSN_FIRST - 10u)
#define PSNRET_NOERROR 0u
#define PSNRET_INVALID 1u
#define PSNRET_INVALID_NOCHANGEPAGE 2u
#define PSM_SETCURSEL (WM_USER + 101u)
#define PSM_REMOVEPAGE (WM_USER + 102u)
#define PSM_ADDPAGE (WM_USER + 103u)
#define PSM_CHANGED (WM_USER + 104u)
#define PSM_RESTARTWINDOWS (WM_USER + 105u)
#define PSM_REBOOTSYSTEM (WM_USER + 106u)
#define PSM_CANCELTOCLOSE (WM_USER + 107u)
#define PSM_QUERYSIBLINGS (WM_USER + 108u)
#define PSM_UNCHANGED (WM_USER + 109u)
#define PSM_APPLY (WM_USER + 110u)
#define PSM_SETTITLEA (WM_USER + 111u)
#define PSM_SETWIZBUTTONS (WM_USER + 112u)
#define PSM_PRESSBUTTON (WM_USER + 113u)
#define PSM_SETCURSELID (WM_USER + 114u)
#define PSM_SETFINISHTEXTA (WM_USER + 115u)
#define PSM_GETTABCONTROL (WM_USER + 116u)
#define PSM_ISDIALOGMESSAGE (WM_USER + 117u)
#define PSM_GETCURRENTPAGEHWND (WM_USER + 118u)
#define PSM_INSERTPAGE (WM_USER + 119u)
#define PSM_SETTITLEW (WM_USER + 120u)
#define PSM_SETFINISHTEXTW (WM_USER + 121u)
#define PSM_SETHEADERTITLEA (WM_USER + 125u)
#define PSM_SETHEADERTITLEW (WM_USER + 126u)
#define PSM_SETHEADERSUBTITLEA (WM_USER + 127u)
#define PSM_SETHEADERSUBTITLEW (WM_USER + 128u)
#define PSM_HWNDTOINDEX (WM_USER + 129u)
#define PSM_INDEXTOHWND (WM_USER + 130u)
#define PSM_PAGETOINDEX (WM_USER + 131u)
#define PSM_INDEXTOPAGE (WM_USER + 132u)
#define PSM_IDTOINDEX (WM_USER + 133u)
#define PSM_INDEXTOID (WM_USER + 134u)
#define PSM_GETRESULT (WM_USER + 135u)
#define PSM_RECALCPAGESIZES (WM_USER + 136u)
#define PSWIZB_BACK 1u
#define PSWIZB_NEXT 2u
#define PSWIZB_FINISH 4u
#define PSWIZB_DISABLEDFINISH 8u
#define PSBTN_BACK 0u
#define PSBTN_NEXT 1u
#define PSBTN_FINISH 2u
#define PSBTN_OK 3u
#define PSBTN_APPLYNOW 4u
#define PSBTN_CANCEL 5u
#define PSBTN_HELP 6u
#define ID_WIZBACK 0x3023u
#define ID_WIZNEXT 0x3024u
#define ID_WIZFINISH 0x3025u
#define ID_APPLY_NOW 0x3021u
#define ID_HELP 9u
HPROPSHEETPAGE W32API CreatePropertySheetPageA(const PROPSHEETPAGEA *);
HPROPSHEETPAGE W32API CreatePropertySheetPageW(const PROPSHEETPAGEW *);
BOOL W32API DestroyPropertySheetPage(HPROPSHEETPAGE);
intptr_t W32API PropertySheetA(const PROPSHEETHEADERA *);
intptr_t W32API PropertySheetW(const PROPSHEETHEADERW *);
#endif
