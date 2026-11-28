/* fx-pointprint continuation 20: the desktop binding of the winspool relay (apps/desktop/printconn.c): the worker thread that takes
 * and reports, the frame-thread launch of Printers through the launcher seam, deferred launches, exits and a session that ends.
 * The service is a model of the TAKE/DONE contract (the production service is exercised against the same executor in
 * tests/host/win32/registry_test.c). SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/printconn.h"
#include "../../../apps/desktop/printconn_exec.h"
#include "../../../apps/desktop/desktop.h"
#include "../../../apps/libprint/printconn_status.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static void snooze_ms(unsigned ms){struct timespec t={.tv_sec=ms/1000,.tv_nsec=(long)(ms%1000)*1000000L};nanosleep(&t,NULL);}

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct { char path[W32R_PC_PATH]; unsigned kind; uint32_t token; int taken; } queue[8];
static unsigned queue_count, takes, dones, wakes;
static uint32_t done_token[8], done_result[8], done_count, link_errors;
static int event_flag;
static struct { char args[4][W32R_PC_PATH + 16]; unsigned count; unsigned origin; } launches[8];
static unsigned launch_count;
static int launch_value, launch_defer;
static uint32_t gone_token, polls;          /* continuation 21: the model service reports this token's caller as gone */
static unsigned close_requests, terminate_calls; static int close_index = -1;

