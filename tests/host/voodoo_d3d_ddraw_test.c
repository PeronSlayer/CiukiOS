/* SPDX-License-Identifier: LGPL-2.1-or-later
 * fx-voodoo12 round 3: the authored DirectDraw (sdk/win32/ddraw) lists the
 * 3dfx Voodoo Graphics / Voodoo2 add-in board as its non-display device and
 * hands its creation to Wine's DirectDraw (WineD3D's second adapter), as
 * Windows 9x lists the Voodoo DirectDraw driver beside the primary display
 * (DirectX 6 SDK DirectDrawEnumerate/DirectDrawEnumerateEx). opengl32's
 * gl_board_query and wineddraw.dll's exports are fakes behind the module's
 * resolvers (dd_gl_load/dd_gl_proc/dd_gl_free, dd_wine_proc); the rest of
 * the fixture is tests/host/win32/ddraw/support.c. One scenario per process:
 *   enumerate      DirectDrawEnumerateA/W: the primary (NULL GUID,
 *                  "display"), then the board (round 4: the Voodoo2 kit
 *                  INF's DirectDrawDrivers GUID, "Voodoo2 DirectX 7 Driver",
 *                  "3dfxV2"); a callback that stops after the primary sees
 *                  no board
 *   enumerate-ex   DirectDrawEnumerateExA/W: the board for dwFlags 0 and
 *                  DDENUM_NONDISPLAYDEVICES, with a NULL monitor; not for
 *                  DDENUM_ATTACHEDSECONDARYDEVICES or DETACHED alone; invalid
 *                  flags refused
 *   noboard        gl_board_query FALSE: the primary alone, every form
 *   voodoo1        device 0001: the Voodoo Graphics kit INF's GUID, "3dfx
 *                  DirectX Driver", "mm3dfx"
 *   create         DirectDrawCreate/Ex with the board's GUID reach Wine's
 *                  exports with the same GUID (and IID), once proven
 *                  (direct3d:board-wineddraw recorded once); other GUIDs keep
 *                  the authored answers; round 4: the other chip's kit GUID
 *                  is refused (DDERR_INVALIDDIRECTDRAWGUID) after one board
 *                  QUERY, without reaching Wine
 *   create-nowine  no wineddraw.dll: DDERR_INVALIDDIRECTDRAWGUID, *out
 *                  cleared */
#include "sdk/win32/ddraw/internal.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* The ddraw fixture's support.c names the resident-GDI hooks that the engine's
 * resident_test.inc defines (fx-hlaccel round 2, dfc21ec7c); this test replaces
 * that engine, so it supplies the same model: resident GDI off, a virtual clock. */
BOOL host_resident_gdi;
static uint64_t resident_now;
uint64_t host_resident_clock(void) { return resident_now; }
void host_resident_wait(uint64_t target) { if (target > resident_now) resident_now = target; }

static struct {
    DWORD device;              /* gl_board_query's answer, 0 none */
    unsigned queries, loads, frees, wine_creates, wine_creates_ex;
    const DDGUID *wine_guid;
    const DDGUID *wine_iid;
    int wine_present;
    struct { int board; char desc[64], name[32]; void *monitor; } seen[4];
    unsigned count, stop_after;
} t;

/* support.c's w32_diag keeps "load" records as "module/detail;". */
extern char host_load_records[2048];
static unsigned board_records(void)
{
    unsigned n = 0;
    for (const char *p = host_load_records; (p = strstr(p, "ddraw.dll/direct3d:board-wineddraw;")); p++) n++;
    return n;
}

/* ---- opengl32 (glcaps.c resolvers) ---- */
static char opengl_handle;
static BOOL API fake_board_query(DWORD *out)
{
    t.queries++;
    if (!t.device) return 0;
    out[0] = t.device; out[1] = 2; out[2] = 4u << 20; out[3] = 4u << 20;
    return 1;
}
static void *fake_gl_proc(const char *module, const char *name)
{
    assert(!strcmp(module, "opengl32.dll"));
    return !strcmp(name, "gl_board_query") ? (void *)fake_board_query : 0;
}
static void *fake_gl_load(const char *module, BOOL *loaded)
{
    assert(!strcmp(module, "opengl32.dll"));
    t.loads++;
    *loaded = 1;
    return &opengl_handle;
}
static BOOL API fake_gl_free(void *m) { assert(m == &opengl_handle); t.frees++; return 1; }

