/* netapi32 Netbios(): the Win32 NCB interface over the kernel's NetBIOS
 * engine (NET_NETBIOS on /dev/net). Microsoft documents the semantics
 * (nb30.h Netbios, NCB): synchronous commands return the NCB code; ASYNCH
 * commands return 0 while pending, set ncb_retcode/ncb_cmd_cplt to
 * NRC_PENDING, reset ncb_event, and on completion call ncb_post or set the
 * event. ncb_event without ASYNCH, or with ncb_post, is NRC_ILLCMD. Like
 * Wine's netapi32 (dlls/netapi32/netbios.c nbCmdThread), an ASYNCH command
 * runs on a worker thread that waits in the kernel.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/nb30.h>
#include <ciuki/abi.h>

BOOL W32API SetEvent(HANDLE);
BOOL W32API ResetEvent(HANDLE);
int netapi32_control(struct ciuki_netbios_ncb *);
#ifndef W32_HOST_MODEL
extern int netapi32_syscall(DWORD, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
/* The process's NetBIOS environment is one /dev/net description, kept open
 * for the process lifetime: its names and sessions end with the process. */
static int description = -1;
int netapi32_control(struct ciuki_netbios_ncb *q)
{
    int fd = __atomic_load_n(&description, __ATOMIC_ACQUIRE);
    if (fd < 0) {
        int opened = netapi32_syscall(CIUKI_SYS_OPEN, (uintptr_t)"/dev/net", O_CLOEXEC, 0, 0);
        if (opened < 0) return opened;
        int expected = -1;
        if (__atomic_compare_exchange_n(&description, &expected, opened, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) fd = opened;
        else { (void)netapi32_syscall(CIUKI_SYS_CLOSE, (unsigned)opened, 0, 0, 0); fd = expected; }
    }
    return netapi32_syscall(CIUKI_SYS_DEVCTL, (unsigned)fd, NET_NETBIOS, (uintptr_t)q, sizeof(*q));
}
#endif

static int writes_lsn(unsigned c) { return c == 0x10 || c == 0x11 || c == 0x16; }
static int writes_num(unsigned c) { return c == 0x30 || c == 0x36 || c == 0x16 || c == 0x21; }
static int writes_callname(unsigned c) { return c == 0x11 || c == 0x21 || c == 0x23; }
static int writes_length(unsigned c)
{ return c == 0x15 || c == 0x16 || c == 0x21 || c == 0x23 || c == 0x33 || c == 0x34 || c == 0x37 || c == 0x78; }
static unsigned char run(NCB *ncb)
{
    unsigned command = ncb->ncb_command & 0x7fu;
    struct ciuki_netbios_ncb q = {.version = CIUKI_NETBIOS_VERSION, .size = sizeof(q),
        .buffer = (uint32_t)(uintptr_t)ncb->ncb_buffer, .length = ncb->ncb_length, .tag = (uint32_t)(uintptr_t)ncb,
        .command = (uint8_t)command, .lsn = ncb->ncb_lsn, .num = ncb->ncb_num, .lana = ncb->ncb_lana_num,
        .rto = ncb->ncb_rto, .sto = ncb->ncb_sto};
    w32_copy(q.callname, ncb->ncb_callname, NCBNAMSZ); w32_copy(q.name, ncb->ncb_name, NCBNAMSZ);
    if (command == 0x35) { q.cancel = q.buffer; q.buffer = 0; q.length = 0; } /* NCBCANCEL: ncb_buffer -> target NCB */
    if (command == 0x17 || command == 0x72) {
        /* NCBCHAINSEND: ncb_callname holds the second buffer's WORD length
         * and its 32-bit pointer. */
        q.length2 = (uint32_t)ncb->ncb_callname[0] | (uint32_t)ncb->ncb_callname[1] << 8;
        q.buffer2 = (uint32_t)ncb->ncb_callname[2] | (uint32_t)ncb->ncb_callname[3] << 8 |
                    (uint32_t)ncb->ncb_callname[4] << 16 | (uint32_t)ncb->ncb_callname[5] << 24;
    }
    int e = netapi32_control(&q);
    unsigned char code = e == -EFAULT ? 0x01 /* NRC_BUFLEN: unusable buffer */ : e ? NRC_SYSTEM : q.retcode;
    if (!e) {
        if (writes_lsn(command)) ncb->ncb_lsn = q.lsn;
        if (writes_num(command)) ncb->ncb_num = q.num;
        if (writes_callname(command)) w32_copy(ncb->ncb_callname, q.callname, NCBNAMSZ);
        if (writes_length(command)) ncb->ncb_length = (unsigned short)q.length;
    }
    ncb->ncb_retcode = code; ncb->ncb_cmd_cplt = code;
    return code;
}
static DWORD W32API worker(void *arg)
{
    NCB *ncb = arg;
    run(ncb);
    if (ncb->ncb_post) ncb->ncb_post(ncb);
    else if (ncb->ncb_event) SetEvent(ncb->ncb_event);
    return 0;
}
unsigned char W32API Netbios(NCB *ncb)
{
    if (!ncb) return NRC_INVADDRESS;
    int async = (ncb->ncb_command & ASYNCH) != 0;
    unsigned command = ncb->ncb_command & 0x7fu;
    /* fx-kfix-r7 (review P1-1): 7Dh/7Eh are the kernel's private resolver
     * and #PRE preload services (CIUKI_NETBIOS_RESOLVE/PRELOAD), reached by
     * libciuki and wsock directly, never through nb30.h Netbios(): to a Win32
     * program they are undefined command codes, refused at once with
     * NRC_ILLCMD like the event/post rule below. */
    if ((!async && ncb->ncb_event) || (async && ncb->ncb_post && ncb->ncb_event) ||
        command == CIUKI_NETBIOS_RESOLVE || command == CIUKI_NETBIOS_PRELOAD) {
        ncb->ncb_retcode = ncb->ncb_cmd_cplt = NRC_ILLCMD; return NRC_ILLCMD;
    }
    if (!async) return run(ncb);
    ncb->ncb_retcode = ncb->ncb_cmd_cplt = NRC_PENDING;
    if (ncb->ncb_event) ResetEvent(ncb->ncb_event);
    HANDLE thread = CreateThread(0, 0, worker, ncb, 0, 0);
    if (!thread) {
        ncb->ncb_retcode = ncb->ncb_cmd_cplt = NRC_OSRESNOTAV;
        if (ncb->ncb_event) SetEvent(ncb->ncb_event); /* signalled for a nonzero return */
        return NRC_OSRESNOTAV;
    }
    CloseHandle(thread);
    return NRC_GOODRET;
}
