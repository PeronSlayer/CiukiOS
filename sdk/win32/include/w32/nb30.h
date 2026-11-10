/* Win32 NetBIOS NCB interface (nb30.h, Microsoft Netbios documentation).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_W32_NB30_H
#define CIUKI_W32_NB30_H
#include <w32/kernel32.h>
#define NCBNAMSZ 16
#define MAX_LANA 254
#define ASYNCH 0x80
#define NRC_GOODRET 0x00
#define NRC_ILLCMD 0x03
#define NRC_BRIDGE 0x23
#define NRC_OSRESNOTAV 0x35
#define NRC_INVADDRESS 0x39
#define NRC_SYSTEM 0x40
#define NRC_PENDING 0xff
typedef struct NCB {
    unsigned char ncb_command;
    unsigned char ncb_retcode;
    unsigned char ncb_lsn;
    unsigned char ncb_num;
    unsigned char *ncb_buffer;
    unsigned short ncb_length;
    unsigned char ncb_callname[NCBNAMSZ];
    unsigned char ncb_name[NCBNAMSZ];
    unsigned char ncb_rto;
    unsigned char ncb_sto;
    void (W32API *ncb_post)(struct NCB *);
    unsigned char ncb_lana_num;
    unsigned char ncb_cmd_cplt;
    unsigned char ncb_reserve[10];
    HANDLE ncb_event;
} NCB;
#if defined(__i386__)
_Static_assert(sizeof(NCB) == 64 && __builtin_offsetof(NCB, ncb_buffer) == 4 && __builtin_offsetof(NCB, ncb_callname) == 10 &&
               __builtin_offsetof(NCB, ncb_post) == 44 && __builtin_offsetof(NCB, ncb_lana_num) == 48 &&
               __builtin_offsetof(NCB, ncb_event) == 60, "nb30.h NCB layout");
#endif
unsigned char W32API Netbios(NCB *);
#endif
