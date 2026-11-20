/* Windows Address Book (wab32.dll) and the MAPI types it uses.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Layouts, method orders and constants follow the public declarations of
 * mingw-w64 wabapi.h, wabdefs.h, wabiab.h, wabcode.h and wabtags.h (placed
 * in the Public Domain) and Wine 10.0 include/mapidefs.h, mapix.h,
 * mapitags.h, mapicode.h and mapiguid.h; the One-Off EntryID follows
 * [MS-OXCDATA] 2.2.5.1. Only the names CiukiOS uses are declared. */
#ifndef CIUKI_W32_WAB_H
#define CIUKI_W32_WAB_H
#include <w32/kernel32.h>

typedef int32_t HRESULT;
typedef int32_t SCODE;
typedef struct { uint32_t Data1; uint16_t Data2, Data3; uint8_t Data4[8]; } WAB_GUID;

typedef struct { ULONG cb; uint8_t *lpb; } SBinary;
typedef struct { ULONG cValues; SBinary *lpbin; } SBinaryArray, ENTRYLIST;
typedef struct { ULONG cValues; char **lppszA; } SLPSTRArray;
typedef struct { ULONG cValues; WCHAR **lppszW; } SWStringArray;
typedef struct { ULONG cValues; int32_t *lpl; } SLongArray;
typedef union {
    int16_t i; int32_t l; ULONG ul; uint16_t b; double dbl; int64_t li; FILETIME ft;
    char *lpszA; WCHAR *lpszW; SBinary bin; WAB_GUID *lpguid;
    SBinaryArray MVbin; SLPSTRArray MVszA; SWStringArray MVszW; SLongArray MVl;
    SCODE err; int32_t x;
} WAB_PV;
typedef struct { ULONG ulPropTag; ULONG dwAlignPad; WAB_PV Value; } SPropValue;
typedef struct { ULONG cValues; ULONG aulPropTag[1]; } SPropTagArray;
typedef struct { ULONG ulAdrEntryPad; ULONG cValues; SPropValue *lpProps; } SRow;
typedef struct { ULONG cRows; SRow aRow[1]; } SRowSet;
typedef struct { ULONG ulReserved1; ULONG cValues; SPropValue *rgPropVals; } ADRENTRY;
typedef struct { ULONG cEntries; ADRENTRY aEntries[1]; } ADRLIST;
typedef struct { ULONG cFlags; ULONG ulFlag[1]; } FlagList;
typedef struct { ULONG ulIndex; ULONG ulPropTag; SCODE scode; } SPropProblem;
typedef struct { ULONG cProblem; SPropProblem aProblem[1]; } SPropProblemArray;
typedef struct { ULONG ulPropTag; ULONG ulOrder; } SSortOrder;
typedef struct { ULONG cSorts, cCategories, cExpanded; SSortOrder aSort[1]; } SSortOrderSet;
typedef struct { ULONG ulVersion; char *lpszError; char *lpszComponent; ULONG ulLowLevelError, ulContext; } MAPIERROR;
typedef struct SRestriction SRestriction;
struct SRestriction {
    ULONG rt;
    union {
        struct { ULONG cRes; SRestriction *lpRes; } resAnd, resOr;
        struct { ULONG ulReserved; SRestriction *lpRes; } resNot;
        struct { ULONG ulFuzzyLevel; ULONG ulPropTag; SPropValue *lpProp; } resContent;
        struct { ULONG relop; ULONG ulPropTag; SPropValue *lpProp; } resProperty;
        struct { ULONG ulReserved1; ULONG ulPropTag; ULONG ulReserved2; } resExist;
        struct { ULONG cValues; SRestriction *lpRes; SPropValue *lpProp; } resComment;
    } res;
};
typedef struct { ULONG cbSize; HANDLE hwnd; char *szFileName; ULONG ulFlags; WAB_GUID guidPSExt; } WAB_PARAM;
/* Named properties (Wine mapidefs.h MAPINAMEID, MNID_ID/MNID_STRING). */
#define MNID_ID 0u
#define MNID_STRING 1u
typedef struct {
    WAB_GUID *lpguid;
    ULONG ulKind;
    union { LONG lID; WCHAR *lpwstrName; } Kind;
} MAPINAMEID;
/* IWABObject::Import (wabapi.h WABIMPORTPARAM; MAPI_DIALOG from Wine mapi.h). */
typedef struct {
    ULONG cbSize;
    void *lpAdrBook;
    HANDLE hWnd;
    ULONG ulFlags;
    char *lpszFileName;
} WABIMPORTPARAM;
/* IAddrBook::Address (mingw-w64 wabdefs.h ADRPARM; strings are TCHAR, wide with MAPI_UNICODE). */
typedef struct {
    ULONG cbABContEntryID;
    uint8_t *lpABContEntryID;
    ULONG ulFlags;
    void *lpReserved;
    ULONG ulHelpContext;
    char *lpszHelpFileName;
    void *lpfnABSDI;
    void *lpfnDismiss;
    void *lpvDismissContext;
    char *lpszCaption;
    char *lpszNewEntryTitle;
    char *lpszDestWellsTitle;
    ULONG cDestFields;
    ULONG nDestFieldFocus;
    char **lppszDestTitles;
    ULONG *lpulDestComps;
    SRestriction *lpContRestriction;
    SRestriction *lpHierRestriction;
} ADRPARM;
#define MAPI_TO 1u
#define MAPI_CC 2u
#define MAPI_BCC 3u
#define DIALOG_MODAL 0x00000001u
typedef SCODE (W32API *WAB_ALLOCATEBUFFER)(ULONG, void **);
typedef SCODE (W32API *WAB_ALLOCATEMORE)(ULONG, void *, void **);
typedef ULONG (W32API *WAB_FREEBUFFER)(void *);
#if defined(__i386__) && !defined(W32_HOST_MODEL)
_Static_assert(sizeof(SPropValue) == 16, "SPropValue is 16 bytes on i386");
_Static_assert(sizeof(SRestriction) == 16, "SRestriction is 16 bytes on i386");
_Static_assert(sizeof(SRow) == 12 && sizeof(ADRENTRY) == 12, "SRow/ADRENTRY are 12 bytes on i386");
_Static_assert(sizeof(WAB_PARAM) == 32, "WAB_PARAM is 32 bytes on i386");
_Static_assert(sizeof(MAPINAMEID) == 12, "MAPINAMEID is 12 bytes on i386");
_Static_assert(sizeof(WABIMPORTPARAM) == 20, "WABIMPORTPARAM is 20 bytes on i386");
_Static_assert(sizeof(ADRPARM) == 72, "ADRPARM is 72 bytes on i386");
#endif

