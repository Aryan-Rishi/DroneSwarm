#!/usr/bin/env python3
"""Checks sequence numbers, replay protection, the neighbour table and the leader (Phase E gate).

Usage: python3 tools/check_table.py board1.txt [board2.txt ...] [--reboots 3] [--expect REPLAY]

Every run in each log is checked, because the tests include reboots. For every board:
  - no sequence number is used twice, across all its runs, and flash is written
    about once per 64 packets;
  - no packet is accepted twice, and no correctly tagged packet is rejected;
  - every neighbour that goes does so after 3 intervals + 2 s of silence;
  - the leader is always the lowest node_id among the board and its neighbours.
With several logs, also: no board rejects another one after it reboots.

--reboots N       also require that some board was heard again after N reboots
--expect REASON   this run contains such packets on purpose (REPLAY, SKEW or SELF):
                  require at least one rejection, instead of none
"""
import argparse
import collections
import os
import sys

import check_link
import nodelog

BLOCK, MISSES, GRACE_MS = 64, 3, 2000             # seqstore.h, neighbours.h
FRESH = ("REPLAY", "SKEW", "SELF")                # NOTIME is normal in the first seconds after a boot
LATE_MS = 200                                     # the radio task looks every 50 ms
check = check_link.check


class Board:
    def __init__(self, path):
        self.name = os.path.basename(path)
        self.runs = nodelog.read(path)
        if not self.runs:
            sys.exit(f"{path}: no node log lines found")
        boots = [l.kv for r in self.runs for l in r if l.tag == "BOOT"]
        ids = {b["node_id"] for b in boots if "node_id" in b}
        if len(ids) > 1:
            sys.exit(f"{path}: the log is from more than one board: {sorted(ids)}")
        self.id = ids.pop() if ids else None
        self.forced = any("seq_forced" in b for b in boots)


def lines(run, *tags):
    return [l for l in run if l.tag in tags]


def booted(run):
    return any("node_id" in l.kv for l in lines(run, "BOOT"))


def check_seq(b):
    used, writes, limit = collections.Counter(), 0, 0
    for run in b.runs:
        sent = [int(l.kv["seq"]) for l in lines(run, "PKT")]
        used.update(sent)
        writes += sum(l.kv.get("ok") == "1" for l in lines(run, "SEQ"))
        limit += 1 + (len(sent) + BLOCK - 1) // BLOCK
    failed = sum(l.kv.get("ok") == "0" for r in b.runs for l in lines(r, "SEQ"))
    again = [s for s, n in used.items() if n > 1]
    if b.forced:
        print("  info  rollover build: numbers start from the same value at every boot")
    else:
        check(not again, f"{sum(used.values())} packets sent in {len(b.runs)} run(s): {len(again)} numbers used twice")
    check(writes <= limit and not failed,
          f"flash: {writes} writes (at most {limit} expected), {failed} failed")
    if any(s2 == 0 and s1 == 65535 for r in b.runs for s1, s2 in pairs([int(l.kv["seq"]) for l in lines(r, "PKT")])):
        print("  info  includes a rollover from 65535 to 0")


def pairs(x):
    return zip(x, x[1:])


def check_receive(b, expect):
    twice, why = 0, collections.Counter()
    for run in b.runs:
        seen = set()
        for l in lines(run, "RX", "RESTART", "REJ"):
            if l.tag == "RESTART":
                print(f"  info  {l.kv['id']} restarted its numbers at {l.kv['seq']}")
            elif l.tag == "RX":
                key = (l.kv["from"], l.kv["seq"], l.kv["ts"])
                twice += key in seen
                seen.add(key)
            elif l.kv["reason"] in FRESH + ("NOTIME",):
                why[l.kv["reason"]] += 1
    check(twice == 0, f"{twice} packets accepted twice")
    if why["NOTIME"]:
        print(f"  info  {why['NOTIME']} packets refused before NTP had set the clock")
    for reason in FRESH:
        if reason == expect:
            print(f"  info  rejected as {reason}: {why[reason]}")
        else:
            check(why[reason] == 0, f"rejected as {reason}: {why[reason]}")
    return why[expect]


