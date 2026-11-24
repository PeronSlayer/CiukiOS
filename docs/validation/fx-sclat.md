# fx-sclat — StarCraft mouse latency on the lease route

Directive: `docs/directives/fx-sclat.md` (2026-11-24). Evidence: trial upd12t, build `1059aff48229`, boot 81,
StarCraft from its CD as pid 44 (`C:\Programs\Starcraft\Starcraft.exe`), log lines 9261-10415 of
`legacy/local/physical/upd12t/boot-000081-starcraft.log` (private, not tracked). Written 2026-11-24 20:33 CET.

## What the record measured

`[input] lease latency` (proc/lease_input.c, fx-scperf round 3) is the time from the moment the mouse IRQ queued a
record in the lease ring (`push`, TSC) to the moment the holder read it (`read_records`, the
`CIUKI_INPUT_LEASE_COVER_FD` read). USER makes that read only in its pump (`sdk/win32/user32/desktop.c
lease_input_drain`, called by `pump()`), and the pump runs only inside the program's own message calls
(PeekMessage, GetMessage, MsgWaitForMultipleObjects; `sdk/win32/user32/messages.c peek_message`). After the read the
message reaches the game at once: the 42 `[user32] click-delay` records of the session have `queue_ms=0` (37), `1` (4)
or `2` (1).

So the number is "how long the program took to ask for its next message", plus anything of ours on that path. Windows
98 has the same structure: "the interrupt handler converts these interrupts to messages and sends the messages to a raw
input thread area, which in turn passes each message to the appropriate message queue" (Windows 98 Resource Kit,
chapter 28, User; `build/rskt/wrkc28_8.htm`); "The system removes the messages, one at a time, from the system message
queue, examines them to determine the destination window, and then posts them to the message queue of the thread that
created the destination window. ... An application can remove a message from its queue by using the GetMessage
function" (Microsoft Learn, About Messages and Message Queues,
https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues). A program that does not
call GetMessage/PeekMessage sees no input on Windows 98 either.

## Correlation with what StarCraft did (upd12t)

Per-second `[3d]` records of pid 44 (game CPU, `266.6` = `W32_SYSTEM`/`W32_S_YIELD`, the empty PeekMessage's yield,
`70269000` = the 4 KiB page of kernel32 `GetTickCount` at 0x70269260-0x702693f0 in a same-day map of kernel32.dll):

