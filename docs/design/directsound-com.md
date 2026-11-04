# DirectSound COM activation

Research checked 2026-11-03 for directive fx-beta-dsound-com.

Primary sources:

- [Microsoft DirectSound reference](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416960(v=vs.85)).
- [Microsoft IClassFactory](https://learn.microsoft.com/en-us/windows/win32/api/unknwn/nn-unknwn-iclassfactory): factories create uninitialized objects; server locks retain the server.
- Pinned Wine 10.0 (`config/wine-pin.json`, commit `b073859675060c9211fcbccfd90e4e87520dc2c2`): [class dispatch](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/dsound/dsound_main.c#L581), [playback construction and initialization](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/dsound/dsound.c#L903), [capture construction](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/dsound/capture.c#L1228), [GUIDs and interface aliases](https://github.com/wine-mirror/wine/blob/wine-10.0/include/dsound.h#L58). The tag is the repository's pinned release. These are behavioral references; no Wine implementation is copied.
- Windows 98 Resource Kit, chapter 12, `wrkc12_1.htm`, WDM Audio: shared mixing and native 32-bit simultaneous playback/capture. Local read-only text at `build/rskt` in the lead tree.

Repository comparison: DSOUND exported only the eight direct creation/enumeration functions. Playback Initialize always returned success, and creation exposed DS8 even for the older class. Capture Initialize always returned ALREADYINITIALIZED. Only the original playback CLSID was registered.

Decision: implement the four playback/capture classes over the existing process mixer. COM construction allocates no native device or worker; Initialize performs acquisition, can be retried after failure, and returns ALREADYINITIALIZED after success. Older playback objects reject IDirectSound8; capture8 shares the capture interface IID but permits capture-buffer8. Reject COM aggregation with CLASS_E_NOAGGREGATION. Count factories, server locks and live devices (buffers retain their device); include capture devices owned by WinMM in unload accounting. Keep the existing WinMM worker/module pin and process-detach cleanup policy, so DSOUND unload cannot terminate another WinMM producer. No replacement mixer or new panic path.

GetDeviceID and full-duplex import census is reported separately; optional APIs and their CLSID are not advertised by this change.

The older playback class still exposes Buffer8 on secondary buffers, matching
[Wine's buffer QueryInterface](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/dsound/buffer.c#L880);
the version check belongs to the device IID, not that buffer IID. Existing
persisted hives keep the repository's explicit no-reseeding policy; the three
new CLSIDs seed new hives. Upgrading an existing hive needs the lead's migration
policy, rather than restoring keys that a user may have deleted.

Optional import census: all `docs/design/win32-census/*.txt`, the provisional
research union `docs/design/research/win32-layer-2026-10-14.md`, and 22 local
reused DLLs in `build/win32/upper/pe` were inspected. The metadata union names
only `dsound.dll!DirectSoundCreate`; the reused DLLs have no DSOUND imports.
No GetDeviceID (ordinal 9) or DirectSoundFullDuplexCreate (ordinal 10) import
was observed. This is evidence for those available inventories, not for absent
original clients. Keep these optional APIs and FullDuplex COM outside this
implementation; expand only if a measured beta import requires them.

Host COM coverage must exercise both failed native acquisition and successful
initialization through the production OLE32, DSOUND and WinMM PEs.
[Microsoft's Initialize contract](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418047(v=vs.85))
requires explicit Initialize after CoCreateInstance, with DS_OK on success.
The H1 game adapter supplies worker threads; the audio-only fixture supplies
a simulated native `/dev/audio` behind its confined syscall trap. The success
route requires nonzero playback PCM, both capture classes starting/stopping,
and balanced native descriptor opens/closes, in addition to the shared probe's
IID, aggregation, initialization and unload assertions. A permanently failing
Initialize therefore fails the success route. This is host integration
coverage, not physical device or audible-output qualification.
