/* SPDX-License-Identifier: MIT -- private PE32 Simple MAPI bridge layout.
 * Deliberately outside the public SDK: no kernel or SDK ABI is extended. */
#ifndef CIUKI_SENDMAIL_PRIVATE_H
#define CIUKI_SENDMAIL_PRIVATE_H
#include <w32/shell.h>
#include <stddef.h>
#define SM_PATH 1044u
#define SM_COUNT 4096u
#define SM_MANIFEST_MAX (12u+SM_COUNT*1044u)
#define SM_MAPI_LOGON_UI 1u
#define SM_MAPI_DIALOG 8u
struct sm_mapi_recipient {
    DWORD ulReserved;
    DWORD ulRecipClass;
    char *lpszName;
    char *lpszAddress;
    DWORD ulEIDSize;
    void *lpEntryID;
};
struct sm_mapi_file {
    DWORD ulReserved;
    DWORD flFlags;
    DWORD nPosition;
    char *lpszPathName;
    char *lpszFileName;
    void *lpFileType;
};
struct sm_mapi_message {
    DWORD ulReserved;
    char *lpszSubject;
    char *lpszNoteText;
    char *lpszMessageType;
    char *lpszDateReceived;
    char *lpszConversationID;
    DWORD flFlags;
    struct sm_mapi_recipient *lpOriginator;
    DWORD nRecipCount;
    struct sm_mapi_recipient *lpRecips;
    DWORD nFileCount;
    struct sm_mapi_file *lpFiles;
};
typedef DWORD (W32API *sm_mapi_send)(uintptr_t,uintptr_t,struct sm_mapi_message *,DWORD,DWORD);
#ifndef SENDMAIL_HOST
_Static_assert(sizeof(void *)==4,"Simple MAPI helper is PE32");
#define SM_FIELD(type,field,offset) _Static_assert(offsetof(struct type,field)==offset,#type "." #field)
_Static_assert(sizeof(struct sm_mapi_recipient)==24,"MapiRecipDesc size");
SM_FIELD(sm_mapi_recipient,ulReserved,0);
SM_FIELD(sm_mapi_recipient,ulRecipClass,4);
SM_FIELD(sm_mapi_recipient,lpszName,8);
SM_FIELD(sm_mapi_recipient,lpszAddress,12);
SM_FIELD(sm_mapi_recipient,ulEIDSize,16);
SM_FIELD(sm_mapi_recipient,lpEntryID,20);
_Static_assert(sizeof(struct sm_mapi_file)==24,"MapiFileDesc size");
SM_FIELD(sm_mapi_file,ulReserved,0);
SM_FIELD(sm_mapi_file,flFlags,4);
SM_FIELD(sm_mapi_file,nPosition,8);
SM_FIELD(sm_mapi_file,lpszPathName,12);
SM_FIELD(sm_mapi_file,lpszFileName,16);
SM_FIELD(sm_mapi_file,lpFileType,20);
_Static_assert(sizeof(struct sm_mapi_message)==48,"MapiMessage size");
SM_FIELD(sm_mapi_message,ulReserved,0);
SM_FIELD(sm_mapi_message,lpszSubject,4);
SM_FIELD(sm_mapi_message,lpszNoteText,8);
SM_FIELD(sm_mapi_message,lpszMessageType,12);
SM_FIELD(sm_mapi_message,lpszDateReceived,16);
SM_FIELD(sm_mapi_message,lpszConversationID,20);
SM_FIELD(sm_mapi_message,flFlags,24);
SM_FIELD(sm_mapi_message,lpOriginator,28);
SM_FIELD(sm_mapi_message,nRecipCount,32);
SM_FIELD(sm_mapi_message,lpRecips,36);
SM_FIELD(sm_mapi_message,nFileCount,40);
SM_FIELD(sm_mapi_message,lpFiles,44);
#undef SM_FIELD
#endif
DWORD sendmail_run(const char *,DWORD *);
const char *sendmail_error(DWORD,DWORD);
#endif
