
## Lead decision (2026-10-29 23:10)

Priority 2 (normal-high) is kept, with the 256-frame safety reserve. When a stream falls behind, the kernel's f1-101 producer boost takes over; the worker no longer runs permanently time-critical.

The cost-accounted replays show no source gaps. The 600 µs stress control (112 gaps) prices a pass the removed locks no longer cost, so it stays as a sensitivity bound, not a blocker.

Quake III's game-thread share and audio continuity are validated in the integration 11b acceptance on QEMU. The media tests pass with leak detection (14 OK).
