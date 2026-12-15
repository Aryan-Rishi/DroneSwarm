# COMP0221 Coursework 1 node

A simulated multirotor drone on a LILYGO LoRa32 v1.6.1 (ESP32 + SX1276). It runs FreeRTOS tasks under ESP-IDF 6.1.

The spec is `../Coursework/CW1_Context.md` and the phase plan is `../Coursework/CW1_Plan.md`.

**Current state:** Phase A is done (task skeleton and timing harness). Phase B (LoRa link) is done, tested on two boards (`logs/2026-12-15_phaseB_two-board/`). Phase C (packet codec and CMAC) is written and passes its laptop and one-board tests (`logs/2026-12-15_phaseC_one-board/`); its two-board tests will be done together with Phase D's. NTP, MQTT, the replay window, the neighbour table and the swarm logic are still to come.

## Build, flash and monitor

```bash
source ~/.espressif/tools/activate_idf_v6.1.sh
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor     # Ctrl+] quits; Ctrl+T Ctrl+L toggles logging to file
```

If you change `sdkconfig.defaults`, delete `sdkconfig` so the new defaults are applied.

### Build profiles (one command each)

| Profile | Command |
|---|---|
| Testing (default): team 20, 868.3 MHz, team key | `idf.py build` |
| **Demo day**: 868.5 MHz, demo key. First edit `CW1_TEAM_ID` in `sdkconfig.demo` to the assigned ID | `idf.py -B build_demo -D SDKCONFIG=build_demo/sdkconfig -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.demo" build` |

To flash a profile build, add `-B build_<x>` to `flash`.

All node options are under `idf.py menuconfig` → **CW1 node**:
- team_id
- channel
- demo key
- broadcast interval and jitter
- attack build
- SUM period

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
- Without `secrets.h`, the default build stops with an error. With the key still all zero, the node runs but keeps its radio off and logs `BOOT radio=off reason=no_key`.

The demo key is the module's published default (Lab10 p.1), selected by `CW1_USE_DEMO_KEY`.

## Tasks

| Task | Prio | Core | Rate | Role | Blocks on |
|---|---|---|---|---|---|
| physics | 24 (highest) | 1 | 50 Hz, `xTaskDelayUntil` | Integrate x/y/z, velocity, yaw | Nothing except its own period |
| radio_io | 20 | 0 | Woken by RX interrupt or every 50 ms; TX every 8 s + 0–1 s jitter | LoRa TX/RX; neighbour table *(Phase E)* | At most 50 ms |
| swarm_ctrl | 15 | 1 | 10 Hz | Leader/follower commands *(stub: slow circle)* | Nothing except its period |
| telemetry | 5 | 0 | 2 Hz | MQTT JSON *(stub: STATE log line)* | Nothing except its period |
| logger | 2 | 0 | On demand | The only task that prints | Its queue |

How data passes between tasks:

- **Physics state:**
  - physics writes it with `xQueueOverwrite` into a length-1 queue;
  - the other tasks read it with `xQueuePeek(..., 0)`.
- **Commands:**
  - swarm_ctrl writes them with `xQueueOverwrite`;
  - physics reads them with `xQueuePeek(..., 0)` and keeps the last command if nothing new has arrived.
- **Log lines:**
  - senders use `xQueueSend(..., 0)`;
  - when the queue is full, the line is dropped and counted.

**Why physics never waits:**
- It holds no mutexes and never prints.
- Its queue operations all have a zero timeout.
- It has the highest priority, on the core that does not run Wi-Fi.

### Task rates (justification to expand in the report)

- **Physics, 50 Hz.** Prescribed by the brief.
- **swarm_ctrl, 10 Hz.** Neighbour state only changes every ~8 s (one LoRa packet each). Between packets the controller extrapolates neighbour positions, and physics smooths commands at 50 Hz under the acceleration limit.
  - At 5 m/s a drone moves 0.5 m per control period, which is small compared with a ~5 m separation radius.
  - Running faster would cost CPU and buy nothing.
- **Telemetry, 2 Hz.** The agreed rate.
- **Radio:** 8 s + 0–1 s jitter. A 47-byte packet takes ≈ 46.2 ms on air at SF7/250 kHz/CR4-5. The 1 % limit therefore allows one packet every ≥ 4.62 s; 8 s is at most ≈ 0.58 % (≈ 0.54 % with the jitter) and leaves headroom.

## Radio

`radio_task.cpp` is the only code that touches the SX1276. It is a state machine (down, receiving, sending) that never waits more than 50 ms.

