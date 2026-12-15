#!/usr/bin/env python3
"""Checks one board's network run against the Phase D gate.

Usage: python3 tools/check_net.py board.txt [--mqtt messages.txt] [--outage 20]

From the node log: NTP set the clock, nothing was sent before that, Wi-Fi and
MQTT came up, every outage ended by itself, and physics never missed a deadline.

From the MQTT recording: every message from this board has exactly the 15 fields,
a correct tag and the values the board logged, and they arrive at 2 Hz. Record it
with a time stamp on each line:

    mosquitto_sub -h BROKER -t 'COMP0221/test/#' -F '%U %t %p' > messages.txt

--outage N also requires a Wi-Fi outage of at least N seconds.

Only the last run in the log is checked, as in check_link.py. The team key is
read from main/secrets.h and never printed.
"""
import argparse
import json
import statistics
import sys

import check_link
import check_packets
import nodelog
import packet

KEYS = packet.FIELDS + ("mac_tag",)
PERIOD_S = 0.5
check = check_link.check


def outages(run, tag):
    """(start, end) in ms for each time the link was lost; end is None if it never came back"""
    out, lost, was_up = [], None, False
    for l in run:
        if l.tag != tag or "up" not in l.kv:
            continue
        if l.kv["up"] == "1":
            if lost is not None:
                out.append((lost, l.t_ms))
            lost, was_up = None, True
        elif was_up and lost is None:
            lost = l.t_ms
    if lost is not None:
        out.append((lost, None))
    return out


def check_log(run, reasons, want_outage):
    """Returns the Wi-Fi and MQTT outages"""
    boot = {k: v for l in run if l.tag == "BOOT" for k, v in l.kv.items()}
    check("node_id" in boot, "BOOT line captured" if "node_id" in boot else
          "no BOOT line: start logging before resetting the board")
    check(not any(r in check_link.CRASHES for r in reasons), f"reset reasons {reasons}")
    t0 = min(l.t_ms for l in run)

    times = [l for l in run if l.tag == "TIME"]
    check(bool(times), f"NTP: clock set {int(times[0].kv['up_ms']) / 1000:.1f} s after boot by {times[0].kv['server']}"
          if times else "NTP: the clock was never set (no TIME line)")
    for l in times[1:]:
        print(f"  info  clock corrected by {int(l.kv['step_us']) / 1000:.1f} ms at {(l.t_ms - t0) / 1000:.0f} s")

    sent = [l for l in run if l.tag in ("TX", "PKT")]
    early = [l for l in sent if l.presync]
    check(not early, f"LoRa: {len(early)} packets sent before the clock was set, "
                     f"{sum(l.tag == 'TX' for l in sent)} after")
    if times:
        check(len(sent) > 0, "LoRa: broadcasts started once the clock was set")

    lost = {}
    for tag, name in (("WIFI", "Wi-Fi"), ("MQTT", "MQTT")):
        ups = [l for l in run if l.tag == tag and l.kv.get("up") == "1"]
        check(bool(ups), f"{name}: connected {(ups[0].t_ms - t0) / 1000:.1f} s into the run" if ups
              else f"{name}: never connected")
        lost[tag] = outages(run, tag)
        for a, b in lost[tag]:
            check(b is not None, f"{name}: lost at {(a - t0) / 1000:.0f} s, " +
                  (f"back by itself after {(b - a) / 1000:.1f} s" if b else "never came back"))
    if want_outage:
        longest = max(((b - a) / 1000 for a, b in lost["WIFI"] if b), default=0)
        check(longest >= want_outage, f"longest Wi-Fi outage {longest:.1f} s (need {want_outage:.0f})")

    phys = check_link.physics(run)
    check(phys is not None and phys["miss"] == 0,
          f"physics: {phys['miss']} missed deadlines; lateness {check_link.lateness(phys)}" if phys
          else "no physics SUM lines")
    down = [(a, b or run[-1].t_ms) for a, b in lost["WIFI"]]
    during = [int(l.kv["late_us"].split("/")[-1]) for l in run
              if l.tag == "SUM" and l.kv.get("task") == "physics" and any(a <= l.t_ms <= b for a, b in down)]
    if during:
        print(f"  info  physics while Wi-Fi was down: max lateness {max(during)} us, over {len(during)} s")

    mqtt = [l.kv for l in run if l.tag == "SUM" and l.kv.get("task") == "mqtt" and "pub" in l.kv]
    if mqtt:
        m = mqtt[-1]
        check(m["err"] == "0", f"telemetry: {m['pub']} messages handed over, {m['skip']} skipped while not ready, "
                               f"{m['err']} errors; slowest hand-over {m['enq_max_us']} us")
    drops = [l.kv["log_drops"] for l in run if l.tag == "SYS" and "log_drops" in l.kv]
    if drops:
        print(f"  info  log lines dropped: {drops[-1]}")
    return boot, lost


def to_hex(value, n):
    """node_id or mac_tag in any of the three forms the node can send"""
    return f"{value:0{2 * n}x}" if isinstance(value, int) else str(value).replace(":", "").lower()


