# Phases C and D: our board with a friend's board and visualiser

- **Captured:** 2026-12-15 16:16 to 16:26 (local), `idf.py monitor` log, originally `log.cw1_node.20261215161649.txt`.
- **Firmware:** commit `bcb8d99` with the `test/sdkconfig.friend` overlay (removed later; in git at `f42c5ad`): team 169, 868.1 MHz, demo key, a public MQTT broker, time from pool.ntp.org.
- **Boards:** ours is `f024f9ad69f0`. The other one runs the friend's own firmware, with node_id `000000000001`.
- **File:** our log only. It holds two runs, because the board was reset once logging was on. The run checked is the second one, 497 s from its `BOOT` line.

## Results (second run)

| | f024f9ad69f0 |
|---|---|
| Clock set by NTP | 8.0 s after boot |
| LoRa packets sent before that / after | 0 / 58 |
| Our tags correct, checked by `tools/packet.py` | 58 of 58 |
| Duty cycle (limit 1 %) | 0.543 % |
| Friend's packets received | 91 of 94 (96.8 %), none rejected for `TAG`, `TEAM`, `VER`, `LEN` or `RANGE` |
| Arrival minus the sender's `ts` | 49 to 85 ms, median 51 ms (46 ms of it is airtime) |
| Wi-Fi outage | 8.3 s; MQTT back 0.6 s after Wi-Fi |
| Physics releases / missed / max lateness | 24833 / 0 / 57 us (11 us during the outage) |
| Telemetry handed over / skipped / errors | 961 / 33 / 0 |
| Slowest hand-over to the MQTT client | 6.9 ms |
| Clock correction after 117 s | -26.6 ms |
| Log lines dropped / crashes | 0 / 0 |
| Least free heap | 169512 bytes |

- Firmware written separately by another person makes packets that ours accepts: same layout, byte order, tag bytes and radio settings.
- The three packets not received are explained. Two (seq 562 and 594) ended within 16 ms of the end of one of our own transmissions, when we cannot receive. The third (seq 622) coincides with a CRC error, so it probably collided with another packet.

## Not shown by this run

`tools/check_net.py --outage 20` and `tools/check_link.py` both report FAILED. The phase was closed anyway.

- **Too short:** 497 s, and the checks need 600 s.
- **Outage too short:** 8.3 s, and the test needs 20 s.
- **Our packets on his board:** his log was not collected.
- **The messages at the broker:** they were not recorded, so their content and rate are checked only up to the hand-over on our board. What the visualiser showed was not written down.
- **`TAG` and `TEAM` rejection on air:** not run. The boot self-test and the laptop tests cover both.

## Friend's board

Every packet had position 1000,1000,5000 although most gave a speed of up to 5 m/s, and node_id `000000000001` is a placeholder, not a MAC address. Both are for him to fix.
