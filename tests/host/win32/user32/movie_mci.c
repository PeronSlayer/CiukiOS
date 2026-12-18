/* fx-gtad3d round 3: the production MCI movie driver in the USER fixture.
 *
 * mciavi32.dll's "avivideo" driver (sdk/win32/audio/mciavi.c) with avifil32
 * (codecs/avi.c, MPEG-1 through codecs/active_movie.c), the ICM decoders
 * (codecs/vcm.c, video.c) and DrawDib (codecs/drawdib.c) draw a movie with
 * GetDC + StretchDIBits into a window of the production USER, whose display
 * presenter shows it on the leased screen. The MCI core (sdk/win32/audio/
 * mci.c) is replaced by its boundary only: the case calls the driver's open,
 * command and close as the core's dispatcher does, and its service every
 * 5 ms of fixture time as the core's worker_main does. Sound is switched off
 * with MCI_SET (the fixture has no waveOut device: every waveOut call fails).
 * The movie files are the ones tests/host/win32/test_gtad3d_movie.py wrote
 * into CIUKI_MOVIE_DIR, served through the fixture's host_app_file hook.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../../sdk/win32/audio/audio.h"
#include "../../../../sdk/win32/audio/mci.h"

const struct mci_driver *W32API CiukiMciDriver(const struct mci_host *);

/* ---- files ---- */
#define MOVIE_FILES 2u
#define MOVIE_HANDLE 0x6d00u
static struct {
  const char *name;
  uint8_t *data;
  uint32_t size, at, open;
} files[MOVIE_FILES] = {{"movies\\logo.mpg", 0, 0, 0, 0}, {"movies\\clip.avi", 0, 0, 0, 0}};
static int load(unsigned i) {
  if (files[i].data)
    return 1;
  const char *dir = getenv("CIUKI_MOVIE_DIR");
  char path[1024];
  if (!dir || snprintf(path, sizeof(path), "%s/%s", dir, strchr(files[i].name, '\\') + 1) >= (int)sizeof(path))
    return 0;
  FILE *f = fopen(path, "rb");
  if (!f)
    return 0;
  long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
  if (n <= 0 || n > 1 << 20 || fseek(f, 0, SEEK_SET)) {
    fclose(f);
    return 0;
  }
  files[i].data = malloc((size_t)n);
  if (files[i].data && fread(files[i].data, 1, (size_t)n, f) != (size_t)n) {
    free(files[i].data);
    files[i].data = 0;
  }
  fclose(f);
  files[i].size = (uint32_t)n;
  return files[i].data != 0;
}
static int slot(uintptr_t h) {
  return h >= MOVIE_HANDLE && h < MOVIE_HANDLE + MOVIE_FILES && files[h - MOVIE_HANDLE].open
             ? (int)(h - MOVIE_HANDLE)
             : -1;
}
unsigned movie_open_files(void) {
  unsigned n = 0;
  for (unsigned i = 0; i < MOVIE_FILES; i++)
    n += files[i].open;
  return n;
}
/* user32_test.c / gdi_host.c: 1 CreateFileA, 2 ReadFile, 3 GetFileSize,
 * 4 SetFilePointer, 6 CloseHandle. Anything else is not a movie file. */
int host_app_file(unsigned op, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t *out) {
  if (op == 1) {
    for (unsigned i = 0; i < MOVIE_FILES; i++)
      if (!strcmp((const char *)a, files[i].name)) {
        if (!load(i) || files[i].open)
          return 0;
        files[i].open = 1;
        files[i].at = 0;
        *out = MOVIE_HANDLE + i;
        return 1;
      }
    return 0;
  }
  int i = slot(a);
  if (i < 0)
    return 0;
  if (op == 2) {
    uint32_t left = files[i].size - files[i].at, n = (uint32_t)c < left ? (uint32_t)c : left;
    memcpy((void *)b, files[i].data + files[i].at, n);
    files[i].at += n;
    *(uint32_t *)d = n;
    *out = 1;
  } else if (op == 3) {
    if (b)
      *(uint32_t *)b = 0;
    *out = files[i].size;
  } else if (op == 4) {
    int64_t to = (c == 0 ? 0 : c == 1 ? files[i].at : files[i].size) + (int64_t)(int32_t)b;
    if (to < 0 || to > files[i].size || d) {
      *out = 0xffffffffu;
    } else {
      files[i].at = (uint32_t)to;
      *out = files[i].at;
    }
  } else if (op == 6) {
    files[i].open = 0;
    *out = 1;
  } else
    return 0;
  return 1;
}

