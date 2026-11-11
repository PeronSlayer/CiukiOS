/* netapi32 Netbios() over the NetBIOS engine with the kernel control's copy
 * semantics: synchronous/ASYNCH commands, ncb_event and ncb_post on worker
 * threads, NCBCHAINSEND, NCBCANCEL by NCB address. Buffers and NCBs live
 * below 4 GiB (MAP_32BIT) because the control carries 32-bit addresses.
 * SPDX-License-Identifier: MIT */
#include "../../../src/kernel/net/netbios.h"
#include <w32/nb30.h>
#include <ciuki/abi.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

void *w32_copy(void *to, const void *from, uint32_t n) { return memmove(to, from, n); }
struct event { pthread_mutex_t m; pthread_cond_t c; int set; };
BOOL W32API SetEvent(HANDLE h) { struct event *e = h; pthread_mutex_lock(&e->m); e->set = 1; pthread_cond_broadcast(&e->c); pthread_mutex_unlock(&e->m); return 1; }
BOOL W32API ResetEvent(HANDLE h) { struct event *e = h; pthread_mutex_lock(&e->m); e->set = 0; pthread_mutex_unlock(&e->m); return 1; }
static int wait_event(struct event *e)
{
    struct timespec t; clock_gettime(CLOCK_REALTIME, &t); t.tv_sec += 5;
    pthread_mutex_lock(&e->m); int r = 0;
    while (!e->set && !r) r = pthread_cond_timedwait(&e->c, &e->m, &t);
    int set = e->set; pthread_mutex_unlock(&e->m); return set;
}
struct thread_start { DWORD (W32API *fn)(void *); void *arg; };
static void *thread_main(void *p) { struct thread_start s = *(struct thread_start *)p; free(p); s.fn(s.arg); return 0; }
static int threads_created;
HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *sa, DWORD stack, DWORD (W32API *fn)(void *), void *arg, DWORD flags, DWORD *id)
{
    (void)sa; (void)stack; (void)flags; (void)id;
    struct thread_start *s = malloc(sizeof(*s)); s->fn = fn; s->arg = arg;
    pthread_t t; if (pthread_create(&t, 0, thread_main, s)) { free(s); return 0; }
    pthread_detach(t); threads_created++; return (HANDLE)(uintptr_t)1;
}
BOOL W32API CloseHandle(HANDLE h) { (void)h; return 1; }

/* ---- the kernel control, as netbios_runtime.c netbios_user ------------------ */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static struct nb_engine engine;
static struct nb_client *environment;
static uint64_t now_cb(void *c) { (void)c; return 1; }
static void udp_none(void *c, uint32_t a, uint16_t b, uint16_t d, const void *p, unsigned n) { (void)c; (void)a; (void)b; (void)d; (void)p; (void)n; }
static int connect_none(void *c, uint32_t a, uint16_t b, uint32_t *d) { (void)c; (void)a; (void)b; (void)d; return -1; }
static int send_none(void *c, uint32_t a, const void *p, unsigned n) { (void)c; (void)a; (void)p; (void)n; return -1; }
static void close_none(void *c, uint32_t a, bool b) { (void)c; (void)a; (void)b; }
static void resume_none(void *c, uint32_t a) { (void)c; (void)a; }
static void *engine_alloc(void *c, size_t n) { (void)c; return calloc(1, n); }
static void engine_release(void *c, void *p, size_t n) { (void)c; (void)n; free(p); }
struct work { struct nb_request r; int done; };
static void completed(struct nb_request *r) { ((struct work *)r->context)->done = 1; pthread_cond_broadcast(&changed); }
static int controls;
int netapi32_control(struct ciuki_netbios_ncb *q)
{
    CHECK(q->version == CIUKI_NETBIOS_VERSION && q->size == sizeof(*q) && !q->reserved);
    unsigned c = q->command;
    bool in = c == NB_SEND || c == NB_SENDNA || c == NB_CHAINSEND || c == NB_CHAINSENDNA || c == NB_DGSEND || c == NB_DGSENDBC;
    bool out = c == NB_RECV || c == NB_RECVANY || c == NB_DGRECV || c == NB_DGRECVBC || c == NB_ASTAT || c == NB_SSTAT || c == NB_FINDNAME || c == NB_ENUM;
    uint32_t capacity = q->length + q->length2;
    struct work *w = calloc(1, sizeof(*w)); uint8_t *buffer = calloc(1, capacity ? capacity : 1);
    if (in) { memcpy(buffer, (void *)(uintptr_t)q->buffer, q->length); if (q->length2) memcpy(buffer + q->length, (void *)(uintptr_t)q->buffer2, q->length2); }
    w->r = (struct nb_request){.command = q->command, .lana = q->lana, .lsn = q->lsn, .num = q->num, .rto = q->rto, .sto = q->sto,
                               .buffer = buffer, .length = capacity, .tag = q->tag, .cancel = q->cancel, .complete = completed, .context = w};
    memcpy(w->r.callname, q->callname, 16); memcpy(w->r.name, q->name, 16);
    pthread_mutex_lock(&lock); controls++;
    if (!environment) environment = nb_client_open(&engine);
    w->r.client = environment;
    nb_submit(&engine, &w->r);
    while (!w->done) pthread_cond_wait(&changed, &lock);
    pthread_mutex_unlock(&lock);
    q->retcode = w->r.retcode; q->lsn = w->r.out_lsn; q->num = w->r.out_num; memcpy(q->callname, w->r.out_callname, 16);
    if (out) { uint32_t n = w->r.out_length < q->length ? w->r.out_length : q->length; memcpy((void *)(uintptr_t)q->buffer, buffer, n); q->length = n; }
    free(buffer); free(w); return 0;
}

