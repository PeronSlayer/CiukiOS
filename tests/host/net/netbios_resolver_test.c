/* SDK NetBIOS resolver order (H-node: WINS/broadcast through the kernel
 * engine, then LMHOSTS) with the kernel control and files substituted.
 * SPDX-License-Identifier: MIT */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <ciuki/abi.h>
static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)
static int engine_mode;          /* 0 answers, 1 not found, 2 unavailable */
static unsigned controls, broadcasts;
static uint8_t last_callname[16];
static struct ciuki_netbios_preload preload_seen[CIUKI_NETBIOS_PRELOAD_MAX]; static unsigned preloaded;
/* fx-bc-net7: a #PRE line is in the name cache from startup and answers first (round 1);
 * GAMEHOST without #PRE keeps the WINS-before-LMHOSTS order of nw3. */
static const char lmhosts[] = "10.1.1.7 GAMEHOST\n10.1.1.8 LMONLY\n10.1.1.9 preloaded #PRE\n10.1.1.10 DC1 #PRE #DOM:workgrp\n\"PRINTER        \\0x20\" 10.1.1.11\n10.1.1.12 \"FAX            \\0x03\" #PRE\n"
    /* fx-gap61 round 3: the KB Q150800 domain master browser line (the Browser half of #DOM). */
    "10.1.1.13 \"OFFICE         \\0x1b\"\n";
int fake_open(const char *path, int flags, ...) { (void)flags; CHECK(!strcmp(path, "/dev/net")); return 42; }
int fake_close(int fd) { CHECK(fd == 42); return 0; }
int ciuki_devctl(int fd, uint32_t op, void *record, uint32_t size)
{
    CHECK(fd == 42 && op == NET_NETBIOS && size == sizeof(struct ciuki_netbios_ncb));
    struct ciuki_netbios_ncb *q = record; controls++;
    CHECK(q->version == CIUKI_NETBIOS_VERSION && (q->command == CIUKI_NETBIOS_RESOLVE || q->command == CIUKI_NETBIOS_PRELOAD));
    if (q->command == CIUKI_NETBIOS_PRELOAD) {
        if (engine_mode == 3) { errno = EACCES; return -1; }
        struct ciuki_netbios_preload records[CIUKI_NETBIOS_PRELOAD_MAX];
        CHECK(q->length % sizeof(records[0]) == 0 && q->length <= sizeof(records));
        memcpy(records, (void *)(((uintptr_t)record & ~(uintptr_t)0xffffffffu) | q->buffer), q->length);
        preloaded = q->length / sizeof(records[0]); memcpy(preload_seen, records, q->length);
        q->retcode = 0; q->num = (uint8_t)preloaded; return 0;
    }
    CHECK(q->length >= 4);
    memcpy(last_callname, q->callname, 16);
    if (engine_mode == 2) { errno = ENOTTY; return -1; }
    if (engine_mode == 1) { q->retcode = 0x05; q->length = 0; return 0; }
    /* The record and the buffer are on the same stack: restore the high half
     * of the 64-bit host address that the 32-bit field cannot carry. */
    uint32_t a = inet_addr("10.9.9.9");
    memcpy((void *)(((uintptr_t)record & ~(uintptr_t)0xffffffffu) | q->buffer), &a, 4); q->retcode = 0; q->length = 4; return 0;
}
int ciuki_net_info(unsigned op, void *record, uint32_t bytes) { (void)op; (void)record; (void)bytes; broadcasts++; errno = ENODEV; return -1; }
/* Round 3: #INCLUDE targets in the protected location, on another drive,
 * on a server, and a traversal out of the protected location. */
static const char *lmhosts_text = lmhosts;
static const char lmhosts_includes[] = "10.1.1.9 preloaded #PRE\n#INCLUDE C:\\SYSTEM\\SETTINGS\\SHARED.LMH\n#INCLUDE D:\\user.lmh\n"
    "#INCLUDE \\\\fileserver\\public\\lmhosts\n#INCLUDE C:\\SYSTEM\\SETTINGS\\..\\..\\mnt\\d\\user.lmh\n";
