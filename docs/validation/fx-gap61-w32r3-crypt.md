# fx-gap61 W32-2 (g61w32r3): CryptoAPI 1.0 and SERIALUI

- **Written:** 2026-11-19 20:49 CET (date checked before writing), worktree `wt/g61w32r3` on `4af545e25` plus the
  uncommitted work of the parallel implementers of the lane.
- **Directive:** `docs/directives/fx-gap61.md` (in git history) (group G1, row W32-2), method `docs/directives/fx-areas.md`.
- **Scope:** host implementation and host evidence on the production PEs (H0/H1 adapters). No QEMU, no image
  build, no hardware run; what still needs them is listed in section 8.

## 1. What was missing

Windows 98 ADVAPI32 4.80 exports the CryptoAPI 1.0 client. The CiukiOS ADVAPI32 exported all 39 `Crypt*`
names (fx-w32exports) but as W21 stubs failing with `ERROR_CALL_NOT_IMPLEMENTED`, so every Windows 98 program
that hashes, derives keys, signs or generates random numbers through CryptoAPI (installers checking a
signature, games with license checks, anything using `CryptGenRandom`) failed. KERNEL32's
`CommConfigDialog`, `GetDefaultCommConfig` and `SetDefaultCommConfig` (round 1, `sdk/win32/kernel32/comm.c`)
call the port configuration provider `serialui.dll`, which the image did not carry, so they failed with 87.

## 2. Sources

- Export set and Windows versions: Geoff Chappell, "ADVAPI32 Functions"
  <https://www.geoffchappell.com/studies/windows/win32/advapi32/api/index.htm>: `CryptAcquireContextA`,
  `CryptCreateHash` ... are "4.0 from Windows NT 4.0, and higher"; `CryptAcquireContextW`, `CryptSetProviderW`,
  `CryptSignHashW`, `CryptVerifySignatureW` "4.80 and higher (Windows)"; `CryptContextAddRef`,
  `CryptDuplicateHash/Key`, `CryptEnumProviders*`, `CryptEnumProviderTypes*`, `CryptGetDefaultProvider*`,
  `CryptSetProviderEx*` "4.80 and higher"; `CryptGetLocalKeyLimits` "4.90 only" (Windows Me). `A_SHA*`,
  `MD4*`, `MD5*` are "5.1 and higher" and `SystemFunction001`-`033` "NT only", `SystemFunction036` "5.1 and
  higher": none of them is an ADVAPI32 4.80 export. The 39 names equal the frozen Windows 98 SE list of
  `config/win98-exports.json` exactly.
- Wine 10.0 (pinned `config/wine-pin.json`, commit `b073859675060c9211fcbccfd90e4e87520dc2c2`):
  `dlls/advapi32/crypt.c`, `crypt.h` (the client: provider lookup in the registry, `LoadLibrary` of the
  "Image Path", the `CP*` provider vtable), `dlls/ntdll/crypt.c` (MD4, MD5, SHA-1), `dlls/rsaenh/*`
  (provider: RC2, RC4, DES/3DES, AES, RSA, `implglue.c` hashing through BCrypt, `rsaenh.rgs`),
  `dlls/bcrypt/*` (`bcrypt_main.c`, `md2.c`, `sha256.c`, `sha512.c`), `dlls/serialui/confdlg.c` and
  `serialui.spec`; the oracles `dlls/advapi32/tests/crypt.c`, `dlls/rsaenh/tests/rsaenh.c`,
  `dlls/serialui/tests/confdlg.c`.