static uint8_t *low;
static NCB *ncb(unsigned k) { return (NCB *)(low + 0x100 * k); }
static uint8_t *buffer(unsigned k) { return low + 0x10000 + 0x10000 * k; }
static void prepare(unsigned k, unsigned command, const char *name, const char *callname, unsigned length)
{
    NCB *n = ncb(k); memset(n, 0, sizeof(*n));
    n->ncb_command = (unsigned char)command; n->ncb_buffer = buffer(k); n->ncb_length = (unsigned short)length;
    if (name) { memset(n->ncb_name, ' ', 16); memcpy(n->ncb_name, name, strlen(name)); }
    if (callname) { memset(n->ncb_callname, ' ', 16); memcpy(n->ncb_callname, callname, strlen(callname)); }
}
static volatile int posted;
static NCB *posted_ncb;
static void W32API post(NCB *n) { posted_ncb = n; __atomic_store_n(&posted, 1, __ATOMIC_RELEASE); }
static int wait_posted(void)
{ for (int i = 0; i < 5000 && !__atomic_load_n(&posted, __ATOMIC_ACQUIRE); i++) { struct timespec t = {0, 1000000}; nanosleep(&t, 0); } return posted; }

int main(void)
{
    low = mmap(0, 0x200000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (low == MAP_FAILED || (uintptr_t)low + 0x200000 > 0xffffffffu) { puts("SKIP netapi32: no 32-bit mapping"); return 1; }
    const struct nb_ops ops = {0, now_cb, udp_none, connect_none, send_none, close_none, resume_none, 0, engine_alloc, engine_release};
    nb_init(&engine, &ops);
    struct nb_config config = {.up = false, .mac = {2, 0, 0, 0, 0x32, 1}};
    nb_configure(&engine, &config);
    struct event e1 = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 1}, e2 = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 1};

    CHECK(Netbios(0) == NRC_INVADDRESS);
    prepare(0, 0x37, 0, 0, 256);
    CHECK(Netbios(ncb(0)) == NRC_GOODRET && ncb(0)->ncb_cmd_cplt == 0 && buffer(0)[0] == 1 && ncb(0)->ncb_length == 256);
    prepare(1, 0x32, 0, 0, 0); ncb(1)->ncb_event = &e1;
    CHECK(Netbios(ncb(1)) == NRC_ILLCMD && ncb(1)->ncb_retcode == NRC_ILLCMD);       /* event without ASYNCH */
    prepare(1, 0x32 | ASYNCH, 0, 0, 0); ncb(1)->ncb_event = &e1; ncb(1)->ncb_post = post;
    CHECK(Netbios(ncb(1)) == NRC_ILLCMD);                                              /* event and post */
    int before = controls;
    CHECK(controls == before);
    /* fx-kfix-r7 (review P1-1): 7Dh/7Eh are kernel services, not nb30.h
     * commands: NRC_ILLCMD without reaching the kernel. */
    prepare(1, 0x7d, 0, 0, 0); CHECK(Netbios(ncb(1)) == NRC_ILLCMD && ncb(1)->ncb_retcode == NRC_ILLCMD);
    prepare(1, 0x7e | ASYNCH, 0, "ANY", 16); CHECK(Netbios(ncb(1)) == NRC_ILLCMD && ncb(1)->ncb_cmd_cplt == NRC_ILLCMD);
    CHECK(controls == before);
    prepare(1, 0x32, 0, 0, 0);
    CHECK(Netbios(ncb(1)) == NRC_GOODRET);
    prepare(2, 0x30, "SERVER", 0, 0); CHECK(Netbios(ncb(2)) == NRC_GOODRET && ncb(2)->ncb_num == 2);
    prepare(3, 0x30, "CLIENT", 0, 0); CHECK(Netbios(ncb(3)) == NRC_GOODRET && ncb(3)->ncb_num == 3);

    /* ASYNCH LISTEN with an event: pending, event reset, set on completion. */
    prepare(4, 0x11 | ASYNCH, "SERVER", "*", 0); ncb(4)->ncb_event = &e1;
    CHECK(Netbios(ncb(4)) == NRC_GOODRET);
    CHECK(ncb(4)->ncb_cmd_cplt == NRC_PENDING || ncb(4)->ncb_cmd_cplt == NRC_GOODRET);
    prepare(5, 0x10, "CLIENT", "SERVER", 0);
    for (int i = 0; i < 1000 && Netbios(ncb(5)) != NRC_GOODRET; i++) { struct timespec t = {0, 1000000}; nanosleep(&t, 0); prepare(5, 0x10, "CLIENT", "SERVER", 0); }
    CHECK(ncb(5)->ncb_retcode == NRC_GOODRET && ncb(5)->ncb_lsn >= 1);
    CHECK(wait_event(&e1) && ncb(4)->ncb_cmd_cplt == NRC_GOODRET && !memcmp(ncb(4)->ncb_callname, "CLIENT", 6));
    unsigned char server = ncb(4)->ncb_lsn, client = ncb(5)->ncb_lsn;

    /* ASYNCH RECV with a post routine. */
    prepare(6, 0x15 | ASYNCH, 0, 0, 64); ncb(6)->ncb_lsn = server; ncb(6)->ncb_post = post;
    CHECK(Netbios(ncb(6)) == NRC_GOODRET);
    prepare(7, 0x14, 0, 0, 5); ncb(7)->ncb_lsn = client; memcpy(buffer(7), "hello", 5);
    for (int i = 0; i < 1000 && !__atomic_load_n(&controls, __ATOMIC_ACQUIRE); i++) { }
    { struct timespec t = {0, 20000000}; nanosleep(&t, 0); } /* the worker reaches the kernel first */
    CHECK(Netbios(ncb(7)) == NRC_GOODRET);
    CHECK(wait_posted() && posted_ncb == ncb(6) && ncb(6)->ncb_retcode == NRC_GOODRET && ncb(6)->ncb_length == 5 && !memcmp(buffer(6), "hello", 5));

    /* NCBCHAINSEND: second buffer length and 32-bit pointer in ncb_callname. */
    prepare(8, 0x17, 0, 0, 3); ncb(8)->ncb_lsn = client; memcpy(buffer(8), "abc", 3);
    uint32_t second = (uint32_t)(uintptr_t)buffer(9); memcpy(buffer(9), "def", 3);
    ncb(8)->ncb_callname[0] = 3; ncb(8)->ncb_callname[1] = 0; memcpy(ncb(8)->ncb_callname + 2, &second, 4);
    CHECK(Netbios(ncb(8)) == NRC_GOODRET);
    prepare(10, 0x15, 0, 0, 64); ncb(10)->ncb_lsn = server;
    CHECK(Netbios(ncb(10)) == NRC_GOODRET && ncb(10)->ncb_length == 6 && !memcmp(buffer(10), "abcdef", 6));

    /* NCBCANCEL names the pending NCB through ncb_buffer. */
    prepare(11, 0x15 | ASYNCH, 0, 0, 64); ncb(11)->ncb_lsn = server; ncb(11)->ncb_event = &e2;
    CHECK(Netbios(ncb(11)) == NRC_GOODRET);
    int cancelled = 0;
    for (int i = 0; i < 1000 && !cancelled; i++) {
        prepare(12, 0x35, 0, 0, 0); ncb(12)->ncb_buffer = (unsigned char *)ncb(11);
        cancelled = Netbios(ncb(12)) == NRC_GOODRET;
        if (!cancelled) { struct timespec t = {0, 1000000}; nanosleep(&t, 0); }
    }
    CHECK(cancelled && wait_event(&e2) && ncb(11)->ncb_retcode == 0x0b);

    prepare(13, 0x12, 0, 0, 0); ncb(13)->ncb_lsn = client; CHECK(Netbios(ncb(13)) == NRC_GOODRET);
    prepare(14, 0x15, 0, 0, 64); ncb(14)->ncb_lsn = server; CHECK(Netbios(ncb(14)) == 0x0a); /* NRC_SCLOSED */
    prepare(15, 0x14, 0, 0, 1); ncb(15)->ncb_lsn = 99; ncb(15)->ncb_lana_num = 3; CHECK(Netbios(ncb(15)) == NRC_BRIDGE);
    CHECK(threads_created == 3);
    pthread_mutex_lock(&lock); nb_client_close(&engine, environment); pthread_mutex_unlock(&lock);
    if (failures) { fprintf(stderr, "netapi32_test: %d failure(s)\n", failures); return 1; }
    puts("PASS netapi32 Netbios: sync/ASYNCH, ncb_event, ncb_post, ILLCMD rules, ENUM, CHAINSEND, CANCEL, LANA check");
    return 0;
}
