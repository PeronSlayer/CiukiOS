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
