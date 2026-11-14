# Internet time (fx-sntp)

The system service uses unicast SNTPv4 over the pinned lwIP 2.2.1 raw UDP
API, confined to its TCP/IP thread. Disk and RTC work runs on a separate
normal-priority service task. Boot and the desktop never wait for a reply.

Research and implementation decisions:

* [RFC 4330, sections 3–5](https://www.rfc-editor.org/rfc/rfc4330): send
  mode 3, accept mode 4/version 4, check source/port and echoed originate
  timestamp, reject unsynchronised/invalid strata and zero timestamps.
  Compute offset using all four timestamps and bound round-trip delay.
* [RFC 5905, sections 6, 7.4, 8 and 14](https://www.rfc-editor.org/rfc/rfc5905):
  unfold the timestamp era around the running UTC clock; DENY/RSTR stop
  requests to that configured server, RATE doubles the interval. Unknown
  KoD codes do not set the clock. This is an unauthenticated leaf client.
* [NIST's Windows XP instructions](https://tf.nist.gov/service/pdf/win2000xp.pdf),
  especially the Internet Time screenshot, show a selectable server,
  Update Now, last result and weekly scheduling.
  [Microsoft's XP support record](https://learn.microsoft.com/en-us/answers/questions/2526468/internet-time-on-xp)
  documents the time.windows.com selection. CiukiOS follows this interaction
  with the directive's pool.ntp.org default and time.windows.com/time.nist.gov
  alternatives, plus a custom hostname.
* [Upstream lwIP SNTP](https://raw.githubusercontent.com/lwip-tcpip/lwip/STABLE-2_2_1_RELEASE/src/apps/sntp/sntp.c)
  uses raw UDP/DNS callbacks. The repository archive contains it, but its
  build recipe does not compile apps/sntp. A small CiukiOS adapter implements
  the required result reporting, cancellation, KoD and service handoff
  directly; no new upstream code is copied or vendored.
* Existing `proc/timezone.c` commits the local RTC and its persisted bias;
  SNTP reuses that transaction. Offsets at most 1000 ms slew at 500 ppm;
  larger offsets step. Monotonic time is unchanged. Network acquisition and
  weekly deadlines use monotonic milliseconds. Failed attempts back off for
  one hour, manual requests have a minimum 15-second spacing, and link loss
  cancels outstanding DNS/UDP work.

Settings are administrator-only and persisted by the service. Reads and
Update Now return immediately, with pending/completion state available to
the panel. A failed settings write preserves the active configuration.
There is no server function, broadcast mode, NTS, or leap-smear policy.

The time syscall accepts a separate version-1 `ciuki_sntp` record (176
bytes) alongside the unchanged 208-byte time-zone record. All added fields
and constants are in the ABI oracle. Realtime wait-word deadlines consume
this same clock and convert their remaining interval through the active
slew; they cannot silently use the old unslewed seed.

The existing network memory proof now charges one additional 32 KiB task
stack (nine tasks total); its measured upper bound is 3,547,136 bytes,
within the unchanged 4 MiB ceiling. The time service's private BSS is 182
bytes before alignment. No per-machine image or memory limit is added.
