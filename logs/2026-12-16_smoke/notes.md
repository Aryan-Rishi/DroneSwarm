# Smoke test: our board with two friends' boards

- **Captured:** 2026-12-16 19:04 to 20:39 (local), `idf.py monitor` logs, originally `log.cw1_node.20261216<HHMMSS>.txt`.
- **Build:** the `test/sdkconfig.smoke` overlay (removed later; in git at `f42c5ad`): team 37, 868.1 MHz, demo key, the broker and visualiser on a friend's laptop (`mqtt://192.168.137.1:1883`, topic `COMP0221/swarm/0/state`, private broker), time from `216.239.35.0`.
- **Boards:** ours is `f024f9ad69f0`. The others ran the friends' own firmware: `901506d85d30`, and later `901506d5d4a0` / `901506d5d49f`. Ids `000000000001` and `fe0000000001` were also heard, from firmware that is not ours.
- **Files:** our log only, one file per run. Each file holds one boot.

| File | Firmware | Note |
|---|---|---|
| `f024f9ad69f0_1904.txt` | `2bfa8d9` | Before the wall fix |
| `f024f9ad69f0_1912.txt` | `2bfa8d9` | Before the wall fix. The follower stall that `test_wall()` in `test/test_swarm.c` reproduces is in this run (leader seq 6155 and 6156) |
| `f024f9ad69f0_1939.txt` | `2bfa8d9` + wall fix | The fix was committed afterwards as "Phase F: keep followers out of the wall zone" |
| `f024f9ad69f0_1950.txt` | `2bfa8d9` + wall fix | The main run |

The app version in the log reads `2bfa8d9` for all four, without `-dirty`, because the build was configured before the edit. The fix was compiled in at 19:17 (`swarm.c.obj`) and that binary was flashed at 19:39.

## Results

| | 19:04 | 19:12 | 19:39 | 19:50 |
|---|---|---|---|---|
| Length | 5 min 22 s | 19 min 31 s | 9 min 38 s | 48 min 23 s |
| Clock set by NTP (after boot) | 3.4 s | 5.7 s | 4.7 s | 3.6 s |
| LoRa packets sent | 34 | 137 | 67 | 341 |
| Duty cycle (limit 1 %) | 0.533 % | 0.546 % | 0.541 % | 0.546 % |
| Packets received | 53 | 185 | 56 | 751 |
| Rejected, by reason | 100 SKEW, 2 CRC, 1 NOTIME | 376 SKEW, 5 CRC, 3 NOCRC, 2 NOTIME | 191 SKEW, 1 CRC, 1 NOCRC | 131 SKEW, 24 SELF, 3 REPLAY, 2 NOTIME, 1 CRC, 1 NOCRC |
| Physics missed deadlines / max lateness | 0 / 32 us | **1** / 26.4 ms | 0 / 1.8 ms | 0 / 1.0 ms |
| Telemetry handed over / skipped / errors | 587 / 5 / 0 | 2327 / 9 / 0 | 1150 / 2 / 0 | 5807 / 5 / 0 |
| Log lines dropped | 0 | 0 | 0 | 0 |
| Least free heap (bytes) | 163476 | 161884 | 161948 | 148860 |

- **Leader:** in every run our node took the friend's lower id as leader within seconds of the first packet, and logged `NEW` / `LEADER`. In the main run the table held up to 3 neighbours, and the leader changed 8 times after the first as boards came and went. Each `GONE` came 17 to 21 s after the last packet, against each sender's own measured interval (about 5 to 6.4 s).
- **Swarm (main run):**
  - Follower distance to the leader had a median of 17.8 m. The largest figures came when a leader had just appeared on the far side.
  - Commanded acceleration stayed at or below 3.33 m/s².
  - The smallest separation in `SUM` was 0.5 m. It happened while the friends' leaders were pinned in the corner (one sent `pos=100000,100000,…` throughout).
- **Wall fix:**
  - **Before the fix (19:12):** the follower hung inside the wall zone with no speed for 7 s, until the next packet.
  - **After the fix (19:39, 19:50):** the commanded horizontal speed still dropped to near 0 for 3 to 9 s at a time. Each time, our drone was at x ≈ y ≈ 85 m, the edge of the 15 m wall zone, while the leader sat in the corner (about 97 to 100 m). It held there and kept climbing or descending towards the leader's height, so this is the intended hold at the edge, not the stall.

## Not shown by this run

- **Missed physics deadline (19:12):** it coincides with a sequence-number flash write that took 42.1 ms (`SEQ ... write_us=42128`), against the usual 1.5 to 3.1 ms. Physics was 26.4 ms late once. This is the "flash write while physics is running" that Phase E had not shown yet. It is open, and nothing has been changed for it.
- **Raised physics lateness (19:39):** lateness was higher for the whole run (up to 1.8 ms, mean up to about 0.7 ms per second), with no misses. Cause not looked into.
- **SKEW rejections:** all come from two of the friends' boards whose clocks were not set, so `ts` is near 0 and `age_ms` is about 1.797e12. They split about evenly between `901506d5d368`, which never entered our table, and some packets of `901506d5d4a0`.
- **REPLAY (main run):** 3 rejections, all of `901506d85d30` at seq 6900, 7000 and 7100, with `ts` near 0. They look like a fault in the friend's firmware every 100 packets, not an attack.
- **SELF (main run):** 24 packets claiming our own `node_id`, `f024f9ad69f0`, with seq 1526 onwards, 5 s apart. Some other board was sending with our id. All were rejected.
- **Other boards' logs:** not collected, so it is not shown that they accepted our packets.
- **Visualiser:** what it showed was not written down.
- **Checker scripts:** they were not run during the test.
- **Moved to `logs/raw/` (not committed):** three other logs from the same evening.
  - 18:54 and 18:57: no Wi-Fi or NTP, so nothing was sent.
  - 20:48: an attack build on team 169, from before MQTT was turned back on in that build.