/* Property types and tags (wabdefs.h, wabtags.h, Wine mapitags.h). */
#define PT_UNSPECIFIED 0x0000u
#define PT_NULL 0x0001u
#define PT_I2 0x0002u
#define PT_LONG 0x0003u
#define PT_R4 0x0004u
#define PT_DOUBLE 0x0005u
#define PT_CURRENCY 0x0006u
#define PT_APPTIME 0x0007u
#define PT_ERROR 0x000au
#define PT_BOOLEAN 0x000bu
#define PT_OBJECT 0x000du
#define PT_I8 0x0014u
#define PT_STRING8 0x001eu
#define PT_UNICODE 0x001fu
#define PT_SYSTIME 0x0040u
#define PT_CLSID 0x0048u
#define PT_BINARY 0x0102u
#define MV_FLAG 0x1000u
#define PT_MV_LONG (MV_FLAG | PT_LONG)
#define PT_MV_STRING8 (MV_FLAG | PT_STRING8)
#define PT_MV_UNICODE (MV_FLAG | PT_UNICODE)
#define PT_MV_BINARY (MV_FLAG | PT_BINARY)
#define PROP_TYPE(t) ((t) & 0xffffu)
#define PROP_ID(t) ((t) >> 16)
#define PROP_TAG(type, id) (((ULONG)(id) << 16) | (type))
#define PR_ENTRYID PROP_TAG(PT_BINARY, 0x0fff)
#define PR_OBJECT_TYPE PROP_TAG(PT_LONG, 0x0ffe)
#define PR_RECORD_KEY PROP_TAG(PT_BINARY, 0x0ff9)
#define PR_INSTANCE_KEY PROP_TAG(PT_BINARY, 0x0ff6)
#define PR_RECIPIENT_TYPE PROP_TAG(PT_LONG, 0x0c15)
#define PR_ROWID PROP_TAG(PT_LONG, 0x3000)
#define PR_DISPLAY_NAME PROP_TAG(PT_STRING8, 0x3001)
#define PR_ADDRTYPE PROP_TAG(PT_STRING8, 0x3002)
#define PR_EMAIL_ADDRESS PROP_TAG(PT_STRING8, 0x3003)
#define PR_COMMENT PROP_TAG(PT_STRING8, 0x3004)
#define PR_DEPTH PROP_TAG(PT_LONG, 0x3005)
#define PR_SEARCH_KEY PROP_TAG(PT_BINARY, 0x300b)
#define PR_CONTAINER_FLAGS PROP_TAG(PT_LONG, 0x3600)
#define PR_DEF_CREATE_DL PROP_TAG(PT_BINARY, 0x3611)
#define PR_DEF_CREATE_MAILUSER PROP_TAG(PT_BINARY, 0x3612)
#define PR_DISPLAY_TYPE PROP_TAG(PT_LONG, 0x3900)
#define PR_GIVEN_NAME PROP_TAG(PT_STRING8, 0x3a06)
#define PR_BUSINESS_TELEPHONE_NUMBER PROP_TAG(PT_STRING8, 0x3a08)
#define PR_HOME_TELEPHONE_NUMBER PROP_TAG(PT_STRING8, 0x3a09)
#define PR_SURNAME PROP_TAG(PT_STRING8, 0x3a11)
#define PR_COMPANY_NAME PROP_TAG(PT_STRING8, 0x3a16)
#define PR_TITLE PROP_TAG(PT_STRING8, 0x3a17)
#define PR_DEPARTMENT_NAME PROP_TAG(PT_STRING8, 0x3a18)
#define PR_MOBILE_TELEPHONE_NUMBER PROP_TAG(PT_STRING8, 0x3a1c)
#define PR_PAGER_TELEPHONE_NUMBER PROP_TAG(PT_STRING8, 0x3a21)
#define PR_BUSINESS_FAX_NUMBER PROP_TAG(PT_STRING8, 0x3a24)
#define PR_COUNTRY PROP_TAG(PT_STRING8, 0x3a26)
#define PR_LOCALITY PROP_TAG(PT_STRING8, 0x3a27)
#define PR_STATE_OR_PROVINCE PROP_TAG(PT_STRING8, 0x3a28)
#define PR_STREET_ADDRESS PROP_TAG(PT_STRING8, 0x3a29)
#define PR_POSTAL_CODE PROP_TAG(PT_STRING8, 0x3a2a)
#define PR_MIDDLE_NAME PROP_TAG(PT_STRING8, 0x3a44)
#define PR_NICKNAME PROP_TAG(PT_STRING8, 0x3a4f)
#define PR_PERSONAL_HOME_PAGE PROP_TAG(PT_STRING8, 0x3a50)
#define PR_BUSINESS_HOME_PAGE PROP_TAG(PT_STRING8, 0x3a51)
#define PR_CONTACT_ADDRTYPES PROP_TAG(PT_MV_STRING8, 0x3a54)
#define PR_CONTACT_DEFAULT_ADDRESS_INDEX PROP_TAG(PT_LONG, 0x3a55)
#define PR_CONTACT_EMAIL_ADDRESSES PROP_TAG(PT_MV_STRING8, 0x3a56)
#define PR_HOME_ADDRESS_CITY PROP_TAG(PT_STRING8, 0x3a59)
#define PR_HOME_ADDRESS_COUNTRY PROP_TAG(PT_STRING8, 0x3a5a)
#define PR_HOME_ADDRESS_POSTAL_CODE PROP_TAG(PT_STRING8, 0x3a5b)
#define PR_HOME_ADDRESS_STATE_OR_PROVINCE PROP_TAG(PT_STRING8, 0x3a5c)
#define PR_HOME_ADDRESS_STREET PROP_TAG(PT_STRING8, 0x3a5d)

