# fx-hlautorun: the Half-Life CD autorun shows no window, a later CD read fails with 1117, the logon-screen shutdown fails with error 16

Directive: `docs/directives/fx-hlautorun.md`. Evidence: the real-hardware trial of
beta-img13 (hardware image `e53ffd38`, build `a33d8d030`). The private boot log was read in
place under `legacy/local/`; nothing from it is copied here, only figures derived from it.

## A. AUTORUN.EXE waits two minutes without a window

### What the process was doing

- The first autorun process ran for about 130 s and had one thread.
- After start-up its thread did almost no user work, about 1-3 ms per second.
- About 74 `[win32] activity` windows name their longest call. All of them name
  `IPCReceive:2147483648:64`, the native `CIUKI_SYS_CHANNEL_RECV` with `edx=0`: a
  blocking channel receive. No window names `Wait` (op 257), which is the path of
  every USER message wait (`GetMessage`, `MsgWaitForMultipleObjects`, modal loops).
  So the thread was not waiting for a message or a timer.
- The longest receive in each window is 503-560 ms, nearly always 508-512 ms.
- The blocked time per window is quantized in steps of about 1,270 ms (1,260-1,290;
  2,545-2,555; 3,969), plus the 1,000-1,040 ms windows that hold the tail of a call.

### Which service

In a Win32 process, the blocking channel receives are the synchronous service RPCs:
w32srv (`ntdll/server.c`), REGISTRY (`ntdll/registry_broker.h`), ACCOUNTS
(`advapi32/rpc.c`) and the start-up compat query. w32srv logs `slow-rpc` above 250 ms, and
it logged none for this process after its start-up compat query.

A Win32 registry call is one `broker_exchange`, which makes four RPCs: BEGIN, PART,
COMMIT and READ.

- The registry service checks the caller on every RPC (`current()` in `rb_exchange`).
- It checks the caller again after a COMMIT dispatch.
- Each check made two ACCOUNTS lookups on a new ACCOUNTS link.
- ACCOUNTS took new links only after its 250 ms idle wait. This is the cause that
  fx-q3ping measured on the VISE installer (`docs/validation/fx-q3ping.md`, §1).

So each RPC cost about 250 ms, and the COMMIT, with two checks, about 510 ms.

| RPC | Identity checks | Cost |
| --- | ---: | ---: |
| BEGIN | 1 | ~250 ms |
| PART | 1 | ~250 ms |
| COMMIT | 2 | ~510 ms (the "longest" of every window) |
| READ | 1 | ~250 ms |
| **one registry API call** | 5 | **~1,260 ms** |

The 1,270 ms quantum of the windows matches one registry API call. The autorun therefore
made about (3,373.9 − 3,252.5) s / 1.27 s ≈ 95 registry calls between its first file read
and its second.

That count is ordinary for a 1998 MFC-style program:

- each `CWinApp::GetProfileString`/`GetProfileInt` under `SetRegistryKey` is an open, three
  creates, a query and four closes, that is 9 registry calls;
- the reused Wine DLLs read their own settings when they load.

At about 1.3 s per call, the program needed more than two minutes before it reached its
`CreateWindow`.

### Ruled out

- **`CreateActCtxW`.** The stub returns `INVALID_HANDLE_VALUE` with
  `ERROR_CALL_NOT_IMPLEMENTED`; the documented failure value is `INVALID_HANDLE_VALUE`
  ([CreateActCtxW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-createactctxw)).
  Activation contexts arrived with Windows XP, so a 1998 program does not import this
  call; one of the reused Wine DLLs makes it. After the same stub, the second and third
  instances ran their single-instance check and exited with code 0, and the first instance
  went on to read its data. The failure is not fatal.
- **Bitmap, palette or display query; DDE or shell call.** None of these is a channel
  receive on a registry-sized quantum. No `Display`, `Message` or `Wait` call is among
  the longest calls.
- **A message that never arrives.** That would be a `Wait`, not `IPCReceive`. This is
  the same conclusion fx-q3ping reached.

### Fix

The cause is fixed by **fx-q3ping**, branch `wt/fx-q3ping`, commit `e77bb9946`:

- the registry keeps one ACCOUNTS link;
- ACCOUNTS serves an open link at once;
- both lookups still run on every check.

A registry call then costs four short round trips instead of about 1.27 s. This branch
starts from `wt/beta-img13`, which does not contain that commit, so no second copy of it
is made here. **The Half-Life autorun needs fx-q3ping in the same image.**

