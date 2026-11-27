/* Authored mixed-disc acceptance probe. A worker issues real MCI/waveOut
 * commands while the window thread receives MM_MCINOTIFY. This reports API
 * observations only: audible output must be recorded by the operator.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/user32.h>
#include "../../../sdk/win32/audio/mci.h"
#include "../../../sdk/win32/audio/audio.h"
extern uint32_t W32API mciSendStringA(const char *, char *, uint32_t, uintptr_t);
extern uint32_t W32API mciSendCommandA(uint32_t, uint32_t, uintptr_t, uintptr_t);
extern uint32_t W32API mciGetDeviceIDA(const char *);
extern uint32_t W32API waveOutOpen(uintptr_t *, uint32_t, const struct wa_format *, uintptr_t, uintptr_t, uint32_t);
extern uint32_t W32API waveOutPrepareHeader(uintptr_t, struct wa_header *, uint32_t);
extern uint32_t W32API waveOutUnprepareHeader(uintptr_t, struct wa_header *, uint32_t);
extern uint32_t W32API waveOutWrite(uintptr_t, struct wa_header *, uint32_t);
extern uint32_t W32API waveOutReset(uintptr_t);
extern uint32_t W32API waveOutClose(uintptr_t);
extern uint32_t W32API waveOutGetVolume(uintptr_t, uint32_t *);
extern uint32_t W32API waveOutSetVolume(uintptr_t, uint32_t);
extern HANDLE W32API GetModuleHandleA(const char *);
extern void W32API ExitProcess(uint32_t);

static uint32_t notices, last_status, last_device, wanted_device, wrong_device;
static uintptr_t callback_window;
static int16_t effects[512];
static void number(const char *label, uint32_t n)
{
    char text[96], digits[10]; unsigned at = 0, count = 0;
    while (*label && at < sizeof(text) - 12) text[at++] = *label++;
    do { digits[count++] = (char)('0' + n % 10); n /= 10; } while (n);
    while (count) text[at++] = digits[--count];
    text[at] = 0; OutputDebugStringA(text);
}

void cdaccept_notify(uint32_t status, uint32_t device)
{
    if (device != __atomic_load_n(&wanted_device, __ATOMIC_ACQUIRE))
        __atomic_store_n(&wrong_device, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&last_status, status, __ATOMIC_RELAXED);
    __atomic_store_n(&last_device, device, __ATOMIC_RELAXED);
    __atomic_add_fetch(&notices, 1, __ATOMIC_RELEASE);
    number("[cdaccept] notify status=", status);
    number("[cdaccept] notify device=", device);
}
static int equal(const char *a, const char *b)
{ while (*a && *a == *b) { a++; b++; } return *a == *b; }
static uint32_t count(void) { return __atomic_load_n(&notices, __ATOMIC_ACQUIRE); }
static int notice(uint32_t before, uint32_t status)
{
    for (unsigned i = 0; i < 1500 && count() == before; i++) Sleep(10);
    return count() == before + 1 && __atomic_load_n(&last_status, __ATOMIC_RELAXED) == status &&
           __atomic_load_n(&last_device, __ATOMIC_RELAXED) == wanted_device &&
           !__atomic_load_n(&wrong_device, __ATOMIC_ACQUIRE);
}
static uint32_t command(const char *s, char *out, uint32_t cap)
{
    uint32_t e = mciSendStringA(s, out, cap, callback_window);
    OutputDebugStringA(s);
    if (e) number("[cdaccept] command error=", e);
    if (out && !e) OutputDebugStringA(out);
    return e;
}
/* Same command sequence is host-tested against production MCI and mixer. */
uint32_t cdaccept_run(uintptr_t window)
{
    uint32_t errors = 0, volume = 0, before, start = 0, end = 0;
    uintptr_t effect = 0;
    int prepared = 0, saved_volume = 0, opened = 0;
    char text[128] = {0};
    struct wa_header header = {0};
    const struct wa_format pcm = {1, 2, 44100, 176400, 4, 16, 0};
#define REQUIRE(e) do { if (!(e)) { number("[cdaccept] failed line=", __LINE__); errors++; goto cleanup; } } while (0)
    callback_window = window;
    __atomic_store_n(&notices, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&wrong_device, 0, __ATOMIC_RELEASE);
    OutputDebugStringA("[cdaccept] begin audible=operator-required");
    REQUIRE(!command("open cdaudio alias acc", text, sizeof(text))); opened = 1;
    __atomic_store_n(&wanted_device, mciGetDeviceIDA("acc"), __ATOMIC_RELEASE);
    REQUIRE(!command("status acc number of tracks", text, sizeof(text)));
    REQUIRE(!equal(text, "0") && !equal(text, "1") && !equal(text, "2"));
    REQUIRE(!command("status acc type track 1", text, sizeof(text)) && equal(text, "other"));
    REQUIRE(!command("status acc type track 2", text, sizeof(text)) && equal(text, "audio"));
    REQUIRE(!command("status acc type track 3", text, sizeof(text)) && equal(text, "audio"));
    REQUIRE(!command("set acc time format tmsf", 0, 0));
    REQUIRE(!command("status acc length track 2", text, sizeof(text)));
    REQUIRE(!command("seek acc to 2", 0, 0));
    REQUIRE(!command("status acc position", text, sizeof(text)) && equal(text, "02:00:00:00"));
    REQUIRE(command("play acc from 1 to 2", 0, 0) == MCIERR_OUTOFRANGE);
    for (unsigned i = 0; i < 256; i++) {
        effects[2*i] = i / 16 % 2 ? 1000 : -1000;
        effects[2*i+1] = i / 16 % 2 ? -500 : 500;
    }
    REQUIRE(!waveOutOpen(&effect, 0, &pcm, 0, 0, 0));
    REQUIRE(!waveOutGetVolume(effect, &volume)); saved_volume = 1;
    header.data = (char *)effects; header.bytes = sizeof(effects);
    header.flags = WA_BEGINLOOP | WA_ENDLOOP; header.loops = 0xffffffffu;
    REQUIRE(!waveOutPrepareHeader(effect, &header, sizeof(header))); prepared = 1;
    REQUIRE(!waveOutWrite(effect, &header, sizeof(header)));
    OutputDebugStringA("[cdaccept] simultaneous-effects begin");
    before = count();
    REQUIRE(!command("play acc from 2 to 3 notify", 0, 0));
    Sleep(30);
    REQUIRE(!command("pause acc", 0, 0));
    REQUIRE(!command("status acc mode", text, sizeof(text)) && equal(text, "paused"));
    Sleep(50); REQUIRE(count() == before);
    REQUIRE(!command("resume acc", 0, 0));
    REQUIRE(!waveOutSetVolume(effect, 0x7fff7fffu)); Sleep(30);
    REQUIRE(!waveOutSetVolume(effect, 0)); Sleep(30);
    REQUIRE(!waveOutSetVolume(effect, volume));
    REQUIRE(notice(before, MCI_NOTIFY_SUCCESSFUL));
    REQUIRE(!command("status acc mode", text, sizeof(text)) && equal(text, "stopped"));
    before = count();
    REQUIRE(!command("play acc from 2 to 3 notify", 0, 0));
    REQUIRE(!command("play acc to 3 notify", 0, 0));
    REQUIRE(notice(before, MCI_NOTIFY_SUPERSEDED)); before = count();
    REQUIRE(!command("stop acc", 0, 0)); REQUIRE(notice(before, MCI_NOTIFY_ABORTED));
    REQUIRE(!command("set acc time format msf", 0, 0));
    struct mci_status st = {.item = MCI_STATUS_POSITION, .track = 2};
    REQUIRE(!mciSendCommandA(wanted_device, MCI_STATUS, MCI_STATUS_ITEM | MCI_TRACK, (uintptr_t)&st));
    start = st.value; st.track = 3;
    REQUIRE(!mciSendCommandA(wanted_device, MCI_STATUS, MCI_STATUS_ITEM | MCI_TRACK, (uintptr_t)&st));
    end = st.value;
    struct mci_seek seek = {.to = start};
    REQUIRE(!mciSendCommandA(wanted_device, MCI_SEEK, MCI_TO, (uintptr_t)&seek));
    struct mci_play play = {.callback = window, .from = start, .to = end}; before = count();
    REQUIRE(!mciSendCommandA(wanted_device, MCI_PLAY, MCI_FROM | MCI_TO | MCI_NOTIFY, (uintptr_t)&play));
    REQUIRE(notice(before, MCI_NOTIFY_SUCCESSFUL));
    REQUIRE(!command("set acc door open", 0, 0));
    REQUIRE(!command("status acc media present", text, sizeof(text)) && equal(text, "false"));
    REQUIRE(command("play acc", 0, 0) == MCIERR_DEVICE_NOT_READY);
    OutputDebugStringA("[cdaccept] tray empty; reinsert and repeat for new media generation");
cleanup:
    if (opened) {
        if (command("close acc", 0, 0)) errors++;
        before = count(); Sleep(100);
        if (count() != before) errors++;
    }
    if (effect) {
        if (saved_volume && waveOutSetVolume(effect, volume)) errors++;
        if (waveOutReset(effect)) errors++;
        if (prepared && waveOutUnprepareHeader(effect, &header, sizeof(header))) errors++;
        if (waveOutClose(effect)) errors++;
    }
    OutputDebugStringA(errors ? "[cdaccept] FAIL" : "[cdaccept] API PASS audible=operator-required");
    return errors;
#undef REQUIRE
}