- Microsoft Learn: [CryptAcquireContext](https://learn.microsoft.com/en-us/windows/win32/api/wincrypt/nf-wincrypt-cryptacquirecontexta)
  (`CRYPT_VERIFYCONTEXT`: no key container, for hashing and one-off keys), [CryptGenRandom](https://learn.microsoft.com/en-us/windows/win32/api/wincrypt/nf-wincrypt-cryptgenrandom),
  [Cryptographic provider types](https://learn.microsoft.com/en-us/windows/win32/seccrypto/cryptographic-provider-types).
  MSDN CryptoAPI "Outline of the Microsoft CryptoAPI Registry Usage"
  <https://techshelps.github.io/MSDN/CRYPTO/devdoc/live/crypto2/sysadmin_4n8l.htm>: installed CSPs under
  `HKLM\...\Provider`, machine defaults under `...\Provider Types`.
- Windows 95/98 providers: NIST CMVP security policy 140sp75, "Windows 95 and Windows 98 Operating System
  Microsoft Base Cryptographic Provider"
  <https://csrc.nist.gov/CSRC/media/projects/cryptographic-module-validation-program/documents/security-policies/140sp75.pdf>
  (RSABASE.DLL, Base provider). A NIST CMVP policy for the Microsoft Enhanced Cryptographic Provider (RSAENH.DLL) names
  Windows 95/98 single-user mode as a platform (read in a search result snippet; that document was not opened). RFC 1321 (MD5, vector "abc" = 900150983cd24fb0d6963f7d28e17f72) and FIPS 180 (SHA-1, "abc" =
  a9993e364706816aba3e25717850c26c9cd0d89d) for the probe vectors.
- SERIALUI: Wine's `confdlg.c` documents `drvGet/SetDefaultCommConfig` as "Used by Win9x KERNEL to get the
  default config for a COMM port"; KERNEL32 loads it by the name `serialui.dll` (comm.c).

## 3. Decisions

| # | Decision | Evidence and reason |
| --- | --- | --- |
| D1 | The client is Wine's own `crypt.c`, built as a new upper module ADVCRYPT.DLL (patch 0043) and the authored ADVAPI32 forwards the 39 Windows 98 `Crypt*` exports to it (`facades.CRYPT_FORWARDS`, `win98_exports` IMPL). | The authored ADVAPI32 is freestanding C against `sdk/win32/include`; the 2530-line upstream client needs Wine headers, debug channels and SEH. A separate module keeps it whole (the file is `#include`d, not copied) and loader forwarders resolve lazily, so programs that never touch CryptoAPI never load it. |
| D2 | ADVCRYPT also carries `dlls/ntdll/crypt.c` (MD4, MD5, SHA-1) and exports `SystemFunction036`, but these are not ADVAPI32 exports. | RSAENH imports `SystemFunction036`; BCRYPT's hash paths call `MD4/MD5/A_SHA*` from NTDLL (Wine) and Windows 98 has no NTDLL. Link order puts ADVCRYPT before the core ADVAPI32 and NTDLL, so the import tables name `advcrypt.dll` (verified on the PEs). The authored ADVAPI32 keeps exporting only what Windows 98 and the earlier MSI work need. |
| D3 | BCRYPT is built hash-only (patch 0044): `UNIX_CALL` reports `STATUS_NOT_IMPLEMENTED` and the NTDLL-private unix call dispatcher is not linked. | RSAENH calls only `BCryptCreateHash/HashData/FinishHash/DestroyHash/DuplicateHash` (verified in the import table). The symmetric/asymmetric BCRYPT paths need GnuTLS; Wine itself answers "no encryption support" without it. The NTDLL-private `__wine_*` unix call imports are not linked, so no Wine-private decision row is needed. |
| D4 | CRYPT32 is not a dependency: the two DPAPI calls RSAENH makes to protect persistent key container blobs store the blobs as exported (patch 0045). | Windows 98 has no DPAPI (Windows 2000). Dropping the calls would make named containers silently non-persistent. The registry key is the access boundary. |
| D5 | Key containers are stored under `HKCU\Software\Microsoft\Cryptography\UserKeys\<name>` and `HKLM\...\MachineKeys\<name>` instead of `Software\Wine\Crypto\RSA` (patch 0045). | No Wine key in a CiukiOS registry. The CryptoAPI 1.0 documentation names the NT 4.0 locations; the exact Windows 9x location could not be confirmed from a primary source (recorded as a limit). |
| D6 | The entropy source of `SystemFunction036` in ADVCRYPT is `CIUKI_SYS_GETENTROPY` through the user-mode gate page (patch 0043). | Wine reads NT interrupt statistics (`NtQuerySystemInformation`), which CiukiOS lacks. The kernel service is the strong, non-blocking source (`abi.h`, policy "anyone"); the PE reaches it with the gate the authored ADVAPI32/USER32 already use. The core `advapi32!SystemFunction036` (used by MSVCRT `rand_s`, RPCRT4 UUIDs) is still SplitMix64 over the TSC and is **not** cryptographic (see section 8). |
| D7 | `CRYPT_VERIFYCONTEXT` does not ask for the user name (patch 0045). | `CryptAcquireContext(VERIFYCONTEXT)` must work without a key container and before a logon (a service, an installer at logon time); Wine called `GetUserNameA` first, which fails with `ERROR_NOT_LOGGED_ON` (1245) without a session. Found by the first H1 run of the probe. |
| D8 | The image registers the Windows 98 providers: `Microsoft Base Cryptographic Provider v1.0` (the Type 001 default) and `Microsoft Enhanced Cryptographic Provider v1.0`, both with Image Path `rsaenh.dll` and Type 1, plus `Provider Types\Type 001` (`apps/w32srv/defaults.c` `crypto_install`, once per table version under `Software\CiukiOS\Components\CryptoAPI`, an existing hive gets it too). The Strong, RSA SChannel and AES providers that Wine's `rsaenh.rgs` also registers are not registered. | NIST CMVP 140sp75 (Base, Windows 95/98) and the Enhanced provider of the 128-bit upgrade; the AES provider (type 24) and SChannel provider are Windows 2000/XP. Wine's `crypt.c` reads only `Image Path`, `Type` and `Name`; `Signature` is not read and is not written. |
| D9 | SERIALUI.DLL is Wine's `dlls/serialui` unchanged except the system msvcrt (patch 0046). | KERNEL32 loads `serialui.dll` and the `drv*` W entry points by name; the module exports the seven Wine/Windows entry points at ordinals 1 to 7. Its dialog resources (46 resource entries) build with Wine's `wrc`. |
| D10 | The four modules are appended to `wine_upper.MODULES` (bases `0x74c40000`, `0x74c50000`, `0x74c70000`, `0x74ca0000`, below the 0x76000000 limit); no recorded base moved. | The 28 earlier PEs were verified by SHA-256 against `config/wine-upper.json` before the new ones were linked after them. |

## 4. Implementation

- `third_party/wine/patches/0043-advcrypt-module.patch` (new module `dlls/advcrypt`: `Makefile.in`,
  `advcrypt.spec`, `crypt.c` and `ntdll_crypt.c` that include the upstream files, configure registration,
  entropy), `0044-bcrypt-hash-only.patch`, `0045-rsaenh-no-dpapi.patch`, `0046-serialui-msvcrt.patch`;
  `third_party/wine/PATCHES.md`.
- `scripts/win32/wine_upper.py`: `MODULES` + `PATCHES` appended, `CONFORMANCE` gets `advapi32:crypt`,
  `rsaenh:rsaenh`, `serialui:confdlg`. `config/wine-upper.json` (recipe patches, 4 DLL records, decisions,
  imports, fit, H0/H1 load evidence, `qualified` for all four) and `docs/design/win32-wine-dependency-audit.md`
  (generated tables) were produced with the tool's own functions (`audit`, `assemble_decisions`, `fit`,
  `record_evidence`, `write_document`); the record now has 32 modules, 31 reused, 29 qualified.
- `scripts/win32/facades.py`: the ADVAPI32 facade forwards the 39 names to `advcrypt`. `scripts/win32/win98_exports.py`:
  all 39 `Crypt*` names are `IMPL` (they left the W21 conventions).
- `apps/w32srv/defaults.c`: the provider registration (D8).
- `src/probes/win32_upper/exercise.c`, `tests/suites/f5-core.json`: the guest upper-DLL fixture exercises the
  four modules (MD5 vector through ADVCRYPT and through BCRYPT's algorithm provider, RSAENH's flag
  validation, SERIALUI's insufficient-buffer and bad-name answers) and the case counts 25 -> 29.
- `docs/credits.md`: the reused PE list (31).

## 5. Tests added or changed

| Test | What it checks | Fails on the old code because |
| --- | --- | --- |
| `tests/host/win32/wine/test_crypt_modules.py` (new) | record and patch order; the facade forwards exactly the 39 Windows 98 names to `advcrypt.`; no NT-only name in ADVAPI32; no open import; exports and imports of the four PEs; and, on the H1 adapter with the real PEs, the W32CORE `w32.crypt`/`w32.serialui` checks and Wine's `crypt`, `rsaenh`, `confdlg` units | the names were W21 stubs; there was no module |
| `tests/host/win32/fixtures/w32core_probe.c` + `test_gap61_w32core.py` | checks `w32.crypt` (verify context, MD5 and SHA-1 of "abc", 16 random bytes twice, RC4 key derived from an MD5 hash decrypts what it encrypted) and `w32.serialui` (`GetDefaultCommConfigA("COM1")` 52-byte COMMCONFIG, 9600 8N1 or the registry value, `ERROR_INSUFFICIENT_BUFFER`, `LPT1` refused); the program imports the 11 ADVAPI32 CryptoAPI names with the Wine-spec widths | `CryptAcquireContextA` failed with 120; `GetDefaultCommConfig` failed with 87 |
| `tests/host/win32/registry_test.c` (`crypto_component`) and `test_registry.py` | the provider keys, once-per-version upgrade of an older hive, a changed Image Path kept; the facade coverage names the 39 forwarders | no provider registration |
| `tests/win32/fixtures/crypt/seed_providers.c` | test-only: registers the Strong/SChannel/AES providers so Wine's units run their provider-specific checks against the module | n/a |
| `tests/host/win32/installers/h1_game.c` | the H1 game gate answers `CIUKI_SYS_GETENTROPY` with `getrandom` | n/a |

## 6. Verification (commands run in the worktree under `flock build/codex/hosttest.lock nice -n 19`)

The four PEs were built in a private output directory (`build/win32/upper-crypt`, never `build/win32/upper`)
with a scratch driver that splits `wine_upper.build()` (unpack and patch, configure, `make -j12` per module,
strip); the tool's own `wine_upper.build(..., modules=<the four>, base=<after msisip>)` (make -j1) then built
them again: **the SHA-256 of all four PEs is identical to the scratch driver's and to the record** (24 s).

| Check | Result |
| --- | --- |
| Patches 0043-0046 apply in order on the pinned archive (`patch --fuzz=0`); fresh unpack and rebuild gives the same four SHA-256 | pass |
| Two builds identical (scratch driver run twice, stock `build()` run once) | `advcrypt 3469bd34...`, `bcrypt 201651d9...`, `rsaenh 99e95ceb...`, `serialui 587464ba...` |
| `wine_upper.audit` against the rebuilt core (facade with forwarders) | no missing import in the four modules (`eager_missing` 0); only four `f5-20b` rows for SERIALUI's USER32 imports; the MSVCRT surface unchanged |
| `python3 -m unittest tests.host.win32.wine.test_cached_upper tests.host.win32.wine.test_wine_upper tests.host.win32.test_wine_audit tests.host.win32.test_w32exports` | 76 tests, 2 failures, 24 skipped. The two failures are `test_w32exports` WINMM `PlaySound` ordinal checks from another implementer's `config/win98-exports.json` (user32/gdi32/winmm pins), unrelated to this change |
| `python3 -m unittest tests.host.win32.test_registry` (25 tests, run as 24 + the torn-write test) | OK (12 s + 324 s); includes `PASS CryptoAPI provider component` |
| `python3 -m unittest tests.host.win32.test_gap61_w32core` | OK (59 KERNEL32 imports bound; the 11 CryptoAPI imports checked against the Wine spec widths) |
| H0 binding of the 31 reused DLLs (production loader model), scratch runner over the private build and core | OK for all 31, `advcrypt/bcrypt/rsaenh/serialui` included |
| H1 DllMain attach/detach of the 31 reused DLLs on the i386 adapter | the four new modules `loaded`, `allocations=2`, attach and detach balanced. Four older DLLs (`comctl32`, `comdlg32`, `oledlg`, `msi`) report `allocations=4` where the test expects 0 or 2; the same four fail identically with the original core and the original 28-module record (tree state of the other lanes), not caused by this work |
| H1 guest-fixture dry run (`test_h1_fixture_dry_run_against_suite_predicates` logic, `fixture_run.py`) | exit 0, 29 DLLs loaded, 29 entries, 0 errors; the test's later `allocations=[02]` regex fails on the same pre-existing count 5 |
| `test_crypt_modules` on the private build (9 tests) | OK: W32CORE `w32.crypt` and `w32.serialui` PASS on H1 with the production PEs and loader |
| Wine `advapi32_test.exe crypt` | 164 tests, 0 todo, 4 failures, all `test_container_sd` (crypt.c 1267, 1268, 1269, 1273): `PP_KEYSET_SEC_DESCR` of a machine key set needs NT registry key security descriptors (`GetSecurityInfo`), which Windows 98 does not have (120) |
| Wine `rsaenh_test.exe rsaenh` | 4425 tests, 7 todo, 4 failures (rsaenh.c 3237, 3263, 3266, 3269): the default container name is the user name and the H1 adapter has no logon session (`ERROR_NOT_LOGGED_ON`). Without `seed_providers.exe` (only Base and Enhanced registered) the unit runs 2295 tests with 21 failures, all missing providers (AES type 24, SChannel, Strong) and the same four |
| Wine `serialui_test.exe confdlg` | 72 tests, 0 failures |
| Compile: `ciuki-cc -O2 -Wall -Wextra -Werror ... apps/w32srv/defaults.c` | OK |

Skipped by name in a checkout without the cached upper build: the `ProductionRuntime` and `BuiltModules`
cases of `test_crypt_modules` (they need the cached PEs, the built core and `conformance-build` programs for
the three modules).

## 7. Row W32-2 (advapi32)

| Before | After (host) |
| --- | --- |
| 39 CryptoAPI exports: W21 stubs (120); `CommConfigDialog`/`Get/SetDefaultCommConfig`: 87 (no provider DLL) | CryptoAPI 1.0 complete through the Microsoft Base and Enhanced providers (Wine `crypt.c` and `rsaenh`, conformance units above); SERIALUI carried, dialog included |

Remaining items of the row (other lanes): the rest of the W21 stub set of ADVAPI32 (security, services, event
log) is outside this item.

## 8. Limits, decisions for the lead, and what needs QEMU or hardware

1. `advapi32!SystemFunction036` in the authored ADVAPI32 (`sdk/win32/advapi32/security.c`, used by the reused
   MSVCRT `rand_s`/`__acrt_rand` paths and RPCRT4) still seeds SplitMix64 from the TSC. It is not an entropy
   source; the kernel service exists (`CIUKI_SYS_GETENTROPY`, edx 0). Switching it needs the test harness
   of `test_registry` (`w32r_gate` stub) and is left to a lead decision; CryptoAPI does not use it (ADVCRYPT
   exports its own).
2. The Windows 9x location of the key containers could not be confirmed from a primary source; the NT 4.0
   CryptoAPI 1.0 keys (`UserKeys`, `MachineKeys`) are used.
3. Key container blobs are not encrypted (no DPAPI on Windows 98; the registry is the boundary).
4. `PP_KEYSET_SEC_DESCR` (machine key set descriptors) fails with 120: Windows 2000+ feature.
5. Windows 98 has no AES, SChannel or Strong provider registration; programs that ask for them get
   `NTE_PROV_TYPE_NOT_DEF`/`NTE_KEYSET_NOT_DEF` as on Windows 98 (the module itself implements them, as the
   seeded unit run shows).
6. QEMU evidence to collect on the next image (SHA-256 of that image): the self-test `W32CORE` lines
   `W32CORE PASS w32.crypt` and `W32CORE PASS w32.serialui`; the guest case `w32-upper-dlls-qemu-t23` with
   `upper_dlls dlls=29 loaded=29 entries=29 errors=0` and the four new `upper_dll name=advcrypt.dll|bcrypt.dll|rsaenh.dll|serialui.dll`
   records `loaded=1 entry=1`; the registry keys `HKLM\Software\Microsoft\Cryptography\Defaults\Provider\Microsoft Base Cryptographic Provider v1.0`
   (`Image Path` rsaenh.dll, `Type` 1) and `...\Provider Types\Type 001`; Wine's `rsaenh` unit on a logged-on
   guest (the four `rsaenh.c` excusals depend on the H1 adapter's missing logon session).
7. `make upper` on the lead's chain rebuilds all 32 modules (the recipe key changed) and refuses a build that
   differs from the record; the four new hashes were reproduced by the tool's own `build()`.
8. Hardware: nothing specific; CryptoAPI and SERIALUI are pure user mode over the registry and the kernel
   entropy and COM services. The H1 results are host evidence, not a guest run.
