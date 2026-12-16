#!/usr/bin/env python3
"""Checks how the swarm flew (Phase F gate), from where the drones really were.

Usage: python3 tools/check_swarm.py board1.txt [board2.txt ...] [--mqtt messages.txt] [--csv FILE]

Positions come from the STATE lines in every board's log, put on one timeline by
their NTP time. --mqtt adds the nodes that have no log here, for example those with
other firmware, from a recording made as for tools/check_net.py. Simulated
neighbours (SIM lines) are included too.

Whenever a node appears or disappears the swarm has to regroup, so the limits apply
from --settle seconds after the last change (default 60):
  - no two drones closer than half the separation radius;
  - followers within 20 m of the leader, 95 % of the time.
What happened before that is printed, but not checked: a node that has just booted
is unknown to the others for up to 9 s, or longer if packets are lost.

Also, for each board with our firmware: no command asks for more than the
acceleration limit, also when the leader changes, and no control period is missed.

--csv saves leader distance and separation twice a second, to plot for the report.
"""
import argparse
import bisect
import csv
import json
import math
import os
import statistics
import sys

import check_link
import check_net
import nodelog

SEPARATION_M, NEAR_M, MAX_ACCEL = 10.0, 20.0, 4000   # swarm.h; phys_model.h
STEP_MS, GAP_MS = 500, 3000                          # grid; a longer silence means it was off
check = check_link.check


def log_positions(path):
    """From one board's log: {node_id: [(t_ms, (x, y, z) in m)]}, {node_id: [boot times]}, its runs"""
    runs, out, boots = nodelog.read(path), {}, {}
    for run in runs:
        ids = [l.kv["node_id"] for l in run if l.tag == "BOOT" and "node_id" in l.kv]
        if ids:
            boots.setdefault(ids[0], []).append(run[0].t_ms)
        for l in run:
            if l.tag == "SIM" and l.kv.get("event") in ("on", "reboot"):
                boots.setdefault(l.kv["id"], []).append(l.t_ms)
            if l.t_ms < nodelog.SYNCED_MS or "x" not in l.kv:
                continue
            who = ids[0] if l.tag == "STATE" and ids else l.kv.get("id") if l.tag == "SIM" else None
            if who:
                out.setdefault(who, []).append((l.t_ms, tuple(int(l.kv[k]) / 1000 for k in "xyz")))
    return out, boots, runs


def mqtt_positions(path):
    out = {}
    with open(path, errors="replace") as f:
        for raw in f:
            try:
                m = json.loads(raw[raw.index("{"):])
                who = check_net.to_hex(m["node_id"], 6)
                at = int(m["ts_s"]) * 1000 + int(m["ts_ms"])
                out.setdefault(who, []).append((at, tuple(m[k] / 1000 for k in ("x_mm", "y_mm", "z_mm"))))
            except (ValueError, KeyError, TypeError):
                continue
    return out


class Track:
    """One drone's path. at(t) is None while it was off, and between its last position
    before a reboot and its first one after: it starts again from its home."""
    def __init__(self, points, boots):
        self.boots = sorted(boots)
        self.points = sorted(set(points))
        self.t = [p[0] for p in self.points]

    def at(self, t):
        i = bisect.bisect_right(self.t, t)
        if i == 0 or i == len(self.t):
            return None
        (t0, p0), (t1, p1) = self.points[i - 1], self.points[i]
        b = bisect.bisect_right(self.boots, t0)
        if t1 - t0 > GAP_MS or (b < len(self.boots) and self.boots[b] <= t1):
            return None
        f = (t - t0) / (t1 - t0)
        return tuple(p + f * (q - p) for p, q in zip(p0, p1))


def fly(tracks):
    """One row per grid step with at least two drones:
    (t_ms, leader, {follower: distance}, separation, seconds since the last change)"""
    start = min(tr.t[0] for tr in tracks.values())
    end = max(tr.t[-1] for tr in tracks.values())
    rows, changes, present, changed = [], [], None, start
    for t in range(start, end + 1, STEP_MS):
        pos = {who: p for who, tr in tracks.items() if (p := tr.at(t))}
        if set(pos) != present:
            if present is not None and pos:
                changes.append((t, sorted(set(pos) - present), sorted(present - set(pos))))
            present, changed = set(pos), t
        if len(pos) < 2:
            continue
        leader, who = min(pos), sorted(pos)
        dist = {f: math.dist(pos[f], pos[leader]) for f in who if f != leader}
        sep = min(math.dist(pos[a], pos[b]) for i, a in enumerate(who) for b in who[:i])
        rows.append((t, leader, dist, sep, (t - changed) / 1000))
    return rows, changes