#ifndef CD_ACCEPT_HOST
static uint32_t finished, result;
static DWORD W32API worker(void *window)
{
    result = cdaccept_run((uintptr_t)window);
    __atomic_store_n(&finished, 1, __ATOMIC_RELEASE);
    return result;
}
static LRESULT W32API proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == MM_MCINOTIFY) { cdaccept_notify((uint32_t)wp, (uint32_t)lp); return 0; }
    return DefWindowProcA(window, message, wp, lp);
}
void W32API entry(void)
{
    WNDCLASSA cls = {0}; cls.lpfnWndProc = proc; cls.lpszClassName = "CiukiCDAccept";
    cls.hInstance = GetModuleHandleA(0);
    if (!RegisterClassA(&cls)) ExitProcess(1);
    HWND window = CreateWindowExA(0, cls.lpszClassName, "CD audio acceptance", 0,
                                  0, 0, 1, 1, 0, 0, cls.hInstance, 0);
    if (!window) ExitProcess(1);
    HANDLE thread = CreateThread(0, 65536, worker, (void *)window, 0, 0);
    if (!thread) ExitProcess(1);
    while (!__atomic_load_n(&finished, __ATOMIC_ACQUIRE)) {
        MSG msg;
        while (PeekMessageA(&msg, window, 0, 0, 1)) DispatchMessageA(&msg);
        Sleep(2);
    }
    CloseHandle(thread); DestroyWindow(window); ExitProcess(result ? 1 : 0);
}
#endif
