/* Production f5-04 queue/wait code; deterministic scheduling and RAM adapter.
 * SPDX-License-Identifier: GPL-2.0-only */
#define W32_KERNEL_BRIDGE
#define w32_pe_validate w32_kernel_pe_validate
#include "../kernel_core_test.c"
#undef main
#include <stdarg.h>
/* The shared kernel harness leaves bridge logging to each adapter. Preserve
 * f5-16 exit diagnostics when the USER fixture tears down its processes. */
void klog(const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  vprintf(fmt, args);
  va_end(args);
  putchar('\n');
  if (on_klog) on_klog(fmt);
}
static struct process *ui_processes[2];
/* [0] and [1],[3],[4]: threads of the first process (the Win16 host's tasks: fx-inst-win16 runs up to four
 * concurrent tasks); [2]: the second process. */
#define UI_THREADS 5
static struct proc_thread *ui_threads[UI_THREADS];
static uint32_t buffers[UI_THREADS];
static unsigned current_thread;
#ifdef HLMENU9_REPLAY
void hm9_kernel_background_lifetime(void) {
  struct task *saved=g_current;
  for (unsigned late=0;late<2;late++) {
    struct process *p;
    struct proc_thread *app=object_process(proc_supervisor(),&p),*worker,*peer;
    CHECK(!proc_thread_prepare(p,0x401000,0,0,0,0,0,true,&worker));
    CHECK(!proc_thread_prepare(p,0x401000,0,0,0,0,0,true,&peer));
    struct ciuki_w32_system_args a={.header={1,sizeof(a),W32_SYSTEM,0},.action=W32_S_THREAD_BACKGROUND};
    CHECK(!w32_record_validate(&a,sizeof(a),true));
    a.handle=1;CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);a.handle=0;
    a.value=1;CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);a.value=0;
    g_current=worker->task;g_current->state=T_RUNNING;
    if (!late) {CHECK(!w32_system_call(worker,&a) && !a.error);CHECK(worker->background);}
    app->exiting=true;task_kill(app->task,0);
    CHECK(p->state==PROC_LIVE && p->live_threads==2);
    peer->exiting=true;task_kill(peer->task,0);
    if (late) {
      CHECK(p->state==PROC_LIVE && p->live_threads==1);
      CHECK(!w32_system_call(worker,&a) && !a.error);
    }
    CHECK(p->state==PROC_STOPPING);
    /* proc_stop cannot kill its current syscall stack. The real syscall
     * return boundary retires it; model that return before collecting. */
    g_current=&controller;worker->exiting=true;task_kill(worker->task,0);
    CHECK(!p->live_threads);
    uint32_t pid=p->pid;
    g_current=&controller;proc_collect();CHECK(!proc_find(pid));
  }
  g_current=saved;
}
void hm9_kernel_observe(void (*observer)(const char *)) { on_klog=observer; }
void hm9_kernel_wait(void) {
  struct proc_thread *t=ui_threads[current_thread];
  w32_paint_wait_detail(t,W32_WORD,0x1234,0,0,777,g_ticks-8,t->task->blocked_ticks);
}
void hm9_kernel_word(void) {
  struct proc_thread *t=ui_threads[current_thread];
  w32_paint_wait_detail(t,W32_WORD,0x1234,0,0,777,g_ticks-70,t->task->blocked_ticks);
}
#endif
static void (*dispatch)(void);
static void interleave(void) {
  if (dispatch)
    dispatch();
}
void ui_kernel_init(void) {
  ram = calloc(HOST_PAGES, PAGE_SIZE);
  CHECK(ram);
  g_current = &controller;
  controller.state = T_RUNNING;
  proc_init();
  ui_threads[0] = object_process(proc_supervisor(), &ui_processes[0]);
  CHECK(!proc_thread_prepare(ui_processes[0], 0x401000, 0, 0, 0, 0, 0, true,
                             &ui_threads[1]));
  ui_threads[2] = object_process(proc_supervisor(), &ui_processes[1]);
  CHECK(!proc_thread_prepare(ui_processes[0], 0x401000, 0, 0, 0, 0, 0, true,
                             &ui_threads[3]));
  CHECK(!proc_thread_prepare(ui_processes[0], 0x401000, 0, 0, 0, 0, 0, true,
                             &ui_threads[4]));
  for (unsigned i = 0; i < UI_THREADS; i++) {
    struct ciuki_w32_vm a = {.bytes = 65536,
                             .flags = W32_MEM_RESERVE | W32_MEM_COMMIT,
                             .protect = W32_PAGE_READWRITE};
    CHECK(!w32_vm_alloc(ui_threads[i]->process->memory, &a));
    buffers[i] = a.address;
  }
  /* fx-q3msg: the personality mapped the production queue status page in
   * both processes, so every USER test below runs with its skipped calls. */
  CHECK(ui_processes[0]->w32->status_frame && ui_processes[1]->w32->status_frame);
  on_schedule = interleave;
  g_current = ui_threads[0]->task;
  g_current->state = T_RUNNING;
}
/* fx-q3msg: what USER reads at CIUKI_W32_QUEUE_STATUS in the current process. */
const volatile struct ciuki_w32_queue_status *ui_kernel_queue_status(void) {
  struct process *p = ui_threads[current_thread]->process;
  return p->w32 && p->w32->status_frame ? P2V(p->w32->status_frame) : 0;
}
/* fx-q3msg: W32_MESSAGE and W32_SERVICE records this fixture served. */
static unsigned queue_calls[16];
unsigned ui_kernel_message_calls(unsigned action) { return action < 16 ? queue_calls[action] : 0; }
void ui_kernel_switch(unsigned i) {
  CHECK(i < UI_THREADS);
  current_thread = i;
  g_current = ui_threads[i]->task;
  g_current->state = T_RUNNING;
}
unsigned ui_kernel_current(void) { return current_thread; }
uint32_t ui_kernel_child_handle(uint32_t gui) {
  struct w32_process *s = ui_processes[1]->w32;
  s->gui = gui;
  s->input_idle = false;
  w32_status_process(ui_processes[1]);   /* fx-q3msg: a reset latch is published */
  uint32_t h;
  CHECK(!w32_handle_install(ui_processes[0], s->identity, 0, false, &h));
  return h;
}
/* fx-inst-acceptance: end (0) or restore (1) the child process, to test a
 * WaitForInputIdle that is in progress when the child exits. */