def report_flight(rows, changes, settle_s):
    t0 = rows[0][0]
    settled = [r for r in rows if r[4] >= settle_s]
    print(f"\nFlight: {(rows[-1][0] - t0) / 1000:.0f} s with two drones or more, {len(settled) * STEP_MS / 1000:.0f} s of it settled")
    if not settled:
        check(False, f"never settled: nobody may come or go for more than {settle_s:.0f} s")
    else:
        sep = min(settled, key=lambda r: r[3])
        check(sep[3] >= SEPARATION_M / 2, f"closest two drones: {sep[3]:.1f} m, at {(sep[0] - t0) / 1000:.0f} s "
                                          f"(limit {SEPARATION_M / 2:.0f}); median {statistics.median(r[3] for r in settled):.1f} m")
        for f in sorted({f for r in settled for f in r[2]}):
            d = sorted(r[2][f] for r in settled if f in r[2])
            p95 = d[int(0.95 * (len(d) - 1))]
            check(p95 <= NEAR_M, f"{f} to its leader: median {statistics.median(d):.1f} m, p95 {p95:.1f} (limit {NEAR_M:.0f}), max {d[-1]:.1f}")

    for i, (t, came, went) in enumerate(changes):
        until = changes[i + 1][0] if i + 1 < len(changes) else rows[-1][0] + 1
        part = [r for r in rows if t <= r[0] < min(until, t + 1000 * settle_s)]
        what = ", ".join([f"{w} on" for w in came] + [f"{w} off" for w in went])
        if not part:
            print(f"  info  {(t - t0) / 1000:6.0f} s  {what}")
            continue
        far = [r[0] for r in part if max(r[2].values()) > NEAR_M]
        together = "together all the time" if not far else \
            f"together after {(far[-1] - t) / 1000:.0f} s" if far[-1] < part[-1][0] else "not yet together at the next change"
        print(f"  info  {(t - t0) / 1000:6.0f} s  {what}: {together}; closest {min(r[3] for r in part):.1f} m")


def report_board(name, runs, rows):
    """What this node asked for, and how good its picture of the swarm was"""
    print(f"\n{name}")
    sums = [(l, r) for r in runs for l in r if l.tag == "SUM" and l.kv.get("task") == "swarm"]
    if not sums:
        check(False, "no SUM task=swarm lines: older or other firmware?")
        return
    if any("sim_nodes" in l.kv for r in runs for l in r if l.tag == "BOOT"):
        print("  info  this board had SIMULATED neighbours: not evidence of a real swarm")
    worst = max(int(l.kv["acc_max"]) for l, _ in sums)
    changes = sum(l.tag == "LEADER" and l.kv["old"] != "none" for r in runs for l in r)
    check(worst <= MAX_ACCEL, f"commands asked for at most {worst / 1000:.2f} m/s^2 (limit {MAX_ACCEL / 1000:.0f}), over {changes} leader changes")
    for task in ("ctrl", "physics"):
        last = [[l.kv for l in r if l.tag == "SUM" and l.kv.get("task") == task][-1:] for r in runs]
        miss = sum(int(kv[0]["tot_miss"]) for kv in last if kv)
        late = max((int(kv[0]["tot_late_max_us"]) for kv in last if kv), default=0)
        run_us = max((int(kv[0]["tot_exec_max_us"]) for kv in last if kv), default=0)
        check(miss == 0, f"{task}: {miss} missed deadlines, max lateness {late} us, longest run {run_us} us")

    truth, wrong = {r[0]: r for r in rows}, []
    start = rows[0][0] if rows else 0
    for l, r in sums:
        me = next((b.kv["node_id"] for b in r if b.tag == "BOOT" and "node_id" in b.kv), None)
        row = truth.get(start + round((l.t_ms - start) / STEP_MS) * STEP_MS)
        if row and l.kv["lead"] == "0" and l.kv["leader"] == row[1] and me in row[2]:
            wrong.append(abs(int(l.kv["dist_mm"]) / 1000 - row[2][me]))
    if wrong:
        wrong.sort()
        print(f"  info  its prediction of the leader's distance is out by: median {statistics.median(wrong):.2f} m, "
              f"p95 {wrong[int(0.95 * (len(wrong) - 1))]:.2f} m")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--mqtt", metavar="FILE")
    ap.add_argument("--settle", type=float, default=60, metavar="S")
    ap.add_argument("--csv", metavar="FILE")
    args = ap.parse_args()

    points, boots, boards = {}, {}, []
    for path in args.logs:
        pos, started, runs = log_positions(path)
        if not runs:
            sys.exit(f"{path}: no node log lines found")
        boards.append((os.path.basename(path), runs))
        for who, b in started.items():
            boots.setdefault(who, []).extend(b)
        for who, p in pos.items():
            points.setdefault(who, []).extend(p)
    if args.mqtt:
        first = min((p[0][0] for p in points.values()), default=0)
        last = max((p[-1][0] for p in points.values()), default=10 ** 15)
        for who, p in mqtt_positions(args.mqtt).items():
            p = [q for q in p if first <= q[0] <= last]   # the recording may cover other runs
            if who not in points and p:
                points[who] = p
                print(f"{who}: positions from {args.mqtt}")
    rows = []
    if len(points) < 2:
        check(False, "need the positions of two drones: more logs, or --mqtt")
    else:
        rows, changes = fly({who: Track(p, boots.get(who, [])) for who, p in points.items()})
        if rows:
            report_flight(rows, changes, args.settle)
        else:
            check(False, "no two drones were ever in the air at the same time")
    for name, runs in boards:
        report_board(name, runs, rows)

    if args.csv and rows:
        who = sorted({f for r in rows for f in r[2]})
        with open(args.csv, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["unix_ms", "t_s", "leader", "separation_m", "since_change_s"] + [f"{x}_to_leader_m" for x in who])
            for t, leader, dist, sep, since in rows:
                w.writerow([t, (t - rows[0][0]) / 1000, leader, f"{sep:.3f}", f"{since:.1f}"] +
                           [f"{dist[x]:.3f}" if x in dist else "" for x in who])
        print(f"\nwrote {args.csv}")
    print("\nFAILED" if check_link.failed else "\nAll checks passed")
    sys.exit(check_link.failed)


if __name__ == "__main__":
    main()