def read_messages(path, node_id):
    """(arrival time or None, message) for this board, and how many other lines there were"""
    ours, others, broken = [], 0, 0
    with open(path, errors="replace") as f:
        for raw in f:
            if "{" not in raw:
                continue
            head, body = raw.split("{", 1)
            try:
                msg = json.loads("{" + body)
            except ValueError:
                broken += 1
                continue
            if to_hex(msg.get("node_id", ""), 6) != node_id:
                others += 1
                continue
            try:
                at = float(head.split()[0])
            except (IndexError, ValueError):
                at = None
            ours.append((at, msg))
    return ours, others, broken


def check_mqtt(path, run, boot, lost):
    print(f"\n{path}")
    if "node_id" not in boot:
        check(False, "cannot tell which messages are ours without a BOOT line")
        return
    msgs, others, broken = read_messages(path, boot["node_id"])
    print(f"  info  {others} messages from other boards, {broken} lines that are not valid JSON")
    # The recording may also cover other runs of the same board
    first, last = min(l.t_ms for l in run), max(l.t_ms for l in run)
    msgs = [(at, m) for at, m in msgs if first <= m.get("ts_s", 0) * 1000 + m.get("ts_ms", 0) <= last]
    if not msgs:
        check(False, "no messages from this board during this run")
        return

    bad = [m for _, m in msgs if set(m) != set(KEYS)]
    check(not bad, f"{len(msgs) - len(bad)} of {len(msgs)} messages have exactly the 15 fields")
    if bad:
        return
    m = msgs[0][1]
    print(f"  info  node_id is written as {json.dumps(m['node_id'])}, mac_tag as {json.dumps(m['mac_tag'])}")

    key = packet.DEMO_KEY if boot.get("demo_key") == "1" else check_packets.team_key()
    if key:
        good = 0
        for _, m in msgs:
            body = packet.pack({**m, "node_id": to_hex(m["node_id"], 6)}, key)
            good += body[-4:].hex() == to_hex(m["mac_tag"], 4)
        check(good == len(msgs), f"{good} of {len(msgs)} have the correct tag for their values")
    else:
        print("  info  tags not checked: no team key in main/secrets.h")

    # Each message was made from the state in the STATE line logged just before it
    states = sorted((l.t_ms, tuple(int(l.kv[k]) for k in ("x", "y", "z", "hdg")))
                    for l in run if l.tag == "STATE" and "hdg" in l.kv)
    same = differ = 0
    for _, m in msgs:
        t = m["ts_s"] * 1000 + m["ts_ms"]
        near = [s for at, s in states if abs(at - t) <= 100]
        if near:
            ok = (m["x_mm"], m["y_mm"], m["z_mm"], m["heading_cd"]) in near
            same, differ = same + ok, differ + (not ok)
    check(same > 0 and differ == 0, f"{same} match the board's own STATE line, {differ} differ")

    ts = [m["ts_s"] + m["ts_ms"] / 1000 for _, m in msgs]
    gaps = [b - a for a, b in zip(ts, ts[1:])]
    check(all(g > 0 for g in gaps), "in order, none repeated")
    if len(gaps) < 10:
        check(False, "too few messages to measure the rate")
        return
    # A gap is expected while there is no connection, and nowhere else
    def explained(a, b):
        return any(lo / 1000 - 10 <= b and a <= (hi or last) / 1000 + 10 for lo, hi in lost["WIFI"] + lost["MQTT"])
    long = [(a, b) for a, b in zip(ts, ts[1:]) if b - a > 1.5 * PERIOD_S]
    missing = sum(round((b - a) / PERIOD_S) - 1 for a, b in long if not explained(a, b))
    steady = [g for g in gaps if g <= 1.5 * PERIOD_S]
    rate = 1 / statistics.mean(steady) if steady else 0
    check(abs(rate - 2) < 0.02, f"rate {rate:.3f} Hz between gaps (want 2)")
    check(missing <= 0.01 * len(msgs), f"{missing} messages missing outside the outages (limit 1 %)")
    for a, b in long:
        if explained(a, b):
            print(f"  info  no messages for {b - a:.1f} s around an outage")
    delays = [1000 * (at - t) for (at, _), t in zip(msgs, ts) if at is not None]
    if delays:
        delays.sort()
        print(f"  info  arrival minus ts: median {statistics.median(delays):.0f} ms, "
              f"p99 {delays[int(0.99 * (len(delays) - 1))]:.0f} ms, max {delays[-1]:.0f} ms "
              "(includes the offset between the two clocks)")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("log")
    ap.add_argument("--mqtt", metavar="FILE", help="mosquitto_sub recording of the same run")
    ap.add_argument("--outage", type=float, default=0, metavar="S", help="require a Wi-Fi outage this long")
    args = ap.parse_args()

    runs = nodelog.read(args.log)
    if not runs:
        sys.exit(f"{args.log}: no node log lines found")
    run = runs[-1]
    reasons = [l.kv["reason"] for r in runs for l in r
               if l.tag == "BOOT" and "reason" in l.kv and "node_id" in l.kv]
    print(f"{args.log}: {nodelog.span_s(run):.0f} s, the last of {len(runs)} run(s)")
    boot, lost = check_log(run, reasons, args.outage)
    if args.mqtt:
        check_mqtt(args.mqtt, run, boot, lost)
    else:
        print("\n  info  no MQTT recording given: messages not checked")
    print("\nFAILED" if check_link.failed else "\nAll checks passed")
    sys.exit(check_link.failed)


if __name__ == "__main__":
    main()
