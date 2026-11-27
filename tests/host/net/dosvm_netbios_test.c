/* DOS INT 5Ch NCB translation over the NetBIOS engine: two VMs on one
 * machine (Windows 98 VNETBIOS local sessions), wait and no-wait commands,
 * post routines, the poll loop and cancellation. SPDX-License-Identifier: MIT */
#include "../../../src/kernel/vm/dosvm_netbios.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static uint8_t memory[2][0x110000];
static struct nb_engine engine;
static uint64_t clock_ms = 1;
static uint64_t now_cb(void *c) { (void)c; return clock_ms; }
static void udp_none(void *c, uint32_t a, uint16_t b, uint16_t d, const void *p, unsigned n) { (void)c; (void)a; (void)b; (void)d; (void)p; (void)n; }
static int connect_none(void *c, uint32_t a, uint16_t b, uint32_t *d) { (void)c; (void)a; (void)b; (void)d; return -1; }
static int send_none(void *c, uint32_t a, const void *p, unsigned n) { (void)c; (void)a; (void)p; (void)n; return -1; }
static void close_none(void *c, uint32_t a, bool b) { (void)c; (void)a; (void)b; }
static void resume_none(void *c, uint32_t a) { (void)c; (void)a; }
static void *engine_alloc(void *c, size_t n) { (void)c; return calloc(1, n); }
static void engine_release(void *c, void *p, size_t n) { (void)c; (void)n; free(p); }

static int vm_read(void *arg, uint32_t at, void *out, unsigned n) { memcpy(out, (uint8_t *)arg + at, n); return 0; }
static int vm_write(void *arg, uint32_t at, const void *in, unsigned n) { memcpy((uint8_t *)arg + at, in, n); return 0; }
static bool vm_resident(void *arg, uint32_t at, unsigned n, bool w) { (void)arg; (void)w; return n && at < 0xa0000 && n <= 0xa0000 - at; }
static int vm_open(void *arg, struct nb_client **out) { (void)arg; *out = nb_client_open(&engine); return *out ? 0 : -1; }
static void vm_close(void *arg, struct nb_client *c) { (void)arg; nb_client_close(&engine, c); }
static int vm_submit(void *arg, struct nb_request *r) { (void)arg; nb_submit(&engine, r); return 0; }
static void *vm_alloc(void *arg, size_t n) { (void)arg; return calloc(1, n); }
static unsigned wakes[2];
static void vm_wake(void *arg) { wakes[arg == memory[1]]++; }
static void vm_release(void *arg, void *p, size_t n) { (void)arg; (void)n; free(p); }

/* A kernel-side request (the /dev/net path) straight to the engine. */
struct engine_box { struct nb_request r; int done; };
static void engine_done(struct nb_request *r) { ((struct engine_box *)r->context)->done = 1; }
static uint8_t engine_call(struct nb_client *c, unsigned command, const uint8_t *callname, void *data, unsigned length,
                           bool privileged)
{
    struct engine_box b; memset(&b, 0, sizeof(b));
    b.r.command = (uint8_t)command; b.r.client = c; b.r.buffer = data; b.r.length = length;
    b.r.privileged = privileged; b.r.complete = engine_done; b.r.context = &b;
    if (callname) memcpy(b.r.callname, callname, NB_NAME);
    nb_submit(&engine, &b.r);
    CHECK(b.done);
    return b.done ? b.r.retcode : 0xff;
}
static struct dosvm_netbios vm[2];
/* NCBs at 1000:0000 + 0x40*k, buffers at 2000:0000 + 0x1000*k. */
static uint8_t *ncb(int v, int k) { return memory[v] + 0x10000 + 0x40 * k; }
static void prepare(int v, int k, unsigned command, const char *name, const char *callname, unsigned length)
{
    uint8_t *n = ncb(v, k); memset(n, 0, 64);
    n[0] = (uint8_t)command;
    n[4] = (uint8_t)((0x1000 * k) & 0xff); n[5] = (uint8_t)((0x1000 * k) >> 8); n[6] = 0x00; n[7] = 0x20; /* 2000:k*1000 */
    n[8] = (uint8_t)length; n[9] = (uint8_t)(length >> 8);
    if (callname) { memset(n + 0x0a, ' ', 16); memcpy(n + 0x0a, callname, strlen(callname)); }
    if (name) { memset(n + 0x1a, ' ', 16); memcpy(n + 0x1a, name, strlen(name)); }
}
static uint8_t *data(int v, int k) { return memory[v] + 0x20000 + 0x1000 * k; }
static uint8_t call(int v, int k, bool *wait)
{ bool w = false; uint8_t al = dosvm_netbios_call(&vm[v], 0x1000, (uint16_t)(0x40 * k), &w); if (wait) *wait = w; else CHECK(!w); return al; }

