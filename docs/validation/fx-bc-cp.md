# fx-bc Control Panel implementation and validation

This record covers the `cp` lane of `docs/directives/fx-bc.md`. Host
results establish implementation behaviour; they do not qualify an image.

## Primary sources and implementation decisions

The owner's Windows 98 Resource Kit extraction was read from
`/home/peronslayer/Desktop/CiukiOS/build/rskt` (read only). Chapter 23,
`wrkc23_2.htm`, Table 23.1 defines the applets. In particular, Keyboard
separates hardware type from typing speed, Multimedia selects real devices,
and System includes device configuration and performance settings.

* Date/Time: [SetLocalTime](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-setlocaltime)
  accepts local civil time; [GetTimeZoneInformation](https://learn.microsoft.com/en-us/windows/win32/api/timezoneapi/nf-timezoneapi-gettimezoneinformation)
  distinguishes disabled DST from standard and daylight time. The existing
  `datetime.inc` and call 97 already implement that separation. Add a geographic
  zone selector without replacing the POSIX rules or changing the RTC model.
* Map: [Natural Earth terms](https://www.naturalearthdata.com/about/terms-of-use/)
  place its geographic data in the public domain. Use its
  [v5.1.2 land polygons](https://github.com/nvkelso/natural-earth-vector/blob/v5.1.2/geojson/ne_110m_land.geojson)
  and [IANA zone.tab](https://github.com/eggert/tz/blob/2026e/zone.tab)
  representative coordinates. Geographic position is a selector, never a
  political time-zone boundary or a substitute for DST rules.
* Device Manager: Resource Kit `wrkc24_3.htm`, “Configuring Device Settings”,
  specifies three Print reports: system summary, selected class/device, and
  all devices plus summary. Before fx-bc the applet had no Print action. Generate
  these reports from the retained inventory, then use the production native
  Print dialog and spooler. Reading the inventory must not probe hardware.
  [Microsoft Device Manager](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/using-device-manager)
  corroborates the separation of status, device properties and driver data.
* Keyboard: [Keyboard Input Overview](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-keyboard-input)
  separates the hardware driver from the language layout;
  [SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa)
  defines repeat delay/speed independently. Keep existing live settings and
  language tables; show the actual retained keyboard hardware and open its
  Device Manager properties rather than pretending a layout installs a driver.
* Performance: Resource Kit `wrkc26_3.htm` permits swap-file drive/size
  selection; `wrkc26_5.htm` defines four acceleration positions (Full,
  software cursor, reduced blits/MMIO, software only). Current
  `system_perf` accepts only Full/None, fixed C: backing and 16-MiB sizing.
  Cosmetic controls alone cannot establish those behaviours.
* Internet: Resource Kit `wrkc20_3.htm` describes home page, history, proxy
  settings, certificates and Internet Options. Existing `internet.inc` and
  the browser share home/search/proxy/history and active scripting policy.
  Broader zone enforcement requires corresponding browser implementation.
* Passwords: Resource Kit `wrkc09_4.htm` describes changing the logon and
  network-resource passwords. CiukiOS's later security contract requires
  the authorized account-service self-change alias; do not restore historical
  optional-logon/default-profile bypass controls.
* Power: Resource Kit `wrkc30_4.htm` describes OnNow, APM/ACPI and schemes.
  Existing `power.inc` uses live capabilities and trusted resume locking;
  capability qualification cannot be replaced with enabled UI controls.
* Network/Multimedia: Resource Kit `wrkc15_3.htm`, `wrkc18_2.htm`,
  `wrkc18_4.htm`, and `wrkc12_1.htm`/`wrkc12_2.htm` distinguish installed
  protocols/services and actual audio routes. The `nw1`, `nw2`, `mm` and
  `pwst` lanes also own the corresponding service work in fx-bc.
* Add/Remove Programs: Table 23.1 requires install/remove, optional components
  and a startup disk. Existing sealed component transactions are preserved.
  `fx-cp-setup.md` explicitly allows an OS-created rescue floppy without
  building the prohibited legacy profile. The kernel's generation-bound,
  boot-sector-last `storage_floppy_copy` already supports a maximum of
  5,760 sectors, including formatting an unformatted medium. The missing
  input is a bootable unified rescue payload: `build_dos_image.py` produces
  a DOS image of at least 128 MiB, which cannot fit. A rescue payload/medium
  decision and a qualified build recipe remain necessary; no writer was
  enabled with a nonbootable or oversized payload.

## Evidence and remaining integration

Implemented a geographic map synchronized with the exact time-zone list,
all three Device Manager report scopes through native Print/spooling, a
Keyboard Hardware route and delivery of toolkit worker wakes to the actual
Control Panel wait channel. Retained upstream source/notices under
`assets/maps/`; the canonical payload inventory includes the notices.
No public SDK/kernel ABI changed and no panic path was added.

| Verification (all host test commands prefixed with `nice -n 19`) | Result |
| --- | --- |
| `python3 -B tests/host/desktop/test_control_completion.py --baseline` | PASS, 3 tests. Original source fails the new map and Print control assertions; deterministic map generation matches the checked-in header. |
| `python3 -B tests/host/desktop/test_control_completion.py --record` | All functional C assertions PASS, including actual spool submission and printer-output readback. Two C exits fail at LeakSanitizer shutdown; not a green sanitizer gate. |
| `python3 -B tests/host/test_devices.py DeviceTests.test_datetime_properties` | PASS with the repository's existing leak-detection setting; map/list, DST, civil time, permissions and refusals. |
| `python3 -B tests/host/desktop/test_control_system_tools.py --update-goldens` | PASS with its existing leak-detection setting; device actions/wizards/performance/profiles and reviewed affected pins. |
| `python3 -B tests/host/test_devices.py DeviceTests.test_applets_and_renders` | Functional PASS, 45 toolkit frames produced; affected frames reviewed/pinned with the recording environment. |
| `python3 -B tests/host/desktop/test_desktop.py DesktopTests.test_control_display_positions` | PASS with recording environment and existing leak-detection setting. Includes staged display settings, input, Internet, setup and power fixture paths. |
| `python3 -B tests/host/desktop/test_control_jobs.py` | Every functional check reaches PASS, including actual toolkit wake delivery. LeakSanitizer exit fails. |
| `python3 -B tests/host/security/test_control_panel_accounts.py` | Production link and exported-symbol uniqueness pass; Administrator, Standard user, Guest and seven desktop/LOGON completion cases reach PASS. Eight subprocesses fail at LeakSanitizer exit. |
| `python3 -B tests/host/desktop/test_setup_components.py` | Catalogue PASS, lifecycle reaches functional PASS (remove/re-add, missing CD, recovery and modification preservation); C fixture fails at LeakSanitizer exit. |
| `python3 -B tests/host/desktop/test_system_sounds.py SystemSoundsTests.test_sounds_control_render` | PASS with existing leak-detection setting, including preferred endpoint/gain/disappearance assertions. |
| `python3 -B tests/host/test_image_payloads.py ImagePayloadTests.test_timezone_map_notices_are_in_the_payload` | PASS; payload mapping only, no image build. |
| `python3 -B tests/host/desktop/control_completion_target.py` | PASS: six production i686 units. |

LeakSanitizer reports a fatal error because this host sandbox does not allow
its ptrace operation. New tests preserve leak detection. No host policy or
sanitizer setting was changed. The lead must rerun these full gates outside
that restriction.

Reviewed the calendar, edited date, Rome/Tokyo map and pending-status text,
Device Manager Print action, both report-selector states, actual Print
dialog, Keyboard Hardware and affected existing frames. Hashes are retained
in the three Control Panel golden JSON files. Original-source replay proved
that the refreshed Multimedia, Programs and System General pins were already
stale: original and modified code produce identical pixels for those three
frames. Their respective hashes are
`283ddbbac49d92868683adea9b1f205cfd76ff8529cf573d70101e6477e1ac58`,
`05e75eec9342245f41e9f71c69302ac249453b1e6d50dc116054592cea2df9a9` and
`a84e87a2230c462bddcd872e46ba7b6b6e9ba0cb13425d5af74f7a561b6c30c0`.

The cp lane remains incomplete: Startup Disk has no fitting unified rescue
payload; full browser zone/content/certificate and dial-up behaviour is
absent; network clients/services/bindings/WINS need `nw1`/`nw2` integration;
multimedia physical routes need `mm`; display/standby/ACPI/resume work overlaps
`pwst`; System still lacks intermediate acceleration, VFAT cache templates,
arbitrary swap drive and smaller swap sizing. Historical keyboard parity and
network password-provider support remain unqualified. Existing later account
security decisions stay binding. Inventory rows retain partial status for
those gaps; fx-bc's beta requirements have not been silently deferred.

Exact commands with recording environment and captured results are in
`build/codex/fx-bc-cp-report.md`. The lead still needs full host/leak gates,
canonical image integration, `acc-t23`, clock/map/DST/permission cases,
Device Manager printing/cancellation/error/completion cases, Keyboard
Hardware/driver/profile adoption and physical shared-lane qualification.
No guest or image-build evidence is claimed here.


## Round 2 decisions and implementation

Windows 98 remains the behavioural reference; no lead choice is required for
these decisions. The original implementation/evidence above remains historical.

* **System Performance (CP-19):** Resource Kit `wrkc26_4.htm`, Table 26.3
  selects NameCache 677/337/2729 and PathCache 32/16/64 for Desktop/Mobile/Server.
  Implement optional, lazily allocated, exact-name/path caches under the existing
  VFS namespace lock. Every FAT publication, media/VFS generation and raw rewrite
  epoch participates in validation. Failed allocation is a miss. No new panic
  or physical-memory limit is introduced. Whole-volume raw changes and remounts
  invalidate lookup epochs as well as the existing chain identities. This is
  essential because a FAT remount resets `mutation_sequence`.
* **Graphics:** `wrkc26_5.htm` defines Full, software cursor, reduced blits/MMIO,
  and None. Keep persisted value 1 as Full for version-1 settings compatibility;
  values 3 and 2 mean Most and Basic. The slider maps visual order explicitly.
  Presenter capability queries, legacy operations and native batch commands all
  enforce the cursor policy. Basic uses software when no safe non-MMIO path is
  qualified; None never nominates the acceleration driver.
* **Swap:** `wrkc26_3.htm` permits minimum/maximum and hard-disk selection.
  Preserve the automatic 16 MiB steps, 1 GiB ceiling and disk reserve. Manual
  whole-MiB sizes use a short first extent and, where needed, a short last
  extent. This permits 0 minimum and maxima below 16 MiB without inflating
  commitment. At most 65 descriptors cover 1 GiB; automatic mode still uses
  at most 64. Slot-handle geometry stays unchanged. Pagefile open trims foreign
  partial tails against the selected geometry before mapping. Save validates
  that the selected letter names a mounted fixed FAT volume; boot binding uses
  that letter and keeps the existing removable/read-only rejection.
* **Internet (CP-8):** Microsoft [About URL Security Zones](https://learn.microsoft.com/en-us/previous-versions/windows/internet-explorer/ie-developer/platform-apis/ms537183(v=vs.85))
  separates actions from site-to-zone assignment. Add per-zone cookie, form and
  download policies alongside scripting. Restricted assignment takes precedence
  over Trusted. An explicit Content block list overrides all zones. Match DNS
  hosts case-insensitively and normalize a terminal dot. The actual fetcher
  checks content/POST forms before network start, incoming/outgoing cookies use
  the same policy, and the actual download controller checks the destination
  zone. Patch `0026-fx-bc-form-policy.patch` checks both source and destination
  before encoding upstream GET, urlencoded POST or multipart POST forms;
  denied submissions never navigate. The original upstream body fails these
  denial assertions.
  Settings persist atomically with backwards-compatible defaults. Unsupported
  IE subsystems are not represented as implemented by those controls.
* **Startup Disk (CP-3):** `wrkc05_6.htm` distinguishes the rescue boot kernel,
  command environment, real-mode CD support and repair utilities. Use the
  approved unified CiukiDOS fork; its upstream BIOS/FAT paths remain available
  before a DFV2 binding. Extract KERNEL.SYS and COMMAND.COM from this build's
  qualified image and verify their recorded identities. No second DOS kernel
  build or retired floppy profile is introduced. The [official FreeDOS 1.3
  release archive](https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/distributions/1.3/official/)
  supplies the already pinned FAT12 sector. `boot12.bin` is exactly the 512-byte
  `UPSTREAM.json::boot` member, SHA-256
  `f8c60bba305fb128a51dd56ed33ab214bf0afabbee0b12e5cbfb98d3c4f6267d`.
  The pinned kernel source `boot/boot.asm` and [upstream boot source](https://github.com/FDOS/kernel/blob/master/boot/boot.asm)
  explain the separate FAT12/FAT16 boot paths. Preserve GPL/FreeCOM/SUPPL notices.
  Build a FAT12 disk in the applet worker for the detected capacity, ask before
  overwriting it, and use the generation-bound existing MEDIA_FLOPPY_WRITE.
  Refresh/load drive A: explicitly before querying its retained generation and
  capacity (including unformatted media). That writer invalidates sector zero, flushes/readbacks the contents, then
  publishes the verified boot sector last. Its existing administrator policy
  remains the authority. Native account repair/hardware-report programs cannot
  run under a standalone real-mode DOS kernel; that requirement remains open.

Round-2 host verification and final row states are recorded in
`build/codex/fx-bc-cp-report.md`. LeakSanitizer remains unavailable under this
sandbox's ptrace policy: the requested `ASAN_OPTIONS=detect_leaks=0` environment
is used for sanitizer invocations; existing script policies are left intact.
No QEMU, systemd scope, canonical image build, git staging/commit/merge or
`dev_diary` edit is authorized in this lane.


The Multimedia page also exposes Hardware through the same retained-device
route as Keyboard, selecting an actual sound device and reusing its driver,
resources and Properties pages. Preferred endpoint identities, recording gain
and CD gain keep their existing service implementations.

The focused filesystem rerun passes all three consumer groups: 18,543
pagefile checks (including cache invalidation and 7/39 and 0/3 MiB backing),
83 production kernel translation units, and 5,343 storage checks. The
BOOT.CFG closed-gate rewrite/remount is covered by that storage regression.
The first broad filesystem run exposed the missing freestanding copy primitive
and the raw-remount cache-epoch defect; both were corrected. The independent
Disk Management fixture also needed its existing pagefile adapter added to its
link command, so its independent active-pagefile refusal could run.


### Final Performance review: KiB and deferred data-volume gates

Resource Kit `wrkc26_3.htm` explicitly specifies kilobytes for the manual
minimum/maximum boxes. The whole-MiB implementation above is superseded:
use KiB in the private model, persisted text and UI, retaining old `min_mb`/
`max_mb` files through checked conversion. Round the minimum up and the
maximum down to a 4-KiB page; refuse a range containing no whole page. FAT
allocation slack may exceed the last page, but is never published as pager
capacity. Clip physical cluster runs to the exact requested page interval,
including an extent beginning within a larger FAT cluster. Automatic 16-MiB
steps, the 1-GiB ceiling and existing disk reserve stay unchanged.

The selected fixed data volume can still have `mount_pending` when C: is
already writable. Preserve the pagefile request through the existing census
and write gate; initialize logging independently and consume paging only
once the target is qualified or definitively refused. Never fall back to
another drive after an absent/invalid selection. This review found the
round-2 first implementation consumed its request too early. A focused host
regression must exercise the production boot-service path before handoff.

The final focused filesystem gate passes four groups, adding the production
selected-drive boot path to pagefile, kernel compilation and storage. New
8-KiB-cluster FAT32 cases cover 4/21-KiB limits, a second extent beginning in
the first extent's last cluster, independent page write/readback, refusal
beyond the owned allocation, and lowering the maximum to 13 KiB on reopen.
Only 20 KiB / 12 KiB respectively is exposed as file length; the final
cluster's remaining bytes never become mapped pager slots. The adapter
budgets at most one partial cluster conservatively before the manager's
unchanged disk reserve. The new boot fixture uses real FAT, VFS, pagefile,
boot logger and process cleanup: D: stays pending through its census, logging
activates independently, and absent Z: / removable D: never fall back to C:.

The first sub-cluster regression failed because `vfs_pagefile_map` counted
only complete file-length clusters. Its kernel-only pagefile mapping now
counts all owned clusters with ceiling division; `pagefile.c` clips those
physical runs to the exact logical page interval. No syscall or SDK record
changed. The complete pager fixture now passes 37,372,203 checks, including
the KiB rounding cases and the existing 128/256/512-MiB pressure profiles.

Final row assessment: CP-4, CP-9 and CP-19 are implemented in the supported
host-tested scope. CP-3, CP-5, CP-8, CP-12, CP-13, CP-14 and CP-15 remain
partial. Their remaining requirements are **not implemented**, not deferred
by a scope decision: standalone native-equivalent rescue utilities; Active
Desktop and remaining display services; certificates/PICS/remaining IE
actions/dial-up; missing multimedia driver/physical routes; complete network
clients/services/bindings/WINS; provider password changes; ACPI standby and
resume. Existing sibling lane reports also retain these service gaps, so
merely integrating their present patches cannot close them. No lead answer
is requested and no beta waiver is inferred. The fx-bc cp gate is not met.

## Round 3 research and integration decisions

The owner requires completion of the seven remaining rows; no scope reduction
or beta waiver is assumed. Re-read the owner's read-only Resource Kit:
`wrkc05_6.htm`/`wrkappb_3.htm` (Startup Disk, CD access and repair tools),
`wrkc06_2.htm` (live HTML desktop items), `wrkc09_4.htm` (Change Other
Passwords, old/new/confirmation and provider participation), `wrkc23_2.htm`
(Network and Multimedia applets), `wrkc12_2.htm` (audio/MIDI), and
`wrkc30_4.htm` (ACPI firmware/driver cooperation).

* [IActiveDesktop](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nn-shlobj_core-iactivedesktop)
  distinguishes live desktop items from ordinary browser windows. Reuse
  pwst's existing NetSurf Web surfaces, per-user settings, compositor layering
  and production regressions. Port as file edits preserving earlier cp work.
* [ACPI sleep/wake](https://uefi.org/specs/ACPI/6.6/16_Waking_and_Sleeping.html)
  and [ACPICA hwsleep](https://github.com/acpica/acpica/blob/master/source/components/hardware/hwsleep.c)
  require state-specific entry and restore. Reuse pwst's S1 worker and
  reversible driver barrier. S3 needs its own waking vector and CPU/chipset
  restoration, which are still a named pwst dependency.
* nw1's `network-provider-contract.md` defines `np_ops`, session mappings
  and filesystem operations. It contains neither component/binding
  configuration nor remote password-change callbacks. Do not invent a
  syscall or claim a credential-cache edit changes a remote account password.
* nw2's `ns_load`, `ns_save`, `ns_lm_hash` and owner/generation-bound
  `sharing.{0,1}.pwl` supply the real local share-password provider. List
  resources without hashes, verify the old hash, publish through `ns_save`.
  Service flags, names and WINS use that same generation-checked config.
  The isolated cp build advertises no installed provider until nw2 is present;
  its recipe links the real store automatically on integration. Host tests
  link the real sources from the read-only sibling tree.
* [FreeDOS SYS](https://help.fdos.org/en/hhstndrd/base/sys.htm),
  [FDISK](https://help.fdos.org/en/hhstndrd/base/fdisk.htm) and
  [FORMAT](https://help.fdos.org/en/hhstndrd/base/format.htm) are separate
  repair utilities, not shell builtins. CD access uses the existing XCDROM
  and SHSUCDX archives, pinned by `RESCUE.json`, with all notices retained
  and the XCDROM source archive in the corresponding-source bundle. No
  Microsoft driver is substituted. Check the three-way menu against the
  pinned kernel's `kernel/config.c`: `MENUDEFAULT`, numbered `MENU` entries,
  `1?DEVICE` and the `CONFIG` selection consumed by FreeCOM.
* [BearSSL X.509](https://bearssl.org/x509.html) distinguishes a CA trust
  anchor from a server certificate and retains hostname, signature, date
  and usage validation. The Internet root store uses the existing decoder
  and verifier, protected per-user storage, DER identities and atomic
  installation. It must never bypass a failed certificate check.
  [CertAddEncodedCertificateToStore](https://learn.microsoft.com/en-us/windows/win32/api/wincrypt/nf-wincrypt-certaddencodedcertificatetostore)
  supports the copy/duplicate semantics; this is an API semantic reference,
  not historical Windows 98 UI evidence.
* [W3C PICS 1.1 labels](https://www.w3.org/PICS/labels.html) specify service
  identity, rating categories, exact/generic URL scope, expiration and HTTP
  or HTML META delivery. Microsoft's original
  [Content Advisor announcement](https://news.microsoft.com/source/1996/01/02/microsoft-teams-with-recreational-software-advisory-council-to-pioneer-parental-control-over-internet-access/)
  identifies RSACi as its default vocabulary. Implement that four-category
  vocabulary with an unrated switch and separate approved sites. Explicit
  blocked sites still win. Parse HTML metadata through the existing libdom
  parser with scripts disabled, and admit no HTML bytes to NetSurf before
  the decision. Do not treat a rating of another URL or an expired label as
  approval. The later account-security contract supplies administrator
  authorization for machine policy instead of introducing a bypass password.

### Round 3 implementation and dependency boundaries

The Web/S1 implementation is a selective port of pwst Round 2, adapted to
the existing cp changes. The Advanced sheet keeps this lane's persisted
graphics mapping: `0=None, 2=Basic, 3=Most, 1=Full`. At integration the lead
must retain one mapping consistently in the panel, registry and presenter;
do not overwrite it with pwst's differently numbered draft. Web admission
also requires the launched NetSurf identity, enabled desktop content and a
configured item slot. Overlength URLs and invalid rectangles block Apply,
Refresh and page/list navigation until corrected or the item is removed.

Internet Properties now manages a protected per-user CA-root store with
preview, SHA-256 identity, explicit default-Cancel confirmation, import,
export and removal. Import rechecks the previewed file's identity; duplicate,
non-CA, oversized and malformed inputs refuse. Mutations serialize through
the existing profile lock and flush the native volume after publication.
The production TLS constructor combines these roots with its built-in
anchors and retains ordinary signature/hostname/date verification. No
server-certificate exception, client private-key store, publisher store or
custom rating-service implementation is claimed.

Content Advisor implements the default four-category RSACi vocabulary,
levels 0–4, approved exact hosts and the unrated-page switch. HTTP labels
and real libdom-parsed META labels share the same bounded parser. HTML is
quarantined up to the existing 8 MiB document ceiling and delivered only
after approval; a denied page delivers zero document bytes. Conditional
cache validators are removed while enforcing ratings, and a 304 refuses
instead of bypassing the decision. Invalid persisted Internet policy denies
actions instead of silently reverting to permissive defaults. Administrator
authorization is checked again by the production save adapter, independently
of disabled widgets. The RSACi/root-store support is narrower than every
historical IE certificate store or third-party `.rat` provider.

The provider bridge links nw2 `config.c`, `secrets.c`, `auth.c` and the
existing BearSSL DES units only when `apps/netshare/share.h` is present.
The isolated lane returns `ENOTSUP` and omits an unavailable provider entry.
The merged recipe automatically enables it. Service edits preserve shares;
password changes distinguish read-only/full-access resources, prove the old
password, reject stale/foreign owners and persist through the actual hashed
password list. Neither public UI records nor frames contain stored hashes
or plaintext secrets; submitted buffers and local hash scratch are wiped.
The nw1 contract supplies no remote password-change/configuration callback,
so changing connection credentials is never reported as changing a remote
password.

Startup Disk now includes the pinned XCDROM and SHSUCDX binaries and all
their notices, with CD/no-CD/help boot choices. The corresponding-source
bundle carries both original archives. This closes the CD payload gap;
it does not add the separate partition/format/check/repair programs.

| Row | Implemented in the cp source state | Exact outstanding dependency |
| --- | --- | --- |
| CP-3 | Runtime FAT12 creation and verified writer; unified kernel, shell, CD drivers, menu, notices and source packaging. | Separate DOS repair-tool packages and their corresponding sources are absent locally; sandbox download of the official package fails DNS (`Errno -3`). The minimal native System Recovery/Setup Rescue environment remains pwst work. BIOS boot evidence is lead-only. |
| CP-5 | Live Web desktop layer, per-user items, staging/rollback, driver workflow, DPI and four graphics policies. | DS-9 explicit timing/refresh provider and physical monitor/adapter/DPMS qualification belong to pwst. Its Round 3 implementation is in progress in the sibling tree and is not integrated/qualified in this source state. |
| CP-8 | Real zone/form/content enforcement, default RSACi Content Advisor and personal CA trust management consumed by TLS. | NW-11 modem/phonebook/PPP/Dial-Up provider is absent; nw1 exposes mapping/filesystem operations, not a dialer. Client private-key identities, other IE certificate-store types and custom `.rat` providers are also not implemented by the current browser support. |
| CP-12 | Preferred real playback/capture/MIDI identities, gains, CD and actual sound-device Hardware navigation. | mm still lacks simultaneous alternate playback-controller routing and foreign codec property/install operations. Its Round 3 UART-MIDI and added capture providers require integration and physical qualification; they are not described as absent. |
| CP-13 | nw2 sharing/browser flags, computer/workgroup and explicit WINS; current TCP/IP/IPX pages retained. | nw1 contract has no client/service component install/remove/bind configuration, DHCP option-44 or NetBIOS scope interface. A shared provider configuration service must supply those operations. |
| CP-14 | Actual nw2 per-user resource-password change with masked old/new/confirm, stale refusal and wiping; native self-password path retained. | nw1 has no remote-provider password-change callback. `np_map`/`np_reconnect` accept authentication material but cannot change the remote account password. |
| CP-15 | Ordered ACPI S1 entry/wake and existing trusted power/device barrier. | pwst Round 3 S3 waking-context and controller restoration work is not integrated/validated here. Full qualified native standby requires that service integration and supported-machine evidence. |

These are partial inventory rows, not beta deferrals or owner waivers.
The cp work stops at the named service/procurement/integration boundaries;
no owner behavior answer is pending. The later mandatory-logon/profile
security contract remains binding. No physical, QEMU or leak-checking
acceptance is inferred from host functional assertions.

### Round 3 verification

All host runners ran sequentially at `nice -n 19`. The permitted
`ASAN_OPTIONS=detect_leaks=0` is inherited only where the repository allows
it. The browser surface runner retains its explicit `detect_leaks=1` and
fails teardown because LeakSanitizer cannot inspect threads under ptrace.
Functional PASS markers do not make that a successful leak gate.

| Host evidence | Result |
| --- | --- |
| `test_control_providers.py` | 3 tests pass: real nw2 protected store, old-password/owner/stale refusal, service/WINS persistence, secret wiping, actual toolkit; 7 i686 units / 29 unique symbols. Original UI fails the new provider-entry assertion. |
| `test_certificates.py` | 2 tests pass: real TLS denial/import acceptance/hostname rejection/removal denial; CA-only/DER/PEM/stale/duplicate/export and toolkit confirmation. Original TLS fails the imported-root verification. |
| `test_content_advisor.py` | 2 tests pass: actual DOM, byte-fragmented HTTP and production fetch. Original fetch delivers bytes before admission; current refused pages deliver zero. |
| Production desktop + v3 | 2 suites pass, including actual CREATE identity/slot admission, no initial focus theft, no task button, Show Desktop, layering/input/exposure and trusted concealment. The new CREATE test caught and fixed a focus defect in the imported code. |
| `test_startup_disk.py` / selected `test_image_payloads.py` | 5 + 2 tests pass: five FAT12 geometries, independent fsck/mtools byte readback, real pinned CD binaries/menu/notices, qualified-input identity/stale refusal, Internet persistence/form negative control, graphics masks and 37,372,203 pager checks. No OS image built. |
| Full Control Panel / completion / System Tools / applet gallery / Display async | Functional checks pass; new controls/tab headers and three full-panel thumbnail pins reviewed. Final combined run checks all pins without recording: **13 tests pass in 172.030 s**. |
| `test_control_panel_accounts.py` | 2 tests pass: actual panel/desktop/LOGON/ACCOUNT for Administrator, Standard user, Guest and seven completion scenarios; symbol uniqueness. |
| Setup components / Sounds / G30B runtime / event-driven jobs | 2 + 1 + 1 + 1 tests pass; existing component recovery, preferred real endpoints, gain/CD, Hardware route, KiB/four-policy models and completion-wait paths retained. |
| `tests/host/acpi/run.py` | **352 cases**, zero failures; S1 success/timeout/preparation failure/serialized requests. ASan/UBSan enabled; LSan not claimed. |
| `control_completion_target.py` | 19 application/crypto + 9 kernel + 6 browser i686 units, 6 browser host units. nm: 417 / 266 / 104 strong external definitions without duplicates. |
| `tests/host/acpi/compile_target.py` | Canonical i686 flags, 4 KiB frame bound, relocatable ACPICA/OSL link and integration units pass. |
| `scripts/test/host_kernel_tests.sh --abi` | **3,676 target/native checks** plus desktop-style static assertions pass. Native -m32 execution unavailable (-31); repository fixed-width fallback passes, off_t/time_t=8. |
| `scripts/gen_api_reference.py` and `--check` | Generated API reference updated/current for DESK_V3_DESKTOP=32 and style mask 63. No new abi.h record. |
| `scripts/test/host_fs_tests.sh --control-performance` | 4 groups pass: 18,543 pagefile checks, KiB/tail cases, 83 kernel units, 5,343 storage checks and selected D:/absent Z:/removable D: boot-service cases. |
| `scripts/test/host_fs_tests.sh --diskmgmt` | Independent native disk/partition/pagefile/FAT checks plus 2 UI tests and 12 pinned frames pass. |
| NetSurf v3/registered surface/chrome cursor | All three functional fixtures reach PASS. The command exits 1 at all three forced LSan teardowns; environment blocker remains. |
| Cross-library symbols / artifact budget / safety | Current port + libnsfb + libdeskui: 529 unique strong external definitions. Filesystem artifacts: 216,204,736 logical / 147,886,080 allocated bytes, both below 260,000,000. No added panic path. |

Exact commands, source hashes, failed initial checks/corrections, final exit
codes, reviewed PNGs and lead-only guest/hardware checks are recorded in
`build/codex/fx-bc-cp-report.md`, `cp-round3-verification.json` and the
`cp-round3-*.log` files. The standalone repair-package probe is explicitly
blocked at `https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/distributions/1.3/repos/base/dosfsck.zip`
with `URLError: [Errno -3] Temporary failure in name resolution`.

Frame review corrected a Web list-column omission, a provider-password
heading/list overlap and a Content Advisor caption clipped by the sheet
border. The fixed certificate UI uses the repository's constant test CA for
deterministic fingerprints; actual TLS tests generate independent fresh keys.
Only the existing included pixman source is reused; the cross-library symbol
audit finds no external-definition collision. No new C source was vendored.
The 42 regenerated raw v3 captures were removed after PNG/pin verification.


## Round 4: serial PPP and cross-lane service integration

This section supersedes the Round 3 absence claims for PPP, nw1 management,
remote password callbacks, Multimedia device/codec pages, explicit refresh and
S3. It does not claim full beta/runtime acceptance. Earlier evidence and all
uncommitted earlier implementation are retained.

The read-only Windows 98 Resource Kit was rechecked at the owner's path:
`wrkc19_5.htm` (PPP defaults, connection properties and encrypted-password/data
options), `wrkc15_3.htm` (DHCP WINS servers and scope), `wrkc09_4.htm`
(provider password changes), `wrkc12_2.htm` (actual device selection),
`wrkc05_6.htm` (Startup Disk tools/menu/CD) and `wrkc30_4.htm` (firmware power).
No private book text or original installer is redistributed.

### Decisions from the primary specifications

- [RFC 1661](https://www.rfc-editor.org/rfc/rfc1661),
  [RFC 1662](https://www.rfc-editor.org/rfc/rfc1662),
  [RFC 1332](https://www.rfc-editor.org/rfc/rfc1332) and the pinned
  [lwIP PPP port](https://www.nongnu.org/lwip/2_1_x/group__ppp.html): use the
  existing verified lwIP archive's serial PPP implementation. Compile its
  real framing/FSM/authentication/IPCP/MPPE and crypto units; do not model a
  connection as connected merely because a modem says CONNECT. One retained
  logon session owns one exclusive existing COM lease. UART I/O stays off
  tcpip_thread. Modem echo/result parsing preserves PPP bytes after CONNECT;
  bounded copied buffers handle arbitrarily fragmented writes/reads.
- [RFC 2759](https://www.rfc-editor.org/rfc/rfc2759) requires unpredictable
  client challenges and verification of the server's authenticator response.
  Seed lwIP's PPP pool with 32 bytes of kernel entropy for every connection;
  fail before leasing COM if entropy is unavailable. The ordinary network
  sequence-number generator is not the authentication seed. PAP, CHAP-MD5
  and MS-CHAPv2 have independent serial peers; CCP/MPPE negotiation and
  encrypted wire output are also exercised; MS-CHAPv2's password hash, DES
  response and mutual authenticator use the host's independent OpenSSL EVP
  implementation ([digest API](https://docs.openssl.org/3.0/man3/EVP_DigestInit/),
  [cipher API](https://docs.openssl.org/3.0/man3/EVP_EncryptInit/)). OpenSSL is
  only an oracle, not an OS dependency. Data-encryption selection requires
  upstream MPPE and compatible MS-CHAP, without accepting PAP fallback.
- [RFC 2132 options 44/47](https://www.rfc-editor.org/rfc/rfc2132) and
  [RFC 1002](https://www.rfc-editor.org/rfc/rfc1002): request WINS/scope from
  DHCP, stage them per receiving interface and commit only with an accepted
  ACK. A real broadcast fixture exposed that lwIP's destination interface
  can be loopback while its input interface is Ethernet. The hook now uses
  `ip_current_input_netif`, as DHCP's receive path does. Explicit WINS/scope
  overrides DHCP; WINS precedes broadcast; binding masks constrain transport.
- [MS-RAP opcode](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/231c9549-4248-41aa-8e6c-ff97df1379d7),
  [request](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/98203603-7faf-4dce-890b-657d23de0c22)
  and [processing](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/66cf63fd-5942-4dcb-ba6d-9436bbf56ce7):
  a remote password change is a provider operation, not a reconnect. The
  registered SMB provider sends NetUserPasswordSet2 over IPC$ once. Prove
  the old password on the server and invalidate matching session credentials
  only after success. A missing reply is uncertain failure; never replay it.
- [Installable driver instances](https://learn.microsoft.com/en-us/windows/win32/multimedia/driver-instances),
  [DRV_OPEN](https://learn.microsoft.com/en-us/windows/win32/multimedia/drv-open)
  and [DRV_CONFIGURE](https://learn.microsoft.com/en-us/windows/win32/multimedia/drv-configure):
  Multimedia lists actual admitted endpoint identities and installed PE32
  DriverProc modules. Foreign configuration runs in cpcodec.exe, through
  actual WinMM OpenDriver/SendDriverMessage/CloseDriver. First/last instances
  own LOAD/ENABLE and DISABLE/FREE, driver IDs are separate from generation
  handles, failed opens/closes are preserved, and callbacks run outside the
  table lock. Configure may request restart. An original installer runs
  through the existing normal program-install path. Filesystem discovery and
  configuration do not establish arbitrary foreign decoder support in ACM/VfW.
- [ACPI sleep/wake](https://uefi.org/specs/ACPI/6.6/16_Waking_and_Sleeping.html)
  and [VBE 3.0](https://pdos.csail.mit.edu/6.828/2005/readings/hardware/vbe3.pdf):
  port pwst's typed S3-preferred/S1 fallback, reserved/validated reset wake
  context, CPU/FPU/PCI/timer restoration, input/ATA/video barriers, S4BIOS
  capability gating and fault latch. Explicit refresh travels through the
  SDK, authenticated desktop message, same-mode preview/Keep/Revert and
  kernel provider. Preserve this lane's Web identity/admission fixes and its
  None/Basic/Most/Full graphics mapping. The independent kernel watchdog
  remains responsible for failed display transactions.
- [FreeDOS CHKDSK](https://help.fdos.org/en/hhstndrd/base/chkdsk.htm) and
  [DOSFSCK](https://help.fdos.org/en/hhstndrd/base/dosfsck.htm): CHKDSK cannot
  replace a FAT32 consistency checker. Unmodified FDISK/FORMAT/CHKDSK with
  embedded sources and SYS with matching kernel sources were recovered from
  the official local FD13-LiteUSB package. Pin/extract/package them and all
  notices; retain the approved unified kernel/shell and CD menu. Four fitting
  FAT12 geometries pass independent fsck/mtools readback; a 360 KiB medium
  returns ENOSPC before writing. Help explicitly states CHKDSK's FAT32 refusal.

### Implemented interfaces and safety boundaries

`ciuki_dialup` is 380 bytes, syscall 90 operations 16..18. GET/CONNECT/
DISCONNECT use a verified live interactive subject, generation checking and
pinned output before side effects. The worker retains the subject through
cleanup and revocation cancels it; other sessions cannot inspect an active
connection or the previous session's saved status. Passwords, seed and TX
scratch are wiped. The phonebook is per UID/profile, generation checked,
locked, fsync/rename/directory-fsync published and stores no password. The
real Connections sheet supplies saved entries, modem/direct serial, baud,
idle time, authentication/encryption, gateway, live status and hangup.
IP traffic, rather than control frames, resets the idle timer. Negotiation
cleanup keeps the PCB/COM buffers until lwIP's bounded LCP termination ends;
the authored peer verifies reconnect after cancellation/revocation. A full
TX ring refuses a chunk without terminating PPP; every frame begins with a
flag for recovery after a partial frame. A paused UART/burst fixture fills
the ring, proves refused output and successful subsequent IP traffic.

`ciuki_network_mapping` is 1,452 bytes; `ciuki_network_admin` is 516 bytes.
`NET_PROVIDER_ADMIN` uses 0x4305 because nw1 now owns 0x4304 for counters.
The additive private router callbacks and durable configuration contract are
in `docs/design/network-provider-contract.md`. Standard users cannot change
machine bindings. Real server authentication controls remote password changes.
The actual MPR/SMB store/transport is ported for native registration; other
nw1 front ends/counter additions and nw2's full server remain lead integration.

Every new ABI record/constant has literal oracle rows, one field per line.
MEDIA_GET_PAGER and its 44-byte snapshot support live Performance data;
HIBERNATE/CAN_HIBERNATE/SET_REFRESH are covered. The API reference is regenerated.
Canonical i686 checks include the changed SDK/desktop/kernel/PE helper and
NASM wake entry. The target compile exposed and fixed a desktop Internet
settings inlining frame overflow, without raising its 4 KiB frame limit.
The source recipe pins all three new patches; all 46 added upstream PPP/
crypto source/header notices are included in the image's existing license
payload. nm checks include the newly included SMB C translation unit and the
actual PPP crypto link. No new panic path is introduced.

### Evidence and exact remaining acceptance

The exact commands, exits and limitations are in the Round 4 report at
`build/codex/fx-bc-cp-report.md`, and JSON/logs under `build/codex/cp-round4/`.
ASan/UBSan use the owner's requested `ASAN_OPTIONS=detect_leaks=0` where
inherited. Scripts forcing leak detection retain it; ptrace teardown failures
remain failures. i386 SIGSYS is a sandbox limit; the ABI script's compiled
32-bit check and native fixed-width fallback are reported separately.

The entire seven-row/full-Windows-98 mandate is not closed: the Startup Disk
still lacks a standalone FAT32 checker, the browser lacks personal client-key
identities/other historical certificate-store types and custom .rat services,
and mm's simultaneous-controller routing/foreign ACM/VfW activation are not
supplied by device/configuration pages. These substantive gaps remain partial
in the inventory. The FAT32 package download is blocked by sandbox DNS
(curl exit 6); CHKDSK's explicit upstream refusal is not bypassed. The browser
and multimedia gaps are implementation gaps, not missing original-media
excuses. None are silently waived by host fixture success.

Lead-only checks: BIOS startup/rescue execution and FAT32 repair; original
modem/serial and Win98/Samba PPP/RAP peers (including MPPE data and bad mutual
CHAP responses); original codec installers and their property dialogs;
physical multi-controller routing; supported refresh timing and watchdog
rollback; T23/E500 S3/resume/device restoration, S4BIOS when firmware supports
it, trusted resume locking and the required integrated-image acceptance gate.
No QEMU, systemd scope or OS image build is evidence for this session.

Final authority refinement: recheck the retained subject after blocking policy
persistence and immediately before namespace publication. A fixture revokes
SYSTEM's subject at the flush boundary and proves no policy is published;
NULL/dead callers are also refused. Standard users see disabled binding/WINS
controls with a reason, and forged UI events do not dispatch a SET. Native
RAP password changes remain available to a live session with the correct
remote old password. Normal PPP disconnect sends LCP termination; physical
faults use carrier-loss handling. The final serial fixture also separates
same-UID/different-session and different-UID/same-session refusal cases.

## Review fix: timing identity and resource lifetimes

Primary-source recheck: VBE 3.0 refresh control and Function 4F0B
([VESA specification](https://pdos.csail.mit.edu/6.828/2005/readings/hardware/vbe3.pdf))
allows pixel-clock normalization. Keep the selected EDID timing separate from
measured refresh; restore, delegated presentation, resume and panel Revert use
the selector, while the monitor status displays the measurement.
[Microsoft's driver-instance contract](https://learn.microsoft.com/en-us/windows/win32/multimedia/driver-instances)
requires one final DISABLE/FREE after the last successful CLOSE. Count callbacks
until their verdict, and share retirement with a failed secondary OPEN.
Disconnected remembered mappings have no live provider context and may survive
a binding edit; open descriptors, including detached descriptors, remain busy.

The local Resource Kit wrkc20_3.htm identifies personal and site certificate
lists. [Microsoft system stores](https://learn.microsoft.com/en-us/windows/win32/seccrypto/system-store-locations)
distinguish MY, ROOT, CA and trust collections. A private key belongs to a
personal identity, never a CA trust anchor. Use BearSSL's actual
[client-certificate API](https://bearssl.org/gitweb/?p=BearSSL;a=blob;f=inc/bearssl_ssl.h)
with connection-owned chain/key storage and explicit per-host identity binding;
never send a personal identity indiscriminately to every HTTPS host. Import
must verify that the private key matches the leaf certificate. Other People
and Publishers certificates do not grant website CA trust. The
[W3C PICS service description](https://www.w3.org/TR/REC-PICS-services/)
is the reference for custom rating vocabularies; a fixed RSACi vocabulary does
not implement custom .rat services.

[FreeDOS DOSFSCK](https://help.fdos.org/en/hhstndrd/base/dosfsck.htm)
explicitly supports FAT32, whereas CHKDSK does not. Checked the actual local
FD13 LiteUSB package directory: only CHKDSK is present. An upstream DOSFSCK
package and its corresponding source are required; a failed DNS download is
not FAT32 repair evidence.

### Review-fix implementation and remaining gaps

The kernel now records the EDID selector independently of the measured rate.
The additive `timing_millihz` field is at offset 92; the current record is 96
bytes. `CIUKI_DISPLAY_REFRESH_V1_SIZE=92` preserves old query/set prefixes and
bounds reply writes. Every new field/constant has literal ABI oracle rows.
The actual panel's Revert and whole-session Cancel capture this selector too.

Provider policy edits retain disconnected remembered mappings but refuse live
provider contexts and descriptors, including descriptors detached by force.
Installable-driver retirement counts callbacks until OPEN/CLOSE verdicts;
state 4 owns a loader reference through final teardown. Successful concurrent
closes and a failed secondary OPEN each have deterministic barrier regressions.

Internet Properties now has separate Root, Personal, Other People,
Intermediate and Publisher collections. Personal import accepts a PEM leaf
chain and unencrypted RSA or supported prime-curve EC key. Match RSA through
modulus and an actual PKCS#1 signature/verifier proof (the upstream public-
exponent reconstruction cannot handle arbitrary imported primes); match EC
through public-point derivation. A durable explicit DNS-host binding selects
the identity before TLS reset. The connection retains and wipes its own key;
removal clears matching site bindings. Export never exports a private key.
The actual BearSSL client proves mutual authentication and application bytes
against independent OpenSSL for both EC and RSA. Other collections do not
become website roots. The production application and host fixtures share the
same portable BearSSL admission source inventory; no new upstream code was
vendored. All added source files retain their original notices.

This does **not** close the six-finding review: standalone FAT32 repair,
custom .rat services, PKCS#12/encrypted-key import and full historical-store
consumers, simultaneous audio-controller routing and foreign ACM/VfW decoder
activation remain unimplemented in this CP worktree. A read-only check of
the sibling mm Round 4 handoff found reported implementations for alternate
controllers and foreign codecs, requiring the lead's cross-lane integration.
No passing CP-worktree regression is claimed for those gaps. The original round's green results using detect_leaks=0 are historical;
this fix round does not override leak detection. Standard affected fixtures
reach their functional markers but fail at the sandbox LSan teardown. Exact
commands, current results and replay sources are in
`build/codex/fx-bc-cp-report.md` and `build/codex/cp-fix/`.

## FAT32 rescue repair source-port decision

The existing rescue payload's CHKDSK refuses FAT32, as documented by
[FreeDOS](https://help.fdos.org/en/hhstndrd/base/dosfsck.htm). Its shell and
formatting/partition tools cannot replace consistency repair of the canonical
FAT32 volume. The original DOSFSCK sources (Werner Almesberger, Roman Hodek,
Imre Leber and Eric Auer) survive in the
[86Duino distribution source mirror](https://github.com/greycookie/86Duino_DuinOS/tree/40932c86b9404b40b7b60e39829b58bb8da5f3aa/FDOS/source/dosfschk).
The mirror is transport provenance, not evidence of official 1.3 package identity.
The port retains every recovered source and notice with hashes. Build the
checker from that exact source with the already pinned Open Watcom 1.9 compiler,
using its self-contained CauseWay runtime; do not claim the unavailable official
DOSFSCK 2.11d binary was recovered. Keep the unified CiukiDOS kernel and shell.

The [DPMI 0.9 specification](https://www.delorie.com/djgpp/doc/dpmi/) defines
conventional-memory allocation and real-mode interrupt simulation. Use those
services for FreeDOS INT21/7305 FAT32 sector access, preserving complete sector
read/modify/write for unaligned metadata. File-backed host repair exercises the
same upstream FAT/LFN consistency engine; DOS target compilation and DOSBox
file-backed execution supplement it. BIOS boot and real disk access still need
the lead's runtime qualification. No separate OS image/profile is built.


## Final six-finding implementation round

Recorded after `date -Is`: 2026-11-06T15:25:43+01:00. This section supersedes
all earlier statements that FAT32 repair, encrypted identities/custom rating
services or actual multimedia runtime are unimplemented. Earlier evidence is
retained as history; a functional PASS followed by failed LeakSanitizer teardown
is never a passing gate. Exact final commands/results and review snapshots are
in `build/codex/fx-bc-cp-report.md`.

### FAT32 recovery

The source port described above is implemented and included by the normal image
payload recipe. Original DOSFSCK 2.11.DOS3 sources are retained byte-for-byte
with Git-blob/SHA-256 pins, GPL notices and a separate portability patch. The
pinned Watcom/CauseWay build produces a standalone executable. The port fixes
host-width FAT/FSINFO writes, circular-chain predecessor/free accounting,
malformed FAT extent arithmetic and single-FAT handling; none adds a panic.
The source offer retains the complete DOSFSCK source/patch/adapter/recipe and
CauseWay sources, including extensionless recipes and linker definitions.

The DOS adapter follows DPMI selector-based copies, typed FreeDOS 7303 layout
and whole-volume BPB extent. FreeDOS's [extended-free-space implementation](https://raw.githubusercontent.com/FDOS/kernel/master/kernel/dosfns.c)
returns data sectors rather than the full raw extent. Its [block I/O cache](https://raw.githubusercontent.com/FDOS/kernel/master/kernel/blockio.c)
must be flushed/invalidated before raw repair as well as afterward. Reject
Windows enhanced-mode sessions, unrecognized DOS ownership, busy locks and
standard-handle redirection onto the target volume. Selector/packet/error/
range/cache/lock ownership is checked against the actual production adapter.

Actual DOS application execution under DOSBox repairs lost chains, bad tails,
circular chains, differing FAT copies and wrong FSINFO counts on sparse volumes
with the canonical FAT32 geometry. Independent fsck.fat/mtools verify repair
and original file bytes. This executes a utility against files; no kernel,
legacy boot profile, OS image build or QEMU was run. Physical raw-disk repair
and BIOS boot remain lead qualification. The runtime formatter regression
fails the exact pre-fix missing-DOSFSCK payload and independently reads back all
files on four fitting diskette geometries; an undersized disk is refused.

### Internet identity and content consumers

[PKCS#12/RFC7292](https://www.rfc-editor.org/rfc/rfc7292),
[PBES2/PBKDF2/RFC8018](https://www.rfc-editor.org/rfc/rfc8018) and
[RC2/RFC2268](https://www.rfc-editor.org/rfc/rfc2268.html) define the imported
formats. MAC verification precedes safe-content decryption; key/certificate
matching precedes publication. Modern AES/SHA256 and legacy RC2/3DES/SHA1 PFX,
encrypted PKCS#8 and unordered chains have independent OpenSSL fixtures.
Explicit per-DNS identities and connection-owned keys serve actual BearSSL
mutual TLS. Auxiliary CA chains support missing intermediates while only Root
supplies website trust. All five historical collections retain real import,
export and removal. Other People and Publishers never silently become TLS
roots; mail/signature application consumers are distinct from certificate
management. Import passwords are transient, masked and wiped on success,
error, chooser cancellation, worker-start failure, page changes and shutdown.
The bounded importer limits individual and aggregate KDF work and nested bags.

[W3C PICS service descriptions](https://www.w3.org/TR/REC-PICS-services/) and
[PICS labels](https://www.w3.org/TR/REC-PICS-labels/) specify custom categories,
multivalued inclusive ranges and optional extension data. The actual applet
imports immutable machine snapshots, configures exact named-value permissions
or numeric bounds and persists pending changes. The browser checks snapshot
identity, applies the installed service vocabulary to actual HTTP/META labels
and denies malformed/missing/forbidden values. Range checks inspect forbidden
interior named values as well as endpoints. Unsupported mandatory extensions
are refused; supported optional numeric extension data is accepted. Remote
label-bureau retrieval, signature trust and external icon fetching are separate
services, not newly claimed consumers of imported vocabularies.

### Multimedia runtime and lifetime

Resource Kit chapter12 and23 distinguish usable device/decoder services from
configuration dialogs. [waveOutOpen](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-waveoutopen),
[acmDriverAdd](https://learn.microsoft.com/en-us/windows/win32/api/msacm/nf-msacm-acmdriveradda)
and [ICInstall](https://learn.microsoft.com/en-us/windows/win32/api/vfw/nf-vfw-icinstall)
require actual mapper selection and driver callbacks. The narrowly imported MM
runtime provides independent controller DMA/claims/clock/capture/IRQ ownership,
resolved WinMM engine ownership and preferred future mapper opens, including
MCI. Foreign ACM/VfW managers execute real driver decoding and checked lifetime
messages. CP Advanced uses the real registration/manager helper, authenticated
worker results and bounded cancellation/reaping. Imported GSM notices, source
pins and the private helper/import bindings are in the payload recipe.

Exact pre-import endpoint/foreign-decoder assertions fail. Actual production
fixtures verify independent PCM/pixels/positions, route retention, preferences,
registration/configuration/removal/cancellation and final module cleanup.
Six codec, six certificate and five custom-rating toolkit frames were reviewed.
The unrelated provider/codec widget-ID collision found by integration tests was
corrected. The original concurrent-close fix remains in the imported runtime.

All six review findings now have implementations and old-source regressions.
Host qualification remains blocked where mandatory LeakSanitizer cannot inspect
threads in this sandbox; the lead must run those unchanged gates successfully.
Canonical target compilation, ABI oracle and generated API-reference results
are recorded with the exact command in the final report. The lead retains
canonical build, acc-t23, original application/installer and physical device
qualification. No feature deferral or new owner decision is requested.

## Claude review and completion (2026-11-07)

Codex ran out of credit during the final round; Claude reviewed the
uncommitted work (Dial-Up PPP over lwIP, provider bindings and passwords,
multimedia/codec pages, display refresh, rescue tools) and reran the host
suites with LeakSanitizer enabled (it works on this workstation).

Defects fixed:

1. **Every host harness that compiles `apps/control/app.c` failed to
   build.** `rating_storage.h` (custom .rat services) included `<unistd.h>`
   after `<ciuki/abi.h>` without the host guard that every other mixed
   translation unit uses (`#undef _SC_*` before `<unistd.h>`, e.g.
   `apps/libdeskui/widgets.c`); the workaround at the top of `app.c`
   (host `<unistd.h>` first) turned that into `-Wmacro-redefined` errors.
   The header now carries the standard guard and the workaround is gone.
   Regression: the Display panel harnesses
   (`test_desktop.py DesktopTests.test_control_display_*`) fail to compile
   before and pass after.
2. **Provider password rows.** `publish()` fills one row per read/full
   password of every share; a compile-time assertion now ties
   `CP_PROVIDER_ROWS` to `NS_SHARES*2` so a larger share table cannot
   overflow the view.
3. **Stale frame pin.** `cp-internet-content` gained the "Custom rating
   services (.rat)..." button after its pin was recorded; the frame was
   reviewed (no clipping, readable spacing) and re-pinned.

Reviewed without change: the kernel PPP worker (COM lease, AT dialing with
a dial-string whitelist, bounded LCP teardown before the PCB is freed,
credential erasure after the worker stops, per-session ownership), the
phonebook (no stored passwords, owner/generation checks, atomic save), the
provider bridge (LM-hash old-password check, wiping), the multimedia
catalogue's PE export parsing, the DOSFSCK DPMI/INT 21h 7305 adapter
(FreeDOS identity, Windows-session refusal, redirected-handle refusal,
flush before raw reads, level-0 lock, read-modify-write of partial
sectors) and the PKCS#12 key-derivation bounds.

Open items recorded for the lead: the i386 PE conformance case of
`tests.host.win32.codecs.test_codecs` crashes in `cc_thread()`
(`sdk/win32/codecs/driver.h`, imported unchanged from fx-bc-mm and
identical in beta-img27), which calls the result of
`GetProcAddress(GetModuleHandleA("kernel32.dll"), ...)` without a NULL
check; and this lane still carries its own refresh-identity fix and early
copies of fx-bc-pwst files, which overlap the pwst implementation already
integrated in beta-img27 (see `build/codex/fx-bc-cp-report.md`).

## fx-bc-unsandboxed lane axq (2026-11-11)

The checks this lane could not run in the Codex sandbox (LeakSanitizer under ptrace, Wine
sockets, Watcom `wmake`) ran on the host. Results, the defects they exposed and their fixes
are in [fx-bc-axq.md](fx-bc-axq.md). The CP-8 gates (certificates, Content Advisor, extensions, Dial-Up PPP, completion, NetSurf surfaces) pass with LeakSanitizer.