The same accept latency is the class that **fx-acceptwake** (native service poll wakes on a
pending connection) closes for every native service, so a later change to the registry's
link handling cannot bring it back.

The autorun itself was already proved on the H1 host (fx-hlis5,
`tests/host/win32/installers/test_is5boot.py` `LocalEngineTests.test_disc_menu_install_in_profile_session`):
with the H1 registry service, whose calls are immediate, the disc menu appears, its install
item starts `is5boot.exe` and the engine shows its first dialog. That test needs the
original disc mounted on the host and is skipped otherwise. So the menu's API sequence
works; on CiukiOS only the cost of each registry call kept it from appearing. The fixture
that reproduces A's cost is fx-q3ping's: `tests/host/security/runtime_protocol_test.c`
counts the registry's ACCOUNTS connects per Win32 registry call, and fails on the old
per-check link.

fx-q3ping also names the peer of every channel wait (`peer=pid:name` on `[win32] activity`
and `syscall-slow`). The next trial therefore shows the registry directly instead of
needing this arithmetic.

Not changed, recorded for the lead:

- Each Win32 registry call stays four RPCs and five identity checks.
- The broker already accepts a single-shot `RB_WIN32` request.
- Using it from the client cuts this to one RPC and two checks. Doing so needs a
  fallback for replies larger than `RB_BODY_MAX`: `win32_dispatch` faults the broker on a
  dispatch error. After fx-q3ping each check costs milliseconds, so the change is not
  needed for this defect.

## B. ERROR_IO_DEVICE (1117) on the second CD read

### Sequence

1. The disc was mounted at about 3,243 s, and the autorun read its first 680 KB at about 3,252 s.
2. D: then had no I/O for about 122 s; the media poller sends only TEST UNIT READY.
3. At about 3,374 s the autorun's 441,856-byte `ReadFile` issued READ(10) at LBA 29199,
   inside the volume (189,659 blocks).
4. After exactly 2,000 ms the ATA layer timed the packet out. The status was `D0h`:
   BSY set, the drive still working.
5. `failure()` stopped and quarantined the whole secondary channel.
6. The next TEST UNIT READY returned `EQUARANTINED`. The optical service dropped the
   medium, and the desktop announced "Disc ejected".
7. The read returned EIO, which Win32 reports as 1117.

### Cause

Every packet except an explicit START STOP UNIT had a 2 s elapsed deadline
(`ATAPI_COMMAND_MS`, f4-02). A CD-ROM drive that has idled stops its spindle, and its next
medium access spins it up again while the drive holds BSY. That takes seconds:

- Linux gives every sr (SCSI/ATAPI CD) command `SR_TIMEOUT` = 30 s
  ([drivers/scsi/sr.h](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/drivers/scsi/sr.h)).
- The old IDE layer waits `ATAPI_WAIT_PC` = 60 s for a packet command, `WAIT_CMD` 10 s
  and `WAIT_WORSTCASE` 30 s
  ([include/linux/ide.h, v4.19](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/include/linux/ide.h?h=v4.19)).