int main(void)
{
    const struct nb_ops ops = {0, now_cb, udp_none, connect_none, send_none, close_none, resume_none, 0, engine_alloc, engine_release};
    nb_init(&engine, &ops);
    struct nb_config config = {.up = false, .mac = {2, 0, 0, 0, 0x5c, 1}};
    nb_configure(&engine, &config);
    for (int i = 0; i < 2; i++) {
        const struct dosvm_netbios_ops vops = {memory[i], vm_read, vm_write, vm_resident, vm_open, vm_close, vm_submit, vm_alloc,
                                               vm_release, vm_wake};
        dosvm_netbios_init(&vm[i], &vops);
    }
    /* Presence check: an invalid command answers 03h in AL and the NCB. */
    prepare(0, 0, 0x7f, 0, 0, 0);
    CHECK(call(0, 0, 0) == NB_ILLCMD && ncb(0, 0)[1] == NB_ILLCMD && ncb(0, 0)[0x31] == NB_ILLCMD);
    /* fx-kfix-r7 (review P1-1): the kernel's private commands are not DOS
     * commands. A guest NCB 7Dh (NB_PRELOAD, length 0) used to reach the
     * engine and purge the machine-wide name cache, #PRE entries included;
     * 7Eh (NB_RESOLVE) was the SDK resolver's. Both answer 03h, the engine
     * never sees them, and the preloaded name still resolves. */
    struct nb_client *kernel_client = nb_client_open(&engine);
    CHECK(kernel_client);
    struct nb_preload pre = {.address = 0x0901000au};
    memset(pre.name, ' ', 15); memcpy(pre.name, "PRELOADED", 9); pre.name[15] = 0x20;
    CHECK(engine_call(kernel_client, NB_PRELOAD, 0, &pre, sizeof(pre), true) == NB_GOODRET);
    uint32_t found[4] = {0};
    CHECK(engine_call(kernel_client, NB_RESOLVE, pre.name, found, sizeof(found), false) == NB_ILLCMD);
    CHECK(engine_call(kernel_client, NB_PRELOAD, 0, 0, 0, false) == NB_ILLCMD);   /* engine-side refusal */
    for (unsigned private_command = 0x7d; private_command <= 0x7e; private_command++) {
        unsigned before = wakes[0];
        prepare(0, 0, private_command, 0, "PRELOADED", 0);
        CHECK(call(0, 0, 0) == NB_ILLCMD && ncb(0, 0)[1] == NB_ILLCMD && ncb(0, 0)[0x31] == NB_ILLCMD);
        prepare(0, 0, private_command | NB_ASYNCH, 0, "PRELOADED", 0);
        CHECK(call(0, 0, 0) == NB_ILLCMD && ncb(0, 0)[0x31] == NB_ILLCMD);
        CHECK(wakes[0] == before);                                       /* never submitted */
    }
    memset(found, 0, sizeof(found));
    CHECK(engine_call(kernel_client, NB_RESOLVE, pre.name, found, sizeof(found), true) == NB_GOODRET && found[0] == pre.address);
    nb_client_close(&engine, kernel_client);
    /* IBM RESET: NCB_LSN = sessions. */
    prepare(0, 0, NB_RESET, 0, 0, 0); ncb(0, 0)[2] = 6;
    CHECK(call(0, 0, 0) == NB_GOODRET);
    prepare(0, 1, NB_ADDNAME, "DOSHOST", 0, 0);
    CHECK(call(0, 1, 0) == NB_GOODRET && ncb(0, 1)[3] == 2);
    prepare(1, 1, NB_ADDNAME, "DOSGUEST", 0, 0);
    CHECK(call(1, 1, 0) == NB_GOODRET);
    prepare(1, 2, NB_ADDNAME, "DOSHOST", 0, 0);
    CHECK(call(1, 2, 0) == NB_DUPNAME); /* one machine-wide name table */

    /* No-wait LISTEN with a post routine at 3000:0100. */
    prepare(0, 2, NB_LISTEN | NB_ASYNCH, "DOSHOST", "*", 0);
    ncb(0, 2)[0x2c] = 0x00; ncb(0, 2)[0x2d] = 0x01; ncb(0, 2)[0x2e] = 0x00; ncb(0, 2)[0x2f] = 0x30;
    CHECK(call(0, 2, 0) == NB_GOODRET && ncb(0, 2)[0x31] == NB_PENDING && ncb(0, 2)[1] == NB_PENDING);
    struct dosvm_netbios_post post;
    CHECK(dosvm_netbios_complete(&vm[0], &post) == 0);
    prepare(1, 3, NB_CALL, "DOSGUEST", "DOSHOST", 0);
    CHECK(call(1, 3, 0) == NB_GOODRET);
    uint8_t lsn_guest = ncb(1, 3)[2];
    CHECK(lsn_guest >= 1);
    CHECK(dosvm_netbios_complete(&vm[0], &post) == 1);
    CHECK(post.es == 0x1000 && post.bx == 0x80 && post.cs == 0x3000 && post.ip == 0x0100 && post.al == NB_GOODRET);
    CHECK(ncb(0, 2)[0x31] == NB_GOODRET && ncb(0, 2)[2] >= 1 && !memcmp(ncb(0, 2) + 0x0a, "DOSGUEST", 8));
    uint8_t lsn_host = ncb(0, 2)[2];

    /* Wait RECV with no data: the poll loop until the other VM sends. */
    prepare(0, 3, NB_RECV, 0, 0, 100); ncb(0, 3)[2] = lsn_host;
    bool wait = false;
    CHECK(call(0, 3, &wait) == NB_PENDING && wait);
    uint8_t al = 0xee;
    CHECK(dosvm_netbios_poll(&vm[0], &al) == 0);
    /* fx-kfix-r7 (review P2-4): the waiting VM is woken by the completion
     * (the glue then leaves its HLT-like block) instead of spinning. */
    unsigned woken = wakes[0];
    CHECK(dosvm_netbios_poll(&vm[0], &al) == 0 && wakes[0] == woken);
    prepare(1, 4, NB_SEND | NB_ASYNCH, 0, 0, 5); ncb(1, 4)[2] = lsn_guest; memcpy(data(1, 4), "frag!", 5);
    CHECK(call(1, 4, 0) == NB_GOODRET);
    CHECK(wakes[0] > woken);
    CHECK(dosvm_netbios_poll(&vm[0], &al) == 1 && al == NB_GOODRET);
    CHECK(ncb(0, 3)[8] == 5 && !memcmp(data(0, 3), "frag!", 5) && ncb(0, 3)[0x31] == NB_GOODRET);
    CHECK(dosvm_netbios_complete(&vm[1], &post) == 0 && ncb(1, 4)[0x31] == NB_GOODRET); /* no post: polled */

    /* CHAINSEND: second buffer length/pointer in NCB_CALLNAME. */
    prepare(1, 5, NB_CHAINSEND, 0, 0, 3); ncb(1, 5)[2] = lsn_guest; memcpy(data(1, 5), "abc", 3);
    ncb(1, 5)[0x0a] = 2; ncb(1, 5)[0x0b] = 0; ncb(1, 5)[0x0c] = 0x00; ncb(1, 5)[0x0d] = 0x70; ncb(1, 5)[0x0e] = 0x00; ncb(1, 5)[0x0f] = 0x20;
    memcpy(memory[1] + 0x27000, "de", 2);
    CHECK(call(1, 5, 0) == NB_GOODRET);
    prepare(0, 4, NB_RECV, 0, 0, 100); ncb(0, 4)[2] = lsn_host;
    CHECK(call(0, 4, 0) == NB_GOODRET && ncb(0, 4)[8] == 5 && !memcmp(data(0, 4), "abcde", 5));

    /* Cancel a no-wait RECV from DOS: NCB_BUFFER points at its NCB. */
    prepare(0, 5, NB_RECV | NB_ASYNCH, 0, 0, 10); ncb(0, 5)[2] = lsn_host;
    CHECK(call(0, 5, 0) == NB_GOODRET);
    prepare(0, 6, NB_CANCEL, 0, 0, 0);
    ncb(0, 6)[4] = 0x40; ncb(0, 6)[5] = 0x01; ncb(0, 6)[6] = 0x00; ncb(0, 6)[7] = 0x10;
    CHECK(call(0, 6, 0) == NB_GOODRET);
    CHECK(dosvm_netbios_complete(&vm[0], &post) == 0 && ncb(0, 5)[0x31] == NB_CMDCAN);

    /* A buffer outside resident memory is refused before submission. */
    prepare(0, 7, NB_SEND, 0, 0, 10); ncb(0, 7)[2] = lsn_host; ncb(0, 7)[6] = 0x00; ncb(0, 7)[7] = 0xb8;
    CHECK(call(0, 7, 0) == NB_BADDR && ncb(0, 7)[1] == NB_BADDR);
    CHECK(dosvm_netbios_call(&vm[0], 0xb800, 0, &wait) == NB_BADDR);

    /* Broadcast datagrams between the VMs. */
    prepare(0, 8, NB_DGRECVBC | NB_ASYNCH, 0, 0, 64); ncb(0, 8)[3] = 2;
    CHECK(call(0, 8, 0) == NB_GOODRET);
    prepare(1, 6, NB_DGSENDBC, 0, 0, 4); ncb(1, 6)[3] = 2; memcpy(data(1, 6), "lan!", 4);
    CHECK(call(1, 6, 0) == NB_GOODRET);
    CHECK(dosvm_netbios_complete(&vm[0], &post) == 0);
    CHECK(ncb(0, 8)[0x31] == NB_GOODRET && ncb(0, 8)[8] == 4 && !memcmp(data(0, 8), "lan!", 4) && !memcmp(ncb(0, 8) + 0x0a, "DOSGUEST", 8));

    /* Local adapter status: permanent node address and names. */
    prepare(0, 9, NB_ASTAT, 0, "*", 200);
    CHECK(call(0, 9, 0) == NB_GOODRET && !memcmp(data(0, 9), "\2\0\0\0\x5c\1", 6) && data(0, 9)[58] == 2);

    /* VM teardown cancels outstanding commands and frees the names. */
    prepare(1, 7, NB_RECV | NB_ASYNCH, 0, 0, 10); ncb(1, 7)[2] = lsn_guest;
    CHECK(call(1, 7, 0) == NB_GOODRET);
    dosvm_netbios_destroy(&vm[1]);
    prepare(0, 10, NB_ADDNAME, "DOSGUEST", 0, 0);
    CHECK(call(0, 10, 0) == NB_GOODRET);
    prepare(0, 11, NB_RECV, 0, 0, 10); ncb(0, 11)[2] = lsn_host;
    CHECK(call(0, 11, 0) == NB_SABORT);
    dosvm_netbios_destroy(&vm[0]);
    if (failures) { fprintf(stderr, "dosvm_netbios_test: %d failure(s)\n", failures); return 1; }
    puts("PASS DOS INT 5Ch: presence, private commands refused, completion wake, RESET, names, wait/no-wait, post routine, poll loop, CHAINSEND, cancel, datagrams, ASTAT, teardown");
    return 0;
}
