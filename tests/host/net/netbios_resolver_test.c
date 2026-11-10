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
static const char lmhosts[] = "10.1.1.7 GAMEHOST #PRE\n10.1.1.8 LMONLY\n";
int fake_open(const char *path, int flags, ...) { (void)flags; CHECK(!strcmp(path, "/dev/net")); return 42; }
int fake_close(int fd) { CHECK(fd == 42); return 0; }
int ciuki_devctl(int fd, uint32_t op, void *record, uint32_t size)
{
    CHECK(fd == 42 && op == NET_NETBIOS && size == sizeof(struct ciuki_netbios_ncb));
    struct ciuki_netbios_ncb *q = record; controls++;
    CHECK(q->version == CIUKI_NETBIOS_VERSION && q->command == CIUKI_NETBIOS_RESOLVE && q->length >= 4);
    memcpy(last_callname, q->callname, 16);
    if (engine_mode == 2) { errno = ENOTTY; return -1; }
    if (engine_mode == 1) { q->retcode = 0x05; q->length = 0; return 0; }
    /* The record and the buffer are on the same stack: restore the high half
     * of the 64-bit host address that the 32-bit field cannot carry. */
    uint32_t a = inet_addr("10.9.9.9");
    memcpy((void *)(((uintptr_t)record & ~(uintptr_t)0xffffffffu) | q->buffer), &a, 4); q->retcode = 0; q->length = 4; return 0;
}
int ciuki_net_info(unsigned op, void *record, uint32_t bytes) { (void)op; (void)record; (void)bytes; broadcasts++; errno = ENODEV; return -1; }
FILE *fake_fopen(const char *path, const char *mode)
{ CHECK(!strcmp(path, "/system/settings/LMHOSTS")); return fmemopen((void *)lmhosts, strlen(lmhosts), mode); }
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
    /* Without the kernel control: direct broadcast, then LMHOSTS. */
    engine_mode = 2;
    CHECK(!ciuki_netbios_resolve("GAMEHOST", 0x20, &a) && a == inet_addr("10.1.1.7") && broadcasts == 1);
    CHECK(ciuki_netbios_resolve("too-long-netbios-name", 0x20, &a) == -1 && errno == EINVAL);
    if (failures) { fprintf(stderr, "netbios_resolver_test: %d failure(s)\n", failures); return 1; }
    printf("PASS SDK resolver H-node order: WINS/broadcast engine, LMHOSTS last, broadcast fallback (%u controls)\n", controls);
    return 0;
}