- **Interrupt:** DIO0 rises when a packet has arrived or has been sent. The interrupt wakes the task and passes it the time. The task then checks the level of DIO0 itself, so a lost interrupt costs at most 50 ms.
- **Airtime budget** (`airtime.c`): checked before every transmission.
  - Credit builds up at 0.917 %, is capped at 3 s and starts empty, so every one-hour window stays within 1 %.
  - If there is not enough credit, the broadcast is skipped, not delayed, and logged as `SKIP`.
- **Airtime figures:** the exact value for 47 bytes is 46.21 ms. RadioLib's `getTimeOnAir()` rounds up to whole milliseconds, so the node prints and charges 47 ms. `air_us` in each `TX` line is measured.
- **Faults:** if the radio does not start, the node keeps running and tries again every 5 s. If a packet is never reported as sent, the chip is reset.

## Packet and tag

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

- **Flags:** we send 0 and accept any value, which is shown in the `RX` line.
- **Not checked yet:** a valid packet that is repeated or old is accepted until Phase E adds the replay window and timestamp check.
- **Timestamps** count from 1970 plus time since boot until Phase D adds NTP.
- **Self-test:** at every boot, `selftest.c` runs known and broken packets through the same code on the chip, with the demo key. If it fails, the radio stays off.

## Log format

Every line has the form `<unix_ms> <TAG> key=value ...`. Before NTP sync (Phase D), `unix_ms` counts from 1970 plus time since boot.

| Tag | When | Content |
|---|---|---|
| `BOOT` | Start-up | Reset reason, node_id, team_id, frequency, key mode, build flags |
| `SUM` | Every 1 s per periodic task | See the field list below |
| `HIST` | Every ~60 s per periodic task | Lateness histogram since boot, in 25 µs bins (the last bin is ≥ 1575 µs) |
| `SYS` | Every ~60 s | Free heap, minimum free heap, log drops, each task's minimum free stack (bytes) |
| `STATE` | 2 Hz | Own position, velocity and heading |
| `TEST` | Start-up | Packet self-test: `ok`, vectors matched, bit flips rejected, time to check one packet (`check_us`) |
| `RADIO` | Radio started or failed | `up`, then the settings and `toa_us`, or where it failed and the RadioLib code |
| `TX` | Each broadcast, when finished | `seq`, `ok`, airtime charged (`toa_us`) and measured (`air_us`), gap since the last one, credit left |
| `PKT` | Each broadcast | `seq` and the exact 47 bytes sent, in hex |
| `SKIP` | Broadcast refused by the airtime budget | Airtime needed and credit available |
| `RX` | Each accepted packet | `from` (node_id), `seq`, `ts`, position, velocity (forward, left, up), heading, flags, RSSI, SNR |
| `REJ` | Each rejected packet | `reason`: `CRC`, `NOCRC`, `RADIO` (reception), or `LEN`, `VER`, `TAG`, `RANGE`, `TEAM`. For 47-byte packets also the node_id, version and team_id it `claims`, which are not proven |
| `SUM task=radio` | Every 1 s | Counts since boot, measured airtime, duty cycle, credit |

`RX` and `REJ` lines are limited to 5 per second in total; the rest are counted in `hidden`.

`SUM` fields for the periodic tasks:
- `n`: releases in this window.
- `miss`: periods overrun (`xTaskDelayUntil` returned pdFALSE).
- `late_us`: min/mean/p50/p99/max lateness, where lateness = actual start − ideal start on the `anchor + k·period` grid.
- `period_us_range`: the range of start-to-start times.
- `exec_us`: mean/max run time.
- Since-boot totals.

## Layout

```
main/      firmware
test/      laptop unit tests (airtime budget, packet codec and tag), overlays for the wrong-key and wrong-team runs
tools/     log analysis scripts, Python packet codec, key generator
logs/      curated run logs (logs/raw/ is git-ignored)
```

## Provenance

| File | Source | CW1 changes |
|---|---|---|
| `physics.c/.h` | Lab08 Ex1 | C++ guards, config.h priority, period_monitor, watchdog |
| `EspHal.h` | Lab04 (IDF 6 patched) | `yield()`; correct interrupt handler, installed once |
| `wifi_psk.c/.h` | Lab05 | no NVS init/erase; tolerate an existing event loop |
| `time_sync.c/.h` | Lab05 | `time_is_synced()` |
| `airtime.c/.h` | Lab04 ex4 token bucket | separate module, time passed in so it can be tested on the laptop |
| `tools/duty_cycle.py` | Lab04 Ex3 script | agreed settings, new log format, measured against calculated, per minute |
| `auth.c/.h` | Lab06 Ex2 fragments | last four bytes, key check, CMAC moved to PSA Crypto (`cmac_psa.c`) |
| `tools/keygen` | Lab06 Ex1 | prints `TEAM_KEY` |
| `packet`, `selftest`, `radio_task`, `period_monitor`, `logger`, `tasks`, `main.cpp`, `config.h` | new | |
