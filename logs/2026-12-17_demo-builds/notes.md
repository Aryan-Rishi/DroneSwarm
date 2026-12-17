# Demo builds on the test channel: normal, attack, normal

- **Captured:** 2026-12-17 15:34 to 15:52 (local), `idf.py monitor` logs, originally `log.cw1_node.20261217<HHMMSS>.txt`. The raw captures are in `logs/raw/`.
- **Build:** `tools/demo.sh build 37`: team 37, 868.1 MHz, demo key. The normal build publishes to `mqtt://192.168.1.2:1883`, topic `COMP0221/swarm/0/state`. The attack build has no broker (`MQTT off=1 reason=bad_config`), as the demo requires (Lab10 p.1).
- **Firmware:** the app version reads `855bb17-dirty`. The normal build was compiled at 15:27 and the attack build at 15:29; the working tree then held the seqlog and demo-script work, committed at 15:33 as `a8e300d` and `8f848c7`. All three runs are from before `88d3697`, so they flew with r_sep 10 m and a 5 m/s physics limit.
- **Boards:** ours is `f024f9ad69f0`. Three other team-37 boards were heard: `901506d85d30` (lowest id, leader), `f024f9ae6000` and `f024f9ae755c`. The `TEAM` rejections are other teams on the same channel.
- **Files:** our log only, one boot each, cut at the reset banner, colour codes removed.

| File | Build |
|---|---|
| `f024f9ad69f0_1534_normal.txt` | normal |
| `f024f9ad69f0_1537_attack.txt` | attack (replay) |
| `f024f9ad69f0_1540_normal.txt` | normal; the long run |

## Results

| | 15:34 normal | 15:37 attack | 15:40 normal |
|---|---|---|---|
| Length (from NTP) | 2 min 33 s | 2 min 23 s | 12 min 0 s |
| Clock set by NTP (after boot) | 2.1 s | 2.8 s | 2.2 s |
| Own LoRa packets sent | 18 | 11, plus 17 replays | 85 |
| Broadcasts skipped (airtime) | 0 | 13 | 0 |
| Duty cycle (limit 1 %) | 0.542 % | 0.894 % | 0.548 % |
| Packets received | 72 | 63 | 335 |
| Rejected, by reason | 102 TEAM, 3 CRC, 1 NOTIME | 92 TEAM, 5 CRC, 3 NOTIME | 503 TEAM, 19 CRC, 2 REPLAY, 1 NOTIME |
| Physics missed deadlines / max lateness | 0 / 25 us | 0 / 778 us | 0 / 488 us |
| Telemetry handed over / skipped / errors | 305 / 3 / 0 | none (no broker) | 1439 / 3 / 0 |
| Log lines dropped | 0 | 0 | 0 |
| Least free heap (bytes) | 164832 | 173504 | 163496 |

- **Sequence numbers in flight (15:40):** `SEQ ok=1 first=3008 ... writes=2 write_us=831 slot=18`, about 9 min after boot, with no `erase=1`, and physics `tot_miss=0` over the 12 min. This is the check for the flash-stall fix in `Tests_Required.md`: a reservation written in flight, under 1 ms, no erase.
- **Attack (15:37):** `ATTACK event=start kind=replay` at boot, captures from all three neighbours, then one replay about every 6 s, each `ok=1`. The node kept flying and broadcasting its own state. Own broadcasts and replays share the airtime bucket, so 13 broadcasts were skipped when credit ran low (`SKIP at=replay` / `SKIP need_us=`), and the duty cycle stayed under 1 %. Physics lateness sat at about 775 us for the whole run instead of near 0, still with no missed deadline. Only our board's log is here, so the effect on the other boards is not shown.
- **Freshness (15:40):** `f024f9ae755c` was reset several times (`GONE` and `NEW back=1`, up to 28 missed). Two of its packets were refused as `REPLAY` (seq 2600 and 2700); each restart was accepted again.
- **Swarm:** followed `901506d85d30` from its first packet in every run. Smallest `sep_min_mm` in `SUM`: 1.2 m, 1.4 m and 3.1 m. These are distances to predicted positions, and there is no other board's log to check them against.
