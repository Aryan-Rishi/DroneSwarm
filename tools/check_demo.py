#!/usr/bin/env python3
"""Checks a run of the demonstration sequence (Phase G gate; Lab10 Steps 2 and 3).

Usage: python3 tools/check_demo.py board1.txt board2.txt [...] --nodes 4 [--mqtt messages.txt]

--nodes is the number of nodes in the swarm, also those without a log here (default:
the number of logs, plus any simulated neighbours). The sequence is found in the logs:
  1. every table fills, and all agree that the lowest node_id leads;
  2. the leader is switched off: a new leader on every other board;
  3. the old leader comes back while a follower reboots: both rejoin, and the old
     leader takes over again.
Also: every board sends with increasing numbers and accepts packets from every other
node, and it lists what was rejected and why.

--mqtt checks that every node was in the visualiser's topic at 2 to 5 Hz. Record it
with:  mosquitto_sub -h BROKER -t TOPIC -F '%U %t %p' > messages.txt
"""
import argparse
import collections
import json
import os
import statistics
import sys

import check_link
import check_net
import nodelog

HOLD_S = 10          # a table must stay full this long to count
TOGETHER_S = 60      # the old leader's return and the follower's reboot are one step
NOISE = ("CRC", "NOCRC", "RADIO", "NOTIME")
check = check_link.check


class Board:
    def __init__(self, path):
        self.name = os.path.basename(path)
        self.runs = [r for r in nodelog.read(path) if any(l.tag == "BOOT" and "node_id" in l.kv for l in r)]
        ids = {l.kv["node_id"] for r in self.runs for l in r if l.tag == "BOOT" and "node_id" in l.kv}
        if len(ids) != 1:
            sys.exit(f"{path}: expected the log of one board with its BOOT line, found {sorted(ids) or 'none'}")
        self.id = ids.pop()
        self.boots = [r[0].t_ms for r in self.runs]
        self.sims = max((int(l.kv["sim_nodes"]) for r in self.runs for l in r if l.tag == "BOOT" and "sim_nodes" in l.kv), default=0)
        # (time, active neighbours, leader), once a second
        self.table = [(l.t_ms, int(l.kv["active"]), l.kv["leader"]) for r in self.runs for l in r
                      if l.tag == "SUM" and l.kv.get("task") == "nbr"]

    def lines(self, *tags):
        return [l for r in self.runs for l in r if l.tag in tags]

    def settled(self, active, leader, after, before=float("inf")):
        """When the table became (active, leader) and stayed so for HOLD_S, or None"""
        since = None
        for t, a, l in self.table:
            if not after <= t < before:
                continue
            if (a, l) != (active, leader):
                since = None
            elif since is None:
                since = t
            if since is not None and t - since >= 1000 * HOLD_S:
                return since
        return None


def check_exchange(boards, known):
    for b in boards:
        print(f"\n{b.name}: node_id {b.id}, {len(b.runs)} run(s)")
        seqs = [int(l.kv["seq"]) for l in b.lines("PKT")]
        steps = [(y - x) % 65536 for x, y in zip(seqs, seqs[1:])]
        check(bool(seqs) and all(0 < s < 32768 for s in steps), f"sent {len(seqs)} packets, numbers always increasing")
        heard = collections.Counter(l.kv["from"] for l in b.lines("RX"))
        missing = sorted(known - {b.id} - set(heard))
        check(not missing, f"accepted packets from {dict(heard)}" + (f", but none from {missing}" if missing else ""))
        why = collections.Counter((l.kv["reason"], "" if l.kv["reason"] in NOISE else l.kv.get("claims", ""))
                                  for l in b.lines("REJ"))
        for (reason, who), n in why.most_common():
            print(f"  info  rejected {n} x {reason}" + (f" claiming to be {who}" if who else ""))
        ours = [w for (r, w) in why if w in known and w != b.id]
        check(not ours, "rejected nothing from the swarm" if not ours else f"rejected packets from {sorted(set(ours))}")


