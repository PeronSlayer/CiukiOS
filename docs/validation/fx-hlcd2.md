# fx-hlcd2: Half-Life with its CD: the GL engine opens, no frame, an Ok dialog

Directive `docs/directives/fx-hlcd2.md`. Host evidence only. The lead runs the
trial on the T23 with the owner's disc (steps in
`build/codex/fx-hlcd2-report.md`).

## Evidence read

- The T23 log `legacy/local/physical/upd12q/boot-000070-cda62ba2-6a014327b5e4d867-hl-2010.log`,
  hl.exe pid 48. For comparison, the upd12p logs (no disc) in
  `legacy/local/physical/upd12p/`.
- The retail binaries from the private T23 backup
  `legacy/local/backup-t23-20261121/C/T23Backup/SIERRA/Half-Life/`:
  - hl.exe SHA-256 `ffa4c95160419d30c99f8de44a8ba0c837c8d4720beb328de87bde47b55c098d`;
  - hw.dll SHA-256 `7a62c4a6d92b5fc7368912847a0f5c8a363cc74c6dd7da448bfda686b00fb1da`;
  - hl_res.dll SHA-256 `072eceb1cd392fe54be2cef9c9c778505142ac9984e13273aa2364a8fd289831`.
- The binaries were disassembled in the session scratchpad only (objdump,
  plus a PE resource/import reader). No binary, string table or disc content
  is tracked.

## What the log shows

1. The launcher's CD check passed with the disc.
   - After the skill choice, `CreateFile("D:\n5.tmp", GENERIC_WRITE, CREATE_NEW)`
     fails (error 19). Then comes a 4 KiB read of the check list: 2.8 s, the
     drive spinning up. Then the probe again, 22 lookups and 11 opens on D:.
   - `hw.dll` is then loaded (`[win32] module pid=48 name=hw.dll`). In
     `Eng_Load` (0x42aa30), the CD check (0x4099e0) comes before the
     `LoadLibrary`: three failed tries return string 338 and never load the
     engine. No "Insert the Half-Life CD" dialog (string 340) was shown.
2. The engine set 640x480x16. It created and made current its GL context on
   the Savage: `[gl] wgl phase=create result=1`,
   `mesa phase=open result=opened`, `wgl phase=make-current result=1`.
3. One Mesa submission followed. Focus then returned to the launcher, and the
   engine window was hidden.
4. The launcher then loaded `HL_Res.dll` string block 27 (strings 416-431) and
   opened its message dialog with only `&Ok` visible (`buttons=00000002`,
   `api=CreateDialog`).
5. `[3d] second pid=48 frames=0` repeated until the quit. At the quit the
   game window was destroyed, then `mesa close frames=0 submissions=1`.

The upd12p dialog (no disc) is not the same dialog. It loaded blocks 15, 18
and 16, and showed both buttons (`buttons=00000006`), the template of a
question. upd12q also shows that dialog once, at the end: the quit
confirmation (block 15, string 235).

## Reconstruction

### hl.exe (launcher)

- **Write probe (0x4095c0).** It is called per CD-ROM root and again from the
  check list. In order:
  1. `GetDriveTypeA == DRIVE_CDROM`.
  2. `GetVolumeInformationA`.
  3. `GetDiskFreeSpaceA`: the free clusters must be 0 (otherwise code 1), and
     the total bytes must be large enough (otherwise code 10).
  4. `CreateFileA(root + "\n5.tmp", GENERIC_WRITE, FILE_SHARE_WRITE, NULL,
     CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL)`.
     - `INVALID_HANDLE_VALUE` returns code 7: read-only medium, accepted.
     - A handle leads to `WriteFile` of 3 bytes, `CloseHandle` and
       `DeleteFileA`, returning code 8 or 2.

  There is no `GetLastError` call. Only `INVALID_HANDLE_VALUE` is compared, so
  the error number (19 or 5) cannot change the result.
- **`Eng_Load` (0x42aa30), after the check.**
  1. `LoadLibrary` of the engine DLL, then `GetProcAddress` of its exports
     (`GL_SetMode`, `GL_Init`, `GL_Shutdown`, ...).
  2. `_SetGameMode` (0x419f00). For OpenGL it runs `VID_SetDIBMode`
     (`ChangeDisplaySettings`), then, inside an exception frame (SEH
     0x41a10c-0x41a16c, filter 0x41a15c returns `EXCEPTION_EXECUTE_HANDLER`),
     `GL_SetMode(hwnd, &dc, &rc, d3d, ...)` and, if it returns non-zero,
     `GL_Init()`. An exception leaves `_SetGameMode` with 0.
  3. `IsWindow(_SetGameMode())`. If it fails (0x42b2a9), the error is chosen by
     `EngineType`:
     - 1 (software): 430;
     - 2 (OpenGL): 428, "the selected OpenGL mode is not supported by the
       video card" (block 27);
     - 3 (D3D): 429.

     Then `FreeLibrary` of the engine and `Eng_Load(NULL, 1)` (engine stubs),
     with no `GL_Shutdown`.
  4. The caller (0x45cb70) shows the code with `0x4120a0(0, error)`. Type 0 is
     the Ok-only message (0x43c265 hides `IDCANCEL`), as in the log.

