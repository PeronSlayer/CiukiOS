/* fx-gap61 w32r4: DriverCallback (drvcall.c) and GetDriverFlags on the
 * production installable-driver table (drivers.c), both included, with modelled module
 * loading and USER entry points. Behaviour of Wine 10.0 dlls/winmm/driver.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/audio/drivers.c"
#include "../../../../sdk/win32/audio/drvcall.c"
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c);              \
      failures++;                                                              \
    }                                                                          \
  } while (0)
static int module_tag, user_tag;
static intptr_t driver_proc_model(uintptr_t id, uintptr_t token, uint32_t message, uintptr_t p1, uintptr_t p2) {
  (void)id, (void)token, (void)p1, (void)p2;
  return message == 3 ? 0x99 : 1; /* DRV_OPEN answers an instance id, the rest succeed */
}
static uintptr_t posted[4], thread_posted[4];
static int post_result = 1, posts, thread_posts, events_set;
static int post_model(uintptr_t window, uint32_t message, uintptr_t wp, intptr_t lp) {
  posted[0] = window, posted[1] = message, posted[2] = wp, posted[3] = (uintptr_t)lp, posts++;
  return post_result;
}
static int thread_post_model(uintptr_t thread, uint32_t message, uintptr_t wp, intptr_t lp) {
  thread_posted[0] = thread, thread_posted[1] = message, thread_posted[2] = wp, thread_posted[3] = (uintptr_t)lp,
  thread_posts++;
  return 1;
}
void *LoadLibraryA(const char *name) { return !strcmp(name, "drv.dll") ? &module_tag : NULL; }
void *GetProcAddress(void *module, const char *name) {
  if (module == &module_tag && !strcmp(name, "DriverProc"))
    return (void *)driver_proc_model;
  if (module == &user_tag && !strcmp(name, "PostMessageA"))
    return (void *)post_model;
  if (module == &user_tag && !strcmp(name, "PostThreadMessageA"))
    return (void *)thread_post_model;
  return NULL;
}
int FreeLibrary(void *module) { return module == &module_tag; }
void Sleep(uint32_t ms) { (void)ms; }
void *GetModuleHandleA(const char *name) { return !strcmp(name, "user32.dll") ? &user_tag : NULL; }
int SetEvent(void *event) {
  events_set++;
  return event != (void *)1;
}
static uintptr_t called[5];
static int calls;
static void function_model(uintptr_t device, uint32_t message, uintptr_t user, uintptr_t p1, uintptr_t p2) {
  called[0] = device, called[1] = message, called[2] = user, called[3] = p1, called[4] = p2, calls++;
}

int main(void) {
  /* GetDriverFlags: WINE_GDF_EXIST for an open driver only. */
  CHECK(GetDriverFlags(0) == 0 && GetDriverFlags(0x12345678u) == 0);
  uintptr_t token = OpenDriverA("drv.dll", NULL, 0);
  CHECK(token);
  CHECK(GetDriverFlags(token) == 0x80000000u);
  CHECK(GetDriverFlags(token + 0x100) == 0);
  CHECK(CloseDriver(token, 0, 0));
  CHECK(GetDriverFlags(token) == 0);
  /* DriverCallback, by DCB_* type (low three bits of the flags). */
  CHECK(!DriverCallback(0, 1, 7, 0x3c9, 1, 2, 3));                /* no callback */
  CHECK(!DriverCallback(0x1234, 0, 7, 0x3c9, 1, 2, 3) && !posts); /* DCB_NULL */
  CHECK(DriverCallback(0x1234, 1, 7, 0x3c9, 1, 2, 3));            /* DCB_WINDOW: hDev, dwParam1 */
  CHECK(posts == 1 && posted[0] == 0x1234 && posted[1] == 0x3c9 && posted[2] == 7 && posted[3] == 2);
  post_result = 0;
  CHECK(!DriverCallback(0x1234, 1, 7, 0x3c9, 1, 2, 3) && posts == 2);
  post_result = 1;
  CHECK(DriverCallback(0x77, 2, 8, 0x3c7, 1, 5, 6)); /* DCB_TASK */
  CHECK(thread_posts == 1 && thread_posted[0] == 0x77 && thread_posted[1] == 0x3c7 && thread_posted[2] == 8 &&
        thread_posted[3] == 5);
  CHECK(DriverCallback((uintptr_t)function_model, 3, 9, 0x3c8, 0xaa, 0xbb, 0xcc)); /* DCB_FUNCTION */
  CHECK(calls == 1 && called[0] == 9 && called[1] == 0x3c8 && called[2] == 0xaa && called[3] == 0xbb && called[4] == 0xcc);
  CHECK(DriverCallback(0x55, 5, 0, 0, 0, 0, 0) && events_set == 1); /* DCB_EVENT */
  CHECK(!DriverCallback(1, 5, 0, 0, 0, 0, 0) && events_set == 2);   /* SetEvent failed */
  CHECK(!DriverCallback(0x55, 4, 0, 0, 0, 0, 0) && !DriverCallback(0x55, 6, 0, 0, 0, 0, 0) &&
        !DriverCallback(0x55, 7, 0, 0, 0, 0, 0));
  CHECK(DriverCallback(0x1234, 0x0f01u, 7, 0x3c9, 1, 2, 3) && posts == 3); /* upper bits ignored */
  if (failures)
    return 1;
  puts("PASS fx-gap61 w32r4 DriverCallback and GetDriverFlags");
  return 0;
}