uint32_t desk_w32_exchange(const void *input, uint32_t n, void *output, uint32_t cap, uint32_t *used)
{
    assert(n == sizeof(struct w32r_request) + 2);
    struct w32r_request q; memcpy(&q, input, sizeof(q));
    assert(q.version == W32R_VERSION && q.op == W32R_PRINT_CONNECT && q.path_bytes == 1 && q.name_bytes == 1 && !q.data_bytes);
    struct w32r_reply r; memset(&r, 0, sizeof(r)); r.version = W32R_VERSION;
    uint8_t *out = output; size_t at = sizeof(r);
    pthread_mutex_lock(&lock);
    if (link_errors) { link_errors--; pthread_mutex_unlock(&lock); return 1062; }
    if (q.index == W32R_PC_TAKE) {
        takes++;
        unsigned i = 0; while (i < queue_count && queue[i].taken) i++;
        if (i == queue_count) r.error = 259;
        else {
            queue[i].taken = 1; r.key = queue[i].token; r.type = queue[i].kind; r.disposition = 10;
            size_t pl = strlen(queue[i].path) + 1;
            assert(cap >= sizeof(r) + pl + 1);
            memcpy(out + at, queue[i].path, pl); at += pl; out[at++] = 0; r.data_bytes = (uint32_t)(pl + 1);
        }
    } else if (q.index == W32R_PC_DONE) {
        assert(q.key && done_count < 8);
        done_token[done_count] = q.key; done_result[done_count++] = q.type; dones++;
    } else if (q.index == W32R_PC_POLL) {
        assert(q.key); polls++;
        r.disposition = q.key == gone_token ? W32R_PC_FINISHED : W32R_PC_LAUNCHED;
    } else assert(0);
    pthread_mutex_unlock(&lock);
    memcpy(out, &r, sizeof(r)); *used = (uint32_t)at;
    return 0;
}
int desk_w32_printconn_event(void) { int e = event_flag; event_flag = 0; return e; }
void desk_launch_origin(struct desktop *d, unsigned origin, const char *label)
{ (void)label; memset(&d->launch_request, 0, sizeof(d->launch_request)); d->launch_request.origin = origin; }
int desk_task_launch_args(struct desktop *d, const char *name, const char *const *args, unsigned count)
{
    assert(!strcmp(name, "printers") && (count == 2 || count == 3) && launch_count < 8);
    launches[launch_count].count = count; launches[launch_count].origin = d->launch_request.origin;
    for (unsigned i = 0; i < count; i++) snprintf(launches[launch_count].args[i], sizeof(launches[0].args[0]), "%s", args[i]);
    launch_count++;
    d->launch_deferred = launch_defer;
    return launch_value;
}
void desk_request_close(struct desktop *dd, int index) { (void)dd; close_requests++; close_index = index; }
static int fake_terminate(uint32_t pid, int sig) { (void)pid; assert(sig == SIGTERM); terminate_calls++; return 0; }
static void wake(void *ctx) { (void)ctx; __atomic_fetch_add(&wakes, 1, __ATOMIC_RELAXED); }
static void enqueue(unsigned kind, const char *path, uint32_t token)
{
    pthread_mutex_lock(&lock);
    assert(queue_count < 8);
    snprintf(queue[queue_count].path, sizeof(queue[0].path), "%s", path);
    queue[queue_count].kind = kind; queue[queue_count].token = token; queue[queue_count].taken = 0; queue_count++;
    pthread_mutex_unlock(&lock);
}
static int until(unsigned *what, unsigned value)
{
    for (unsigned i = 0; i < 5000; i++) {
        if (__atomic_load_n(what, __ATOMIC_ACQUIRE) >= value) return 1;
        snooze_ms(1);
    }
    return 0;
}
static struct desktop d;
int main(void)
{
    d.wake = wake;
    /* a request that waited before the desktop started is taken at the start without an event */
    enqueue(1, "\\\\srv\\prn", 101);
    desk_printconn_tick(&d);                      /* starts the worker */
    assert(until(&takes, 1) && until(&wakes, 1));
    launch_value = 4321; launch_defer = 0;
    desk_printconn_tick(&d);                      /* frame thread: starts Printers */
    assert(launch_count == 1 && launches[0].origin == DESK_LAUNCH_PRINTCONN && !strcmp(launches[0].args[0], "--relay") &&
           !strcmp(launches[0].args[1], "--network=\\\\srv\\prn"));
    desk_printconn_exited(&d, 111, 0);            /* another program's exit is not ours */
    snooze_ms(20); assert(dones == 0);
    desk_printconn_exited(&d, 4321, (int)((unsigned)pcs_encode(0) << 8));
    assert(until(&dones, 1) && done_token[0] == 101 && done_result[0] == 0);
    /* a result with an error, a deferred start and the completion that carries the pid */
    enqueue(1, "\\\\srv\\two", 102);
    event_flag = 1; desk_printconn_tick(&d);
    assert(until(&takes, 3));
    launch_value = 0; launch_defer = 1;
    unsigned before = launch_count;
    for (unsigned i = 0; i < 2000 && launch_count == before; i++) { desk_printconn_tick(&d); snooze_ms(1); }
    assert(launch_count == before + 1 && !strcmp(launches[1].args[1], "--network=\\\\srv\\two"));
    desk_printconn_tick(&d); assert(launch_count == before + 1);   /* still starting: not launched twice */
    desk_printconn_completed(&d, 4322);
    desk_printconn_exited(&d, 4322, (int)((unsigned)pcs_encode(1801) << 8));
    assert(until(&dones, 2) && done_token[1] == 102 && done_result[1] == 1801);
    /* a launcher that answers nothing (neither a pid nor a deferral) fails the call: ERROR_GEN_FAILURE */
    enqueue(1, "\\\\srv\\three", 103);
    event_flag = 1; desk_printconn_tick(&d);
    launch_value = 0; launch_defer = 0; before = launch_count;
    for (unsigned i = 0; i < 2000 && dones < 3; i++) { desk_printconn_tick(&d); snooze_ms(1); }
    assert(until(&dones, 3) && done_token[2] == 103 && done_result[2] == 31);
    /* AddPrinterDriver (continuation 21): Printers starts on the driver directory and name, and its exit is the result */
    enqueue(2, "/Drivers/HP", 104);
    snprintf(queue[queue_count - 1].path, sizeof(queue[0].path), "%s", "/Drivers/HP");
    event_flag = 1; desk_printconn_tick(&d);
    launch_value = 4800; before = launch_count;
    for (unsigned i = 0; i < 2000 && launch_count == before; i++) { desk_printconn_tick(&d); snooze_ms(1); }
    assert(launch_count == before + 1 && launches[launch_count - 1].count == 3 && !strcmp(launches[launch_count - 1].args[0], "--relay") &&
           !strcmp(launches[launch_count - 1].args[1], "--driver-dir=/Drivers/HP") && !strncmp(launches[launch_count - 1].args[2], "--driver-name=", 14));
    desk_printconn_exited(&d, 4800, (int)((unsigned)pcs_encode(5) << 8));
    assert(until(&dones, 4) && done_token[3] == 104 && done_result[3] == 5);
    /* a start that fails with a launcher error, and a session that is ending (nothing new starts) */
    enqueue(1, "\\\\srv\\four", 105);
    event_flag = 1; desk_printconn_tick(&d);
    assert(until(&takes, 8));
    d.power.state = 1; launch_value = 4400; before = launch_count;
    for (unsigned i = 0; i < 50; i++) { desk_printconn_tick(&d); snooze_ms(1); }
    assert(launch_count == before);
    d.power.state = 0; launch_value = -ENOENT;
    for (unsigned i = 0; i < 2000 && dones < 5; i++) { desk_printconn_tick(&d); snooze_ms(1); }
    assert(until(&dones, 5) && done_token[4] == 105 && done_result[4] == 2);
    /* the service cannot be reached: the worker keeps looking and nothing is lost */
    pthread_mutex_lock(&lock); link_errors = 3; pthread_mutex_unlock(&lock);
    enqueue(1, "\\\\srv\\five", 106);
    event_flag = 1; desk_printconn_tick(&d);
    launch_value = 4500; before = launch_count;
    for (unsigned i = 0; i < 6000 && launch_count == before; i++) { event_flag = 1; desk_printconn_tick(&d); snooze_ms(1); }
    assert(launch_count == before + 1 && !strcmp(launches[launch_count - 1].args[1], "--network=\\\\srv\\five"));
    pthread_mutex_lock(&lock); link_errors = 2; pthread_mutex_unlock(&lock);       /* the result cannot be reported at first either */
    desk_printconn_exited(&d, 4500, 0);
    for (unsigned i = 0; i < 6000 && dones < 6; i++) { event_flag = 1; desk_printconn_tick(&d); snooze_ms(1); }
    assert(dones == 6 && done_token[5] == 106 && done_result[5] == 0);
    /* continuation 21: the caller cancelled while Printers is open: the worker learns it from the service (POLL, on the watch event) and the frame thread asks
     * Printers' window to close, again after a while, and ends the process when it stays */
    d.terminate = fake_terminate;
    enqueue(1, "\\\\srv\\six", 107);
    event_flag = 1; desk_printconn_tick(&d);
    launch_value = 4600; before = launch_count;
    for (unsigned i = 0; i < 6000 && launch_count == before; i++) { desk_printconn_tick(&d); snooze_ms(1); }
    assert(launch_count == before + 1);
    d.clients[2].window = 1; d.clients[2].pid = 4600; d.clients[2].internal = 0; d.clients[3].window = 1; d.clients[3].pid = 999;   /* Printers' window and another program's */
    snooze_ms(30); assert(close_requests == 0);                         /* the caller still waits: the worker's looks change nothing */
    pthread_mutex_lock(&lock); gone_token = 107; pthread_mutex_unlock(&lock);
    event_flag = 1;
    for (unsigned i = 0; i < 6000 && !close_requests; i++) { desk_printconn_tick(&d); snooze_ms(1); }
    assert(close_requests == 1 && close_index == 2 && !terminate_calls && polls >= 2);
    for (unsigned i = 0; i < PCX_CLOSE_FRAMES * (PCX_CLOSE_TRIES + 1) + 5 && !terminate_calls; i++) desk_printconn_tick(&d);
    assert(close_requests == PCX_CLOSE_TRIES && terminate_calls == 1);  /* a window that stayed: the process is ended */
    desk_printconn_exited(&d, 4600, 9);                                 /* ended by the signal */
    assert(until(&dones, 7) && done_token[6] == 107 && done_result[6] == 1223);
    /* no window left to close: the process is ended at once */
    enqueue(1, "\\\\srv\\seven", 108);
    d.clients[2].window = 0; close_requests = 0; terminate_calls = 0;
    event_flag = 1; desk_printconn_tick(&d);
    launch_value = 4700; before = launch_count;
    for (unsigned i = 0; i < 6000 && launch_count == before; i++) { desk_printconn_tick(&d); snooze_ms(1); }
    pthread_mutex_lock(&lock); gone_token = 108; pthread_mutex_unlock(&lock);
    event_flag = 1;
    for (unsigned i = 0; i < 6000 && !terminate_calls; i++) { desk_printconn_tick(&d); snooze_ms(1); }
    assert(!close_requests && terminate_calls == 1);
    desk_printconn_exited(&d, 4700, 9);
    assert(until(&dones, 8) && done_token[7] == 108);
    desk_printconn_stop(&d);
    puts("PASS printconn: start take, launch, deferred start, exit, driver refusal, launcher failure, ending session, caller gone closes the window");
    return 0;
}
