# fx-fsload: DOS games run slowly in full screen (VM gets 25–64 % of the CPU)

- **Written:** 2026-11-01 15:00 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-fsload`, branch `wt/fx-fsload` from `wt/beta-img8` (`1e349e267`).

## Evidence (T23 trial of img8, `712f000a`)

The owner reports that DOS games now go full screen but run "in slow motion", and that Windows applications are generally slow. The `vm_perf_*` and `[cpu]` records below are per 5 s and per 2 s windows.

**Duke Nukem 3D (`gen=29920`):**
- `guest_permille≈495`, `monitor_permille≈140`, `off_cpu_us≈1.8 s` of every 5 s.

**Warcraft II (`gen=32232`):**
- `guest_permille≈255`, `monitor_permille≈380`, `off_cpu_us≈1.85 s`.
- Its monitor cost per 5 s:
  - `pm_int` 26021 exits, 906 ms. The top vector is `path=pm vector=21 ax=2c00`, 25549 calls and 259 ms: Get System Time polled about 5000 times a second from protected mode.
  - `pm_flags` 92825 exits, 450 ms.
  - `io` 17320 exits, 240 ms, mostly Sound Blaster ports 222h and 220h: 16k exits and 220 ms.
  - `timer` 1656 exits, 75 ms.

**CPU while the DOS VM is full screen** (`idle_pm=0`):

```
[cpu] window_ms=2002 idle_pm=0 irq_pm=20 device_pm=240 normal_pm=740
[cpu] top=dosvm#71:606k,audio-re#20:86k,desktop#46:79k,storage-#15:65k,device-w#9:48k
[cpu] top=dosvm#76:638k,desktop#46:65k,storage-#15:62k,device-w#9:52k,audio-re#20:38k
```

**CPU on the idle desktop:**

```
[cpu] window_ms=2000 idle_pm=816 device_pm=113 normal_pm=59 switches=12500
[cpu] top=storage-#15:60k,device-w#9:50k,desktop#54:8k,desktop#56:8k,desktop#46:7k
```

**Disk log volume:** `[kernel] bootlog writes=9328 bytes=40296448`, about 40 MB in one session. `[storage] barrier` records make up 8069 of the 20933 lines kept.

**While `quake3.exe` runs:** `desktop#46` uses 20 % of the CPU and `bios-inp#41` 5 %. There are `boosts_starvation=204` and about 6500 switches a second.

## Scope

Research the Windows 98 behaviour first and cite it in `docs/validation/fx-fsload.md`:
- the VMM time-slice scheduler and the foreground or exclusive full-screen VM priority (Resource Kit, `build/rskt/`, chapters on the DOS VM and multitasking);
- what the System VM does while a DOS VM is in exclusive full screen.

Then:

1. **Measure the background load.**
   - Measure on the host, or from the trial records above, what `storage-writer` (`#15`), `device-work` (`#9`), `audio-resample` (`#20`), `desktop` (`#46`, `#54`, `#56`) and `bios-input` (`#41`) do each second, both on the idle desktop and with a VM in full screen.
   - Remove the waste in the class, for example:
     - the desktop must not compose or poll while a full-screen VM owns the display;
     - the boot log must not write tens of MB with a barrier per write (`[storage] barrier` records about their own log writes). Keep evidence records and batch writes; the bootlog contract and `budget_dropped_lines` already exist;
     - idle wakeups, 12.5k switches per 2 s on an idle desktop.
2. **Give the full-screen DOS VM the CPU as Windows 98 gives an exclusive full-screen VM.** Keep audio and input real time. Do not starve the storage and the device workers that the VM itself depends on.
3. **Hot paths for Warcraft II, the class of DPMI games that poll the time and the Sound Blaster:**
   - **INT 21h AH=2Ch from protected mode.** Today it is reflected to real mode at about 10 µs a call. Research how Windows 98 handles it: DOSMGR and the VTD reflect it, but its cost there is far lower. Make the reflection path cheaper, or answer the call in the monitor from the same virtual clock that the real-mode DOS uses. The two must stay identical, including the midnight rollover and the BIOS tick count at 40:6C.
   - **`pm_flags`.** These are CLI, STI, PUSHF and POPF traps in protected-mode DPMI code, 18k a second. Research how Windows 9x runs DPMI clients (IOPL and VIF/PVI) and reduce the traps without breaking virtual IF. The fx-raptorkbd CLI-region rule must stay.
   - **Sound Blaster DSP status polling at 22Ah, 22Eh and 22Ch** (here 222h and 220h, from the records). Make the read cheaper. Look for a fast path in the I/O dispatch.
4. **Tests** (`nice -n 19`), all green:
   - `scripts/test/host_kernel_tests.sh`, including dosvm;
   - H57 `--deice`;
   - `run_dos_memory.sh`;
   - the DOS extender tests;
   - `tests/host/dos` discover;
   - the audio host tests.

   Report the before and after costs from the host models, where they exist.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- If a part needs more than this directive allows, implement what is safe and report the rest with numbers.
- Write the report to `build/codex/fx-fsload-report.md`.
