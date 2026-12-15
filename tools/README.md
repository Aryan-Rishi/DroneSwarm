# Analysis scripts

Python 3. The packet scripts need the `cryptography` package; the others need nothing extra.

| Script | Use |
|---|---|
| `duty_cycle.py LOG...` | Airtime per minute, measured against calculated, and duty cycle (RP-07). `--csv FILE` saves the table. |
| `check_link.py LOG LOG...` | Pass/fail check of a multi-board radio run: duty cycle, missed physics deadlines, lateness against the Phase A baseline, delivery in each direction. |
| `check_packets.py LOG LOG...` | Pass/fail check of the packets in a multi-board run: tags, and received values against the bytes sent. `--expect-reject TAG` for runs where the boards must refuse each other. |
| `check_net.py LOG --mqtt FILE` | Pass/fail check of one board's network run: NTP, nothing sent before it, outages, missed physics deadlines, and the MQTT messages (fields, tags, 2 Hz). `--outage 20` requires a 20 s outage. |
| `check_table.py LOG...` | Pass/fail check of Phase E: sequence numbers across reboots, flash writes, replays, neighbour expiry, leader. Prints the timeline of `NEW`, `GONE` and `LEADER`. `--reboots 3` requires three reboots of one board; `--expect REPLAY` is for runs that contain replays on purpose. |
| `packet.py` | Python packet codec. Prints the test vectors to compare with another team; `--decode HEX` reads one packet. |
| `keygen/` | Firmware that prints a new team key (README, Secrets). |
| `nodelog.py` | Shared log reader. |
