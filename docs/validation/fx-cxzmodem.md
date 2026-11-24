# fx-cxzmodem: serial transfer qualification

Round 2, 2026-11-24 (`date -Is` checked before writing). Independent lrzsz
normal transfers and bidirectional SIGKILL/ZCRESUM recovery pass. YMODEM-G
receive passes 20 consecutive repetitions of each size 0, 4096 and 65573
(60 transfers); exact bytes, receiver control bytes and the complete null
batch header's CRC are checked. Leak-enabled host reruns remain with the lead.

## Sources and decisions

- Forsberg, [X/YMODEM Protocol Reference, section 5/Figure 6](https://techheap.packetizer.com/communications/modems/xmodem-ymodem_reference.html):
  G mode replies to a filename header with `G`, streams data without ACKs,
  replies to EOT with `ACK,G`, and does not acknowledge the null batch header.
  Correct Ciuki's extra header/null ACKs and its sender's ACK waits. Ordinary
  YMODEM keeps its existing handshake. Errors still cancel G mode with CAN.
- Upstream lrzsz [lsz.c](https://github.com/UweOhse/lrzsz/blob/master/src/lsz.c),
  `getnak`, `wcputsec`, `wctx`, `wctxpn`: Optiong skips block ACK waits,
  including block zero, while EOT requires ACK. The null header may retain
  nonzero metadata/padding; its empty filename ends the batch.
- Upstream [rbsb.c](https://github.com/UweOhse/lrzsz/blob/master/src/rbsb.c),
  `io_mode(0)`: exit calls `tcflush(TCIOFLUSH)`. On a PTY this can discard
  unconsumed final output. The failing pre-fix repetition 17, size 0, records
  lrzsz exit 0, Ciuki still waiting, no relay backlog, and only 134 sender
  bytes (133-byte filename header plus EOT). No null header reached the relay.
  Fix the harness by capturing lrzsz G sender stdout in a pipe and relaying
  those exact bytes to Ciuki's PTY. lrzsz stdin remains a raw PTY; Ciuki's
  stdin/stdout remain the other raw PTY. This is explicitly a hybrid capture,
  with unchanged 127-byte reads/37-byte relay writes, no synthesized replies,
  delays or protocol retries. Other cases retain full PTY input/output.
- Forsberg, [ZMODEM, October 14, 1988](https://techheap.packetizer.com/communications/modems/zmodem8.html),
  sections 7.2–7.4 and 11: retain Round 1's CANFC32/ZBIN32, four-byte checksums,
  escaping, CRC-16 fallback, ZCRESUM/ZRPOS and stale-ZEOF handling. Upstream
  [zm.c](https://github.com/UweOhse/lrzsz/blob/master/src/zm.c) supplies the
  independent implementation, not incorporated code. No Round 2 ZMODEM edits.
- [lsz manual](https://github.com/UweOhse/lrzsz/blob/master/man/lsz.1): lrzsz
  sends YMODEM-G on request but its receiver does not request it. Its matrix
  therefore covers Ciuki G receive; sender coverage uses independent wire
  vectors and production-pair batch/cancellation tests. XMODEM lacks a length
  field, so its witnesses use aligned binary data with a non-padding tail.
- Windows 98 Resource Kit, read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc21_2.htm`, Table 21.4,
  lists the transfer family and requires an error-controlled link for G mode.
  [C-Kermit tutorial](https://www.kermitproject.org/ckututor.html) informs the
  optional binary-mode peer; C-Kermit is absent and explicitly skipped.

## Witnesses

Final log: `build/codex/cxzmodem-round2-peer-final.log` (10 methods: 9 PASS,
1 optional C-Kermit SKIP). Diagnosis: `cxzmodem-round2-reproduce.log`.

| Witness | Result and evidence boundary |
| --- | --- |
| `test_independent_yg` | PASS: receive 0/128/2081, send 0/128; G-only header, no data/null ACK, EOT ACK,G, immediate sender completion, exact bytes and independent Python CRC oracle. |
| `test_lrzsz_yg_receive` | PASS: repetitions 1–20, each 0/4096/65573. Each checks exact file bytes, receiver transcript `GG ACK G`, empty filename in complete final block, and its CRC. Stops on first failure. |
| `test_lrzsz` | PASS: 27 normal cases (ZMODEM, ZMODEM-CR, YMODEM both ways at three sizes; G receive at three sizes; XMODEM-CRC, 1K, checksum both ways at 4096). Z cases require CRC-32 wire markers. |
| `test_lrzsz_crash_resume` | PASS: new processes after SIGKILL in both directions, nonzero on-wire ZRPOS, exact final 65573 bytes. Final partial lengths: send 32768, receive 4096. |
| Independent CRC/resume vectors | PASS: CRC-16/32, corruption rejected before file write, stale EOF, all byte values, escaped controls, ZCRESUM and ZRPOS=377. |
| Production-pair PTY normal/crash harness | PASS: all eight protocols, plus bidirectional SIGKILL/restart. Harness evidence only, not independent-peer qualification. |
| Terminal/serial regressions | PASS: all 17 tests, no skips, ASan/UBSan enabled; see report for exact commands. LSan is disabled only as explicitly required for this sandbox. |
| C-Kermit | SKIP: optional executable absent. |

Peer: lead-supplied official Arch lrzsz 0.13.1-1 package (signature verification
reported in the directive); `lrzsz-sz` and `lrzsz-rz` both report 0.13.1.
Measured package SHA-256:
`49af1373b3a79cc6e9d3255cb1ff1107b7e9beaaf808f4ef07bfd4d7be851c3c`.
No downloaded source is vendored. No kernel ABI/public SDK edits or panic paths.
The existing `.zpart`/`.zrec` callbacks, `.ht` decision and physical printing
qualification retain their existing scope.

## Reproduction

Run serially with `nice -n 19`. No test downloads packages or builds images.
Temporary adapters, files, PTYs, pipes and children are cleaned on failure too.

```sh
nice -n 19 env ASAN_OPTIONS=detect_leaks=0 CIUKI_REQUIRE_LRZSZ=1 \
  CIUKI_SZ="$PWD/build/downloads/lrzsz/root/usr/bin/lrzsz-sz" \
  CIUKI_RZ="$PWD/build/downloads/lrzsz/root/usr/bin/lrzsz-rz" \
  python3 -m unittest tests.host.desktop.test_transfer_peer -v
```

Outside the sandbox change `detect_leaks=0` to `detect_leaks=1`. Full exact
commands, terminal reruns and results are in `build/codex/cxzmodem-report.md`
(also mirrored as `fx-cxzmodem-report.md`). No H1, image, guest, UART/modem or
hardware result is claimed. The hybrid G output capture qualifies protocol
interoperability; it does not qualify lrzsz's PTY exit-flush behaviour or a
physical error-controlled serial link.