/* Object types, display types, flags (wabdefs.h). */
#define MAPI_ADDRBOOK 2u
#define MAPI_ABCONT 4u
#define MAPI_MAILUSER 6u
#define MAPI_DISTLIST 8u
#define DT_MAILUSER 0u
#define DT_DISTLIST 1u
#define DT_NOT_SPECIFIC 0x00050000u
#define MAPI_MODIFY 0x00000001u
#define MAPI_BEST_ACCESS 0x00000010u
#define MAPI_UNICODE 0x80000000u
#define MAPI_SEND_NO_RICH_INFO 0x00010000u
#define KEEP_OPEN_READONLY 0x00000001u
#define KEEP_OPEN_READWRITE 0x00000002u
#define AB_RECIPIENTS 0x00000001u
#define AB_SUBCONTAINERS 0x00000002u
#define AB_MODIFIABLE 0x00000004u
#define CREATE_CHECK_DUP_STRICT 0x00000001u
#define CREATE_CHECK_DUP_LOOSE 0x00000002u
#define CREATE_REPLACE 0x00000004u
#define MAPI_UNRESOLVED 0u
#define MAPI_AMBIGUOUS 1u
#define MAPI_RESOLVED 2u
#define TBL_ALL_COLUMNS 0x00000001u
#define TBL_NOADVANCE 0x00000001u
#define TBLSTAT_COMPLETE 0u
#define TBLTYPE_SNAPSHOT 0u
#define TABLE_SORT_DESCEND 0x00000001u
#define BOOKMARK_BEGINNING 0u
#define BOOKMARK_CURRENT 1u
#define BOOKMARK_END 2u
#define DIR_BACKWARD 0x00000001u
#define FL_SUBSTRING 0x00000001u
#define FL_PREFIX 0x00000002u
#define FL_IGNORECASE 0x00010000u
#define RES_AND 0u
#define RES_OR 1u
#define RES_NOT 2u
#define RES_CONTENT 3u
#define RES_PROPERTY 4u
#define RES_EXIST 8u
#define RES_COMMENT 10u
#define RELOP_LT 0u
#define RELOP_LE 1u
#define RELOP_GT 2u
#define RELOP_GE 3u
#define RELOP_EQ 4u
#define RELOP_NE 5u
#define WAB_RESOLVE_NO_ONE_OFFS 0x20000000u
#define WAB_RESOLVE_FIRST_MATCH 0x02000000u
#define WABOBJECT_ME_NOCREATE 0x00000002u
#define MAPI_CREATE 0x00000002u
#define MAPI_DIALOG 0x00000008u
#define WAB_VCARD_FILE 0x00000000u
#define WAB_VCARD_STREAM 0x00000001u
#define WABOBJECT_LDAPURL_RETURN_MAILUSER 0x00000001u   /* fx-gap61 round 4: mingw-w64 wabapi.h */
#define MAPI_E_NETWORK_ERROR ((HRESULT)0x80040115)       /* Wine mapicode.h */

