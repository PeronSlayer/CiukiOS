/* The Win32 machine folders by CSIDL: the common (all-users) folders and,
 * for a process with no profile (SYSTEM tools, the pre-logon bootstrap, the
 * driver-pack installer), the Windows 98 single-user layout. One table for
 * SHGetFolderPath's machine answers (sdk/win32/shell/folders.c) and the
 * driver-pack installer's shell-folder DIRIDs 16384+CSIDL (fx-ndis round
 * 17; Microsoft "Using Dirids"; Wine 10.0 dlls/setupapi/dirid.c
 * MIN_CSIDL_DIRID..MAX_CSIDL_DIRID), so the two never differ. A NULL path
 * is a CSIDL with no machine folder (CSIDL_PROFILE).
 * Private header, not an SDK interface. SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_PRIVATE_CSIDL_FOLDERS_H
#define CIUKI_PRIVATE_CSIDL_FOLDERS_H
#define CIUKI_CSIDL_MACHINE_FOLDERS \
 {0,"C:\\WINDOWS\\Desktop"},{2,"C:\\WINDOWS\\Start Menu\\Programs"}, \
 {6,"C:\\WINDOWS\\Favorites"},{21,"C:\\WINDOWS\\Templates"}, \
 {5,"C:\\Documents"},{7,"C:\\WINDOWS\\Start Menu\\Programs\\StartUp"}, \
 {8,"C:\\WINDOWS\\Recent"},{9,"C:\\WINDOWS\\SendTo"}, \
 {11,"C:\\WINDOWS\\Start Menu"},{16,"C:\\WINDOWS\\Desktop"}, \
 {20,"C:\\WINDOWS\\FONTS"},{22,"C:\\WINDOWS\\Start Menu"}, \
 {23,"C:\\WINDOWS\\Start Menu\\Programs"},{24,"C:\\WINDOWS\\Start Menu\\Programs\\StartUp"}, \
 {25,"C:\\WINDOWS\\Desktop"},{26,"C:\\WINDOWS\\Application Data"}, \
 {28,"C:\\WINDOWS\\Application Data"}, \
 {32,"C:\\WINDOWS\\Temporary Internet Files"},{33,"C:\\WINDOWS\\Cookies"}, \
 {34,"C:\\WINDOWS\\History"}, \
 {35,"C:\\WINDOWS\\Application Data"},{36,"C:\\WINDOWS"}, \
 {37,"C:\\WINDOWS\\SYSTEM"},{38,"C:\\Program Files"}, \
 {40,0}, \
 {13,"C:\\Documents\\Music"},{14,"C:\\Documents\\Videos"}, \
 {19,"C:\\WINDOWS\\NetHood"},{27,"C:\\WINDOWS\\PrintHood"},{39,"C:\\Documents\\Pictures"}, \
 {31,"C:\\WINDOWS\\Favorites"},{45,"C:\\WINDOWS\\Templates"}, \
 {53,"C:\\Documents\\Music"},{54,"C:\\Documents\\Pictures"},{55,"C:\\Documents\\Videos"}, \
 {43,"C:\\Program Files\\Common Files"},{46,"C:\\Documents"}
/* The machine folder of csidl (its low byte, as SHGetFolderPath reads it
 * without the CSIDL_FLAG_* bits), or NULL when there is none. */
static inline const char *ciuki_csidl_machine_path(unsigned csidl)
{
    static const struct { unsigned id; const char *path; } folders[]={ CIUKI_CSIDL_MACHINE_FOLDERS };
    for(unsigned i=0;i<sizeof(folders)/sizeof(*folders);i++) if(folders[i].id==(csidl&255u)) return folders[i].path;
    return 0;
}
#endif
