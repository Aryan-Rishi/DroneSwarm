# Phase A baseline: default build, no radio or Wi-Fi

- **Captured:** 2026-12-15 12:20 (local), `idf.py monitor` log, originally `log.cw1_node.20261215122001.txt`.
- **Firmware:** default profile, built 12:19 from the sources in the commit that adds this file.
- **Board:** one board. Its node_id is not recorded, because logging started ~19.6 s after boot and missed the `BOOT` lines.
- **Span:** 19.6 s to 95.1 s since boot (75.5 s). Timestamps are time since boot (no NTP until Phase D).
- **Load:** radio, MQTT and swarm logic are stubs, so this is the best case to compare later phases against.

## Results (since-boot totals at the last SUM line of each task)

| Task | Period | Releases | Missed | Max lateness | Start-to-start range | Max run time |
|---|---|---|---|---|---|---|
| physics | 20 ms | 4705 | 0 | 1 us | 19999..20001 us | 237 us |
| ctrl | 100 ms | 941 | 0 | 1 us | 99999..100001 us | 39 us |
| telem | 500 ms | 187 | 0 | 0 us | 500000..500000 us | 245 us |

- `HIST` at 60 s: every release of all three tasks is in the first bin (< 25 us).
- `SYS` at 60 s: 0 log drops, at least 3488 bytes of stack free in every watched task.
- Stub TX gaps are 8.10 to 8.90 s, inside the 8 s + 0..1 s design.

## Reading the numbers

- Lateness is relative to the earliest release seen, so a constant offset is not visible.
- `late_us` p50/p99 = 25 is the upper edge of the first histogram bin, not a measured 25 us.
- Some seconds have no `telem` SUM line. Its 2 Hz window sometimes closes after 3 releases; nothing was dropped.
- Physics run time rises from ~64 to ~75 us while the wall-avoidance rule is steering.

## Not covered

- Timing under artificial CPU and serial load. That test was removed from the firmware; it is optional evidence in `CW1_Plan.md` (Phase J).