/* ---- wineddraw.dll ---- */
static char wine_object;
static DDRESULT API fake_create(const DDGUID *guid, DD **out, void *outer)
{
    assert(!outer);
    t.wine_creates++; t.wine_guid = guid;
    *out = (DD *)&wine_object;
    return 0;
}
static DDRESULT API fake_create_ex(const DDGUID *guid, void **out, const DDGUID *iid, void *outer)
{
    assert(!outer);
    t.wine_creates_ex++; t.wine_guid = guid; t.wine_iid = iid;
    *out = &wine_object;
    return 0;
}
static void *fake_wine_proc(const char *name)
{
    if (!t.wine_present) return 0;
    if (!strcmp(name, "DirectDrawCreate")) return (void *)fake_create;
    if (!strcmp(name, "DirectDrawCreateEx")) return (void *)fake_create_ex;
    return 0;
}

/* ---- callbacks ---- */
static BOOL record(const DDGUID *guid, const char *desc, const char *name, void *monitor)
{
    assert(t.count < 4);
    t.seen[t.count].board = guid != 0;
    if (guid) assert(dd_equal(guid, &dd_voodoo_guids[t.device == 1 ? 0 : 1]));
    snprintf(t.seen[t.count].desc, sizeof(t.seen[0].desc), "%s", desc);
    snprintf(t.seen[t.count].name, sizeof(t.seen[0].name), "%s", name);
    t.seen[t.count].monitor = monitor;
    t.count++;
    return !t.stop_after || t.count < t.stop_after;
}
static void narrow(char *out, const WCHAR *in, unsigned size)
{
    unsigned i = 0;
    for (; in[i] && i + 1 < size; i++) { assert(in[i] < 128); out[i] = (char)in[i]; }
    out[i] = 0;
}
static BOOL API enum_a(DDGUID *g, char *d, char *n, void *c) { assert(c == &t); return record(g, d, n, 0); }
static BOOL API enum_w(DDGUID *g, WCHAR *d, WCHAR *n, void *c)
{
    char dd[64], nn[32];
    assert(c == &t);
    narrow(dd, d, sizeof(dd)); narrow(nn, n, sizeof(nn));
    return record(g, dd, nn, 0);
}
static BOOL API enum_exa(DDGUID *g, char *d, char *n, void *c, void *m) { assert(c == &t); return record(g, d, n, m); }
static BOOL API enum_exw(DDGUID *g, WCHAR *d, WCHAR *n, void *c, void *m)
{
    char dd[64], nn[32];
    assert(c == &t);
    narrow(dd, d, sizeof(dd)); narrow(nn, n, sizeof(nn));
    return record(g, dd, nn, m);
}

static void reset(void) { t.count = 0; t.stop_after = 0; memset(t.seen, 0, sizeof(t.seen)); }
static void expect(unsigned count, const char *desc, const char *name)
{
    assert(t.count == count);
    assert(!t.seen[0].board && !strcmp(t.seen[0].desc, "CiukiOS DirectDraw") && !strcmp(t.seen[0].name, "display"));
    if (count == 2) {
        assert(t.seen[1].board && !strcmp(t.seen[1].desc, desc) && !strcmp(t.seen[1].name, name) && !t.seen[1].monitor);
    }
    reset();
}
static void enumerate_all(unsigned count, const char *desc, const char *name)
{
    assert(DirectDrawEnumerateA(enum_a, &t) == 0); expect(count, desc, name);
    assert(DirectDrawEnumerateW(enum_w, &t) == 0); expect(count, desc, name);
    assert(DirectDrawEnumerateExA(enum_exa, &t, 0) == 0); expect(count, desc, name);
    assert(DirectDrawEnumerateExW(enum_exw, &t, 0) == 0); expect(count, desc, name);
    assert(DirectDrawEnumerateExA(enum_exa, &t, 4 /* DDENUM_NONDISPLAYDEVICES */) == 0); expect(count, desc, name);
}