/* ---- no sound device: every waveOut/ACM call fails ---- */
uint32_t W32API waveOutOpen(uintptr_t *h, uint32_t id, const void *format, uintptr_t cb, uintptr_t data,
                            uint32_t flags) {
  (void)id, (void)format, (void)cb, (void)data, (void)flags;
  if (h)
    *h = 0;
  return 2; /* MMSYSERR_BADDEVICEID */
}
uint32_t W32API waveOutClose(uintptr_t h) { (void)h; return 5; }
uint32_t W32API waveOutPrepareHeader(uintptr_t h, struct wa_header *p, uint32_t n) { (void)h, (void)p, (void)n; return 5; }
uint32_t W32API waveOutUnprepareHeader(uintptr_t h, struct wa_header *p, uint32_t n) { (void)h, (void)p, (void)n; return 5; }
uint32_t W32API waveOutWrite(uintptr_t h, struct wa_header *p, uint32_t n) { (void)h, (void)p, (void)n; return 5; }
uint32_t W32API waveOutReset(uintptr_t h) { (void)h; return 5; }
uint32_t W32API waveOutPause(uintptr_t h) { (void)h; return 5; }
uint32_t W32API waveOutRestart(uintptr_t h) { (void)h; return 5; }
uint32_t W32API waveOutGetPosition(uintptr_t h, void *p, uint32_t n) { (void)h, (void)p, (void)n; return 5; }
uint32_t W32API CiukiWaveSetGain(uintptr_t h, uint32_t l, uint32_t r) { (void)h, (void)l, (void)r; return 5; }
uint32_t W32API acmStreamOpen(uintptr_t *h, uintptr_t d, const void *s, const void *t, void *f, uintptr_t cb,
                              uintptr_t data, uint32_t flags) {
  (void)d, (void)s, (void)t, (void)f, (void)cb, (void)data, (void)flags;
  if (h)
    *h = 0;
  return 512; /* ACMERR_NOTPOSSIBLE */
}
uint32_t W32API acmStreamClose(uintptr_t h, uint32_t f) { (void)h, (void)f; return 5; }
uint32_t W32API acmStreamPrepareHeader(uintptr_t h, void *p, uint32_t f) { (void)h, (void)p, (void)f; return 5; }
uint32_t W32API acmStreamUnprepareHeader(uintptr_t h, void *p, uint32_t f) { (void)h, (void)p, (void)f; return 5; }
uint32_t W32API acmStreamConvert(uintptr_t h, void *p, uint32_t f) { (void)h, (void)p, (void)f; return 5; }

/* ---- the MCI core's side of the driver boundary (mci.c host_*) ---- */
static unsigned movie_begun, movie_completed, movie_aborted, movie_lock_depth;
static uint32_t movie_status;
static struct mci_cleanup *deferred;
static void host_begin(struct mci_device *d) { (void)d; movie_begun++; }
static void host_complete(struct mci_device *d, uint32_t status) {
  (void)d;
  movie_completed++;
  movie_status = status;
}
static void host_abort(struct mci_device *d) { (void)d; movie_aborted++; }
static void *host_alloc(uint32_t n) { return calloc(1, n); }
static void host_free(void *p) { free(p); }
static void host_lock(void) { movie_lock_depth++; }
static void host_unlock(void) { movie_lock_depth--; }
static void host_wake(void) {}
static void host_defer(struct mci_cleanup *c) {
  c->next = deferred;
  deferred = c;
}
static const struct mci_host host = {MCI_BOUNDARY_VERSION, host_begin, host_complete, host_abort, host_alloc,
                                     host_free, host_lock, host_unlock, host_wake, host_defer};
static struct mci_device device;
static const struct mci_driver *driver;
/* Open ELEMENT ("movies\\logo.mpg"); PARENT/STYLE as "open ... parent %d
 * style child" passes them (MCI_DGV_OPEN_PARENT | MCI_DGV_OPEN_WS). */
uint32_t movie_open(const char *element, uintptr_t parent, uint32_t style) {
  if (!driver)
    driver = CiukiMciDriver(&host);
  if (!driver || device.data)
    return 1;
  memset(&device, 0, sizeof(device));
  device.id = 1;
  device.devtype = driver->devtype;
  device.driver = driver;
  device.host = &host;
  snprintf(device.element, sizeof(device.element), "%s", element);
  snprintf(device.type, sizeof(device.type), "%s", driver->type);
  struct mci_open p = {.element = (uintptr_t)device.element, .style = style, .parent = parent};
  uint32_t flags = MCI_OPEN_ELEMENT | (parent ? MCI_DGV_OPEN_PARENT | MCI_DGV_OPEN_WS : 0);
  movie_begun = movie_completed = movie_aborted = 0;
  movie_status = 0;
  host_lock();
  uint32_t e = driver->open(&device, flags, &p);
  host_unlock();
  return e;
}
uint32_t movie_command(uint32_t message, uint32_t flags, void *parms) {
  host_lock();
  uint32_t e = device.data ? driver->command(&device, message, flags, parms) : 1;
  host_unlock();
  return e;
}
/* The worker's pass (mci.c worker_main: service under the MCI lock). */
void movie_service(uint32_t now) {
  host_lock();
  if (device.data)
    driver->service(&device, now);
  host_unlock();
}
/* Done: the driver reported MCI_NOTIFY_SUCCESSFUL (1) or a failure. */
unsigned movie_done(uint32_t *status) {
  if (status)
    *status = movie_status;
  return movie_completed;
}
void movie_close(void) {
  host_lock();
  if (device.data)
    driver->close(&device);
  device.data = 0;
  host_unlock();
  while (deferred) {
    struct mci_cleanup *c = deferred;
    deferred = c->next;
    if (!c->run(c->context)) {
      c->next = 0;
      deferred = c; /* still referenced: run again at the next close */
      break;
    }
  }
}
unsigned movie_locked(void) { return movie_lock_depth; }
/* Plays the driver began (host->begin) and aborted (host->abort). */
unsigned movie_begins(unsigned *aborts) {
  if (aborts)
    *aborts = movie_aborted;
  return movie_begun;
}