def check_table(b):
    gone_bad = leader_bad = sums = gones = leaders = skipped = 0
    for n, run in enumerate(b.runs, 1):
        if not booted(run):
            skipped += 1
            continue
        t0, active = run[0].t_ms, set()
        # All these lines come from one task, so their order in the log is the real one
        for l in lines(run, "NEW", "GONE", "LEADER", "SUM"):
            kv, at = l.kv, f"run {n} {(l.t_ms - t0) / 1000:7.1f} s"
            if l.tag == "NEW":
                active.add(kv["id"])
                print(f"  {at}  NEW     {kv['id']}" + (" (back)" if kv["back"] == "1" else ""))
            elif l.tag == "GONE":
                gones += 1
                active.discard(kv["id"])
                silent, limit, interval = int(kv["silent_ms"]), int(kv["limit_ms"]), int(kv["interval_ms"])
                gone_bad += limit != MISSES * interval + GRACE_MS or not limit <= silent <= limit + LATE_MS
                print(f"  {at}  GONE    {kv['id']} after {silent / 1000:.1f} s (interval {interval / 1000:.1f} s)")
            elif l.tag == "LEADER":
                leaders += 1
                leader_bad += kv["new"] != min(active | {b.id})
                print(f"  {at}  LEADER  {kv['old']} -> {kv['new']}" + (" (itself)" if kv["self"] == "1" else ""))
            elif kv.get("task") == "nbr":
                sums += 1
                leader_bad += kv["leader"] != min(active | {b.id}) or int(kv["active"]) != len(active)
    if skipped:
        print(f"  info  table not checked in {skipped} run(s) without a BOOT line")
    check(gone_bad == 0, f"{gones} neighbours went, {gone_bad} of them at the wrong time")
    check(sums > 0 and leader_bad == 0,
          f"leader is the lowest node_id: {leaders} choices and {sums} SUM lines, {leader_bad} wrong")


def check_reboots(rx, tx):
    """What rx made of tx around each reboot of tx. Returns the reboots after which it was heard."""
    heard = 0
    starts = [r[0].t_ms for r in tx.runs if booted(r)]
    for run in rx.runs:
        got = [l.t_ms for l in lines(run, "RX") if l.kv["from"] == tx.id]
        for i, t in enumerate(starts):
            end = starts[i + 1] if i + 1 < len(starts) else float("inf")
            heard += any(g < t for g in got) and any(t < g < end for g in got)
    bad = collections.Counter(l.kv["reason"] for r in rx.runs for l in lines(r, "REJ")
                              if l.kv.get("claims") == tx.id and l.kv["reason"] not in ("CRC", "NOCRC", "RADIO", "NOTIME"))
    check(not bad, f"{rx.name} heard {tx.name} again after {heard} reboot(s), and rejected {dict(bad) or 'nothing'}")
    return heard


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--reboots", type=int, default=0, metavar="N")
    ap.add_argument("--expect", choices=FRESH, metavar="REASON")
    args = ap.parse_args()

    boards, expected = [Board(p) for p in args.logs], 0
    for b in boards:
        print(f"\n{b.name}: node_id {b.id or 'unknown'}, {len(b.runs)} run(s)")
        if not b.id:
            check(False, "no BOOT line: start logging before resetting the board")
            continue
        tests = [l.kv for r in b.runs for l in lines(r, "TEST") if l.kv.get("part") == "fresh"]
        check(bool(tests) and all(t["ok"] == "1" for t in tests), f"freshness self-test passed at {len(tests)} boot(s)")
        check_seq(b)
        expected += check_receive(b, args.expect)
        check_table(b)
        phys = [p for p in map(check_link.physics, b.runs) if p]
        check(bool(phys) and not any(p["miss"] for p in phys),
              f"physics: {sum(p['miss'] for p in phys)} missed deadlines, max lateness {max((p['max'] for p in phys), default=0)} us")
        drops = max((int(l.kv["log_drops"]) for r in b.runs for l in lines(r, "SYS")), default=0)
        if drops:
            print(f"  info  {drops} log lines dropped: an event may be missing above")

    if args.expect:
        check(expected > 0, f"{expected} packets rejected as {args.expect} (this test needs at least one)")
    most = 0
    if len(boards) > 1 and not args.expect:
        print("\nReboots")
        most = max(check_reboots(rx, tx) for rx in boards for tx in boards if rx is not tx and tx.id)
    if args.reboots:
        check(most >= args.reboots, f"a board was heard again after {most} reboots (need {args.reboots})")

    print("\nFAILED" if check_link.failed else "\nAll checks passed")
    sys.exit(check_link.failed)


if __name__ == "__main__":
    main()
