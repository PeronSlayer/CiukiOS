# fx-gap61 round 4 (w32r4): Windows 98 USER32, GDI32 and WINMM functions ported from Wine 10.0

Date: 2026-11-20. Lane `w32r4` (branch `wt/w32r4`). Follows the "Remaining" list of
`docs/validation/fx-gap61-w32exports.md`.

## Rule and method

A name is ported when (1) the Windows 98 SE DLL exports it and Windows 98 implements it (Platform SDK
"Requirements: Windows 98", Microsoft Learn function pages, 9x behaviour), (2) CiukiOS exported it only as a
W21 stub (`build/apps/win32/{user32,gdi32,winmm.dll}-coverage.json` of the tree before the change, crossed
with `config/win98-exports.json`), and (3) Wine 10.0 implements it (`build/external/wine-10.0/dlls/user32`,
`dlls/win32u`, `dlls/gdi32`, `dlls/winmm`). A name Wine lists as `stub` in its `.spec`, or implements as a
FIXME placeholder (failure, or success without effect), is not implemented by Wine and stays a typed W21
stub. Each port follows the Wine function and is adapted onto the CiukiOS USER/GDI/WINMM internals; every
ported name moved to `IMPL` in `scripts/win32/win98_exports.py`, and `scripts/win32/user32.py` now fails a
build that lacks an `IMPL` USER32 name, as `gdi32.py` and `audio.py` already did.

Before: USER32 156, GDI32 61, WINMM 25 W21 names (Windows 98 export names). After round 1: USER32 106, GDI32 34,
WINMM 8; after round 2: USER32 96, GDI32 30 (pfnRealizePalette and pfnSelectPalette left with the lead's change of the nonreturning
internals), WINMM 8 (`scripts/win32/builtins.py` coverage).

## USER32 (`sdk/win32/user32/w32r4_ports.c`, `w32r4.h`)