### hw.dll (engine)

- **`GL_SetMode` (0x10095080).** `GetDC`, `ChoosePixelFormat`/`SetPixelFormat`/
  `DescribePixelFormat`, `wglCreateContext`, `wglMakeCurrent`, then returns 1.
  Its failures show a `MessageBoxA`; the log has none. It returned 1.
- **`GL_Init` (0x10094d40).**
  - `glGetString(VENDOR/RENDERER/VERSION/EXTENSIONS)` through `Con_DPrintf`
    (0x10081c40). That prints nothing with `developer 0`, so no long-string
    copy happens.
  - The extension checks, from GLQuake's `gl_vidnt.c` `CheckTextureExtensions`:
    - 0x10094920:
      - `GL_EXT_paletted_texture` + `GL_EXT_shared_texture_palette`: it
        stores `wglGetProcAddress("glColorTableEXT")` with no check.
      - `strstr(extensions, "GL_EXT_texture_object ")` and no `-gl11`:
        `bindTexFunc = wglGetProcAddress("glBindTextureEXT")`; NULL is
        `Sys_Error("GetProcAddress for BindTextureEXT failed")`.
    - 0x10094aa0: `GL_SGIS_multitexture` (`glMTexCoord2fSGIS`,
      `glSelectTextureSGIS`).
  - The vendor checks pick `hw/opengl.cfg` variants and cannot fail.
- **`Sys_Error` (0x10053f60)**, under the launcher, calls the launcher's error
  callback from the engine interface (+0x54). It does not call `MessageBoxA`;
  the error unwinds to hl.exe's frame in `_SetGameMode`.

### The failing call

Mesa 7.11.2 turns on `GL_EXT_texture_object` and `GL_EXT_vertex_array` for
every context (`main/extensions.c` `default_extensions`, applied by
`_mesa_init_extensions`, `main/context.c:755`). The Savage string therefore
contains `"GL_EXT_texture_object "`.

CiukiOS `wglGetProcAddress` on a Mesa context returned only:
- the 43 `extensions.json` exports;
- 497 thunks generated for WineD3D's `USE_GL_FUNC` names
  (`sdk/mesa/generate_wgl_extensions.py`).

`glBindTextureEXT` is in neither, although Mesa's glapi resolves it (an alias
of `BindTexture`, `gl_API.xml`). `wglGetProcAddress("glBindTextureEXT")`
returned NULL. The chain from there: `Sys_Error` → `_SetGameMode` = 0 → string
428 → `FreeLibrary(hw.dll)`.

The context made by `GL_SetMode` was never deleted, because `GL_Shutdown` is
not called on that path. It kept its lease, and the 3D runtime reported it
every second with 0 frames until the window was destroyed at the quit.

### Item 3: why 0 frames

The engine never ran a frame. `Eng_Load`'s "Running a frame" and
`MakeEngVisible` come after `_SetGameMode` returns a window. The engine was
not waiting on the dialog: the dialog is the launcher's report that the
engine start failed.

The 16 bpp mode, the Savage Mesa path and the GoldSrc states were already
qualified on the host (fx-hlplay-gl, `tests/host/mesa_hlgl.inc`). That replay
called `w32_*` directly and never went through `wglGetProcAddress`.

### Item 1: CreateFile on a CD under Windows

- The Windows NT CDFS sample (`filesys/cdfs/create.c` `CdCommonCreate`)
  completes `FILE_CREATE` with `STATUS_ACCESS_DENIED`, as it does every
  disposition other than open and overwrite.
- Wine maps `EROFS` to `STATUS_ACCESS_DENIED` (`dlls/ntdll/unix/file.c`
  `errno_to_status`).
- Both give `ERROR_ACCESS_DENIED` (5).
- Windows 98's `CDFS.VXD` is not public, and the Resource Kit does not state
  the code.