| 2 s latency window (end, from the arm at ~414.5 s) | avg / max | the game in that window |
| --- | --- | --- |
| 419.2 s (L9382) | 14 / 73 ms | main menu loading: 235-4,796 yields/s, 274-739 file reads/s |
| 421.2, 423.3 s | 2 / 27, 2 / 20 ms | menu running: 7,785-9,125 yields/s, frames every 16 ms (`present-cadence max_us=31868-36026`) |
| 425.3 s (L9693) | 12 / 136 ms | 2 clicks; yields 6,512/s; a 188 ms gap without frames |
| 427.3 s (L9759) | 64 / 760 ms | 2 clicks; campaign screen load (`glue\campaign\*.smk` lookups, 104 reads/s), yields 4,177/s, 707 ms without frames |
| 429.3 s (L9846) | 283 / 785 ms | 2 clicks; `ADVAPI32`, `rsaenh`, `battle.snp`, `standard.snp` loaded, 941 reads and 632 seeks in 428.2-429.2, yields 715/s, 810 ms without frames |
| 431.4 s (L9896) | 396 / 1,203 ms | 587 of 837 samples in `GetTickCount` (429.2-430.2): the game polls the clock in its own loop; yields 2,636/s; main thread in its own `Wait` 327 ms; 1,128 ms without frames |
| 433.4 s (L9949) | 24 / 267 ms | 4 clicks; briefing room load (`glue\ReadyT\*.smk`, `TAdFid00.smk`), yields 2,098/s |
| 435.9 s (L9998) | 214 / 1,440 ms | 582 of 945 samples in `GetTickCount` (434.2-435.2), yields 1,556/s; then the mission load (435.2-436.2: 193 reads, 1,699 faults, yields 2,509/s); 810 ms without frames |
| 437.9 s (L10044) | 159 / 1,380 ms | the records queued during that load, read when it ended (`TMaTlk02.smk`: the mission's first portrait) |
| 439.9-450.1 s | 1-11 / 15-175 ms | the mission: 7,002-12,025 yields/s; the 167-175 ms maxima follow portrait video switches (`TMaFid00.smk`, `TSCTlk00.smk`) and a 130 ms `Wait` of the main thread |

Every bad window follows a click that starts a screen transition, and in every one the game's own message polling
stopped: yields fell from about 10,000 to 715-4,177 a second, the presents stopped for 0.7-1.1 s, and the CPU went to
the game's own work (file loads, `GetTickCount` polling, waits on its own threads). The main thread was never
starved: it is the busiest task (`[cpu] top=Starcraf#121:584k...`), its activity shows `blocked_ms=0-8` in the menu and
mission seconds (its longer blocked times, 24-456 ms, are in the transitions, in its own `Wait`, `Sleep` and `ReadFile`
calls), and it ran with the input boost (`effective=11`). The large numbers are honest and are the game's;
nothing on our message path delayed a read in this log. In the good windows the remaining latency (avg 0.6-2.3 ms,
max 15-38 ms) is the game's frame work between two PeekMessage calls; part of it is our present copy, which the main
thread sometimes runs itself (`longest=Display:513:3:4..13`, `W32_DISPLAY_FRAME`; `[display] present` copy avg 3.0 ms,
max 12 ms).

## Change: the record says whether the program was reading

The kernel now sees where the program's message calls end and splits each record's wait at the first call that could
have taken it:

- `lease_input_message_call(process, tid, kind)` (proc/lease_input.c, declared in `ciuki/lease_input.h`), called
  from `proc/win32/system.c` (an empty PeekMessage's `W32_S_YIELD_PROCESS`), `proc/win32/message.c` (a SELECT that
  returned a message: a PeekMessage/GetMessage that found one) and `proc/win32/wait.c` (a message wait with
  `W32_WAIT_SERVICES`, which a routed record ends, from entry to return). In all three USER's pump has already run in
  that call.
- Per thread of the holder (four slots, least recently used replaced, a waiting thread kept), the end of its last
  call. A call that ends now began after the previous one ended, so it passed every record queued before that end:
  those records are "asked for" now (`asked_at`, a prefix of the ring in queueing order). A record queued while a
  thread waits for messages is asked for at once. A thread's first call passes nothing (its start is unknown), so the
  attribution to us is conservative: a record queued between a pump and the end of the same call is never charged to
  us.
- At the read: `ours` = read time minus `asked_at` (0 when never asked: the read itself was the first call that
  could take it); the program's part = the rest. Records whose program part is 100 ms or more (a program drawing at
  ten frames a second asks within that) are `not_reading`; the others are `reading`.
- Ring overflow (`make_room`), the failed-copy push-back and every arm/disarm keep `asked` a prefix and reset the
  slots.

New companion records (the existing lines are unchanged; klog lines are 256 bytes, so the split is its own line,
worst case 236 and 242 characters):

```
[input] lease latency holder= cover= window_ms= records= reads= avg_us= max_us= over1ms= over4ms= over16ms= lost=
[input] lease split holder= reading= reading_avg_us= reading_max_us= reading_over16ms= not_reading= not_reading_max_us= ours_max_us= ours_over4ms=
[input] lease route=disarmed holder= reason= ... latency_avg_us= latency_max_us= over4ms= renews=
[input] lease route-split holder= reading= reading_avg_us= reading_max_us= reading_over16ms= not_reading= not_reading_max_us= ours_max_us= ours_over4ms=
```

`reading_*` is the latency a player feels while the game runs its message loop (it includes `ours`); `not_reading`
counts the records that waited 100 ms or more for the program to ask (loads, fades, its own blocking calls), with the
longest whole wait; `ours_max_us`/`ours_over4ms` are the delays after a message call of the program could have taken
a record (USER skipping it, the queue status page not yet showing it, a woken GetMessage thread not yet scheduled).

## Not changed, for the lead

