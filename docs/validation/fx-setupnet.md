# Setup adapter refresh, copy progress and password focus

## Sources and implementation decisions

- Microsoft Windows 98 Resource Kit, chapter 2, “Enumeration of Plug and
  Play on First Boot” (`wrkc02_1.htm` in the owner's read-only extracted kit):
  Setup enumerates and verifies existing hardware. Setup and Device Manager
  therefore continue consuming the same kernel device inventory.
- Resource Kit, chapter 15, “Automatically Configuring IP Addresses with
  DHCP” (`wrkc15_3.htm`): installing TCP/IP enables automatic DHCP by default;
  manual addressing disables it. Keep Setup's DHCP default for an admitted
  NIC regardless of cable state. With no NIC, leave NETWORK.INI absent,
  preserving CiukiOS's existing missing-file DHCP fallback for future hardware.
- [Microsoft automatic TCP/IP addressing documentation](https://learn.microsoft.com/en-us/windows-server/troubleshoot/how-to-use-automatic-tcpip-addressing-without-a-dh)
  distinguishes DHCP configuration from availability of a server. No APIPA or
  other network-stack policy changes are part of this fix.
- [Intel 8254x Software Developer's Manual](https://www.intel.com/content/dam/doc/manual/pci-pci-x-family-gbe-controllers-software-dev-manual.pdf),
  section 4.1 (printed pages 71–72) and table 5-1 (page 95): 82540EM
  desktop uses vendor/device 8086h:100Eh and Ethernet class 020000h. Preserve the existing
  kernel class and binding logic; READY follows ready/running, not link state.

## Regression analysis

Within 72387f1e5..a84a495c6, commit 72d91c3cb changed
st_network_refresh() to clear and re-query the entire device inventory as
well as the network state. Unlike the initialized requests in st_inventory(),
these cleared records lack version/size. sdk/libciuki/posix.c forwards the records unchanged;
devices_query() rejects the missing header with EINVAL. Refresh then replaces
the previously successful inventory with an unavailable adapter. Restore both
request headers on each refresh, including after a prior failure.

The native PCI name lookup only changes names and propagates syscall errors;
it does not remove adapters. Cache successful and unsuccessful lookups by all
four PCI identity components for the lifetime of Setup's native adapter.

network_binding() checks PCI bus/device/function/vendor/device and sets READY
for ready && running unless quarantined. net.c initially assigns the reason
"admission"; a successfully running interface can retain that text. It is not
an error. A VirtualBox-shaped inventory test exercises this binding and the
legacy nodes: 27 of 64 records, with the e1000 READY both with link up and
with link down, without changing the inventory capacity or the kernel ABI.

Copy and verification share the existing COPY transaction phase. Private
snapshot counters distinguish read-back progress without changing the public
transaction API or disk layout. Only the current file group is active during
copy; read-back has its own row and counters and no copy ETA.

Password plaintext remains in Setup's wiped secret storage. Only masked
characters enter libdeskui's edit renderer, sharing its focus cue, scrolling
and caret geometry with ordinary edit fields.

Host verification and integration limitations are recorded in
build/codex/setupnet-report.md.

## Host validation

The production Setup harness passes its full scenarios, 72 frame references
and 36 localized mode/page fixtures; the report-destination run passes nine
references. The old refresh, with only the two header initializations removed,
fails the running-adapter assertion. The corrected refresh passes repeated
queries with both link states. The native name test observes three database
open attempts for three PCI identities, including an unsuccessful lookup.

The device inventory suite, libsetup transactions in both layouts (including
read-back counters and installed network settings), the production network
settings loader, nine unchanged toolkit frames and the Setup localization
check (461 marked strings) pass. ASan/UBSan ran with the caller's instructed
ASAN_OPTIONS=detect_leaks=0 sandbox setting. LeakSanitizer, H1 and image/guest
qualification remain with the lead; no hardware evidence is claimed here.

## Round 2 policy and completion callbacks

Rechecked Resource Kit chapter 2 (`wrkc02_1.htm`, enumeration and device
verification) and chapter 15 (`wrkc15_3.htm`, automatic DHCP), and the Microsoft
and Intel primary sources linked above. Retaining a failed device's identity
does not make it configurable. Setup and the offline writer now use the same
private READY-network-record predicate, independent of cable state. An
interactive page with no usable adapter keeps the automatic DHCP choice; the
writer leaves NETWORK.INI absent for automatic/manual choices without usable
hardware. An explicit `Network=none` is distinct and always writes disabled
settings, including for failed, quarantined or absent devices. No public
records, kernel states, or installed payload/disk-layout rules change.

A file-completion callback is a paintable snapshot. Keep its active group
until the next file or verification takes over, and render that group active
even if its final file just completed. This also covers the interval after the
last copied file while directory metadata and disk flush finish. Verification
then clears the copy group and activates its own row. Host coverage captures
real transaction completion snapshots in both layouts and feeds them through
the production Setup renderer in English and Italian; no active field is
filled in by that replay.

The first COPY callback shows the group of the first file the copy will write.
The transaction records it while it prepares the manifest, because the copy
walks the same records in the same order. The installed native layout copies
shared assets and programs before the system files; showing the system row
first would light it, return it to pending and light it again later.

The progress line of the Installing page ("64 of 128 files, 4 MB of 8 MB") was
not marked for translation and stayed English in Italian. It is now in the
catalog, and the replay checks it in both languages. The pinned copy frames
now use a partially copied state with one active step; their previous fixture
left both group counters at zero.

With no usable adapter the summary page reads "Network: automatic (DHCP)":
this is the setting the installed system applies to an adapter found later.

Known limit, unchanged by this work: a manual address is stored for the first
network interface of the kernel's list. On a computer with two adapters whose
first one failed, Setup names the second (the usable one) and the manual
address is saved for the first; the usable adapter then starts with DHCP.

The full Setup, libsetup, report-destination, device inventory, network
settings and localization suites pass with LeakSanitizer enabled. Eight
negative checks (one defect put back in each) all fail in the expected
assertion. These are host results; the installed first boot still needs the
guest evidence listed in build/codex/setupnet-report.md.