- In a low power condition the device must return to the active condition to process a
  command that accesses the medium (T10 power-condition proposals
  [06-299r1](https://www.t10.org/ftp/t10/document.06/06-299r1.pdf); for ATA,
  [LKML](https://lkml.iu.edu/hypermail/linux/kernel/0203.2/0926.html): "each ATA command
  which requires media access will result in a transition to power state active";
  [OSDev ATA/ATAPI Power Management](https://wiki.osdev.org/ATA/ATAPI_Power_Management)).
- SFF-8020i §5 and §10 (already the reference of f4-02) give no 2 s bound for data
  commands.

Ruled out:
- **Read size and extent crossing.** The READ(10) was one 64 KiB-or-smaller packet,
  inside the volume and accepted by the drive (it was BSY, not CHECK CONDITION).
- **A transport fault.** A transport fault would show DF, ERR, a wrong phase or `FFh`,
  not plain BSY with DRDY|DSC.

### The other spin-up behaviour

A drive may also answer a medium access during spin-up at once with CHECK CONDITION,
NOT READY, ASC/ASCQ 04/01 ("logical unit is in process of becoming ready") instead of
holding BSY. The old code took that sense as a medium change: `media_changed(NOT_READY)`
started a new generation, the optical service dropped D:, and the read returned EIO, which
is again 1117. Linux retries exactly this sense after a delay: `scsi_io_completion_action`
gives NOT READY 04/01 `ACTION_DELAYED_RETRY`, bounded by the command's timeouts
([drivers/scsi/scsi_lib.c, v6.12](https://elixir.bootlin.com/linux/v6.12/source/drivers/scsi/scsi_lib.c)).
The USB storage bind in this tree already waits out 04/01 the same way
(`src/kernel/usb/usb_storage.c`, 100 ms steps).

### Fix

`atapi_packet_deadline_ms` (`src/kernel/drivers/ata.c`, constant `ATAPI_MEDIUM_MS` in
`ciuki/ata.h`) sets the deadline by opcode:

| Commands | Deadline | Reason |
| --- | ---: | --- |
| READ(10) 28h, READ CD BEh, READ TOC 43h, READ CAPACITY 25h, READ SUB-CHANNEL 42h, PLAY AUDIO MSF 47h, PAUSE/RESUME 4Bh | 30 s | medium access: may spin up (Linux sr) |
| START STOP UNIT 1Bh without IMMED | 10 s | unchanged (f4-02) |
| TEST UNIT READY, REQUEST SENSE, INQUIRY, MODE SENSE, PREVENT ALLOW, STOP PLAY, immediate START | 2 s | no spindle wait; keeps the 1 s media poller bounded |

- A drive that stays BSY for the whole medium deadline is still a transport fault: it
  quarantines the channel, as before.
- A transport fault on READ(10) is still never retried.
- **Becoming ready.** `packet_checked` repeats a medium-access packet that got NOT READY
  04/01, after `ATAPI_BECOMING_READY_MS` (100 ms) each time, within the same
  `ATAPI_MEDIUM_MS` deadline. The CHECK CONDITION comes before any data, so the repeat is
  the same request. The generation is not changed while the drive becomes ready. When the
  deadline runs out, the old handling applies: NOT READY medium, new generation, EIO, and
  no quarantine. Every other sense, and every control packet, keeps the single-shot rule.
  The records are `[optical] media ... stage=becoming-ready opcode=.. generation=..` at the
  first answer and `... retries=N elapsed_ms=.. result=..` at the end.
- The channel mutex is held through a spin-up, which serializes the ATA peer as every
  packet already did.

Design record: amendment in `docs/design/optical-drive-binding.md`.

**The class.** Every ATAPI command reaches `packet_admit` → `packet_checked` with this
deadline:
- ISO mount reads;
- `ReadFile` on D:;
- the CD-audio READ CD and PLAY paths;
- the DOS VM CD-audio paths, which go through `atapi_packet`.

The TOC and capacity reads of `atapi_ready` take the medium deadline too.

## C. Shutdown error 16 at the logon screen

### Cause

The logon screen's message "Shutdown could not complete (error 16)" is the
`LGN_STATE_POWER_UNCERTAIN` branch. It requires call 73 to return EBUSY after
`power_progress = UNCERTAIN`, and only one place does that:
`power_devices_quiesce_terminal()` failing after a successful storage flush.

Its last step is `ata_power_quiesce()`, which fenced every discovered channel with
`channel_fence()`, and `channel_fence()` reports idle only when `!c->stopped`. Part B had
stopped the secondary channel, so the fence refused on every attempt of that boot. The
power-off path returned EBUSY after the irreversible step, and the user was told to press
reset. This is deterministic; it needs no other refusing device.

The `[power] native quiesce failed` record went to the serial line only. The flush before
it had already run `bootlog_shutdown()`, which closes BOOT.LOG, so the disk log ends at the
power request.

### Audit: every refusal on the orderly path reachable from the logon screen

| Stage | Refusal | Before or after the irreversible step | Reaches BOOT.LOG before | After |
| --- | --- | --- | --- | --- |
| concurrent request | EBUSY, `power_running` | before | yes | yes |
| `storage_sync`: blackbox / startup-log | EBUSY | before (logon retries 5 s) | yes | + component STORAGE |
| `storage_sync`: `bootlog_shutdown` drain owner | EBUSY | before | yes | + component STORAGE |
| `storage_sync`: `storage_shutdown` (dos image check, namespace, writer, reservations, open node on the current generation of a drive, POSIX holders) | EBUSY | before (logon retries) | **no**: BOOT.LOG is already closed | serial + QUERY component STORAGE; residual, see below |
| `net_power_quiesce`: lock/drain timeouts | EBUSY | after (UNCERTAIN) | no | serial + QUERY NETWORK |
| `net_power_quiesce`: quarantined NIC | EIO | after | no | **preflight record in BOOT.LOG** + NETWORK |
| `audio_power_quiesce`: lock timeout / quarantined | EBUSY / EIO | after | no | preflight (quarantined) + AUDIO |
| `usb_power_quiesce`: take timeout / host quarantined before shutdown | -16 / EIO | after | no | preflight (quarantined) + USB |
| `ata_power_quiesce`: channel stopped by an earlier fault | EBUSY | after | no | **fixed** for packet-only channels; a stopped channel with a fixed disk: preflight + DISK and channel |
| `ata_power_quiesce`: owner, active command, BSY/DRQ on a live channel, bus master not provable | EBUSY | after | no | serial `[ataN] power fence refused cause=...` + DISK and channel |
| provider soft-off (APM worker pending/not connected, ACPI) | EBUSY / EIO | after (STOPPED) | no | serial + QUERY PROVIDER |

The trial's case, a mounted CD whose last read failed and whose reading process was
killed, is covered by these stages:
- **storage.** The fault had already dropped the medium. The D: nodes of the old
  generation are skipped by the open-node check (`ro && generation != current`), and the
  killed process's handles were closed when it was torn down. So storage did not refuse,
  and the trial's flush completed.
- **ATA fence.** It refused, as shown above.

### Fix

1. **ATA fence** (`ata_channel_power_fence`, used by `ata_power_quiesce`). A stopped
   channel is contained when all of these hold:
   - it holds only packet devices;
   - no task owns it or has a command active on it;
   - its bus master is stopped, or bus mastering is revoked and read back
     (`ata_dma_revoke` halts when it cannot be).

   Such a channel counts as fenced for the power-off. A stopped channel runs no command,
   and `failure()` already set nIEN and masked or quarantined its interrupt and claims. A
   read-only packet device has no write cache whose data a power cut could lose.

   Unchanged:
   - a stopped channel with a fixed disk refuses (its data may not be durable);
   - a live channel whose device stays BSY/DRQ refuses;
   - `ata_channel_idle()` (the driver-registry release proof) stays strict.

   Each refusal is logged with its channel and cause. `ata_power_quiesce()` names the
   first channel that refused in that attempt, and `ata_power_refused_channel()` returns
   it.
2. **Naming the refusing component.**
   - `power_devices_quiesce_terminal()` runs net, audio, USB and ATA one by one and
     records the first that refuses (`power_devices_refusal`).
   - `power.c` logs `[power] shutdown refused stage=<flush|quiesce|soft-off>
     component=<storage|network|audio|usb|ata|provider> instance=<n> error=<errno>`.
   - It reports the same in call 73 QUERY bits 8-15 (`CIUKI_POWER_COMPONENT_*`) and
     16-23 (instance), new constants in `abi.h` with `abi_layout` rows. QUERY users test
     bits, so the added bits change nothing for them.
   - Each REBOOT/OFF attempt clears them.
3. **BOOT.LOG before the message.** `power_devices_quiesce_preflight()` reads, without
   locks or changes, the refusals that are certain: a quarantined NIC, a quarantined sound
   device, a USB host quarantined before shutdown, a stopped ATA channel with a fixed
   disk. `power.c` logs `[power] preflight refusal expected stage=quiesce ...` just
   before the storage flush, while BOOT.LOG is still written; the flush drains it to the
   disk. The sequence itself is unchanged: storage is still made durable first.
4. **Desktop and Setup.** The same terminal text is shown by the desktop
   (`apps/desktop/client.c`) and by Setup (`apps/setup/app.c`) when their own REBOOT/OFF
   ends UNCERTAIN. All three now build it with `du_power_uncertain_text()`
   (`apps/libdeskui/power_refusal.h`, header only), which names the component from the
   QUERY bits. The SDK header `ciuki/power.h`, `execution-abi.md` and the generated
   `docs/developer-api.md` document the bits.
5. **Logon screen.**
   - LOGON copies QUERY bits 8-23 into UI_STATE flags (`LGN_STATE_REFUSED_MASK`, the
     encoder admits exactly those bits) and logs `[logon] power refused component=...`.
   - LOGON_UI names the component:
     - in the terminal message: "It could not stop the disk or CD-ROM controller ata1
       safely.";
     - in the refusal notice: "CiukiOS could not shut down: <component> did not stop
       (error N).".
   - The notice's bits are cleared when it is acknowledged; the terminal case keeps them.

Design record: amendment in `docs/design/power-policy.md`.

### Residual, not changed

- **Storage-volume refusals.** A refusal of the storage-volume stage comes after
  `bootlog_shutdown()`, so its `[storage] shutdown busy drive=X holder=...` and
  `[power] shutdown refused stage=flush component=storage ...` records do not enter this
  boot's BOOT.LOG file. They still reach the disk before the message: every `klog` record
  is also captured by the black box (`src/kernel/core/output.c`), the disk is still
  running at that point, and `flush_storage()` calls `power_checkpoint()`
  (`blackbox_checkpoint()`) right after the record. The next boot's BOOT.LOG starts with
  the black box replay (`bootlog_activate`, `blackbox_replay`), so the records appear
  there.
- **The boot log stays closed.** That refusal changes nothing else, which means BOOT.LOG
  stays closed for the rest of the boot if the user gives up; later records still reach
  the black box, which the storage writer keeps flushing. Reopening the log would need
  `bootlog_activate` from the power path, which rotates BOOT.LOG; predicting the holders
  would need the namespace lock. Either is a storage-contract change for the lead.
- **Refusals after the ATA fence.** Of the quiesce steps only the ATA fence runs after the
  system disk stops taking commands, so only its refusals cannot be checkpointed. The
  certain ones (a stopped channel with a fixed disk) are the preflight record; a transient
  one (an owner, a BSY device) reaches the serial line only.
- **The "Disc ejected" notice.** The desktop shows it when a transport fault quarantines
  the drive. With the longer deadline this needs a drive that is really wedged. Naming
  it as a device failure is a desktop change outside this directive.

## Tests (host, `nice -n 19`)

`scripts/test/host_kernel_tests.sh` passes (rc=0). The inventory in
`tests/host/test_kernel_latency.py` names `channel_fence_master` for the ATA failed-idle
`pic_mask` site, which is unchanged. The preflight predicates are ordinary prototypes in
`ciuki/power_sleep.h`, and the fixtures that link `power_quiesce.c` without an owner stub
them (`tests/host/audio/shutdown_order_test.inc`, `tests/host/power_sleep_test.c`).

- `tests/host/atapi_test.inc` `test_packet_spinup`, in `ata_test`:
  - the deadline table;
  - a 5 s spin-up READ(10) that completes, with nothing quarantined. With the old 2 s
    deadline it fails, its channel is quarantined and `max_packet_ms` < 5000: the trial's
    sequence;
  - TEST UNIT READY still bounded at 2 s;
  - a wedged READ failing between 2 s and 30 s;
  - the power fence of a stopped channel: it refuses with a fixed-disk peer and names
    `stopped_disk`, is contained when packet-only (the old code refused), and refuses on a
    live busy channel (`device_busy`).
- `tests/host/atapi_test.inc` `test_packet_becoming_ready`, in `ata_test`:
  - a READ(10) answered three times with NOT READY 04/01 completes with its data, in the
    same generation, with no quarantine (the old code returned EIO and changed the
    generation);
  - a drive that never becomes ready fails within the medium deadline as a NOT READY
    medium, without quarantine;
  - INQUIRY with the same sense, and a READ with NOT READY 3A/00, stay single-shot.
- `tests/host/power_sleep_test.c`:
  - the terminal barrier names network, audio, USB and ATA with its channel, and clears
    on success;
  - the preflight predicts each owner.
- `tests/host/power_runtime_test.c` `test_refusal_component`:
  - the trial (ata1) in the `[power]` record and QUERY bits;
  - the preflight record emitted before `storage_sync`;
  - STORAGE and PROVIDER refusals, and no bits for the ENOTSUP "safe to turn off" case.

  The fx-5 equality on QUERY now includes the STORAGE bits.
- `tests/host/security/logon_service_test.c` `power-refused`:
  - QUERY bits reach UI_STATE;
  - the notice is cleared on acknowledge;
  - the terminal case keeps ata1.
- `tests/host/desktop/shutdown_sequence_test.h` (desktop `test_shell_launcher`): an
  UNCERTAIN shutdown with QUERY naming DISK ata1 shows "It could not stop the disk or
  CD-ROM controller ata1 safely.".
- `tests/host/setup/setup_test.c`: an UNCERTAIN Setup power-off with QUERY naming USB
  shows "It could not stop a USB controller safely.".
- `tests/host/security/logon_ui_test.c`:
  - the terminal frame differs when a component is named;
  - the notice text for PROVIDER and USB;
  - the unchanged text without a component;
  - the existing goldens unchanged.