void ui_kernel_child_alive(uint32_t alive) {
  ui_processes[1]->state = alive ? PROC_LIVE : PROC_ZOMBIE;
}
void ui_kernel_close_handle(uint32_t h) { CHECK(!w32_handle_close(ui_processes[0], h)); }
uint32_t ui_kernel_child_feedback(uint32_t arm) {
  if (arm) ui_processes[1]->w32->launch_feedback_until=g_ticks+5000;
  w32_status_process(ui_processes[1]);   /* fx-q3msg */
  return ui_processes[1]->w32->launch_feedback_until!=0;
}
void ui_kernel_child_wait(uint32_t pending, uint32_t timeout) {
  unsigned previous = current_thread;
  ui_kernel_switch(2);
  struct proc_thread *t = ui_threads[2];
  struct ciuki_w32_message_args m = {.action = W32_MSG_MARK,
    .bits = pending ? W32_QS_POSTMESSAGE : 0, .message.wparam = W32_QS_ALL};
  CHECK(!w32_message_call(t, &m) && !m.error);
  struct ciuki_w32_wait_args a = {.wake_mask = W32_QS_ALL, .timeout = timeout};
  CHECK(!w32_wait_call(t, &a) && !a.error);
  ui_kernel_switch(previous);
}
uint32_t ui_kernel_tid(void) { return ui_threads[current_thread]->tid; }
uint32_t ui_kernel_pid(void) {
  return ui_threads[current_thread]->process->pid;
}
uint32_t ui_kernel_ticks(void) { return (uint32_t)g_ticks; }
void ui_kernel_schedule(void (*fn)(void)) { dispatch = fn; }
/* q3exec3: the next cross-thread send of MESSAGE is refused as the kernel
 * refuses it when the sender's queue charge cannot be allocated
 * (src/kernel/proc/win32/message.c, W32_MSG_START: error 8). */