- **Input boost above the game's own ABOVE_NORMAL thread.** `task_input_delivered` (core/task.c) gives the reader
  base+2 for 20 ticks after every delivered record, refreshed by the next one, without decay and whether or not the
  thread waited. StarCraft's main thread (base 9) runs at 11 while the mouse moves, above its streaming thread #122
  (tid 75, base 10, set by the game); when the main thread is CPU-bound, #122 waits for the 100 ms starvation dispatch
  (`task.c starvation_eligible`, `ready_since + 100`): nine 1.3-4.6 KB `ReadFile` calls of tid 75 served from the
  cache (`cache_hits=3-6 wait=none`) took 256-302 ms; the four with a `file-cost` record show `kernel_ms=0`,
  `blocked_ms=0-2`, `switches=3-5` and `file-cost-us other=99799 ... data=199956` (whole 100 ms steps). Microsoft Learn, Priority Boosts (https://learn.microsoft.com/en-us/windows/win32/procthread/priority-boosts):
  "When a window receives input, such as timer messages, mouse messages, or keyboard input, the scheduler boosts the
  priority of the thread that owns the window", and "After raising a thread's dynamic priority, the scheduler reduces
  that priority by one level each time the thread completes a time slice, until the thread drops back to its base
  priority." With that decay the boosted main thread would be back at 9 after two slices and #122 would run within
  them, not after 100 ms. Not an input-latency cause in this log (the main thread is the reader and is never
  starved), and audio did not underrun (`underruns=1` constant), so no scheduler change is made here.
- **GetCursorPos on the lease route.** USER returns its own last processed position (`input.c GetCursorPos`,
  `u32_pointer`), updated only when the pump dispatches records. Wine 10.0 reads the cursor the server keeps for the
  desktop and asks the driver when it is stale: "query new position from graphics driver if we haven't updated
  recently ... `if (NtGetTickCount() - last_change > 100) ret = user_driver->pGetCursorPos( pt );`"
  (`dlls/win32u/input.c get_cursor_pos`, local copy `build/external/wine-10.0`); Windows 98 moves the pointer at
  interrupt time. A program that calls GetCursorPos without pumping messages sees a stale position here. StarCraft pumps
  about 10,000 times a second while it plays, so this does not show in upd12t; publishing the kernel's lease position
  to GetCursorPos needs an ABI addition (queue status page field or call) and is left for a decision.
- **MSG.time base.** Routed and desktop input records carry `monotonic_ns = g_ticks * 1,000,000`, the IRQ0 count
  (1,000.15 Hz with divisor 1193), while GetTickCount is `ticks * 1193 * 1000 / 1193182` (true milliseconds). The two
  drift 0.015 %: about 65 ms at 430 s of uptime, which is why `click-delay` shows `desk_ms=-1` for almost every click in
  this log. On Windows GetMessageTime and GetTickCount share one base; a program comparing them sees input "from the
  future". Outside this directive; reported.

## Host evidence

`tests/host/lease_input_test.c test_sclat_split` (run by `tests/host/test_lease_input.py`), on the upd12t pattern with
the 1 ms host tick:

| case | result |
| --- | --- |
| PeekMessage every 1 ms, a packet every 10 ms, a 6 ms frame every fifth packet: 400 records | all `reading`, avg 2,000 us, max 6,000 us, `ours_max_us=0` |
| a click, then 1.2 s without message calls while 120 packets arrive | `[input] lease split holder=44 reading=11 reading_avg_us=41000 reading_max_us=90000 reading_over16ms=8 not_reading=110 not_reading_max_us=1190000 ours_max_us=0 ours_over4ms=0` |
| a pending record passed by two complete calls, read 30 ms later | `reading`, `ours_max_us=30000`, `ours_over4ms=1` |
| a record queued while the reader waits in GetMessage, read 5 ms later | ours 5 ms |
| 1,100 records in the 1,024 ring, 600 passed by a call, read 501 ms later | `asked` prefix 524 after 76 drops; 524 records with 501 ms ours, 827 `not_reading` as computed |
| a failed copy, also with a call passing the newer record during the copy | the record goes back asked; prefix kept |
| five threads | the waiting thread keeps its slot, the least recently used other is replaced, a new thread passes nothing |
| disarm | the earlier `route=disarmed` record unchanged, `route-split` with the route's totals |

T23 records that will prove it (StarCraft on the COVER route): in each transition window `[input] lease split ...
not_reading=` close to the window's records with `not_reading_max_us` equal to the latency line's `max_us`, and
`ours_max_us` small (a few ms at most); while playing, `reading_avg_us` and `reading_max_us` close to the latency
line's values and `ours_over4ms=0`; the same on `[input] lease route-split` at the disarm. A large `ours_max_us` would
mean our message path held input back and would point at USER's pump, the queue status page or the scheduler.
