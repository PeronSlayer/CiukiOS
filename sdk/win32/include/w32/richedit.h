/* Classic Rich Edit 1.0/2.0 ABI. SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_W32_RICHEDIT_H
#define CIUKI_W32_RICHEDIT_H
#include <w32/controls.h>
typedef struct {
  LONG cpMin;
  LONG cpMax;
} CHARRANGE;
typedef DWORD(W32API *EDITSTREAMCALLBACK)(uintptr_t, uint8_t *, LONG, LONG *);
#pragma pack(push, 4)
typedef struct {
  uintptr_t dwCookie;
  DWORD dwError;
  EDITSTREAMCALLBACK pfnCallback;
} EDITSTREAM;
typedef struct {
  UINT cbSize;
  DWORD dwMask;
  DWORD dwEffects;
  LONG yHeight;
  LONG yOffset;
  DWORD crTextColor;
  uint8_t bCharSet;
  uint8_t bPitchAndFamily;
  char szFaceName[32];
} CHARFORMATA;
typedef struct {
  UINT cbSize;
  DWORD dwMask;
  DWORD dwEffects;
  LONG yHeight;
  LONG yOffset;
  DWORD crTextColor;
  uint8_t bCharSet;
  uint8_t bPitchAndFamily;
  WCHAR szFaceName[32];
} CHARFORMATW;
typedef struct {
  UINT cbSize;
  DWORD dwMask;
  DWORD dwEffects;
  LONG yHeight;
  LONG yOffset;
  DWORD crTextColor;
  uint8_t bCharSet;
  uint8_t bPitchAndFamily;
  char szFaceName[32];
  uint16_t pad;
  uint16_t wWeight;
  int16_t sSpacing;
  DWORD crBackColor;
  DWORD lcid;
  DWORD dwReserved;
  int16_t sStyle;
  uint16_t wKerning;
  uint8_t bUnderlineType;
  uint8_t bAnimation;
  uint8_t bRevAuthor;
} CHARFORMAT2A;
typedef struct {
  UINT cbSize;
  DWORD dwMask;
  DWORD dwEffects;
  LONG yHeight;
  LONG yOffset;
  DWORD crTextColor;
  uint8_t bCharSet;
  uint8_t bPitchAndFamily;
  WCHAR szFaceName[32];
  uint16_t pad;
  uint16_t wWeight;
  int16_t sSpacing;
  DWORD crBackColor;
  DWORD lcid;
  DWORD dwReserved;
  int16_t sStyle;
  uint16_t wKerning;
  uint8_t bUnderlineType;
  uint8_t bAnimation;
  uint8_t bRevAuthor;
} CHARFORMAT2W;
typedef struct {
  UINT cbSize;
  DWORD dwMask;
  uint16_t wNumbering;
  uint16_t wReserved;
  LONG dxStartIndent;
  LONG dxRightIndent;
  LONG dxOffset;
  uint16_t wAlignment;
  int16_t cTabCount;
  LONG rgxTabs[32];
} PARAFORMAT;
typedef struct {
  UINT cbSize;
  DWORD dwMask;
  uint16_t wNumbering;
  uint16_t wEffects;
  LONG dxStartIndent;
  LONG dxRightIndent;
  LONG dxOffset;
  uint16_t wAlignment;
  int16_t cTabCount;
  LONG rgxTabs[32];
  LONG dySpaceBefore;
  LONG dySpaceAfter;
  LONG dyLineSpacing;
  int16_t sStyle;
  uint8_t bLineSpacingRule;
  uint8_t bOutlineLevel;
  uint16_t wShadingWeight;
  uint16_t wShadingStyle;
  uint16_t wNumberingStart;
  uint16_t wNumberingStyle;
  uint16_t wNumberingTab;
  uint16_t wBorderSpace;
  uint16_t wBorderWidth;
  uint16_t wBorders;
} PARAFORMAT2;
typedef struct {
  NMHDR nmhdr;
  CHARRANGE chrg;
  uint16_t seltyp;
} SELCHANGE;
typedef struct {
  CHARRANGE chrg;
  char *lpstrText;
} TEXTRANGEA;
typedef struct {
  CHARRANGE chrg;
  WCHAR *lpstrText;
} TEXTRANGEW;
typedef struct {
  CHARRANGE chrg;
  const char *lpstrText;
  CHARRANGE chrgText;
} FINDTEXTEXA;
typedef struct {
  CHARRANGE chrg;
  const WCHAR *lpstrText;
  CHARRANGE chrgText;
} FINDTEXTEXW;
typedef struct {
  DWORD cb;
  DWORD flags;
  UINT codepage;
  const char *lpDefaultChar;
  BOOL *lpUsedDefChar;
} GETTEXTEX;
typedef struct {
  DWORD flags;
  UINT codepage;
} GETTEXTLENGTHEX;
typedef struct {
  DWORD flags;
  UINT codepage;
} SETTEXTEX;
typedef struct {
  HDC hdc;
  HDC hdcTarget;
  RECT rc;
  RECT rcPage;
  CHARRANGE chrg;
} FORMATRANGE;
typedef struct {
  NMHDR nmhdr;
  RECT rc;
} REQRESIZE;
typedef struct {
  NMHDR nmhdr;
  UINT msg;
  WPARAM wParam;
  LPARAM lParam;
} MSGFILTER;
typedef struct {
  NMHDR nmhdr;
  UINT msg;
  WPARAM wParam;
  LPARAM lParam;
  CHARRANGE chrg;
} ENPROTECTED;
typedef struct {
  NMHDR nmhdr;
  UINT msg;
  WPARAM wParam;
  LPARAM lParam;
  CHARRANGE chrg;
} ENLINK;
#pragma pack(pop)
#define SF_TEXT 1u
#define SF_RTF 2u
#define SF_RTFNOOBJS 3u
#define SF_UNICODE 0x10u
#define SFF_SELECTION 0x8000u
#define SFF_PLAINRTF 0x4000u
#define SCF_SELECTION 1u
#define SCF_WORD 2u
#define SCF_ALL 4u
#define CFM_BOLD 1u
#define CFM_ITALIC 2u
#define CFM_UNDERLINE 4u
#define CFM_STRIKEOUT 8u
#define CFM_PROTECTED 0x10u
#define CFM_LINK 0x20u
#define CFM_SIZE 0x80000000u
#define CFM_COLOR 0x40000000u
#define CFM_FACE 0x20000000u
#define CFM_OFFSET 0x10000000u
#define CFM_CHARSET 0x08000000u
#define CFE_BOLD 1u
#define CFE_ITALIC 2u
#define CFE_UNDERLINE 4u
#define CFE_STRIKEOUT 8u
#define CFE_PROTECTED 0x10u
#define CFE_LINK 0x20u
#define CFE_AUTOCOLOR 0x40000000u
#define PFM_STARTINDENT 1u
#define PFM_RIGHTINDENT 2u
#define PFM_OFFSET 4u
#define PFM_ALIGNMENT 8u
#define PFM_TABSTOPS 0x10u
#define PFM_NUMBERING 0x20u
#define PFA_LEFT 1u
#define PFA_RIGHT 2u
#define PFA_CENTER 3u
#define PFA_JUSTIFY 4u
#define PFN_BULLET 1u
#define EN_SELCHANGE 0x702u
#define ENM_CHANGE 1u
#define ENM_UPDATE 2u
#define ENM_SCROLL 4u
#define ENM_SCROLLEVENTS 8u
#define ENM_KEYEVENTS 0x10000u
#define ENM_MOUSEEVENTS 0x20000u
#define ENM_REQUESTRESIZE 0x40000u
#define ENM_SELCHANGE 0x80000u
#define ENM_PROTECTED 0x200000u
#define ENM_LINK 0x4000000u
#define EN_MSGFILTER 0x700u
#define EN_REQUESTRESIZE 0x701u
#define EN_PROTECTED 0x704u
#define EN_LINK 0x70bu
#define ECO_AUTOWORDSELECTION 1u
#define ECO_AUTOVSCROLL 0x40u
#define ECO_AUTOHSCROLL 0x80u
#define ECO_NOHIDESEL 0x100u
#define ECO_READONLY 0x800u
#define ECO_WANTRETURN 0x1000u
#define ECOOP_SET 1u
#define ECOOP_OR 2u
#define ECOOP_AND 3u
#define ECOOP_XOR 4u
#define FR_DOWN 1u
#define FR_WHOLEWORD 2u
#define FR_MATCHCASE 4u
#define GT_USECRLF 1u
#define GT_SELECTION 2u
#define GTL_USECRLF 1u
#define GTL_PRECISE 2u
#define GTL_CLOSE 4u
#define GTL_NUMCHARS 8u
#define GTL_NUMBYTES 0x10u
#define ST_KEEPUNDO 1u
#define ST_SELECTION 2u
#define EM_CANPASTE (WM_USER + 50u)
#define EM_DISPLAYBAND (WM_USER + 51u)
#define EM_EXGETSEL (WM_USER + 52u)
#define EM_EXLIMITTEXT (WM_USER + 53u)
#define EM_EXLINEFROMCHAR (WM_USER + 54u)
#define EM_EXSETSEL (WM_USER + 55u)
#define EM_FINDTEXT (WM_USER + 56u)
#define EM_FORMATRANGE (WM_USER + 57u)
#define EM_GETCHARFORMAT (WM_USER + 58u)
#define EM_GETEVENTMASK (WM_USER + 59u)
#define EM_GETOLEINTERFACE (WM_USER + 60u)
#define EM_GETPARAFORMAT (WM_USER + 61u)
#define EM_GETSELTEXT (WM_USER + 62u)
#define EM_HIDESELECTION (WM_USER + 63u)
#define EM_PASTESPECIAL (WM_USER + 64u)
#define EM_REQUESTRESIZE (WM_USER + 65u)
#define EM_SELECTIONTYPE (WM_USER + 66u)
#define EM_SETBKGNDCOLOR (WM_USER + 67u)
#define EM_SETCHARFORMAT (WM_USER + 68u)
#define EM_SETEVENTMASK (WM_USER + 69u)
#define EM_SETOLECALLBACK (WM_USER + 70u)
#define EM_SETPARAFORMAT (WM_USER + 71u)
#define EM_SETTARGETDEVICE (WM_USER + 72u)
#define EM_STREAMIN (WM_USER + 73u)
#define EM_STREAMOUT (WM_USER + 74u)
#define EM_GETTEXTRANGE (WM_USER + 75u)
#define EM_FINDWORDBREAK (WM_USER + 76u)
#define EM_SETOPTIONS (WM_USER + 77u)
#define EM_GETOPTIONS (WM_USER + 78u)
#define EM_FINDTEXTEX (WM_USER + 79u)
#define EM_GETWORDBREAKPROCEX (WM_USER + 80u)
#define EM_SETWORDBREAKPROCEX (WM_USER + 81u)
#define EM_SETUNDOLIMIT (WM_USER + 82u)
#define EM_REDO (WM_USER + 84u)
#define EM_CANREDO (WM_USER + 85u)
#define EM_GETUNDONAME (WM_USER + 86u)
#define EM_GETREDONAME (WM_USER + 87u)
#define EM_STOPGROUPTYPING (WM_USER + 88u)
#define EM_SETTEXTMODE (WM_USER + 89u)
#define EM_GETTEXTMODE (WM_USER + 90u)
#define EM_AUTOURLDETECT (WM_USER + 91u)
#define EM_GETAUTOURLDETECT (WM_USER + 92u)
#define EM_GETTEXTEX (WM_USER + 94u)
#define EM_GETTEXTLENGTHEX (WM_USER + 95u)
#define EM_SETTEXTEX (WM_USER + 97u)
#define EM_FINDTEXTW (WM_USER + 123u)
#define EM_FINDTEXTEXW (WM_USER + 124u)
#define TM_PLAINTEXT 1u
#define TM_RICHTEXT 2u
#define TM_SINGLELEVELUNDO 4u
#define TM_MULTILEVELUNDO 8u
#define TM_SINGLECODEPAGE 0x10u
#define TM_MULTICODEPAGE 0x20u
/* Explicit registration keeps Wine's loaded RICHED20/RICHED32 classes in
 * control of Win32 applications; native USER-only clients may opt in. */
BOOL W32API CiukiRichEditRegister(void);
#endif