static unsigned outside_opens;
FILE *fake_fopen(const char *path, const char *mode)
{
    static const char shared[] = "10.1.1.20 SHAREDPRE #PRE\n", user[] = "10.6.6.6 EVIL #PRE\n", remote[] = "10.6.6.7 REMOTE #PRE\n";
    if (!strcmp(path, "/system/settings/LMHOSTS")) return fmemopen((void *)lmhosts_text, strlen(lmhosts_text), mode);
    if (!strcmp(path, "/SYSTEM/SETTINGS/SHARED.LMH")) return fmemopen((void *)shared, strlen(shared), mode);
    outside_opens++;
    if (!strcmp(path, "/mnt/d/user.lmh")) return fmemopen((void *)user, strlen(user), mode);
    if (!strcmp(path, "//fileserver/public/lmhosts")) return fmemopen((void *)remote, strlen(remote), mode);
    errno = ENOENT; return NULL;
}
#define open fake_open
#define close fake_close
#define fopen fake_fopen
#include "../../../sdk/libciuki/names.c"
#undef open
#undef close
#undef fopen
int main(void)
{
    uint32_t a = 0;
    /* WINS (engine) answers before LMHOSTS, even for an LMHOSTS name. */
    CHECK(!ciuki_netbios_resolve("gamehost", 0x20, &a) && a == inet_addr("10.9.9.9"));
    CHECK(!memcmp(last_callname, "GAMEHOST       \x20", 16) && broadcasts == 0);
    /* Not found by WINS or broadcast: LMHOSTS last. */
    engine_mode = 1;
    CHECK(!ciuki_netbios_resolve("LMONLY", 0x20, &a) && a == inet_addr("10.1.1.8"));
    CHECK(ciuki_netbios_resolve("NOWHERE", 0x20, &a) == -1 && errno == EHOSTUNREACH);
    CHECK(!ciuki_netbios_resolve("office", 0x1b, &a) && a == inet_addr("10.1.1.13"));        /* <domain><1B> */
    CHECK(ciuki_netbios_resolve("OFFICE", 0x1c, &a) == -1 && errno == EHOSTUNREACH);         /* only the explicit suffix */
    /* Without the kernel control: direct broadcast, then LMHOSTS. */
    engine_mode = 2;
    CHECK(!ciuki_netbios_resolve("GAMEHOST", 0x20, &a) && a == inet_addr("10.1.1.7") && broadcasts == 1);
    CHECK(ciuki_netbios_resolve("too-long-netbios-name", 0x20, &a) == -1 && errno == EINVAL);
    /* #PRE answers from the cache order before WINS, without a control. */
    engine_mode = 0; unsigned before = controls;
    CHECK(!ciuki_netbios_resolve("PRELOADED", 0x20, &a) && a == inet_addr("10.1.1.9") && controls == before);
    /* NBTSTAT -R: every #PRE line becomes cache records (<00> and <20>, an
     * explicit 16th character once, #DOM:<domain> as the group <1C>). */
    unsigned loaded = 0;
    CHECK(!ciuki_netbios_preload(&loaded) && loaded == 6 && preloaded == 6);
    CHECK(!memcmp(preload_seen[5].name, "FAX            \x03", 16) && preload_seen[5].address == inet_addr("10.1.1.12"));
    CHECK(!memcmp(preload_seen[0].name, "PRELOADED      \x00", 16) && !memcmp(preload_seen[1].name, "PRELOADED      \x20", 16));
    CHECK(preload_seen[0].address == inet_addr("10.1.1.9") && !preload_seen[0].group);
    CHECK(!memcmp(preload_seen[2].name, "DC1            \x00", 16) && !memcmp(preload_seen[4].name, "WORKGRP        \x1c", 16) && preload_seen[4].group == 1);
    CHECK(preload_seen[4].address == inet_addr("10.1.1.10"));
    engine_mode = 3; CHECK(ciuki_netbios_preload(&loaded) == -1 && errno == EACCES);
    /* Boot preload of the SYSTEM logon service: #INCLUDE only inside C:\SYSTEM\SETTINGS. */
    engine_mode = 0; lmhosts_text = lmhosts_includes; outside_opens = 0;
    CHECK(!ciuki_netbios_preload_protected(&loaded) && loaded == 4 && !outside_opens);
    CHECK(!memcmp(preload_seen[2].name, "SHAREDPRE      \x00", 16) && preload_seen[3].address == inet_addr("10.1.1.20"));
    /* NBTSTAT -R by an administrator follows every #INCLUDE, as Windows 98 does. */
    CHECK(!ciuki_netbios_preload(&loaded) && loaded == 8 && outside_opens >= 2);
    CHECK(!memcmp(preload_seen[4].name, "EVIL           \x00", 16) && !memcmp(preload_seen[6].name, "REMOTE         \x00", 16));
    printf("PASS SDK #PRE boot preload: protected location only (%u records), NBTSTAT -R follows every #INCLUDE\n", 4u);
    if (failures) { fprintf(stderr, "netbios_resolver_test: %d failure(s)\n", failures); return 1; }
    printf("PASS SDK resolver H-node order: WINS/broadcast engine, LMHOSTS last, broadcast fallback (%u controls)\n", controls);
    return 0;
}