def check_sequence(boards, n, known):
    """Returns (first full, last full) times, or None"""
    first = min(known)
    t0 = max(b.boots[0] for b in boards)
    print(f"\nStep 1: tables fill ({n} nodes, leader {first})")
    full = {b: b.settled(n - 1, first, b.boots[0]) for b in boards}
    for b, t in full.items():
        check(t is not None, f"{b.name}: " + (f"full {(t - b.boots[0]) / 1000:.0f} s after its boot" if t else
                                             f"never held {n - 1} neighbours with leader {first}"))
    if None in full.values():
        return
    all_full = max(full.values())

    print("\nStep 2: the leader goes off")
    others = [b for b in boards if b.id != first]
    ends = {}
    for b in others:
        ends[b] = next((l for l in b.lines("GONE") if l.kv["id"] == first and l.t_ms > all_full), None)
        check(ends[b] is not None, f"{b.name}: " + (f"lost {first}" if ends[b] else f"{first} never went"))
    if not others or None in ends.values():
        return
    second = min(known - {first})
    # Off since its last line if we have its log, else since the last packet anyone heard
    off = max(l.t_ms - int(l.kv["silent_ms"]) for l in ends.values())
    own = next((b for b in boards if b.id == first), None)
    if own:
        off = max((r[-1].t_ms for r in own.runs if r[-1].t_ms < min(l.t_ms for l in ends.values())), default=off)
    new = {b: b.settled(n - 2, second, off) for b in others}
    for b, t in new.items():
        check(t is not None, f"{b.name}: " + (f"{second} leads {(t - off) / 1000:.0f} s after the leader went off" if t else
                                             f"never held {n - 2} neighbours with leader {second}"))
    if None in new.values():
        return
    agreed = max(new.values())
    print(f"  info  one leader on every board after {(agreed - off) / 1000:.0f} s; "
          f"the first and last board differ by {(agreed - min(new.values())) / 1000:.0f} s")

    print("\nStep 3: the old leader comes back, and a follower reboots")
    back = min((l.t_ms for b in others for l in b.lines("NEW") if l.kv["id"] == first and l.t_ms > agreed), default=None)
    check(back is not None, f"{first} was heard again" if back else f"{first} never came back")
    if back is None:
        return
    on = min((t for t in own.boots if t > off), default=back) if own else back
    reboots = [(b, t) for b in others for t in b.boots if t > agreed and abs(t - on) < 1000 * TOGETHER_S]
    sim = [l for b in boards for l in b.lines("SIM") if l.kv.get("event") == "reboot" and abs(l.t_ms - on) < 1000 * TOGETHER_S]
    check(bool(reboots or sim), "a follower rebooted at that time: " +
          (", ".join([b.id for b, _ in reboots] + [l.kv["id"] for l in sim]) or
           "none found (give the log of the one that did)"))
    end = {b: b.settled(n - 1, first, on) for b in boards}
    for b, t in end.items():
        check(t is not None, f"{b.name}: " + (f"full again and following {first} {(t - on) / 1000:.0f} s later" if t else
                                             f"never again held {n - 1} neighbours with leader {first}"))

    steady = [(b, l) for b in others for l in b.lines("GONE") if full[b] < l.t_ms < off]
    print(f"\n  info  neighbours lost and found again before step 2: {len(steady)}" +
          "".join(f"\n        {b.name} at {(l.t_ms - t0) / 1000:.0f} s: {l.kv['id']}, {l.kv['missed']} missed so far" for b, l in steady))


def check_mqtt(path, boards, known):
    print(f"\n{path}")
    first, last = min(b.boots[0] for b in boards), max(b.runs[-1][-1].t_ms for b in boards)
    seen = collections.defaultdict(list)
    with open(path, errors="replace") as f:
        for raw in f:
            try:
                m = json.loads(raw[raw.index("{"):])
                t = int(m["ts_s"]) * 1000 + int(m["ts_ms"])
                if first <= t <= last:
                    seen[check_net.to_hex(m["node_id"], 6)].append((t, (m["x_mm"], m["y_mm"], m["z_mm"])))
            except (ValueError, KeyError, TypeError):
                continue
    for who in sorted(known):
        msgs = seen.pop(who, [])
        if len(msgs) < 10:
            check(False, f"{who}: {len(msgs)} messages")
            continue
        gaps = [b[0] - a[0] for a, b in zip(msgs, msgs[1:])]
        rate = 1000 / max(statistics.median(gaps), 1)
        check(1.8 <= rate <= 5.2 and len({p for _, p in msgs}) > len(msgs) / 2,
              f"{who}: {len(msgs)} messages at {rate:.1f} Hz, {len({p for _, p in msgs})} different positions, longest gap {max(gaps) / 1000:.1f} s")
    if seen:
        print(f"  info  also in the recording: {sorted(seen)}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--nodes", type=int, metavar="N")
    ap.add_argument("--mqtt", metavar="FILE")
    args = ap.parse_args()

    boards = [Board(p) for p in args.logs]
    if len({b.id for b in boards}) < len(boards):
        sys.exit("two of the logs are from the same board: put its runs in one file")
    sims = max(b.sims for b in boards)
    n = args.nodes or len(boards) + sims
    known = {b.id for b in boards} | {l.kv["from"] for b in boards for l in b.lines("RX")}
    if sims:
        print("info  this run has SIMULATED neighbours: not evidence of a real swarm")
    if len(known) != n:
        check(False, f"expected {n} nodes, but the logs show {len(known)}: {sorted(known)}")
    check_exchange(boards, known)
    if n < 3:
        check(False, "the sequence needs 3 nodes or more")
    else:
        check_sequence(boards, n, known)
    if args.mqtt:
        # Simulated neighbours are never published
        check_mqtt(args.mqtt, boards, {b.id for b in boards} if sims else known)
    print("\nFAILED" if check_link.failed else "\nAll checks passed")
    sys.exit(check_link.failed)


if __name__ == "__main__":
    main()
