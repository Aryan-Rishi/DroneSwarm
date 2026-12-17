# Analysis scripts

Python 3. The packet scripts need the `cryptography` package and `rehearse.py` needs pyserial; the others need nothing extra.

| Script | Use |
|---|---|
| `duty_cycle.py LOG...` | Airtime per minute, measured against calculated, and duty cycle. `--csv FILE` saves the table. |
| `check_link.py LOG LOG...` | Pass/fail check of a multi-board radio run: duty cycle, missed physics deadlines, lateness against a run without radio, delivery in each direction. |
| `check_packets.py LOG LOG...` | Pass/fail check of the packets in a multi-board run: tags, and received values against the bytes sent. `--expect-reject TAG` for runs where the boards must refuse each other. |
| `check_net.py LOG --mqtt FILE` | Pass/fail check of one board's network run: NTP, nothing sent before it, outages, missed physics deadlines, and the MQTT messages (fields, tags, 2 Hz). `--outage 20` requires a 20 s outage. |
| `check_table.py LOG...` | Pass/fail check of freshness and neighbours: sequence numbers across reboots, flash writes, replays, neighbour expiry, leader. Prints the timeline of `NEW`, `GONE` and `LEADER`. `--reboots 3` requires three reboots of one board; `--expect REPLAY` is for runs that contain replays on purpose. |
| `check_swarm.py LOG...` | Pass/fail check of the swarm's flight, from the real positions of all drones: separation, distance to the leader, commanded acceleration, missed deadlines. `--mqtt FILE` adds nodes without a log; `--csv FILE` saves the distances over time for plots. |
| `demo.sh build TEAM_ID [MHZ]` | Builds both demo firmwares, normal and attack, and checks their settings. The channel is 868.1 MHz unless given, or 868.5 MHz for a team_id below 20. `demo.sh flash normal\|attack PORT` flashes one without rebuilding. |
| `rehearse.py PORT...` | Runs the Lab10 sequence (leader off, then back while a follower reboots) and records every board here, and the MQTT messages. Needs the ESP-IDF environment for pyserial. |
| `check_demo.py LOG...` | Pass/fail check of that recording: packets exchanged, tables full, new leader on every board, both nodes back, and the times taken. `--mqtt FILE` also checks that every node was visible at 2 to 5 Hz. |
| `packet.py` | Python packet codec. Prints the test vectors to compare with another team; `--decode HEX` reads one packet. |
| `keygen/` | Firmware that prints a new team key (README, Secrets). |
| `nodelog.py` | Shared log reader. |