/* Result codes (wabcode.h, Wine mapicode.h). */
#define S_OK ((HRESULT)0)
#define E_NOINTERFACE ((HRESULT)0x80004002)
#define E_FAIL ((HRESULT)0x80004005)
#define E_OUTOFMEMORY ((HRESULT)0x8007000e)
#define E_INVALIDARG ((HRESULT)0x80070057)
#define MAPI_E_CALL_FAILED E_FAIL
#define MAPI_E_NOT_ENOUGH_MEMORY E_OUTOFMEMORY
#define MAPI_E_INVALID_PARAMETER E_INVALIDARG
#define MAPI_E_INTERFACE_NOT_SUPPORTED E_NOINTERFACE
#define MAPI_E_NO_ACCESS ((HRESULT)0x80070005)
#define MAPI_E_NO_SUPPORT ((HRESULT)0x80040102)
#define MAPI_E_BAD_CHARWIDTH ((HRESULT)0x80040103)
#define MAPI_E_INVALID_ENTRYID ((HRESULT)0x80040107)
#define MAPI_E_OBJECT_CHANGED ((HRESULT)0x80040109)
#define MAPI_E_NOT_FOUND ((HRESULT)0x8004010f)
#define MAPI_E_UNKNOWN_ENTRYID ((HRESULT)0x80040201)
#define MAPI_E_TOO_BIG ((HRESULT)0x80040305)
#define MAPI_E_UNEXPECTED_TYPE ((HRESULT)0x80040304)
#define MAPI_E_INVALID_BOOKMARK ((HRESULT)0x80040405)
#define MAPI_E_COLLISION ((HRESULT)0x80040604)
#define MAPI_E_USER_CANCEL ((HRESULT)0x80040113)
#define MAPI_E_AMBIGUOUS_RECIP ((HRESULT)0x80040700)
#define MAPI_W_ERRORS_RETURNED ((HRESULT)0x00040380)

/* Interface identifiers (Wine mapiguid.h: {xxxxxxxx-0000-0000-C000-000000000046}). */
#define WAB_IID_IMAPITABLE 0x00020301u
#define WAB_IID_IMAPIPROP 0x00020303u
#define WAB_IID_IADDRBOOK 0x00020309u
#define WAB_IID_IMAILUSER 0x0002030au
#define WAB_IID_IMAPICONTAINER 0x0002030bu
#define WAB_IID_IABCONTAINER 0x0002030du
#define WAB_IID_IDISTLIST 0x0002030eu
#define WAB_IID_IMAPIPROPDATA 0x0002031au

/* The registry key through which programs find wab32.dll (wabapi.h). */
#define WAB_DLL_PATH_KEY "Software\\Microsoft\\WAB\\DLLPath"

HRESULT W32API WABOpen(void **adrbook, void **wabobject, WAB_PARAM *param, DWORD reserved);
HRESULT W32API WABOpenEx(void **adrbook, void **wabobject, WAB_PARAM *param, DWORD reserved,
                         WAB_ALLOCATEBUFFER, WAB_ALLOCATEMORE, WAB_FREEBUFFER);
SCODE W32API WABCreateIProp(const WAB_GUID *iid, WAB_ALLOCATEBUFFER, WAB_ALLOCATEMORE, WAB_FREEBUFFER,
                            void *reserved, void **propdata);
#endif
