# LoRa Drone Swarm

Simulated drones on ESP32 LoRa boards that fly as a swarm, elect a leader and reject forged or replayed packets. Individual coursework (Coursework 1) for UCL's COMP0221 *Networking, Real-time Operating Systems and Security* module, December 2026.

[Project page with the interactive demo replay](https://www.aryanrishi.com/projects/drone-swarm)

A simulated multirotor drone on a LILYGO LoRa32 v1.6.1 (ESP32 + SX1276). It runs FreeRTOS tasks under ESP-IDF 6.1.

<p align="center">
  <img src="docs/media/visualiser.webp" alt="Team 37's three drones in teal fly together among team 69's in magenta in the class visualiser, then the camera turns around the swarm" width="560">
  <br>
  <em>Team 37 (teal: 5d30, this node 69f0, and 6000) and team 69 (magenta) in the class visualiser during testing after the Lab 10 demo, 18 Dec 2026. Screen recording at 10× speed.</em>
</p>

| **≈0.55%** | **0** | **376/376** |
|:---:|:---:|:---:|
| duty cycle against the 1% limit | missed 50 Hz physics deadlines in a 12-minute run, after the flash-write fix | bit flips rejected by the packet self-test that runs at every boot |

## The problem

Each LILYGO LoRa32 board simulates a multirotor drone, and the boards have to fly together as a swarm, talking only over LoRa. Every node broadcasts the class's agreed 47-byte packet without exceeding the 1% duty cycle of the 868 MHz band. Each packet carries an AES-128-CMAC tag under a shared key, and a receiver has to reject anything forged, damaged, from another team or replayed.

On top of that, each node keeps a table of its neighbours, agrees on a leader (the lowest `node_id`), runs its physics at 50 Hz without missing a deadline, and publishes its state at 2 Hz over MQTT to the class broker, where a visualiser draws every team's drones.

## Results

- **Duty cycle ≈ 0.55 %** against the 1 % limit (0.53–0.55 % in every normal run).
- **0 missed 50 Hz physics deadlines** in a 12-minute run, after the flash-write fix (see Freshness).
- **376 of 376 bit flips rejected** by the packet self-test that runs at every boot.
- **48-minute smoke test** (16 Dec), with two other boards through the broker and visualiser: 341 packets sent at 0.546 %, 751 received, no missed physics deadline (worst lateness 1.0 ms), 5,807 telemetry messages handed over without an error, no log lines dropped.
- **Separately written firmware** (15 Dec): 91 of its 94 packets received and none rejected for tag, team, version, length or range.
- **Simulated on a laptop**, four nodes in 10-minute flights: once settled with 3 % packet loss, 0 of 100 runs brought two drones closer than 3.5 m (see Swarm for the harder cases).

### The Lab 10 demo, replayed

At the demo on 18 Dec 2026 this node flew in team 8 with three other boards. These replays come from the MQTT recording of every board on the lab broker: a top-down view of the 100 m arena, and below it each follower's horizontal speed.

**Thrash attack** (a teammate's attack firmware and logs). From 10:11:29 a forged leader, `00:00:00:00:00:01`, sends a packet with the right key and time every 5 s, jumping between (15, 15) and (85, 85) m. Every follower, this node included, takes the lowest id as leader and turns round at each jump. They bunch up in the middle: closest approach 1.4 m, 69f0 and 755c. Over the attack's last 20 s the followers' median speed was 0.3–0.5 m/s. All three are moving again about 21 s after the last forged packet. This is the known limit of the leader rule (see Neighbours and leader).

![Replay of the thrash attack: the followers chase a forged leader that jumps between two corners, and their speeds collapse](docs/media/demo-thrash-attack.gif)

**Leader switched off.** 5d30, the lowest id, leads; this node follows. 5d30 stops sending at 10:03:55. About 18 s later it has missed three broadcasts and is dropped, and 69f0, now the lowest id, takes the lead and flies the leader's 25 m circle at 2.0 m/s. 5d30 is back at 10:05:22 and, with the lower id, takes the lead back 4 s later.

![Replay of the leader being switched off: 69f0 takes the lead, then hands it back when 5d30 returns](docs/media/demo-leader-off.gif)

*Both replays at 12× speed. The interactive version is on [the project page](https://www.aryanrishi.com/projects/drone-swarm).*

## Known limits

- **Leadership can be hijacked.** Any node with the key can lead just by using a low `node_id`, as the thrash attack shows.
- **The join gap.** A drone that has just booted and the swarm don't know about each other for up to 17 s: 8 s for NTP, then up to 9 s for the next broadcast.
- **One side of the link.** In the test runs only this board's log was collected, so they don't show that the other boards accepted its packets.

## Testing or demo: which commands?

| | Testing | Demo day |
|---|---|---|
| Commands | `idf.py build`, then `idf.py flash monitor` | `tools/demo.sh build`, then `tools/demo.sh flash` |
| team_id | 37 | Given by the demonstrator |
| Channel | 868.1 MHz | 868.5 MHz |
| Key | Our team key, from `main/secrets.h` | The module's demo key |
| MQTT topic | `COMP0221/test/team37` | `COMP0221/swarm/0/state` |
| Firmware | Normal node | Normal node and attack node |

- Never mix the two: use the same kind of build on every board. With different keys, the boards reject each other's packets.
- Never use `idf.py flash` for the demo: it flashes the testing build.
- Both need `main/secrets.h`, with the Wi-Fi details filled in (see Secrets).
- The port is `/dev/ttyACM0` in these examples. Yours may differ, for example `/dev/ttyUSB0` or `/dev/ttyACM1`. To check, run `ls /dev/ttyACM* /dev/ttyUSB*` with the board plugged in.

## Testing

```bash
# 1. Once per terminal
source ~/.espressif/tools/activate_idf_v6.1.sh

# 2. Build
idf.py build

# 3. Flash, and open the monitor (Ctrl+] quits; Ctrl+T Ctrl+L toggles logging to file)
idf.py -p /dev/ttyACM0 flash monitor
```

After changing the code, repeat steps 2 and 3.

**Rehearsing the demo.** To practise with the demo firmwares, including the attack, build them for the test channel. This leaves the demo channel free:

```bash
tools/demo.sh build 37                     # team 37, 868.1 MHz, demo key
tools/demo.sh flash normal /dev/ttyACM0    # or: flash attack
```

`test/README.md` describes a recorded and checked rehearsal.

**If the build fails or has old settings**

- `idf.py` says the project was configured with a different Python (`python` and `python3`): VS Code and the terminal have both used the same build folder. Run `idf.py fullclean` and build again. It deletes only generated files.
- The `BOOT` line shows an old team_id or channel: `sdkconfig` keeps its old values when the defaults change in `sdkconfig.defaults` or `main/Kconfig.projbuild`. Delete `sdkconfig` and build again. This also removes anything you set in `idf.py menuconfig`.

## Demo day

<details>
<summary>Building and flashing the demo firmwares, what to show, and the replay attack</summary>

The Week 10 demo (Lab10) uses two firmwares: the normal node, and the same node with the replay attack. Both are built beforehand, so each change during the demo is only a flash.

```bash
# 1. Once per terminal
source ~/.espressif/tools/activate_idf_v6.1.sh

# 2. Build both firmwares (about 5 min). Replace TEAM_ID with the number the demonstrator gives
tools/demo.sh build TEAM_ID 868.5

# 3. Every board: flash the normal node. This also opens the monitor
tools/demo.sh flash normal /dev/ttyACM0

# 4. Attack step, on the attacker's board only
tools/demo.sh flash attack /dev/ttyACM0

# 5. After the attack, on the same board: press BOOT to stop it, then go back to normal
tools/demo.sh flash normal /dev/ttyACM0
```

**After every flash**, press Ctrl+T Ctrl+L to save the log to a file, then Ctrl+T Ctrl+R to reset the board, so that the log has its `BOOT` lines. Each monitor writes its own file, in the project folder. Ctrl+] leaves the monitor, which must be closed before the next flash.

### Changing the team_id

The demonstrator chooses the team_id for the demo. It is the first number after `build`, and no file needs editing. For example, for team_id 5:

```bash
tools/demo.sh build 5 868.5
tools/demo.sh flash normal /dev/ttyACM0
```

- A board keeps its old team_id until it is flashed again.
- Every board in the group needs the same team_id. A board with another one is ignored, and the others log its packets as `REJ` with reason `TEAM`.
- To check it, look at the `TEAM_ID=` that `tools/demo.sh flash` prints before flashing, or at `team_id=` in the `BOOT` line of the log.
- Do not change it in `sdkconfig.demo` or `idf.py menuconfig`. The script sets it from the command and ignores both.

### What to show

| Lab10 step | Where to look |
|---|---|
| 2: packets and table | `TX` with rising `seq`, `RX` from every other node, `SUM task=nbr` with `active` one less than the number of nodes. `REJ` gives the reason for each rejection |
| 3: leader lost and replaced | The others log `GONE` and `LEADER` after 3 of the leader's broadcast intervals + 2 s: about 18 to 21 s if it broadcasts every 5 to 6 s, about 27 s if it runs our firmware. The next lowest `node_id` takes over. When it is back, `NEW ... back=1` and `LEADER` again |
| 4: attack | See The attack, below |

### The attack

1. The attacker, a follower, runs `tools/demo.sh flash attack /dev/ttyACM0` and starts its log as above.
2. The replay starts by itself at boot, before NTP has set the clock, so that `ATTACK event=start` has a time in 1970. For a start with the real time, press the BOOT button once to stop it, and again to start it when everyone is watching. One captured packet is then sent again about every 6 s (`ATTACK event=tx`).
3. After about a minute, **press BOOT to stop, and only then flash**. Only the button logs `ATTACK event=stop`, and Lab10 asks for both start and stop.
4. `tools/demo.sh flash normal /dev/ttyACM0`, and the node rejoins.

- A defender with our firmware that heard the original rejects the replay as `REPLAY`, however old it is, because the sequence number is checked before the clock. If it missed the original, or has just rebooted, the clock check decides: `SKEW` if the packet is more than 2 s old, and accepted once if it is newer. The node whose packet is replayed logs `SELF`.
- The attack build does not publish to the broker (Lab10 p.1), so its drone stands still in the visualiser until the normal firmware is back.

### Afterwards

Go back to the commands under Testing, so that the demo channel stays free.

</details>

## Node options

<details>
<summary>Settings under <code>idf.py menuconfig</code></summary>

All node options are under `idf.py menuconfig` → **CW1 node**:
- team_id
- channel
- demo key
- broadcast interval and jitter
- attack build
- SUM period
- NTP server, MQTT broker and topic
- how `node_id` and `mac_tag` are written in the JSON
- largest accepted clock difference (`SKEW`)
- forced sequence number, for the rollover test only
- simulated neighbours, for testing with one board only

Firmware from before the `seqlog` partition must not be flashed onto a board that has run this version: it would start its sequence numbers from 0 again (see Freshness).

</details>

## Secrets

Copy `main/secrets.example.h` to `main/secrets.h` and fill it in. `secrets.h` is git-ignored and is never submitted; the submitted zip contains only the template.

To make a team key (once per team), run the separate key generator and paste the line it prints over the `TEAM_KEY` definition in `secrets.h`:

```bash
cd tools/keygen
idf.py build
idf.py -p /dev/ttyACM0 flash monitor     # prints: static const uint8_t TEAM_KEY[16] = { ... };
```

- Do not save that serial output or take a screenshot of it. Every reset prints a different key, so use one and then flash the node firmware over it.
- Every board in the team needs the same key.
- Every build needs `secrets.h` for the Wi-Fi details, including the demo build. A broker login is optional and goes there too.
- Until the Wi-Fi details are filled in, the node flies but sends nothing, and logs `BOOT wifi=off reason=no_details`.
- Without `secrets.h`, the default build stops with an error. With the key still all zero, the node runs but keeps its radio off and logs `BOOT radio=off reason=no_key`.

The demo key is the module's published default (Lab10 p.1), selected by `CW1_USE_DEMO_KEY`.

## Tasks

| Task | Prio | Core | Rate | Role | Blocks on |
|---|---|---|---|---|---|
| physics | 24 (highest) | 1 | 50 Hz, `xTaskDelayUntil` | Integrate x/y/z, velocity, yaw | Nothing except its own period |
| radio_io | 20 | 0 | Woken by RX interrupt or every 50 ms; TX every 8 s + 0–1 s jitter | LoRa TX/RX; neighbour table and leader | At most 50 ms, plus 5 ms for the table's mutex |
| swarm_ctrl | 15 | 1 | 10 Hz | Leader's path, or flocking (see Swarm) | Its period, plus at most 5 ms for the table's mutex |
| telemetry | 5 | 0 | 2 Hz | MQTT JSON, and a STATE log line | Its period; at worst the MQTT client's lock, for at most 3 s |
| logger | 2 | 0 | On demand | The only task that prints | Its queue |

How data passes between tasks:

- **Physics state:**
  - physics writes it with `xQueueOverwrite` into a length-1 queue;
  - the other tasks read it with `xQueuePeek(..., 0)`.
- **Commands:**
  - swarm_ctrl writes them with `xQueueOverwrite`;
  - physics reads them with `xQueuePeek(..., 0)` and keeps the last command if nothing new has arrived.
- **Neighbour table:**
  - only radio_io changes it, and after each change it updates a shared copy;
  - swarm_ctrl takes its own copy with `radio_get_neighbours()`. The mutex is held only while copying 1.4 kB, and both sides give up after 5 ms.
- **Log lines:**
  - senders use `xQueueSend(..., 0)`;
  - when the queue is full, the line is dropped and counted.

**Why physics never waits:**
- It holds no mutexes and never prints.
- Its queue operations all have a zero timeout.
- It has the highest priority, on the core that does not run Wi-Fi.
- The one thing that can hold it up is a flash write, which stops both cores: one about every 64 broadcasts, kept well under 1 ms by never erasing flash in flight (see Freshness).

### Task rates (justification to expand in the report)

- **Physics, 50 Hz.** Prescribed by the brief.
- **swarm_ctrl, 10 Hz.** Neighbour state only changes every ~8 s (one LoRa packet each). Between packets the controller extrapolates neighbour positions, and physics smooths commands at 50 Hz under the acceleration limit.
  - At 3 m/s a follower moves 0.3 m per control period, which is small compared with the 7 m separation radius.
  - Running faster would cost CPU and buy nothing.
- **Telemetry, 2 Hz.** The agreed rate.
- **Radio:** 8 s + 0–1 s jitter. A 47-byte packet takes ≈ 46.2 ms on air at SF7/250 kHz/CR4-5. The 1 % limit therefore allows one packet every ≥ 4.62 s; 8 s is at most ≈ 0.58 % (≈ 0.54 % with the jitter) and leaves headroom.

## Radio

<details>
<summary>Interrupts, airtime budget and fault handling</summary>

`radio_task.cpp` is the only code that touches the SX1276. It is a state machine (down, receiving, sending) that never waits more than 50 ms.

- **Interrupt:** DIO0 rises when a packet has arrived or has been sent. The interrupt wakes the task and passes it the time. The task then checks the level of DIO0 itself, so a lost interrupt costs at most 50 ms.
- **Airtime budget** (`airtime.c`): checked before every transmission.
  - Credit builds up at 0.917 %, is capped at 3 s and starts empty, so every one-hour window stays within 1 %.
  - If there is not enough credit, the broadcast is skipped, not delayed, and logged as `SKIP`.
- **Airtime figures:** the exact value for 47 bytes is 46.21 ms. RadioLib's `getTimeOnAir()` rounds up to whole milliseconds, so the node prints and charges 47 ms. `air_us` in each `TX` line is measured.
- **Faults:** if the radio does not start, the node keeps running and tries again every 5 s. If a packet is never reported as sent, the chip is reset.

</details>

## Packet and tag

<details>
<summary>The 47-byte packet, its AES-128-CMAC tag and the order of the checks</summary>

`packet.c` writes and reads the agreed 47-byte packet; the layout is at the top of `packet.h`. `auth.c` makes and checks its tag. Neither calls ESP-IDF, so the laptop tests run the same code.

- **Byte order:** big-endian, written field by field. A struct is never copied into the buffer.
- **Tag:** AES-128-CMAC of bytes 0 to 42, keeping the **last** four of its 16 bytes (`tag16[12..15]`). It is compared in constant time.
- **CMAC on the board:** `cmac_psa.c` uses PSA Crypto. The `mbedtls_cipher_cmac_*()` calls from Lab06 are private in the mbedTLS 4 that ESP-IDF 6 ships.
- **Velocity:** physics keeps it along the world axes. The packet carries forward / left / up relative to the heading, so it is rotated first.
- **Receiving:** checks run in this order, and the first failure is the logged reason.

| Reason | Check |
|---|---|
| `LEN` | exactly 47 bytes |
| `VER` | version is 1 |
| `TAG` | the tag is correct for our key; no field is used before this |
| `RANGE` | position 0..100000 mm, heading 0..35999, `ts_ms` 0..999, each velocity within ±30 m/s |
| `TEAM` | `team_id` is ours |
| `SELF` | the sender is not ourselves: someone is sending our own packets back |
| `NOTIME` | our clock has been set by NTP; normal for a few seconds after a boot |
| `REPLAY` | the packet is new (see Freshness) |
| `SKEW` | `ts` is within 2 s of our clock |

- **Flags:** we send 0 and accept any value, which is shown in the `RX` line.
- **Timestamps** come from NTP. Nothing is sent before the first sync.
- **Self-test:** at every boot, `selftest.c` runs known and broken packets through the same code on the chip, with the demo key. If it fails, the radio stays off.

</details>

## Freshness

<details>
<summary>Sequence numbers in flash and the replay window</summary>

A recorded packet still has a correct tag, so the tag alone does not stop a replay.

- **Our own numbers** (`seqstore.c`): `seq` is reserved in flash 64 at a time, and the reservation is written before any number in it is used.
  - A reboot skips at most 64 numbers and never repeats one. Receivers see a jump forwards.
  - That is one flash write per 64 packets, about 160 a day. If a write fails, the node does not broadcast (`SKIP at=seq_store`) and tries again at the next slot.
  - **Why not NVS:** ESP-IDF stops the scheduler of both cores for every flash operation, so it does not matter which core physics is on. Now and then NVS has to erase a page first. One such write took 42 ms in the smoke test of 2026-12-16, and physics missed a deadline.
  - **Instead** (`seqlog.c`): the reservation is appended to its own small partition (`partitions.csv`), in flash that was erased earlier. In flight that is one 4-byte write. Erasing is done at boot, before physics starts. Only after 511 reservations without a reboot, about 3 days, does it have to erase in flight; the `SEQ` line then says `erase=1`.
  - **Power cuts:** each value is stored together with its inverse, so a half-written one is recognised and the value before it is used.
  - **Older boards:** the first boot moves the number over from NVS (`SEQ ... migrated=1`) and deletes it there.
  - `idf.py erase-flash` resets the numbers to 0.
- **Other nodes' numbers** (`replay.c`): for each sender, a window of 32 numbers, compared across the rollover from 65535 to 0.

| Packet | Result |
|---|---|
| Higher `seq`, and `ts` not older | accepted |
| Higher `seq`, older `ts` | `REPLAY`: recorded before the sender restarted its numbers |
| Same `seq` as the last one | `REPLAY`, whatever its `ts` |
| Lower `seq`, `ts` more than 2 s newer than any accepted | accepted and logged as `RESTART`: the sender lost its numbers in a reboot |
| Lower `seq`, within the window, not seen yet | accepted once: it arrived out of order |
| Any other lower `seq` | `REPLAY` |

- **After our own reboot** the windows are empty. The clock check still refuses a recording more than 2 s old, and nothing is accepted before NTP has set the clock.
- **After a neighbour goes**, its window is kept.
- **Known limit:** a sender that loses its numbers after sending only one packet repeats that number, so one genuine packet is refused.
- The class has not published its freshness rules, so these are our own. If it does, change `judge()` in `replay.c`.

</details>

## Neighbours and leader

<details>
<summary>Neighbour table, expiry and the leader rule</summary>

- **Table** (`neighbours.c`): 16 entries. Only packets that pass every check above get in. If 16 neighbours are active, a new one is ignored and counted (`full` in `SUM task=nbr`).
- **Expiry:** a neighbour may miss two broadcasts in a row and is `GONE` at the third, after 3 × its interval + 2 s.
  - The interval is measured for each sender, because teams broadcast at different rates. It is kept between 4.6 s (the fastest that 1 % duty cycle allows for 47 bytes) and 60 s.
  - For our own 8 to 9 s schedule the limit is about 27.5 s. The airtime sets this: the interval cannot be much shorter, so a lost leader cannot be noticed much sooner.
  - The 2 s cover jitter. With 1 s, about 1 in 20 neighbours that missed two broadcasts was dropped too early in simulation; with 2 s, none.
- **Leader:** the lowest `node_id` among ourselves and the active neighbours, compared as a 48-bit big-endian number. A change is logged as `LEADER`.
- **Limit of this rule:** any node with the key can become leader by using a low `node_id`.

</details>

## Swarm

<details>
<summary>Leader path, flocking, prediction and simulation results</summary>

`swarm.c` turns our own state and the neighbour table into a forward speed, climb and turn rate. The numbers are at the top of `swarm.h`.

- **Leader:** flies a level circle of 25 m radius around the centre, at 2 m/s (one lap in 79 s). It steers for a point a little ahead on the circle and remembers nothing, so a new leader carries on from where it is.
- **Followers** add up these velocities, up to 3 m/s:

| Part | What it does |
|---|---|
| Leader influence | 70 % of the leader's velocity, plus a pull towards it from beyond 12 m |
| Alignment | 30 % of the group's mean velocity |
| Cohesion | a weak pull towards the middle of the group |
| Separation | a push away from any drone nearer than 7 m (r_sep, the same for every pair: leader or follower), harder the nearer it is |

- **Prediction:** a neighbour's state is up to 9 s old, so its position now is worked out from its velocity and its turn rate, for up to 30 s. The turn rate comes from its last two headings. With a straight line instead, followers were wrong by several metres on every curve.
- **Gone neighbours:** nobody follows them, but for 60 s after their last packet we still keep clear of where they should be. Three lost packets do not make a drone disappear.
- **The leader does not avoid its followers;** they avoid it. Otherwise they would push it off its path. It only gives way to a lower node_id that has gone.
- **No jumps:** speed, climb and turn change by a limited amount per step, together at most 3.5 m/s², below the 4 m/s² of the physics.
- **Walls:** near a wall, the physics turns the drone to the centre whatever it is asked. Followers therefore slow down before the 15 m wall zone, and one that is already in it flies to the centre. Otherwise a follower that wants to go outwards gets no speed and hangs there.
- **Start:** each node has its own home, worked out from its node_id, 15 to 35 m up and below the swarm. It is the same after every reboot and logged as `BOOT home=`.

Simulated on the laptop (`test/test_swarm.c`, 10-minute flights of 4 nodes), counting a run as bad if any two drones come closer than r_sep/2 = 3.5 m. Physics caps horizontal speed at 3 m/s:

| Situation | Bad runs | Closest, median run |
|---|---|---|
| Settled, 3 % packet loss | 0 of 100 | 6.3 m |
| Settled, 10 % loss | 4 of 100 | 6.3 m |
| While the leader is lost and returns, 3 % loss | 11 of 100 | 4.9 m |

**Known limit:** the last row cannot be 0 at this broadcast rate. A drone that has just booted and the swarm do not know of each other for up to 17 s: 8 s for NTP, then up to 9 s for the next broadcast.

**Simulated neighbours** (`simnodes.c`, off by default, set under `idf.py menuconfig`): up to three virtual drones inside one board, to see all this work without a second one. Their packets are never transmitted or published.

</details>

## Network

<details>
<summary>Wi-Fi, NTP and MQTT</summary>

The node never waits for the network. Wi-Fi, NTP and MQTT start in the background, and everything else runs whether or not they work.

- **Wi-Fi** (`wifi_psk.c`): reconnects by itself, waiting 1, 2, then 4 s between attempts.
- **Time** (`time_sync.c`): asks the NTP server each time Wi-Fi connects, and then every hour.
  - The radio sends nothing until the clock has been set once (`SKIP at=no_time`), and telemetry publishes nothing.
  - Wi-Fi power saving is off until the reply arrives, because the delay it adds would become clock error.
- **MQTT** (`telemetry.c`): 2 Hz, QoS 0, client ID `cw1-<node_id>`.
  - The message has exactly the 15 packet fields, and its `mac_tag` is correct for the values in it.
  - States are handed to the MQTT client's own task, which does the sending. With no connection they are dropped, not queued.
  - The node subscribes to nothing.
- **`seq` in telemetry** is that of the last LoRa broadcast, so it repeats for about 16 messages.
  - Anyone who can read the broker can turn a message back into a validly tagged packet. With a `seq` already used, replaying it over LoRa gains nothing: our receivers refuse it as `REPLAY`. With new numbers, it would make them reject our own next broadcasts.
- **Attack build:** the demo's attack firmware has no broker address, so it publishes nothing and logs `MQTT off=1 reason=bad_config`. The replay goes out over LoRa only.
- **MQTT client setting:** the client sends one queued message per loop and then waits for incoming data, by default for 1 s. That is too slow for 2 Hz, so `sdkconfig.defaults` shortens it to 100 ms.

</details>

## Log format

<details>
<summary>Every log tag and its fields</summary>

Every line has the form `<unix_ms> <TAG> key=value ...`. Before the first NTP sync after a power-on, `unix_ms` counts from 1970; the log tools move those lines onto the real timeline.

| Tag | When | Content |
|---|---|---|
| `BOOT` | Start-up | Reset reason, node_id, team_id, frequency, key mode, build flags; broker and topic |
| `WIFI` | Link up or lost, and each failed attempt | `up`, then the address, or the ESP-IDF `reason` (201: network not found; 15 or 204: usually a wrong password) and the wait before the next attempt |
| `TIME` | Each NTP reply | Server, how far the clock moved (`step_us`), time since boot |
| `MQTT` | Broker connected, lost or refused | `up`, number of connections since boot; `refused` 4 or 5 means a login problem |
| `SUM` | Every 1 s per periodic task | See the field list below |
| `HIST` | Every ~60 s per periodic task | Lateness histogram since boot, in 25 µs bins (the last bin is ≥ 1575 µs) |
| `SYS` | Every ~60 s | Free heap, minimum free heap, log drops, each task's minimum free stack (bytes) |
| `STATE` | 2 Hz | Own position, velocity and heading |
| `TEST` | Start-up | Packet self-test, then the freshness rules (`part=fresh`): `ok`, vectors matched, bit flips rejected, time to check one packet (`check_us`) |
| `RADIO` | Radio started or failed | `up`, then the settings and `toa_us`, or where it failed and the RadioLib code |
| `TX` | Each broadcast, when finished | `seq`, `ok`, airtime charged (`toa_us`) and measured (`air_us`), gap since the last one, credit left |
| `PKT` | Each broadcast | `seq` and the exact 47 bytes sent, in hex |
| `ATTACK` | Attack build only | `event=capture` (a frame recorded to replay, with its `from` and `seq`), `event=start`/`event=stop` (the replay began — at boot if `CW1_ATTACK_AUTOSTART`, else on the BOOT button — or was stopped), `event=tx` (one captured frame retransmitted, with its `seq`, `ok` and measured airtime). The node's own `TX`, `PKT` and `STATE` lines go on as usual; only the replay is logged as `ATTACK`, and it never goes through MQTT |
| `SEQ` | Start-up, and each sequence number reservation | Start-up (`open=1`): the value found, whether it came from NVS (`migrated`), sectors erased, time taken. Reservation: first number of the block, the value `stored`, flash writes since boot, time taken (`write_us`), its place in the log (`slot`), and `erase=1` if flash had to be erased. `store=none` in the rollover build |
| `SKIP` | Broadcast not sent | Refused by the airtime budget: airtime needed and credit available. Clock not set yet: `at=no_time`. Flash failed: `at=seq_store` |
| `RX` | Each accepted packet | `from` (node_id), `seq`, `ts`, position, velocity (forward, left, up), heading, flags, RSSI, SNR, and `age_ms`: arrival minus the sender's `ts` |
| `REJ` | Each rejected packet | `reason`: `CRC`, `NOCRC`, `RADIO` (reception), or one from the table under Packet and tag. For undamaged 47-byte packets also the node_id, version and team_id it `claims`, which are not proven. From `SELF` on the tag was correct, and `seq` and `age_ms` are added |
| `RESTART` | A sender's numbers started again | node_id and its new `seq` |
| `NEW` | A neighbour appears | node_id, `back=1` if it had been there before, number of active neighbours |
| `GONE` | A neighbour has expired | Time since it was last heard, the limit, its interval, packets received and missed |
| `LEADER` | Start-up, and each change | `old`, `new`, `self=1` if we lead |
| `SUM task=swarm` | Every 1 s | `lead=1` if we lead, the leader, distance to it (`dist_mm`), nearest neighbour in this second (`sep_min_mm`, -1 if none), largest acceleration asked for (`acc_max`, mm/s²), the command. Distances are to predicted positions |
| `SIM` | Simulated neighbours only | Position of each, every 1 s; `event=on`, `off` or `reboot` |
| `NBR` | Every 10 s per active neighbour | Age, interval, packets received and missed, RSSI, SNR |
| `SUM task=nbr` | Every 1 s | Active neighbours, leader, packets ignored because the table was full |
| `SUM task=radio` | Every 1 s | Counts since boot, measured airtime, duty cycle, credit |
| `SUM task=mqtt` | Every 1 s | Wi-Fi, NTP and MQTT state; messages handed over (`pub`), skipped while not ready, failed; longest hand-over |

`RX` and `REJ` lines are limited to 5 per second in total; the rest are counted in `hidden`.

`SUM` fields for the periodic tasks:
- `n`: releases in this window.
- `miss`: periods overrun (`xTaskDelayUntil` returned pdFALSE).
- `late_us`: min/mean/p50/p99/max lateness, where lateness = actual start − ideal start on the `anchor + k·period` grid.
- `period_us_range`: the range of start-to-start times.
- `exec_us`: mean/max run time.
- Since-boot totals.

</details>

## Layout

```
main/      firmware
test/      laptop unit tests (airtime budget, packet codec and tag, JSON, sequence numbers and their flash log, replay window, neighbour table, whole swarms), settings of the demo's attack build
tools/     log analysis scripts, demo builds and rehearsal, Python packet codec, key generator
logs/      curated run logs (logs/raw/ is git-ignored)
docs/      README media: visualiser recording, demo replays
```

## Provenance

<details>
<summary>Where each file came from</summary>

| File | Source | CW1 changes |
|---|---|---|
| `physics.c/.h`, `phys_model.c/.h` | Lab08 Ex1 | C++ guards, config.h priority, period_monitor, watchdog; model split from the task, so it runs on the laptop |
| `EspHal.h` | Lab04 (IDF 6 patched) | `yield()`; correct interrupt handler, installed once |
| `wifi_psk.c/.h` | Lab05 | never waits; back-off; no NVS init/erase; errors returned; details kept out of flash storage and logs |
| `time_sync.c/.h` | Lab05 | never waits; late replies count; asks again on reconnection; corrections logged |
| `airtime.c/.h` | Lab04 ex4 token bucket | separate module, time passed in so it can be tested on the laptop |
| `tools/duty_cycle.py` | Lab04 Ex3 script | agreed settings, new log format, measured against calculated, per minute |
| `auth.c/.h` | Lab06 Ex2 fragments | last four bytes, key check, CMAC moved to PSA Crypto (`cmac_psa.c`) |
| `tools/keygen` | Lab06 Ex1 | prints `TEAM_KEY` |
| `telemetry.c/.h` | new, after Lab05 Ex5 | MAC-based client ID, QoS 0 |
| `seqstore`, `seqlog`, `replay`, `neighbours` | new, after Lab06 Ex3, Lab07 Ex2 and Lab08 Ex2 | |
| `swarm`, `simnodes` | new; simulated neighbours after Lab08, "If you are behind" | |
| `packet`, `packet_json`, `node`, `selftest`, `radio_task`, `period_monitor`, `logger`, `tasks`, `main.cpp`, `config.h` | new | |

</details>
