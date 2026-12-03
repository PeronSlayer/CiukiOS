/* Production console presentation with the real service, compositor and text.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/desktop/desktop.h"
#include "../../../apps/desktop/printconn.h"
#pragma weak desk_printconn_exited
#include "../../../apps/desktop/input_text.h"
#include "../../../apps/libdeskui/deskui.h"
#include "../../../apps/w32srv/registry.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SH_FACE DU_FACE
#define SH_INK DU_INK
static struct wr_server server;
static unsigned measure_allocations, measured_allocations, changed, exchanges;
static void notify(void) {changed=1;}
void *__real_malloc(size_t);
void *__real_calloc(size_t, size_t);
void *__wrap_malloc(size_t bytes) {
  if (measure_allocations)
    measured_allocations++;
  return __real_malloc(bytes);
}
void *__wrap_calloc(size_t count, size_t bytes) {
  if (measure_allocations)
    measured_allocations++;
  return __real_calloc(count, bytes);
}
static struct du_rect R(struct desk_box b) {
  return (struct du_rect){b.x, b.y, b.w, b.h};
} static void damage(struct desktop *d, struct desk_box b) {
  desk_damage_add(&d->damage, b, d->width, d->height);
}
static unsigned keymap_mods(const struct desktop *d) {
  return d->sh.modifiers & DU_SHIFT ? CIUKI_KEYMAP_SHIFT : 0;
}
#include "../../../apps/desktop/win32_console_impl.h"
int desk_w32_console_ready(void) {int ready=changed;changed=0;return ready;}
uint32_t desk_w32_exchange(const void *input, uint32_t n, void *output,
                           uint32_t cap, uint32_t *used) {
  exchanges++;
  size_t size = 0;
  uint32_t e = wr_dispatch(&server, 1, input, n, output, cap, &size);
  *used = (uint32_t)size;
  return e;
}
static char clipboard[32770];
int du_system_clipboard_text_set(const char *text, size_t size) {
  assert(size < sizeof(clipboard));
  memcpy(clipboard, text, size);
  clipboard[size] = 0;
  return 0;
}
const char *du_system_clipboard_text_get(void) { return clipboard; }
int desk_internal_open(struct desktop *d, int kind) {
  assert(kind == DESK_INTERNAL_CONSOLE);
  for (unsigned i = 0; i < DESK_CLIENTS; i++)
    if (!d->clients[i].window) {
      struct desk_client *c = &d->clients[i];
      c->internal = kind;
      c->window = 1;
      c->window_id = i + 1;
      c->channel = -1;
      c->info.width = 640;
      c->info.height = 448;
      c->frame = desk_frame(640, 448, 0, 32);
      d->focus = (int)i;
      return (int)i;
    }
  return -1;
}
void desk_drop_client(struct desktop *d, int index) {
  dc_release(d, index);
  memset(&d->clients[index], 0, sizeof(d->clients[index]));
  d->clients[index].channel = -1;
}
/* These unrelated paths must not be used by the console exit replay. */
void desk_files_host_close(struct desktop *d) { (void)d; assert(0); }
static void desk_diag_record(const char *line,int n) { (void)line;(void)n;assert(0); }
void desk_schedsvc_exited(struct desktop *,uint32_t,int) __attribute__((weak));
static void dos_pipe_reply(struct desktop *d,int i,int channel,uint32_t pid,uint32_t serial,int32_t status)
{ (void)d;(void)i;(void)channel;(void)pid;(void)serial;(void)status;assert(0); }
void desk_end_task_choice(struct desktop *d,int choice) { (void)d;(void)choice;assert(0); }
#include "child_exit_impl.h"
static uint32_t client(unsigned pid, unsigned action, uint32_t key,
                       uint32_t type, const void *data, unsigned bytes,
                       void *out, unsigned cap, struct w32r_reply *reply) {
  uint8_t request[1024] = {0};
  assert(bytes + sizeof(struct w32r_request) + 2 <= sizeof(request));
  struct w32r_request a = {.version = 1,
                           .op = W32C_OP,
                           .index = action,
                           .key = key,
                           .type = type,
                           .path_bytes = 1,
                           .name_bytes = 1,
                           .data_bytes = bytes};
  memcpy(request, &a, sizeof(a));
  if (bytes)
    memcpy(request + sizeof(a) + 2, data, bytes);
  uint8_t *response = malloc(sizeof(*reply) + cap);
  size_t used;
  assert(response);
  assert(!wr_dispatch(&server, pid, request, sizeof(a) + 2 + bytes, response,
                      sizeof(*reply) + cap, &used));
  memcpy(reply, response, sizeof(*reply));
  if (reply->data_bytes) {
    assert(reply->data_bytes <= cap);
    memcpy(out, response + sizeof(*reply), reply->data_bytes);
  }
  free(response);
  return reply->error;
}
int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);
  assert(argc == 2);
  struct wr_io io;
  wr_posix_io(&io, argv[1]);
  assert(wr_init(&server, &io, 0));
  server.compat_writer_pid = 1;
  server.console_notify = notify;
  struct w32r_reply reply;
  assert(!client(10, W32C_ALLOC, 0, 0, NULL, 0, NULL, 0, &reply));
  uint32_t id = reply.key;
  uint16_t text[] = {'C', 'i', 'u', 'k', 'i'};
  assert(!client(10, W32C_WRITE, W32C_OUTPUT_HANDLE, 0, text, sizeof(text),
                 NULL, 0, &reply));
  struct desktop *d = calloc(1, sizeof(*d));
  assert(d);
  d->width = 1024;
  d->height = 768;
  d->pixels = calloc(d->width * d->height, 4);
  assert(d->pixels);
  for (unsigned i = 0; i < DESK_CLIENTS; i++)
    d->clients[i].channel = -1;
  desk_console_poll(d);
  int i = d->focus;
  assert(i >= 0 && d->clients[i].console_view);
  assert(d->clients[i].pid == 10); /* represented CUI process, not the desktop */
  struct desk_console_view *v = d->clients[i].console_view;
  assert(v->state.id == id && v->state.processes == 1 &&
         v->cells[0].Char.UnicodeChar == 'C');
  assert(d->clients[i].info.width == 640 && d->clients[i].info.height == 448);
  struct du_canvas canvas = {d->pixels,
                             (int)d->width,
                             (int)d->height,
                             {0, 0, (int)d->width, (int)d->height}};
  struct desk_box body = desk_content(&d->clients[i]);
  dc_paint(d, i, &canvas, body);
  unsigned ink = 0;
  for (unsigned n = 0; n < d->width * d->height; n++)
    ink += d->pixels[n] != 0;
  assert(ink > 1000);
  assert(d->pixels[(body.y + 28 + 13) * d->width + body.x + 5 * 8] == 0xaaaaaa);
  d->now_ns += 100000001;
  measure_allocations = 1;
  desk_console_poll(d);
  measure_allocations = 0;
  assert(measured_allocations == 0);
  unsigned idle=exchanges;
  for (unsigned ms=0;ms<60000;ms++) {
    d->now_ns+=1000000;
    desk_console_poll(d);
    assert(!wr_tick(&server,ms));
  }
  assert(exchanges==idle && !changed);
  puts("PASS idle desktop console: 60 s, zero console wakeups, RPC or allocations");
  dc_click(d, i, body.x + 10, body.y + 10);
  assert(v->mark);
  dc_click(d, i, body.x + 1, body.y + 30);
  d->mouse_x = body.x + 4 * 8;
  d->mouse_y = body.y + 30;
  d->buttons = 1;
  assert(desk_console_pointer(d));
  d->buttons = 0;
  assert(desk_console_pointer(d));
  dc_click(d, i, body.x + 70, body.y + 10);
  assert(!strcmp(clipboard, "Ciuki") && !v->mark && !v->selected);
  strcpy(clipboard, "pasted\n");
  dc_click(d, i, body.x + 130, body.y + 10);
  assert(v->paste);
  d->now_ns += 100000001;
  desk_console_poll(d);
  assert(!v->paste);
  uint16_t line[32];
  assert(!client(10, W32C_READ, W32C_INPUT_HANDLE, 32, NULL, 0, line,
                 sizeof(line), &reply));
  assert(reply.count == 8 && line[0] == 'p' && line[6] == '\r' &&
         line[7] == '\n');
  dc_click(d, i, body.x + 200, body.y + 10);
  assert(v->properties);
  dc_paint(d, i, &canvas, body);
  dc_click(d, i, body.x + 40, body.y + 105);
  assert(v->state.font == 20 && d->clients[i].info.width == 800);
  dc_click(d, i, body.x + 260, body.y + 105);
  assert(v->state.info.dwSize.Y == 1000);
  assert(dc_key(d, i, DU_KEY_ENTER, 1));
  assert(!v->properties);
  d->sh.modifiers = DU_ALT;
  assert(dc_key(d, i, DU_KEY_ENTER, 1));
  assert(strstr(v->notice, "stays windowed"));
  d->sh.modifiers = DU_CTRL;
  assert(dc_key(d, i, 0x2e, 1));
  assert(!client(10, W32C_CONTROL, 0, 0, NULL, 0, NULL, 0, &reply) &&
         reply.count == 1 && reply.type == 0);
  d->sh.modifiers = 0;
  assert(dc_key(d, i, 0x1e, 1));
  assert(!client(10, W32C_PEEK, W32C_INPUT_HANDLE, 1, NULL, 0, line,
                 sizeof(line), &reply));
  assert(!client(10,W32C_FLUSH,W32C_INPUT_HANDLE,0,NULL,0,NULL,0,&reply));
  d->sh.text_insert=0x20ac;
  assert(dc_key(d,i,0,1)); d->sh.text_insert=0;
  INPUT_RECORD committed={0};
  assert(!client(10,W32C_EVENTS,W32C_INPUT_HANDLE,1,NULL,0,&committed,sizeof(committed),&reply));
  assert(reply.count==1 && committed.EventType==KEY_EVENT && committed.Event.KeyEvent.bKeyDown &&
         committed.Event.KeyEvent.uChar.UnicodeChar==0x20ac && !committed.Event.KeyEvent.wVirtualKeyCode);
  puts("PASS fx-rfix-gaps committed console Unicode reaches the production service input queue");
  assert(!client(11,W32C_ATTACH,10,0,NULL,0,NULL,0,&reply));
  uint32_t window=d->clients[i].window_id;
  struct desk_box frame=d->clients[i].frame;
  d->children[0].pid=10;
  assert(!wr_exit(&server, 10));
  /* The represented parent exits before the presenter can refresh. The
   * actual desktop callback must not close the surviving child's console. */
  desk_child_exited(d,10,0);
  assert(!d->children[0].pid && d->clients[i].console_view==v && d->clients[i].window_id==window);
  assert(!memcmp(&frame,&d->clients[i].frame,sizeof(frame)));
  assert(!client(11,W32C_CONTROL,0,0,NULL,0,NULL,0,&reply) && !reply.count);
  d->now_ns+=100000001;
  desk_console_poll(d);
  assert(d->clients[i].console_view==v && d->clients[i].window_id==window && d->clients[i].pid==11);
  assert(v->state.processes==1 && v->cells[0].Char.UnicodeChar=='C');
  assert(!client(11,W32C_CONTROL,0,0,NULL,0,NULL,0,&reply) && !reply.count);
  puts("PASS console parent exit before presenter refresh: child survives, same window, no close event");
  assert(!wr_exit(&server,11));
  desk_child_exited(d,11,0);
  d->now_ns += 100000001;
  desk_console_poll(d);
  assert(!d->clients[i].window && !d->clients[i].console_view);
  assert(!client(20, W32C_ALLOC, 0, 0, NULL, 0, NULL, 0, &reply));
  d->now_ns += 100000001;
  desk_console_poll(d);
  i = d->focus;
  v = d->clients[i].console_view;
  assert(v);
  dc_release(d, i);
  assert(!client(20, W32C_CONTROL, 0, 0, NULL, 0, NULL, 0, &reply) &&
         reply.count == 1 && reply.type == CTRL_CLOSE_EVENT);
  free(d->pixels);
  free(d);
  wr_destroy(&server);
  puts("PASS desktop console text colours Mark Copy Paste properties Alt+Enter "
       "input last-exit close");
  return 0;
}
