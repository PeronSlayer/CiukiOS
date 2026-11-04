# T23 img18: caller cancellation must not eject a USB disk

## Evidence and source comparison

The supplied `t23-img18-BOOT.LOG` records the Lexar 05dc:a81d mounting as
F: (lines 9329–9338) and G: (9430–9440). Both disappear after a TEST UNIT
READY (`cmd=00`) CSW is refused before descriptor submission (9367–9376,
9540–9550): `result=-110`, `valid=0`, `td=00000000`, `frames=0`,
`elapsed_ms=0`. The root port is still connected and enabled (`00000095`).
The following queue records each count one cancelled request and no device
timeout. This establishes a host-side refusal followed by quarantine, not
an observed USB disconnect. The records cannot distinguish caller deadline
expiry from a signal or other cancellation, nor establish the contents of
the songs or their playback. The other stick (1516:8628, E:) has an actual
port disconnect at tick 935779 (9225–9227).

Research completed before implementation:

- The local Windows 98 Resource Kit, chapter 30, `wrkc30_1.htm` (WDM/USB)
  and `wrkc30_5.htm` (Troubleshooting USB, lines 21–52), documents the
  layered USB host/class-driver model and diagnosis using controller,
  port, power and device state. It does not specify BOT cancellation or
  authorize treating an application timeout as unplugging a device.
- [USB MSC Bulk-Only Transport 1.0 §§3.4, 5.3.3–5.3.4](https://www.usb.org/sites/default/files/usbmassbulk_10.pdf)
  requires finishing the outstanding CSW before another CBW, or restoring
  framing with class reset, Clear HALT IN, Clear HALT OUT. A caller stopping
  its wait cannot silently abandon an issued CBW.
- [Intel 82801CAM ICH3-M datasheet §5.16.2.2](https://edbatalha.info/compaq-n610c/Intel%2082801%20ICH3-M%2029071601.pdf)
  describes descriptor-driven transactions and QH advancement. A refusal
  with no valid TD does not demonstrate a device transaction timeout.
  The repository's `assets/drivers/CATALOG.TXT`, pack inventory and
  `third_party/drivers/` have no applicable UHCI vendor source/manual;
  the existing USB contract already cites this Intel document.
- [Microsoft USB pipe abort documentation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdfusb/nf-wdfusb-wdfusbtargetpipeabortsynchronously)
  separates request cancellation and completion from device removal. This
  is modern WDF documentation, not evidence of a Windows 98 implementation.
- [Linux v6.12 usb-storage transport.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/usb/storage/transport.c)
  distinguishes aborted commands from transport errors, waits for unlinked
  requests to finish, and uses reset recovery for lost BOT framing. No code
  is imported.

Repository comparison: `usb_storage.c:bulk_end` clips each phase to
`blk_request_remaining_ms()`, while `live()` treats
`blk_request_interrupted()` as disconnect. A zero caller budget thus becomes
an immediate UHCI timeout, an invalid CSW and a terminal device fault.
`block_take`, readiness wrappers and the final block-I/O error fallback also
turn caller failures into quarantine. `cache.c:prefetch_now` returns
milliseconds although request clocks and `blk_request_remaining_ms` use
microseconds; this is a separate unit error, not proof of this trial's cause.

## Implementation decision

Check caller cancellation/deadlines before acquiring the host and before
issuing each CBW. Once issued, finish the command's data and CSW under the
existing USB transport, bind and hardware-check bounds. Physical connection,
controller health, DMA retirement and protocol validation still apply.
Complete necessary REQUEST SENSE independently of the caller so cancellation
cannot disguise a genuine media change. Return caller errors at safe
boundaries without quarantine; an issued successful write/flush keeps its
completion result and is never resent. Preserve the existing readiness
checks, including unit-attention handling; caching TUR is unnecessary to fix
this correctness defect. Convert the prefetch request clock to microseconds.

Add bounded per-request serial records naming the caller error, command,
boundary, last tag, controller tick and online state. Hardware confirmation
must repeat the Lexar browse/play/cancel/reopen sequence: a caller-stop record
must leave the medium mounted and a later read must work. Genuine disconnect
and transport-fault records must still remove the medium. Exact host commands
and results are recorded in `build/codex/fx-t23-usbeject-report.md`.
