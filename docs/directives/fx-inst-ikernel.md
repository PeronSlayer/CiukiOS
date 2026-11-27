# fx-inst-ikernel — InstallShield 5.5, 6.x, 7.x (IKernel), InstallShield Express and InstallShield's MSI front end

- **Origin:** fx-instcensus lane 4. **Implementer:** Codex `gpt-6.1-sol`, effort `xhigh`. Does not touch the IS5 16-bit
  `install.exe` chain (fx-wormsauto) or `sdk/win32/is5boot`.
- **Family facts (InstallShield 6.x documentation, Wine bug reports on IKernel):** `Setup.exe` (PE) reads `Setup.ini`,
  `Setup.inx`/`setup.ins`, unpacks `data1.cab`/`data1.hdr` (InstallShield cabinets, not MS-CAB), registers and starts
  `IKernel.exe` as an **out-of-process COM local server** (`{...}\LocalServer32`, `CoCreateInstance(CLSCTX_LOCAL_SERVER)`,
  DCOM marshalling of `IDispatch`), uses `_ISDel.exe`, `_Setup.dll`, `ctor.dll`, `objectps.dll` (proxy/stub), `iscript.dll`,
  `iuser.dll`, writes `HKLM\Software\InstallShield\Engine\...` and `%ProgramFiles%\Common Files\InstallShield\engine\6\Intel 32`.
  InstallShield 7 Basic MSI and "InstallScript MSI" use `ISScript.msi` + Windows Installer (needs fx-inst-msi).
- **State:** no fixture; out-of-process COM was out of scope (fx-installcompat matrix). Samples downloaded by fx-instcensus:
  `legacy/local/installers/ar505` (Acrobat Reader 5.0.5, InstallShield, version to confirm), `isexpress2` (InstallShield
  Express 2 product setup), `ar40` (InstallShield 5.x self-extractor).

## Required

1. Local-server COM activation in ole32/combase/rpcss as Windows 98 SE DCOM 1.3 does it (Wine 10.0 `dlls/combase/rpc.c`,
   `programs/rpcss`): class factory registration, `CoRegisterClassObject` from a started server, standard marshalling of
   `IDispatch`/type-library interfaces through `oleaut32`/`rpcrt4` over the CiukiOS named-pipe transport (fx-bc-oleoop).
2. Run the IS 5.5/6/7 engines to completion (census samples, plus a lawful IS6/IS7 game demo of the period), including the
   engine's `_ISREG32`/self-registration, `RebootDialog`, `SdShowMsg`, `ComponentMoveData`, shared-file counting.
3. InstallShield Express 2/3 setups (their 32-bit engine) to completion.
4. Host tests: a minimal authored local-server COM pair (EXE server + client) on the H1 adapter; census rows completed.

## Acceptance

Census `is-ar505`, `isx2` and one IS6/IS7 game demo reach `completed`; QEMU `acc-installer-is6`.

Estimate: 3–4 days.
