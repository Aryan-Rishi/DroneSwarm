# Phase C: one board, real packets

- **Captured:** 2026-12-15 14:08 to 14:12 (local), `idf.py monitor` log, originally `log.cw1_node.20261215140857.txt`.
- **Firmware:** default profile (team 20, 868.3 MHz, team key), Phase C sources before they were committed.
- **File:** named by node_id. The first 2 s are from before the reset; the run checked is the second one, 182 s from its `BOOT` line.

## Results

| | f024f9ad69f0 |
|---|---|
| Self-test | passed: 3 of 3 vectors, 376 of 376 bit flips rejected |
| Time to check one packet (tag included) | 230 us |
| Packets sent / transmit errors / skipped | 21 / 0 / 0 |
| Tags correct, checked by `tools/packet.py` | 21 of 21 |
| Airtime per packet, measured (calculated 46.21 ms) | 46.49 ms |
| Duty cycle (limit 1 %) | 0.536 % |
| Physics releases / missed / max lateness | 9058 / 0 / 8 us |
| Least free stack, radio_io | 4580 of 6144 bytes |
| Log lines dropped | 0 |
| Rejected packets | 42 CRC |

- The packets agree with the node's own `STATE` lines: headings within 0.05 degrees while circling, velocity 2000 mm/s forward and 0 to 1 mm/s sideways.
- Four packets were sent near a wall (seq 2, 5, 9, 20), where the physics boundary rule turns the drone at up to 45 deg/s. There the `STATE` lines, 0.5 s apart, are too coarse for a close comparison.
- The team key does not appear in the log.

## Rejected packets

All failed the LoRa CRC, with a strong signal (-71 to -96 dBm) but negative SNR, as in the Phase B run. The likely source is other groups' nodes on a neighbouring channel. Their `claims=` values are damaged bytes and do not identify anyone.

## Limits

- One board shows that packets are built, tagged and sent. It does not show that another board accepts them, or any `TAG`, `TEAM` or `VER` rejection on air.
- Timestamps count from 1970 (no NTP until Phase D).
