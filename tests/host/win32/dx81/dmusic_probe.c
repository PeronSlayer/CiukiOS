/* fx-dxextras: host-only probe of DirectMusic with the CiukiOS General MIDI
 * collection on the H1 runtime (tests/host/win32/dx81/test_dx81.py). Never
 * staged in an image.
 *
 * It asks the DirectMusic loader for GUID_DefaultGMCollection (Wine 10.0
 * dmloader resolves it through HKLM\Software\Microsoft\DirectMusic
 * GMFilePath, which the w32srv defaults seed), enumerates its instruments,
 * loads a Standard MIDI File by its full path as a segment, connects its band
 * track to that collection, initialises a performance on the default
 * DirectSound device (InitAudio), downloads the segment's instruments to the
 * dmsynth port and plays it. The test reads the CiukiOS audio path model's
 * report (tests/host/win32/audio/h1_audio.c) for nonzero PCM.
 *
 * Wine 10.0 refuses the same file given as DMUS_OBJ_MEMORY: the loader's
 * resource stream returns E_FAIL for a read past the end (dmloader
 * loaderstream.c IDirectMusicLoaderResourceStream_IStream_Read), and the MIDI
 * parser's end-of-file probe for another MTrk then fails the load (dmime
 * midi.c midi_parser_parse); the file stream returns S_FALSE there. The
 * probe records that upstream behaviour as "memory-segment".
 *
 * Before DirectMusic starts, the probe asks the CiukiOS DirectSound for what
 * Wine 10.0's synth sink asks of it (dmsynth synthsink.c: a
 * DSBCAPS_CTRLPOSITIONNOTIFY buffer and BUFFER_SUBDIVISIONS = 100
 * notification positions; dsound.h allows up to DSBNOTIFICATIONS_MAX =
 * 100000). Without them the sink renders its first subdivision only, the
 * looping buffer repeats it, and the sink's teardown (performance Release ->
 * port Release -> synth_sink_deactivate -> synth_sink_wait_play_end) waits
 * for a notification forever. fx-dsnotify: DirectSound accepts them and the
 * probe releases the performance; only a DirectSound that refuses them
 * leaves it to ExitProcess (reported). Argument "notify": the 100, 64 and
 * DSBNOTIFICATIONS_MAX checks alone.
 *
 * Argument "absent": negative control run without the collection file; the
 * loader must refuse the default collection. Results are printed as
 * "DMUS <item> hr=<hr> [count=<n>]" lines.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
typedef unsigned long DWORD;
typedef int BOOL;
typedef long HRESULT;
typedef void *HANDLE;
typedef void *HMODULE;
typedef struct { unsigned long d1; unsigned short d2, d3; unsigned char d4[8]; } GUID;
#define API __declspec(dllimport) __stdcall
API HMODULE LoadLibraryA(const char *);
API void *GetProcAddress(HMODULE, const char *);
API HANDLE GetStdHandle(DWORD);
API BOOL WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
API void Sleep(DWORD);
API DWORD GetTickCount(void);
API HANDLE CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
API BOOL CloseHandle(HANDLE);
API HANDLE CreateEventA(void *, BOOL, BOOL, const char *);
API char *GetCommandLineA(void);
API void ExitProcess(unsigned);

typedef struct com { void **vtbl; } com;
typedef DWORD (__stdcall *release_t)(com *);
typedef HRESULT (__stdcall *init_t)(void *);
typedef void (__stdcall *uninit_t)(void);
typedef HRESULT (__stdcall *create_t)(const GUID *, void *, DWORD, const GUID *, void **);

/* dmusici.h struct _DMUS_OBJECTDESC (MSVC layout, 848 bytes on i386). */
typedef struct {
    DWORD dwSize, dwValidData;
    GUID guidObject, guidClass;
    DWORD ftDate[2], vVersion[2];
    unsigned short wszName[64], wszCategory[64], wszFileName[260];
    long long llMemLength;
    const unsigned char *pbMemData;
    void *pStream;
} DMUS_OBJECTDESC;
_Static_assert(sizeof(DMUS_OBJECTDESC) == 848, "DMUS_OBJECTDESC layout");
#define DMUS_OBJ_OBJECT 0x001
#define DMUS_OBJ_CLASS 0x002
#define DMUS_OBJ_FILENAME 0x010
#define DMUS_OBJ_FULLPATH 0x020
#define DMUS_OBJ_MEMORY 0x400
#define DMUS_APATH_SHARED_STEREOPLUSREVERB 1
#define DMUS_AUDIOF_ALL 0x3f
#define DMUS_SEG_ALLTRACKS 0x80000000u

