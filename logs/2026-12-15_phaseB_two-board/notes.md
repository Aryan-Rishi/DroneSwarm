# Phase B: two boards, test frames on the agreed radio settings

- **Captured:** 2026-12-15 12:57 to 13:07 (local), `idf.py monitor` logs, both boards on one PC.
- **Firmware:** default profile (team 20, 868.3 MHz), Phase B sources, built 12:40, as in the commit that adds this file.
- **Files:** named by node_id. Neither log has its `BOOT` lines, so each node_id is taken from the `RX` lines of the other board.

| File | Original name | Span since boot |
|---|---|---|
| `f024f9ad69f0.txt` | `log.cw1_node.20261215125729.txt` | 7.6 s to 604.2 s (596.5 s) |
| `901506d8a2ec.txt` | `log.cw1_node.20261215125733.txt` | 6.6 s to 596.2 s (589.5 s) |

## Results

| | f024f9ad69f0 | 901506d8a2ec |
|---|---|---|
| Packets sent / transmit errors / skipped | 70 / 0 / 0 | 69 / 0 / 0 |
| Airtime per packet, measured (calculated 46.21 ms) | 46.50 ms | 46.50 ms |
| Duty cycle (limit 1 %) | 0.546 % | 0.544 % |
| Heard from the other board while logging | 69 of 69 | 69 of 69 |
| RSSI of those packets | -34 to -41 dBm | -33 to -40 dBm |
| Physics releases / missed / max lateness | 30175 / 0 / 2 us | 29776 / 0 / 4 us |
| Rejected packets | 17 CRC, 1 NOCRC | 7 CRC, 1 NOCRC |

- Gaps between broadcasts are 8.00 to 9.00 s, mean 8.54 s, as designed.
- `901506d8a2ec` started about 5 s later, so the first packet from `f024f9ad69f0` (seq 0) was sent before its log began.
- Physics lateness matches the Phase A baseline (0 missed, max 1 us).

## Rejected packets

Not from these two boards. Nearly all are 47 bytes, and most are multiples of about 4.7 s apart, which is the shortest interval 1 % allows for that size. The signal is strong (-67 to -86 dBm) but the SNR is negative, so the likely source is another group's node on a neighbouring channel (868.1 or 868.5 MHz overlaps 868.3 MHz at 250 kHz).

## Limits

- The logs are 3.5 s and 10.5 s short of the 10 min in the gate, and have no `BOOT` lines.
- Physics run time is ~18 us here against ~64 us in the Phase A log, with the same physics code. Cause not known.