int main(int argc, char **argv)
{
    setbuf(stdout, NULL);
    assert(argc == 2);
    const char *s = argv[1];
    dd_gl_proc = fake_gl_proc; dd_gl_load = fake_gl_load; dd_gl_free = fake_gl_free;
    dd_wine_proc = fake_wine_proc;
    t.device = 2; t.wine_present = 1;
    if (!strcmp(s, "enumerate")) {
        assert(DirectDrawEnumerateA(enum_a, &t) == 0); expect(2, "Voodoo2 DirectX 7 Driver", "3dfxV2");
        assert(DirectDrawEnumerateW(enum_w, &t) == 0); expect(2, "Voodoo2 DirectX 7 Driver", "3dfxV2");
        t.stop_after = 1;
        assert(DirectDrawEnumerateA(enum_a, &t) == 0); expect(1, 0, 0);
        t.stop_after = 1;
        assert(DirectDrawEnumerateW(enum_w, &t) == 0); expect(1, 0, 0);
        assert(t.loads == t.frees && t.queries == 2);
    } else if (!strcmp(s, "enumerate-ex")) {
        assert(DirectDrawEnumerateExA(enum_exa, &t, 0) == 0); expect(2, "Voodoo2 DirectX 7 Driver", "3dfxV2");
        assert(DirectDrawEnumerateExW(enum_exw, &t, 4) == 0); expect(2, "Voodoo2 DirectX 7 Driver", "3dfxV2");
        assert(DirectDrawEnumerateExA(enum_exa, &t, 5) == 0); expect(2, "Voodoo2 DirectX 7 Driver", "3dfxV2");
        assert(DirectDrawEnumerateExA(enum_exa, &t, 1) == 0); expect(1, 0, 0);   /* attached displays only */
        assert(DirectDrawEnumerateExW(enum_exw, &t, 2) == 0); expect(1, 0, 0);   /* detached displays only */
        assert(DirectDrawEnumerateExA(enum_exa, &t, 8) == DDERR_INVALIDPARAMS && !t.count);
        t.stop_after = 1;
        assert(DirectDrawEnumerateExA(enum_exa, &t, 0) == 0); expect(1, 0, 0);
        assert(t.loads == t.frees && t.queries == 3);
    } else if (!strcmp(s, "noboard")) {
        t.device = 0;
        enumerate_all(1, 0, 0);
        assert(t.queries == 5 && t.loads == t.frees);
    } else if (!strcmp(s, "voodoo1")) {
        t.device = 1;
        enumerate_all(2, "3dfx DirectX Driver", "mm3dfx");
    } else if (!strcmp(s, "create")) {
        DD *dd = 0;
        void *dd7 = 0;
        static const DDGUID iid7 = {0x15e65ec0u, 0x3b9c, 0x11d2, {0xb9, 0x2f, 0x00, 0x60, 0x97, 0x97, 0xea, 0x5b}};
        const DDGUID *board = &dd_voodoo_guids[1];               /* a Voodoo2 */
        assert(DirectDrawCreate(board, &dd, 0) == 0 && dd == (DD *)&wine_object);
        assert(t.wine_creates == 1 && t.wine_guid == board && dd_direct3d_proven && board_records() == 1);
        assert(DirectDrawCreateEx(board, &dd7, &iid7, 0) == 0 && dd7 == &wine_object);
        assert(t.wine_creates_ex == 1 && t.wine_guid == board && t.wine_iid == &iid7 && board_records() == 1);
        assert(t.queries == 2 && t.loads == t.frees);    /* one board QUERY per creation, kept detection */
        /* Another GUID keeps the authored DirectDraw's answer (no driver GUID
         * other than the board's is known: DDERR_INVALIDDIRECTDRAWGUID). */
        DDGUID other = *board;
        other.d[7] ^= 1;
        dd_direct3d_proven = 0;
        assert(DirectDrawCreate(&other, &dd, 0) == (DDRESULT)0x88760231 && t.wine_creates == 1);
        assert(t.queries == 2);                            /* not a 3dfx GUID: no QUERY */
        /* Round 4: the Voodoo Graphics driver's GUID with a Voodoo2 present
         * is a driver that is not installed: refused, Wine not reached. */
        dd = (DD *)&wine_object;
        assert(DirectDrawCreate(&dd_voodoo_guids[0], &dd, 0) == (DDRESULT)0x88760231 && !dd && t.wine_creates == 1);
        dd7 = &wine_object;
        assert(DirectDrawCreateEx(&dd_voodoo_guids[0], &dd7, &iid7, 0) == (DDRESULT)0x88760231 && !dd7);
        assert(t.wine_creates_ex == 1 && !dd_direct3d_proven && t.queries == 4);
        /* and with a Voodoo Graphics present its own GUID reaches Wine */
        t.device = 1;
        assert(DirectDrawCreate(&dd_voodoo_guids[0], &dd, 0) == 0 && t.wine_creates == 2 && t.wine_guid == &dd_voodoo_guids[0]);
        assert(DirectDrawCreate(&dd_voodoo_guids[1], &dd, 0) == (DDRESULT)0x88760231 && t.wine_creates == 2);
    } else if (!strcmp(s, "create-nowine")) {
        DD *dd = (DD *)&wine_object;
        t.wine_present = 0;
        assert(DirectDrawCreate(&dd_voodoo_guids[1], &dd, 0) == (DDRESULT)0x88760231 && !dd);
        void *dd7 = &wine_object;
        assert(DirectDrawCreateEx(&dd_voodoo_guids[1], &dd7, 0, 0) == (DDRESULT)0x88760231 && !dd7);
        assert(!t.wine_creates && !t.wine_creates_ex && !dd_direct3d_proven && !board_records());
    } else {
        fprintf(stderr, "unknown scenario %s\n", s);
        return 2;
    }
    printf("PASS voodoo ddraw %s: queries=%u loads=%u wine=%u/%u\n", s, t.queries, t.loads, t.wine_creates,
           t.wine_creates_ex);
    return 0;
}