- CiukiOS returns 19 (`ERROR_WRITE_PROTECT`) for any Win32 write on an optical
  drive (`src/kernel/proc/win32/files.c`, `optical_path`). That follows
  directive f5-15a ("read-only media: ERROR_WRITE_PROTECT only on the CD
  drive").
- Half-Life does not read the code, so it is not this failure. Changing it
  contradicts f5-15a; that is left to the lead (see the report).

## Fix

The fix is in `wglGetProcAddress` on a Mesa context. It now answers every
entry point of Mesa's static glapi table (`glapi/glprocs.h`, 1292 names, the
names `_glapi_get_proc_address` resolves without a dynamic stub), as Mesa's
own WGL does. Microsoft Learn `wglGetProcAddress`: it "returns the address of
an OpenGL extension function for use with the current OpenGL rendering
context".

`sdk/mesa/generate_wgl_extensions.py` now generates:
- **Aliases of this DLL's exports** (`gl_API.xml alias=`, 50 names). They
  return the export, for example `glBindTextureEXT` → `w32_glBindTexture`,
  `glArrayElementEXT` → `w32_glArrayElement`, `glDrawArraysEXT` →
  `w32_glDrawArrays`, `glMultiTexCoord2f` → `w32_glMultiTexCoord2fARB`. An
  alias then behaves exactly as the core name, through the same CiukiOS
  dispatch:
  - the capability refusal of draws;
  - the GL error record;
  - the front-buffer present on `glFlush`;
  - the software provider when a lease change took the context off Mesa.
- **Stdcall thunks for the 452 other names** (949 in all with WineD3D's).
  Examples: GL 1.2-1.4 core (`glDrawRangeElements`, `glWindowPos*`,
  `glSecondaryColor*`, `glFogCoord*`, `glPointParameterf`), the
  `GL_EXT_vertex_array` calls with a count, `glColorTableEXT`, NV/ATI/MESA
  extensions. The shapes come from Wine's `wgl_driver.h`, and for 3 names
  from `gl_API.xml`.
- **WineD3D's 497 thunks and their lookups are byte-identical.** WineD3D asks
  only for its own names, so the D3D path does not change.
- **The build fails if a static Mesa name has no procedure.** `--check`
  compares the generated files with the tree.
  `tests/host/test_mesa_wgl.py` runs it.
- **Size.** The `.text` of `mesa_extensions.c` (production PE flags) grows
  from 85 495 to 165 098 bytes. The thunks are static: no new export.
- **No other change.** The software provider's namespace is unchanged
  (`gl_mesa_extension_proc` is not reached without a Mesa context). The TinyGL
  string lists no `GL_EXT_texture_object`.

## Host evidence

`tests/host/mesa_hlgl.inc` (run by the Savage suite at 32 and 16 bpp and by
the tdfx suite) replays the sequence:
- **`GL_Init`'s checks, in hw.dll's order and with its strings**, ending with
  the trailing-space `strstr`. Then:
  - `glBindTextureEXT` is returned and is `w32_glBindTexture`.
  - `GL_EXT_vertex_array`'s three pointer calls work through the thunks
    (`glGetPointerv` returns the pointers).
  - SGIS multitexture is neither listed nor resolved.
- **Every texture bind of the GoldSrc frames goes through the returned
  binder**, as `GL_Bind` does.
- **Namespace check.** Each Mesa static entry point of a core version up to
  `GL_VERSION`, and of each `GL_EXTENSIONS` name, must be returned
  (`tests/host/mesa_wgl_namespace.inc`, generated).

The suite with the pre-fx-hlcd2 `mesa_extensions.c` stops at the replay:
`HL Sys_Error: GetProcAddress for BindTextureEXT failed`. The commands and
exit codes are in the report.

## Sources

- Microsoft Learn, wglGetProcAddress:
  https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-wglgetprocaddress
- id Software Quake (GPL), `WinQuake/gl_vidnt.c` `CheckTextureExtensions`:
  https://raw.githubusercontent.com/id-Software/Quake/master/WinQuake/gl_vidnt.c
- Mesa 7.11.2 (pinned, `third_party/mesa-7.11.2`): `src/mesa/main/extensions.c`
  (`default_extensions`, `_mesa_init_extensions`), `src/mapi/glapi/glprocs.h`,
  `src/mapi/glapi/glapi_getproc.c` (`_glapi_get_proc_address`),
  `src/mapi/glapi/gen/gl_API.xml` (aliases)
- Wine `include/wine/wgl_driver.h` (pinned, `third_party/wine9-d3d`)
- Microsoft Windows-driver-samples, `filesys/cdfs/create.c`:
  https://raw.githubusercontent.com/microsoft/Windows-driver-samples/main/filesys/cdfs/create.c
- Wine `dlls/ntdll/unix/file.c` `errno_to_status`:
  https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/ntdll/unix/file.c