static uint32_t refused_send;
void ui_kernel_refuse_send(uint32_t message) { refused_send = message; }
void ui_kernel_pause(uint32_t n) {
  g_ticks += n;
  if (dispatch)
    dispatch();
}
int32_t ui_kernel_call(void *record, uint32_t bytes) {
  struct ciuki_w32_header *header = record;
  CHECK(bytes == header->size);
  CHECK(!w32_record_validate(record, bytes, true));
  struct proc_thread *thread = ui_threads[current_thread];
  if (header->operation == W32_MESSAGE) {
    struct ciuki_w32_message_args *r = record, a = *r;
    if (a.action < 15) queue_calls[a.action]++;
    if (refused_send && a.action == W32_MSG_START &&
        a.message.message == refused_send) {
      refused_send = 0;
      r->error = 8;
      return 0;
    }
    uint32_t original = a.buffer, capacity = a.bytes;
    if (capacity) {
      CHECK(capacity <= 65536);
      CHECK(!ua_write(thread->process->memory, buffers[current_thread],
                      (void *)(uintptr_t)original, capacity));
      a.buffer = buffers[current_thread];
    }
    CHECK(!w32_message_call(thread, &a));
    if (capacity && !a.error &&
        (a.action == W32_MSG_GET || a.action == W32_MSG_SEND ||
         a.action == W32_MSG_POLL_REPLY || a.action == W32_MSG_SELECT)) {
      CHECK(!ua_read(thread->process->memory, (void *)(uintptr_t)original,
                     buffers[current_thread], capacity));
    }
    if (a.token && a.message.lparam == a.buffer)
      a.message.lparam = original;
    a.buffer = original;
    *r = a;
    return 0;
  }
  if (header->operation == W32_WAIT) {
    struct ciuki_w32_wait_args *r = record, a = *r;
    uint32_t original = a.handles;
    if (a.count) {
      CHECK(!ua_write(thread->process->memory, buffers[current_thread],
                      (void *)(uintptr_t)original, a.count * 4));
      a.handles = buffers[current_thread];
    }
    CHECK(!w32_wait_call(thread, &a));
    a.handles = original;
    *r = a;
    return 0;
  }
  if (header->operation == W32_SYSTEM) {
    CHECK(bytes == sizeof(struct ciuki_w32_system_args));
    return (int32_t)w32_system_call(thread, record);
  }
  if (header->operation == W32_DIAGNOSTIC) {
#ifdef HLPAINT3_USER
    /* Translate the host address into model RAM just like W32_MESSAGE.
     * The kernel must do its own bounded resident reads and validation. */
    struct ciuki_w32_diagnostic *a=record;
    if (a->kind==CIUKI_W32_DIAG_PAINT) {
      uint32_t address;
      uint8_t *arg=a->payload+sizeof(struct ciuki_w32_paint);
      memcpy(&address,arg,sizeof(address));
      if (address) {
        CHECK(!ua_write(thread->process->memory,buffers[current_thread],(void *)(uintptr_t)address,
                        sizeof(struct ciuki_w32_paint_batch)));
        memcpy(arg,&buffers[current_thread],sizeof(address));
        w32_diagnostic_record(thread,record);
        memcpy(arg,&address,sizeof(address));
        return 0;
      }
    }
#endif
    w32_diagnostic_record(thread, record);
    return 0;
  }
  if(header->operation==W32_REPORT){
    CHECK(bytes==sizeof(struct ciuki_w32_report_args));
    return (int32_t)w32_report_call(thread,record);
  }
  if (header->operation == W32_SERVICE) {
    struct ciuki_w32_service_args *r = record;
    if (r->action==W32_SVC_SESSION) { queue_calls[15]++; return (int32_t)w32_service_call(thread,r); }
    r->endpoint = 7;
    r->result = 1;
    return 0;
  }
  CHECK(false);
  return -1;
}
static uint64_t idle_event_tick;
static unsigned idle_wait_calls;
static uint64_t idle_first_deadline;
static void idle_wait(uint64_t deadline) {
  if (!idle_wait_calls++) idle_first_deadline=deadline;
  uint64_t wake=deadline<idle_event_tick ? deadline : idle_event_tick;
  CHECK(wake>g_ticks && wake!=UINT64_MAX);
  if(wake==idle_event_tick)idle_event_tick=UINT64_MAX;
  g_ticks=wake-1; /* schedule's one tick is the next event or timer deadline */
}
void ui_kernel_idle_begin(uint32_t event_ms) {
  idle_event_tick=event_ms==UINT32_MAX ? UINT64_MAX : g_ticks+event_ms;
  idle_wait_calls=0;idle_first_deadline=0;on_kwait=idle_wait;
}
unsigned ui_kernel_idle_end(uint64_t *deadline) {
  on_kwait=0;*deadline=idle_first_deadline;return idle_wait_calls;
}
void ui_kernel_session_notify(uint32_t pid,uint32_t tid) {
  for (unsigned i=0;i<UI_THREADS;i++)
    if (ui_threads[i]->tid==tid && ui_threads[i]->process->pid==pid) {
      ui_threads[i]->w32->session_pending=true;
      w32_status_thread(ui_threads[i]);   /* fx-q3msg: as the kernel's latch sites */
      w32_changed_wake();
    }
}
void ui_kernel_fonts_changed(void) { w32_fonts_changed(); }
void ui_kernel_finish(void) {
  dispatch = 0;
  on_schedule = 0;
  g_current = &controller;
  proc_discard(ui_processes[1]);
  proc_discard(ui_processes[0]);
  CHECK(!sends && !w32_accounts.messages && !w32_accounts.objects &&
        !w32_accounts.handles);
  free(ram);
  puts("PASS USER production kernel queues and teardown");
}

/* This fixture creates no Win16 DOS session. */

/* Win16 admission observes the same production queue used by GetMessage. */
int ui_kernel_queue_count(uint32_t tid,uint32_t *count) {
    struct ciuki_w32_message_args a={.action=W32_MSG_STATUS,.tid=tid};
    if(w32_message_call(ui_threads[current_thread],&a) || a.error)return 0;
    *count=a.token;return 1;
}