/* Vtable slots, counted from Wine 10.0 include/dmusici.h and dmusicc.h. */
enum { LOADER_GET_OBJECT = 3, COLLECTION_ENUM_INSTRUMENT = 4, SEGMENT_SET_PARAM = 19, SEGMENT_DOWNLOAD = 29,
       SEGMENT_UNLOAD = 30, PERFORMANCE_IS_PLAYING = 14, PERFORMANCE_CLOSE_DOWN = 38,
       PERFORMANCE_INIT_AUDIO = 44, PERFORMANCE_PLAY_SEGMENT_EX = 45, PERFORMANCE_STOP_EX = 46 };

static const GUID CLSID_DirectMusicLoader_ = {0xd2ac2892, 0xb39b, 0x11d1, {0x87, 0x04, 0x00, 0x60, 0x08, 0x93, 0xb1, 0xbd}};
static const GUID CLSID_DirectMusicPerformance_ = {0xd2ac2881, 0xb39b, 0x11d1, {0x87, 0x04, 0x00, 0x60, 0x08, 0x93, 0xb1, 0xbd}};
static const GUID CLSID_DirectMusicSegment_ = {0xd2ac2882, 0xb39b, 0x11d1, {0x87, 0x04, 0x00, 0x60, 0x08, 0x93, 0xb1, 0xbd}};
static const GUID CLSID_DirectMusicCollection_ = {0x480ff4b0, 0x28b2, 0x11d1, {0xbe, 0xf7, 0x00, 0xc0, 0x4f, 0xbf, 0x8f, 0xef}};
static const GUID GUID_DefaultGMCollection_ = {0xf17e8673, 0xc3b4, 0x11d1, {0x87, 0x0b, 0x00, 0x60, 0x08, 0x93, 0xb1, 0xbd}};
static const GUID GUID_ConnectToDLSCollection_ = {0x1db1ae6b, 0xe92e, 0x11d1, {0xa8, 0xc5, 0x00, 0xc0, 0x4f, 0xa3, 0x72, 0x6e}};
static const GUID IID_IDirectMusicLoader8_ = {0x19e7c08c, 0x0a44, 0x4e6a, {0xa1, 0x16, 0x59, 0x5a, 0x7c, 0xd5, 0xde, 0x8c}};
static const GUID IID_IDirectMusicPerformance8_ = {0x679c4137, 0xc62e, 0x4147, {0xb2, 0xb4, 0x9d, 0x56, 0x9a, 0xcb, 0x25, 0x4c}};
static const GUID IID_IDirectMusicSegment8_ = {0xc6784488, 0x41a3, 0x418f, {0xaa, 0x15, 0xb3, 0x50, 0x93, 0xba, 0x42, 0xd4}};
static const GUID IID_IDirectMusicCollection_ = {0xd2ac287c, 0xb39b, 0x11d1, {0x87, 0x04, 0x00, 0x60, 0x08, 0x93, 0xb1, 0xbd}};

/* Standard MIDI File, format 0, 96 ticks per quarter note: program change
 * to GM program 1 (Acoustic Grand Piano) on channel 1, C4 and C5 held for
 * two quarter notes (one second at the default 120 BPM), end of track. */
static const unsigned char midi[] = {
    'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96,
    'M', 'T', 'r', 'k', 0, 0, 0, 24,
    0x00, 0xc0, 0x00,
    0x00, 0x90, 60, 100,
    0x00, 0x90, 72, 100,
    0x81, 0x40, 0x80, 60, 64,
    0x00, 0x80, 72, 64,
    0x00, 0xff, 0x2f, 0x00};
_Static_assert(sizeof(midi) == 14 + 8 + 24, "MTrk length");

static HANDLE out;