| DLL | Function | Windows 98 behaviour/source | Wine 10.0 file:function | Status |
| --- | --- | --- | --- | --- |
| USER32 | GetCursorInfo | Windows 98 (Active Accessibility): screen cursor, CURSOR_SHOWING, position | win32u/input.c:NtUserGetCursorInfo | ported: cursor and show count of the foreground window's thread; while no window of the process is foreground (activation is the desktop's) the calling thread's state; position from GetCursorPos |
| USER32 | GetGUIThreadInfo | Windows 98: active, focus, capture, menu owner, move/size, caret of a thread (0 = foreground) | win32u/message.c:NtUserGetGUIThreadInfo | ported: thread record (active, focus), capture, `u32_menu_owner_tracking`, new `u32_move_size_window` (childframe.c move/size loop), caret via new `u32_caret_info` (classic.c); wrong cbSize -> FALSE/87; thread without USER state -> zeros and TRUE (Wine) |
| USER32 | GetTitleBarInfo | Windows 98: caption rectangle and button states | win32u/defwnd.c:NtUserGetTitleBarInfo | ported: inside rectangle from `u32_frame`, SM_CYCAPTION/SM_CYSMCAPTION, SM_CXSIZE; state rules as Wine |
| USER32 | GetScrollBarInfo | Windows 98: bar rectangle (screen), thumb, part states | win32u/scroll.c:NtUserGetScrollBarInfo, get_scroll_bar_info | ported (scroll.c `u32_scroll_bar_info` over its `measure`/`bar_rect`; SBM_GETSCROLLBARINFO for OBJID_CLIENT); pressed parts not reported (USER keeps no pressed part) |
| USER32 | FlashWindowEx | Windows 98: flash caption/taskbar button | win32u/window.c:NtUserFlashWindowEx (semi-stub) | ported: Wine validation (NULL 998, hwnd/cbSize 87); flash or FLASHW_STOP through FlashWindow (DESK_V3_FLASH); returns the previous state; uCount/dwTimeout not repeated (as Wine) |
| USER32 | SendMessageCallbackA/W | Windows 95/98: asynchronous send with result callback | user32/message.c:SendMessageCallbackA/W; win32u/message.c:send_message_callback, call_sendmsg_callback | ported: same thread runs and calls back at once; another thread: kernel `W32_MSG_START`, token kept per thread, polled (`W32_MSG_POLL_REPLY`) and called back from PeekMessage/GetMessage/WaitMessage (messages.c); GetMessage/WaitMessage wait in 10 ms slices only while a callback is pending; pointer messages -> 1159; HWND_BROADCAST to every top-level window; thread cleanup cancels pending sends |
| USER32 | InSendMessageEx | Windows 98: ISMEX_* flags of the current message | user32/message.c:InSendMessageEx | ported: ISMEX_NOSEND, ISMEX_SEND, ISMEX_REPLIED from the send frame; the kernel does not distinguish notify/callback deliveries, so they report ISMEX_SEND |
| USER32 | GetMessageExtraInfo / SetMessageExtraInfo | Windows 95/98 | user32/message.c | ported: new `struct u32_thread.message_extra`, cleared when a message is retrieved (CiukiOS input carries no hardware extra information) |
| USER32 | GetInputState | Windows 95/98: key or button input waiting | win32u/input.c:get_input_state | ported: queue status of the calling thread (W32_MSG_STATUS with its own tid, which does not consume the changed bits), QS_KEY \| QS_MOUSEBUTTON |
| USER32 | SetMessageQueue | Windows 95/98 | user32/message.c:SetMessageQueue | ported: TRUE (queues grow as needed) |
| USER32 | BroadcastSystemMessageA/W, BroadcastSystemMessage | Windows 95/98: broadcast to applications | user32/message.c:BroadcastSystemMessageExW, bcast_childwindow | ported: Wine flag mask (87), BSF_QUERY via SendMessageTimeout 2000 ms with the hang flags and BROADCAST_QUERY_DENY, BSF_POSTMESSAGE, else SendNotifyMessage, BSF_IGNORECURRENTTASK; one window station/desktop, so ALLDESKTOPS/ALLCOMPONENTS = EnumWindows; `BroadcastSystemMessage` is an alias of the A form (Wine spec) |
| USER32 | EnumPropsA/W, EnumPropsExA/W | Windows 95/98 | user32/property.c:EnumPropsExA/W | ported over a snapshot of the window's property list (a callback may remove properties); -1 without properties, else the last callback result; a property set by atom passes the atom (Microsoft "EnumPropsEx"; Wine passes the atom name) |
| USER32 | GetWindowModuleFileNameA/W | Windows 98 | user32/win.c:GetWindowModuleFileNameA/W | ported: KERNEL32 GetModuleFileNameA of the window's instance; other processes' windows -> 1400; W widens the ANSI result |
| USER32 | RealGetWindowClass | Windows 98 export name of RealGetWindowClassA | user32.spec alias | alias (ALIASES) |
| USER32 | RealChildWindowFromPoint | Windows 98 | win32u/window.c:NtUserRealChildWindowFromPoint | ported: ChildWindowFromPointEx(CWP_SKIPTRANSPARENT \| CWP_SKIPINVISIBLE) |
| USER32 | GetClassWord / SetClassWord | Windows 95/98 | win32u/class.c:get_class_word, NtUserSetClassWord | ported: class extra WORD, 1413 past cbClsExtra, negative index -> Get/SetClassLongA |
| USER32 | MenuItemFromPoint | Windows 98 | win32u/menu.c:NtUserMenuItemFromPoint, find_item_by_coords | ported: item rectangles of `u32_menu_item_rect` (menu bar of the window that has the menu, or an open popup level); -1 outside or for a bad menu |
| USER32 | DrawCaption, DrawCaptionTempA/W | Windows 95/98 | user32/nonclient.c:DrawCaption, DrawCaptionTempA; win32u/defwnd.c:NtUserDrawCaptionTemp, draw_caption_bar | ported: band (solid, or DC_GRADIENT in CiukiOS's 16 strips), DC_INBUTTON face with the 55AA pattern, small icon, text in the SPI_GETNONCLIENTMETRICS caption font; returns nonzero (Microsoft; Wine returns FALSE) |
| USER32 | ChangeMenuA/W | Windows 95/98 | user32/menu.c:ChangeMenuA/W | ported (Append/Delete/Modify/Remove/Insert) |
| USER32 | SwapMouseButton | Windows 95/98 | user32/sysparams.c:SwapMouseButton | ported: previous SM_SWAPBUTTON, SPI_SETMOUSEBUTTONSWAP |
| USER32 | TileChildWindows / CascadeChildWindows | Windows 95/98 | user32/mdi.c | ported: CiukiOS TileWindows/CascadeWindows of the parent |
| USER32 | LookupIconIdFromDirectory(Ex) | Windows 95/98 | user32/cursoricon.c:LookupIconIdFromDirectoryEx, CURSORICON_FindBestIcon/Cursor | ported exactly (closest size then depth to the display's BITSPIXEL or 1 for LR_MONOCHROME; cursors largest-not-larger then smallest-larger) |
| USER32 | EnumDisplayDevicesA | Windows 98 | user32/sysparams.c:EnumDisplayDevicesA | ported: DISPLAY_DEVICEW narrowed; DeviceID/DeviceKey only within cb |
| USER32 | EnumDisplaySettingsExA | Windows 98 | user32/sysparams.c:EnumDisplaySettingsExA | ported: DEVMODEW answer narrowed, dmSize 124 |
| USER32 | ChangeDisplaySettingsExA | Windows 98 | user32/sysparams.c:ChangeDisplaySettingsExA; gdi32/dc.c:GdiConvertToDevmodeW | ported: DEVMODEA widened (names, +32/+64 moves, driver extra), then ChangeDisplaySettingsExW; dmSize below dmFields reports success (Wine, tested on Windows by Wine's monitor.c) |
| USER32 | AnimateWindow | Windows 98 | user32/win.c:AnimateWindow (partial) | ported: Wine's show/hide without the animation, 87 when already in the state |
| USER32 | SwitchToThisWindow | Windows 95/98 | user32/win.c | ported |
| USER32 | Get/SetInternalWindowPos | Windows 95/98 | win32u/window.c:NtUserGet/SetInternalWindowPos | ported: GetWindowPlacement; set keeps the restored rectangle of a minimized/maximized window or moves a normal one; no separate minimized position (the desktop places icons) |
| USER32 | SetWindowsHookW | Windows 95/98 export | user32/hook.c:SetWindowsHookW | ported: SetWindowsHookExW of the calling thread |
| USER32 | EditWndProc | Windows 95/98 export (EDIT class procedure) | user32/winproc.c:EditWndProcA | ported: the registered EDIT class procedure |
| USER32 | PaintDesktop / SetDeskWallpaper | Windows 95/98 | user32/desktop.c | ported: COLOR_BACKGROUND brush over the desktop client area (the native desktop draws the wallpaper; USER has no wallpaper bitmap); SPI_SETDESKWALLPAPER |
| USER32 | GetKBCodePage, SetLastErrorEx | Windows 95/98 | user32/input.c, user32/misc.c | ported (GetOEMCP; SetLastError) |
| USER32 | CallMsgFilter | Windows 98 export name | user32.spec -> NtUserCallMsgFilter | alias of CallMsgFilterA |
| USER32 | SetSystemCursor | Windows 98 | user32/cursoricon.c: FIXME, returns TRUE | typed stub: not implemented by Wine |
| USER32 | AlignRects, BlockInput, GetAltTabInfo, GetGuiResources, UnloadKeyboardLayout, SetSysColorsTemp, SetDebugErrorLevel, WINNLSEnableIME/GetEnableStatus/GetIMEHotkey, SendIMEMessageExA/W | various | user32/misc.c, input.c, resource.c, sysparams.c: FIXME placeholders | typed stubs: not implemented by Wine |
| USER32 | DrawFrame, EndTask, IsHungThread, GetMouseMovePoints | | user32.spec `stub` / absent | typed stubs: not implemented by Wine |
| USER32 | CharNextExW / CharPrevExW | Windows 98 stub (no code page for Unicode) | user32/lstr.c: return NULL by design | unchanged typed stub (same NULL answer) |
| USER32 | ShowWindowAsync, GetShellWindow, SetShellWindow, Get/SetProcessDefaultLayout, DrawMenuBarTemp, desktops, window stations, user-object security, device notifications, DdeImpersonateClient, ImpersonateDdeClientWindow, DdeSetQualityOfService, logon/system-thread internals | NT/2000 functions Windows 98 exports but does not implement | — | typed stubs (Windows 98 does not implement them) |
| USER32 | RegisterHotKey / UnregisterHotKey | Windows 95/98 | win32u/input.c (server hot keys) | ported in round 2 (below) |
| USER32 | AttachThreadInput | Windows 95/98 | win32u/input.c:NtUserAttachThreadInput (shared input state) | typed stub, see round 2 (below) |
| USER32 | DdeAbandonTransaction, DdeAddData, DdeConnectList, DdeDisconnectList, DdeEnableCallback, DdeKeepStringHandle, DdePostAdvise, DdeQueryConvInfo, DdeQueryNextServer, DdeReconnect, DdeSetUserHandle | Windows 95/98 DDEML | user32/dde_client.c, dde_server.c, dde_misc.c | 8 ported in round 2; DdeConnectList, DdeQueryNextServer, DdeDisconnectList are Wine FIXME placeholders (below) |
| USER32 | DragObject | Windows 95/98 (undocumented File Manager drag protocol) | win32u/defwnd.c:NtUserDragObject | typed stub: Wine 10.0 NtUserDragObject is a FIXME placeholder (round 2) |

## GDI32 (`sdk/win32/gdi32/w32r4.c`, `metafile.c`, `upper.c`)

| DLL | Function | Windows 98 behaviour/source | Wine 10.0 file:function | Status |
| --- | --- | --- | --- | --- |
| GDI32 | CombineTransform | XFORM product (Windows 95/98) | dlls/gdi32/objects.c:CombineTransform | ported: Wine's terms, aliasing allowed, NULL -> FALSE; IEEE single arithmetic on the bits (no FPU), one round-to-nearest-even |
| GDI32 | GetCharWidthFloatW, GetCharABCWidthsFloatW | Windows 95/98 | dlls/gdi32/text.c | ported: integer widths as FLOAT, as GetCharWidthFloatA |
| GDI32 | AddFontResourceW, RemoveFontResourceW, CreateScalableFontResourceW | Windows 95/98 | dlls/gdi32/text.c | ported: names to code page 1252, A functions |
| GDI32 | EnumFontsW | Windows 95/98 | dlls/gdi32/text.c:EnumFontsW | ported (upper.c): EnumFontsA list through the LOGFONTW/TEXTMETRICW thunk |
| GDI32 | GetKerningPairsW; GetKerningPairs, GetGlyphOutline | Windows 95/98 | dlls/gdi32/font.c; gdi32.spec aliases | ported; the two undecorated names are aliases (ALIASES['gdi32.dll']) |
| GDI32 | GetOutlineTextMetricsW | Windows 95/98 | dlls/gdi32/text.c, win32u NtGdiGetOutlineTextMetricsInternalW | ported (size query, partial buffer as Wine) |
| GDI32 | GetCharacterPlacementA | Windows 95/98 | dlls/gdi32/text.c | ported via GetCharacterPlacementW |
| GDI32 | PolyTextOutA/W | Windows 95/98 | dlls/gdi32/text.c | ported (ExtTextOut loop) |
| GDI32 | GetRasterizerCaps | Windows 95/98 | win32u/font.c:NtGdiGetRasterizerCaps | ported (TT_AVAILABLE \| TT_ENABLED) |
| GDI32 | SetICMMode, EnumICMProfilesA/W | Windows 98 ICM 2.0 | dlls/gdi32/dc.c, icm.c | ported with Wine semantics (no colour transform; the sRGB profile) |
| GDI32 | CreateDIBPatternBrush | Windows 95/98 | dlls/gdi32/objects.c | ported (GlobalLock + CreateDIBPatternBrushPt) |
| GDI32 | GdiGetBatchLimit | Windows 95/98 | dlls/gdi32/objects.c | ported (1) |
| GDI32 | GetMetaFileA/W, GetEnhMetaFileDescriptionA/W, GetEnhMetaFilePaletteEntries, EnumEnhMetaFile, PlayEnhMetaFileRecord | Windows 95/98 | dlls/gdi32/metafile.c, enhmetafile.c | ported onto the CiukiOS metafile player |
| GDI32 | CancelDC, CreateColorSpaceA, Get/SetColorSpace, GetLogColorSpaceA/W, SetICMProfileA/W, UpdateICMRegKeyA/W, EnableEUDC, SetMagicColors | various | FIXME placeholders in Wine | typed stubs: not implemented by Wine |
| GDI32 | FixBrushOrgEx | Platform SDK: does nothing, returns FALSE | dlls/gdi32/dc.c | typed stub: Windows 98 does not implement it (FALSE is the documented answer) |
| GDI32 | SetLayout | mirroring only on the Arabic/Hebrew editions | dlls/gdi32/dc.c, win32u | typed stub (GDI_ERROR), see round 2 |
| GDI32 | GetMetaRgn / SetMetaRgn | Windows 95/98 | dlls/gdi32/dc.c, win32u/clipping.c | ported in round 2 (below) |

## WINMM (`sdk/win32/audio`)

| DLL | Function | Windows 98 behaviour/source | Wine 10.0 file:function | Status |
| --- | --- | --- | --- | --- |
| WINMM | mmioInstallIOProcA/W, mmioSendMessage, mmioSetBuffer, mmioRenameA/W | Windows 95/98 MMIO | dlls/winmm/mmio.c | ported (mmio.c): Wine's buffered engine for handles opened through an application I/O procedure; DOS/memory files without one keep the CiukiOS engine; two Wine bugs not copied (mmioRenameA "+element" procedure, temporary procedure removal) |
| WINMM | DriverCallback, GetDriverFlags | Windows 95/98 installable drivers | dlls/winmm/driver.c | ported (new drvcall.c; drivers.c) |
| WINMM | mciGetDriverData, mciSetDriverData, mciDriverNotify, mciDriverYield | Windows 95/98 MCI drivers | dlls/winmm/mci.c | ported (mci.c, `struct mci_device.driver_data`) |
| WINMM | mciLoadCommandResource, mciFreeCommandResource | Windows 95/98 | dlls/winmm/mci.c | ported (new mcicmd.c, bounded by SizeofResource); the string parser keeps its built-in tables (no installable MCI driver host) |
| WINMM | midiOutMessage, midiInMessage, midiStreamPosition | Windows 95/98 | dlls/winmm/winmm.c, lolvldrv.c | ported (midi.c, wave.c): driver messages mapped onto the CiukiOS MIDI functions; no MIDI input handle exists (INVALHANDLE); stream position on the mixer clock |
| WINMM | midiConnect / midiDisconnect, midiOutCachePatches / midiOutCacheDrumPatches | Windows 98 | dlls/winmm/winmm.c: FIXME | typed stubs: not implemented by Wine |
| WINMM | mmioInstallIOProc16, winmmf_ThunkData32, winmmsl_ThunkData32 | 16-bit thunk glue | — | unchanged (no prototype) |

## Decisions

- Float maths in GDI32: the FPU audit rule is unchanged and green (`gdi32-audit.json`
  `fpu_simd_instructions: []`). CombineTransform computes Wine's expression on the IEEE binary32 bits
  (exact products, one rounding); it is the correctly rounded value, which an x87 evaluation misses by one
  ulp on about 1 term in 2.4 million (double rounding). Float widths are integer-to-FLOAT conversions.
- Round 1 needed no desktop protocol message (FlashWindowEx uses DESK_V3_FLASH, SwapMouseButton and SetDeskWallpaper
  SystemParametersInfo); round 2 uses 124/125 for the hot keys, 126-127 stay free.
- SendMessageCallback to another thread uses the kernel's existing started-send records (W32_MSG_START /
  W32_MSG_POLL_REPLY); the kernel is unchanged. A reply wakes no queue, so GetMessage and WaitMessage wait
  in 10 ms slices only while the thread has an unanswered callback send.
- Shared USER files received only seams: `internal.h` (`message_extra`, callback declarations),
  `messages.c` (callback delivery in peek_message/GetMessageA/WaitMessage, extra-info reset),
  `runtime.c` (cleanup), `classic.c` (`u32_caret_info`), `childframe.c` (`u32_move_size_window`),
  `scroll.c` (`u32_scroll_bar_info`, SBM_GETSCROLLBARINFO).
- Where Microsoft's documented Windows behaviour and Wine differ, the Windows behaviour is kept and recorded
  (EnumPropsEx atoms, DrawCaption return value, GetCursorInfo/GetGUIThreadInfo adapted to desktop-owned
  activation).

## Tests

- USER32: `tests/host/win32/user32/w32r4_test.inc` (`test_w32r4`, run by the production fixture
  `test_production_user32`), checks from Wine 10.0 dlls/user32/tests (win.c test_FlashWindowEx,
  test_GetWindowModuleFileName, GetGUIThreadInfo size check; scroll.c test_GetScrollBarInfo; broadcast.c
  test_parameters; monitor.c ChangeDisplaySettingsExA device names, dmDriverExtra and dmSize 0; sysparams.c
  EnumDisplaySettingsExA) and Microsoft's documentation for the rest. On the old tree the fixture does not
  link (none of the names existed in the USER sources). The PE replay of `tests/host/win32/ddraw` got
  GlobalLock/GlobalUnlock models (gdi32 now imports them).
- GDI32: `tests/host/win32/gdi32/w32r4_test.c` (`Gdi32Tests.test_w32r4_windows98_exports_ported_from_wine`).
- WINMM: `tests/host/win32/media/test_media.py` `test_w32r4_midi_mci_driver_services`,
  `test_w32r4_mmio_io_procedures`, `test_w32r4_driver_callback_and_flags`.
- Guards: `tests/host/win32/test_w32exports.py` (frozen tables, aliases, ordinals, built store).

No QEMU or hardware run was made; no hardware-only path changed.

## Round 2 (2026-11-20): the remaining Windows 98 + Wine items

| DLL | Function | Windows 98 behaviour/source | Wine 10.0 file:function | Status |
| --- | --- | --- | --- | --- |
| USER32 | DdeKeepStringHandle | Windows 95/98 DDEML | dde_misc.c:DdeKeepStringHandle (WDML_IncHSZ) | ported (dde.c): one more reference of a valid string handle of a valid instance |
| USER32 | DdeAddData | Windows 95/98 DDEML | dde_misc.c:DdeAddData | ported: writes at the offset, grows the object (zero filled), same handle |
| USER32 | DdeSetUserHandle | Windows 95/98 DDEML | dde_misc.c:DdeSetUserHandle | ported for client (0x5xxxxxxx) and server-side (0x6xxxxxxx) conversations; QID_SYNC sets the conversation's value; transactions are synchronous here, so another id is DMLERR_UNFOUND_QUEUE_ID |
| USER32 | DdeQueryConvInfo | Windows 95/98 DDEML | dde_misc.c:DdeQueryConvInfo, WDML_GetLocalConvInfo | ported: CONVINFO (96 bytes) up to cb, returns cb: hUser, hConvPartner when both ends are in this process (ST_ISLOCAL), service and topic string handles the conversation now owns, wStatus (ST_CONNECTED, ST_CLIENT, ST_BLOCKED, ST_TERMINATED when the partner window is gone), wConvst XST_CONNECTED, ConvCtxt (cb 36, CP_WINANSI), hwnd/hwndPartner; other ids DMLERR_UNFOUND_QUEUE_ID |
| USER32 | DdeEnableCallback | Windows 95/98 DDEML | dde_misc.c:DdeEnableCallback, WDML_EnableCallback | ported: EC_ENABLEALL/EC_ENABLEONE/EC_DISABLE/EC_QUERYWAITING per conversation or instance; nothing is ever queued (EC_QUERYWAITING FALSE). Adaptation: Windows holds transactions for a disabled server; the synchronous CiukiOS transport cannot hold the client's send, so a disabled server answers DDE_FBUSY (client: DMLERR_BUSY) |
| USER32 | DdeAbandonTransaction | Windows 95/98 DDEML | dde_client.c:DdeAbandonTransaction | ported: TRUE (Wine answers TRUE in every case; CiukiOS refuses TIMEOUT_ASYNC, so there is no asynchronous transaction to drop) |
| USER32 | DdePostAdvise | Windows 95/98 DDEML | dde_server.c:DdePostAdvise | ported: valid instance and item -> TRUE; this DDEML accepts no XTYP_ADVSTART, so a server has no advise links to serve |
| USER32 | DdeReconnect | Windows 95/98 DDEML | dde_client.c:DdeReconnect | ported: only a client conversation whose server window is gone connects again to the same service and topic (DdeConnect) and keeps the user handle; otherwise 0 |
| USER32 | DdeConnectList, DdeQueryNextServer, DdeDisconnectList | Windows 95/98 DDEML | dde_client.c: `FIXME(...stub)` returning 1/0/TRUE | typed stubs: not implemented by Wine 10.0 |
| USER32 | RegisterHotKey / UnregisterHotKey | Windows 95/98 | win32u/input.c:NtUserRegisterHotKey/NtUserUnregisterHotKey; server/queue.c register_hotkey, unregister_hotkey, queue_hotkey_message | ported: new desktop protocol messages DESK_HOTKEY=124 / DESK_HOTKEY_PRESSED=125 (apps/desktop/protocol.h); the desktop keeps the system-wide table (apps/desktop/client.c), refuses a key and modifier set already held (-EEXIST -> ERROR_HOTKEY_ALREADY_REGISTERED 1409), replaces the same window/id/thread, drops a connection's keys with it; a key press or autorepeat with exactly those modifiers (MOD_ALT/CONTROL/SHIFT/WIN; MOD_NOREPEAT drops repeats) becomes DESK_HOTKEY_PRESSED instead of keyboard input, the release reaches the program, Ctrl+Alt+Del never matches (apps/desktop/shell_g18.h before the shortcut keys). USER32 (sdk/win32/user32/w32r4_hotkey.c) checks the thread rule (1408), answers ERROR_HOTKEY_NOT_REGISTERED (1419), posts WM_HOTKEY (wParam id, lParam modifiers \| vk << 16, QS_HOTKEY) to the window or the thread, and frees a destroyed window's or ended thread's keys |
| USER32 | AttachThreadInput | Windows 95/98 | win32u/input.c:NtUserAttachThreadInput (server attach_thread_input: shared input state) | remaining typed stub: CiukiOS keeps focus, active window, capture and key state per thread (struct u32_thread, input.c); attaching needs a shared input record consulted by GetFocus/SetFocus/GetActiveWindow/GetKeyState/capture, a change across input.c and windows.c (input.c's SetActiveWindow is being changed in parallel); not done half-way |
| USER32 | DragObject | Windows 95/98 (undocumented) | win32u/window.c:NtUserDragObject is `FIXME("stub!"); return 0` | typed stub: not implemented by Wine 10.0 |
| GDI32 | SetMetaRgn | Windows 95/98 | win32u/clipping.c:NtGdiSetMetaRgn; gdi32/dc.c:SetMetaRgn | ported (clip.c, new `struct dc_state.meta`): the clip region intersected with the meta region becomes the meta region, the clip region is reset; returns the meta region's type, ERROR without one |
| GDI32 | GetMetaRgn | Windows 95/98 | gdi32/dc.c:GetMetaRgn -> NtGdiGetRandomRgn(2) | ported: GetRandomRgn 2 (meta) and 3 (meta and clip) answer the meta region; the meta region clips every drawing (gdi_visible, gdi_clip_rects), GetClipBox, RectVisible; SaveDC/RestoreDC keep it, DeleteDC frees it |
| GDI32 | SetLayout | Windows 98: mirroring on the Arabic/Hebrew editions | gdi32/dc.c:SetLayout -> win32u NtGdiSetLayout, mapping.c (mirrored window-to-viewport transform), clipping (mirrored regions), dibdrv bitblt (LAYOUT_BITMAPORIENTATIONPRESERVED), text alignment | remaining typed stub: a correct port needs right-to-left mirroring in the CiukiOS mapping core (gdi_transform), clip regions, blits and text; the stub now fails with GDI_ERROR (convention 4) instead of 0, which read as the previous layout of a successful call |

Decisions (round 2):
- The lead approved one edit inside u32_wire_token (sdk/win32/user32/desktop.c): the windowless DESK_HOTKEY request is
  accepted like DESK_REGIONAL. Nothing else in that function changed; the dispatch of DESK_HOTKEY_PRESSED is one line in
  event_dispatch.
- The desktop answers a full hot-key table with -ENOMEM (USER: ERROR_NOT_ENOUGH_MEMORY) so that -EEXIST alone maps to
  ERROR_HOTKEY_ALREADY_REGISTERED.
- SetMetaRgn is not recorded into an enhanced metafile (Wine's EMFDC_SetMetaRgn); a metafile DC keeps the CiukiOS recorder's
  existing behaviour.

Tests (round 2):
- tests/host/win32/user32/w32r4_test.inc `test_w32r4_dde` (DDEML server on a second fixture thread) and `test_w32r4_hotkeys`
  (packets, WM_HOTKEY delivery to window and thread, replacement, 1409/1408/1400/87/1419, destroy); test_user32.py checks
  their traces. The PE census check of typed USER stubs now uses BlockInput (RegisterHotKey is implemented).
- tests/host/desktop/v3_test.c `hotkey_request` (parse bounds, conflicts, replacement, press/autorepeat/MOD_NOREPEAT,
  release routed to the focused window, unregister, connection teardown).
- tests/host/win32/gdi32/w32r4_test.c `meta_region` (Wine dlls/gdi32/tests/clipping.c GetRandomRgn sequence, pixels,
  SelectClipRgn(NULL), SaveDC/RestoreDC).
