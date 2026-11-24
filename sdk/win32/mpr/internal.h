/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_MPR_INTERNAL_H
#define CIUKI_MPR_INTERNAL_H
#include <w32/mpr.h>
#include <ciuki/abi.h>
void *mpr_alloc(DWORD);
void mpr_free(void *);
void mpr_erase(void *,DWORD);
DWORD mpr_control(struct ciuki_network_mapping *);
DWORD mpr_cache_get(struct ciuki_network_mapping *); /* keeps the password field */
DWORD mpr_dialog(HWND,BOOL,const NETRESOURCEA *,DWORD);
/* fx-bc-nw4: WNetAddConnection2A plus the dialog's "Save this password". */
DWORD mpr_add_connection(const NETRESOURCEA *,const char *,const char *,DWORD,BOOL save);
DWORD mpr_restore_dialog(HWND,const NETRESOURCEA *,DWORD,const char *);
DWORD mpr_password_dialog(HWND,const NETRESOURCEA *,DWORD,const char *);
int mpr_to_utf8(const char *,char *,DWORD);
int mpr_from_utf8(const char *,void *,DWORD,BOOL);
int mpr_wide(const WCHAR *,char *,DWORD);
DWORD mpr_drive_remote(char drive,char *remote,DWORD *count); /* WNetGetConnectionA of "X:" */
#endif