/* The compiler lowers the descriptor initialisers to these (no CRT linked). */
void *memcpy(void *d, const void *s, unsigned n)
{
    unsigned char *x = d;
    const unsigned char *y = s;
    while (n--) *x++ = *y++;
    return d;
}
void *memset(void *d, int c, unsigned n)
{
    unsigned char *x = d;
    while (n--) *x++ = (unsigned char)c;
    return d;
}

static void put(const char *s)
{
    DWORD n = 0, done;
    while (s[n]) n++;
    WriteFile(out, s, n, &done, 0);
}
static void hex(DWORD v)
{
    char b[11] = "0x";
    for (int i = 0; i < 8; i++) b[2 + i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
    b[10] = 0;
    put(b);
}
static void report(const char *item, HRESULT hr)
{
    put("DMUS ");
    put(item);
    put(" hr=");
    hex((DWORD)hr);
    put("\n");
}
static void release(com *o) { ((release_t)o->vtbl[2])(o); }

/* What dmsynth's sink asks of DirectSound (Wine 10.0 synthsink.c
 * synth_sink_create_buffer / synth_sink_render_thread). */
static const GUID IID_IDirectSoundNotify_ = {0xb0210783, 0x89cd, 0x11d0, {0xaf, 0x08, 0x00, 0xa0, 0xc9, 0x25, 0xcd, 0x16}};
static HRESULT dsound_notify_positions(DWORD positions)
{
    HMODULE ds = LoadLibraryA("dsound.dll");
    HRESULT (__stdcall *create)(const GUID *, com **, void *) =
        ds ? (HRESULT (__stdcall *)(const GUID *, com **, void *))GetProcAddress(ds, "DirectSoundCreate") : 0;
    com *dsound = 0, *buffer = 0, *notify = 0;
    HRESULT hr = create ? create(0, &dsound, 0) : -1;
    if (hr || !dsound) return hr ? hr : -1;
    hr = ((HRESULT (__stdcall *)(com *, void *, DWORD))dsound->vtbl[6])(dsound, 0, 2 /* DSSCL_PRIORITY */);
    struct { unsigned short tag, channels; DWORD rate, bytes_per_second; unsigned short align, bits, extra; } format =
        {1, 2, 22050, 88200, 4, 16, 0};
    /* One frame per position when there are more positions than fit. */
    struct { DWORD size, flags, bytes, reserved; void *format; GUID algorithm; } desc =
        {36, 0x100 | 0x8000 | 0x10000, positions > 100 ? positions * 4 : 88000, 0, &format, {0}};
    if (!hr)
        hr = ((HRESULT (__stdcall *)(com *, void *, com **, void *))dsound->vtbl[3])(dsound, &desc, &buffer, 0);
    if (!hr && buffer)
        hr = ((HRESULT (__stdcall *)(com *, const GUID *, void **))buffer->vtbl[0])(buffer, &IID_IDirectSoundNotify_,
                                                                                    (void **)&notify);
    HANDLE event = CreateEventA(0, 0, 0, 0);
    static struct { DWORD offset; HANDLE event; } table[100000];
    for (DWORD i = 0; i < positions && i < 100000; i++) {
        table[i].offset = i * (desc.bytes / positions);
        table[i].event = event;
    }
    if (!hr && notify)
        hr = ((HRESULT (__stdcall *)(com *, DWORD, void *))notify->vtbl[3])(notify, positions, table);
    if (notify) release(notify);
    if (buffer) release(buffer);
    release(dsound);
    if (event) CloseHandle(event);
    return hr;
}
/* fx-dsnotify: wait MS of real time. The H1 model returns a main thread's
 * Sleep after at most 10 ms (tests/host/win32/installers/h1_game.c,
 * W32_WAIT without handles), which cut the performance to a few hundredths
 * of a second; GetTickCount is real time on CiukiOS, Windows and H1. */
static void wait_ms(DWORD ms)
{
    DWORD start = GetTickCount();
    while (GetTickCount() - start < ms) Sleep(10);
}
static void count(const char *item, DWORD refs)
{
    /* The item names the call that just returned; "release-*" lines are
     * preceded by a "DMUS begin <item>" marker so a hang inside it is visible. */
    put("DMUS ");
    put(item);
    put(" refs=");
    hex(refs);
    put("\n");
}

void __stdcall entry(void)
{
    out = GetStdHandle((DWORD)-11);
    const char *p = GetCommandLineA();
    int absent = 0, notify_only = 0;
    for (; *p; p++) {
        if (p[0] == 'a' && p[1] == 'b' && p[2] == 's' && p[3] == 'e' && p[4] == 'n' && p[5] == 't') absent = 1;
        if (p[0] == 'n' && p[1] == 'o' && p[2] == 't' && p[3] == 'i' && p[4] == 'f' && p[5] == 'y') notify_only = 1;
    }
    HRESULT notified = dsound_notify_positions(100);
    report("dsound-notify-100", notified);
    if (notify_only) {
        report("dsound-notify-64", dsound_notify_positions(64));
        report("dsound-notify-100000", dsound_notify_positions(100000));
        put("DMUS DONE\n");
        ExitProcess(0);
    }
    HMODULE ole = LoadLibraryA("ole32.dll");
    init_t co_init = ole ? (init_t)GetProcAddress(ole, "CoInitialize") : 0;
    create_t co_create = ole ? (create_t)GetProcAddress(ole, "CoCreateInstance") : 0;
    uninit_t co_uninit = ole ? (uninit_t)GetProcAddress(ole, "CoUninitialize") : 0;
    if (!co_init || !co_create || !co_uninit) {
        put("DMUS ole32 missing\n");
        ExitProcess(2);
    }
    report("CoInitialize", co_init(0));
    com *loader = 0, *collection = 0, *segment = 0, *performance = 0;
    HRESULT hr = co_create(&CLSID_DirectMusicLoader_, 0, 1, &IID_IDirectMusicLoader8_, (void **)&loader);
    report("loader", hr);
    if (!loader) ExitProcess(3);
    typedef HRESULT (__stdcall *get_object_t)(com *, DMUS_OBJECTDESC *, const GUID *, void **);
    get_object_t get_object = (get_object_t)loader->vtbl[LOADER_GET_OBJECT];

    /* The default GM collection, as a game asks for it. */
    DMUS_OBJECTDESC desc = {.dwSize = sizeof(desc), .dwValidData = DMUS_OBJ_OBJECT | DMUS_OBJ_CLASS,
                            .guidObject = GUID_DefaultGMCollection_, .guidClass = CLSID_DirectMusicCollection_};
    hr = get_object(loader, &desc, &IID_IDirectMusicCollection_, (void **)&collection);
    report(absent ? "absent-collection" : "collection", hr);
    if (collection) {
        typedef HRESULT (__stdcall *enum_t)(com *, DWORD, DWORD *, unsigned short *, DWORD);
        enum_t enumerate = (enum_t)collection->vtbl[COLLECTION_ENUM_INSTRUMENT];
        DWORD count = 0, melodic = 0, drums = 0, patch;
        unsigned short name[64];
        while (count < 100000 && enumerate(collection, count, &patch, name, 64) == 0) {
            if (patch & 0x80000000u) drums++;
            else if (!(patch & 0x7f7f00u)) melodic++;
            count++;
        }
        put("DMUS instruments count=");
        hex(count);
        put(" bank0=");
        hex(melodic);
        put(" drums=");
        hex(drums);
        put("\n");
    }
    if (absent || !collection) goto done;

    /* Upstream behaviour: a Standard MIDI File as DMUS_OBJ_MEMORY. */
    DMUS_OBJECTDESC memory = {.dwSize = sizeof(memory), .dwValidData = DMUS_OBJ_CLASS | DMUS_OBJ_MEMORY,
                              .guidClass = CLSID_DirectMusicSegment_, .llMemLength = sizeof(midi), .pbMemData = midi};
    report("memory-segment", get_object(loader, &memory, &IID_IDirectMusicSegment8_, (void **)&segment));
    if (segment) {
        release(segment);
        segment = 0;
    }
    /* The same file by its full path becomes a segment (Wine 10.0 dmime
     * midi.c: program changes become band track entries). */
    static const char path[] = "C:\\WINDOWS\\TEMP\\ciukigm.mid";
    HANDLE f = CreateFileA(path, 0x40000000 /* GENERIC_WRITE */, 0, 0, 2 /* CREATE_ALWAYS */, 0x80, 0);
    DWORD written = 0;
    report("write-midi", f != (HANDLE)-1 && WriteFile(f, midi, sizeof(midi), &written, 0) && written == sizeof(midi)
                             ? 0 : -1);
    if (f != (HANDLE)-1) CloseHandle(f);
    DMUS_OBJECTDESC file = {.dwSize = sizeof(file), .dwValidData = DMUS_OBJ_CLASS | DMUS_OBJ_FILENAME | DMUS_OBJ_FULLPATH,
                            .guidClass = CLSID_DirectMusicSegment_};
    for (unsigned i = 0; path[i]; i++) file.wszFileName[i] = (unsigned char)path[i];
    report("segment", get_object(loader, &file, &IID_IDirectMusicSegment8_, (void **)&segment));
    if (!segment) goto done;
    typedef HRESULT (__stdcall *set_param_t)(com *, const GUID *, DWORD, DWORD, long, void *);
    report("connect", ((set_param_t)segment->vtbl[SEGMENT_SET_PARAM])(segment, &GUID_ConnectToDLSCollection_,
                                                                         0xffffffffu, DMUS_SEG_ALLTRACKS, 0, collection));
    report("performance", co_create(&CLSID_DirectMusicPerformance_, 0, 1, &IID_IDirectMusicPerformance8_,
                                     (void **)&performance));
    if (!performance) goto done;
    typedef HRESULT (__stdcall *init_audio_t)(com *, void **, void **, void *, DWORD, DWORD, DWORD, void *);
    hr = ((init_audio_t)performance->vtbl[PERFORMANCE_INIT_AUDIO])(performance, 0, 0, 0,
                                                                   DMUS_APATH_SHARED_STEREOPLUSREVERB, 64,
                                                                   DMUS_AUDIOF_ALL, 0);
    report("InitAudio", hr);
    if (hr) goto close;
    typedef HRESULT (__stdcall *download_t)(com *, com *);
    report("download", ((download_t)segment->vtbl[SEGMENT_DOWNLOAD])(segment, performance));
    typedef HRESULT (__stdcall *play_t)(com *, com *, void *, void *, DWORD, long long, void **, void *, void *);
    report("play", ((play_t)performance->vtbl[PERFORMANCE_PLAY_SEGMENT_EX])(performance, segment, 0, 0, 0, 0, 0, 0, 0));
    wait_ms(300);
    typedef HRESULT (__stdcall *is_playing_t)(com *, com *, void *);
    report("playing", ((is_playing_t)performance->vtbl[PERFORMANCE_IS_PLAYING])(performance, segment, 0));
    wait_ms(1700);
    typedef HRESULT (__stdcall *stop_t)(com *, com *, long long, DWORD);
    report("stop", ((stop_t)performance->vtbl[PERFORMANCE_STOP_EX])(performance, 0, 0, 0));
    report("unload", ((download_t)segment->vtbl[SEGMENT_UNLOAD])(segment, performance));
close:
    report("CloseDown", ((HRESULT (__stdcall *)(com *))performance->vtbl[PERFORMANCE_CLOSE_DOWN])(performance));
done:
    /* A DirectSound that refuses the positions (the defect) would hang the
     * release below: report it instead, so the test fails on the missing
     * "release-performance" line rather than at its timeout. */
    if (performance && notified) {
        put("DMUS skip release-performance (DirectSound refused the synth sink's notification positions)\n");
        performance = 0;
    }
    if (performance) {
        put("DMUS begin release-performance\n");
        count("release-performance", ((release_t)performance->vtbl[2])(performance));
    }
    if (segment) {
        put("DMUS begin release-segment\n");
        count("release-segment", ((release_t)segment->vtbl[2])(segment));
    }
    if (collection) {
        put("DMUS begin release-collection\n");
        count("release-collection", ((release_t)collection->vtbl[2])(collection));
    }
    put("DMUS begin release-loader\n");
    count("release-loader", ((release_t)loader->vtbl[2])(loader));
    co_uninit();
    put("DMUS CoUninitialize\n");
    put("DMUS DONE\n");
    ExitProcess(0);
}
