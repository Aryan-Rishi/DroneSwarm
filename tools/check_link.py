#!/usr/bin/env python3
"""Checks a two-board (or larger) radio run against the Phase B gate.

Usage: python3 tools/check_link.py board1.txt board2.txt [...] [--min-s 600] [--baseline LOG]

For every board: run length, resets, duty cycle, radio errors, missed physics
deadlines and lateness, and delivery from every other board. Delivery is counted
from gaps in seq between the first and last packet heard. The exit code is 0
only if every check passes.

Only the last run in each log is checked, so it is fine (and needed, to capture
the BOOT line) to reset the board just after logging starts. An unplanned reset
shows up as a run that is too short, or as a crash in the reset reason.
"""
import argparse
import glob
import os
import sys

import duty_cycle
import nodelog

CRASHES = ("PANIC", "INT_WDT", "TASK_WDT", "WDT", "BROWNOUT")
HERE = os.path.dirname(os.path.abspath(__file__))
failed = False


def check(ok, text):
    global failed
    failed |= not ok
    print(f"  {'PASS' if ok else 'FAIL'}  {text}")


def physics(run):
    """Missed deadlines and lateness figures from the last SUM and HIST lines"""
    sums = [l.kv for l in run if l.tag == "SUM" and l.kv.get("task") == "physics"]
    if not sums:
        return None
    out = {"n": int(sums[-1]["tot_n"]), "miss": int(sums[-1]["tot_miss"]),
           "max": int(sums[-1]["tot_late_max_us"]), "p99": None}
    hists = [l.kv for l in run if l.tag == "HIST" and l.kv.get("task") == "physics"]
    if hists:
        counts, seen = [int(c) for c in hists[-1]["counts"].split(",")], 0
        for b, c in enumerate(counts):
            seen += c
            if seen >= 0.99 * sum(counts):
                out["p99"] = (b + 1) * int(hists[-1]["bin_us"])
                break
    return out


def lateness(p):
    p99 = f"p99 < {p['p99']} us, " if p["p99"] else ""
    return f"{p99}max {p['max']} us, over {p['n']} releases"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--min-s", type=float, default=600, help="shortest acceptable run (default 600)")
    ap.add_argument("--baseline", help="log without radio to compare lateness with (default: the Phase A log)")
    args = ap.parse_args()

    boards = {}   # path -> (node_id, run)
    for path in args.logs:
        runs = nodelog.read(path)
        if not runs:
            sys.exit(f"{path}: no node log lines found")
        run = runs[-1]
        ids = [l.kv["node_id"] for l in run if l.tag == "BOOT" and "node_id" in l.kv]
        reasons = [l.kv["reason"] for r in runs for l in r if l.tag == "BOOT" and "reason" in l.kv and "node_id" in l.kv]
        crashed = [r for r in reasons if r in CRASHES]
        boards[path] = (ids[0] if ids else None, run)

        print(f"\n{path}: node_id {ids[0] if ids else 'unknown'}")
        check(bool(ids), "BOOT line captured" if ids else "no BOOT line: start logging before resetting the board")
        check(not crashed, f"reset reasons {reasons}")
        if len(runs) > 1:
            print(f"  info  checking the last of {len(runs)} runs in this log")
        span = nodelog.span_s(run)
        check(span >= args.min_s, f"run length {span:.0f} s (need {args.min_s:.0f})")

        txs = duty_cycle.transmissions(run)
        duty = 100 * sum(t[1] for t in txs) / 1e6 / span if span else 0
        check(bool(txs) and duty < 1, f"duty cycle {duty:.3f} % from {len(txs)} packets (limit 1 %)")

        radio = [l.kv for l in run if l.tag == "SUM" and l.kv.get("task") == "radio"]
        down = sum(l.tag == "RADIO" and l.kv.get("up") == "0" for l in run)
        errs = int(radio[-1]["tx_err"]) if radio else -1
        check(errs == 0 and down == 0, f"radio: {errs} transmit errors, down {down} times")

        phys = physics(run)
        check(phys is not None and phys["miss"] == 0,
              f"physics: {phys['miss']} missed deadlines; lateness {lateness(phys)}" if phys else "no physics SUM lines")
        rejects = {}
        for l in run:
            if l.tag == "REJ":
                rejects[l.kv.get("reason")] = rejects.get(l.kv.get("reason"), 0) + 1
        if rejects:
            print(f"  info  rejected packets logged: {rejects}")

    base = args.baseline
    if not base:
        found = glob.glob(os.path.join(HERE, "..", "logs", "*phaseA*", "*.txt"))
        base = found[0] if found else None
    if base:
        phys = physics(max(nodelog.read(base), key=nodelog.span_s))
        print(f"\nBaseline without radio: {phys['miss']} missed deadlines; lateness {lateness(phys)}")

    print("\nDelivery")
    for rx_path, (rx_id, run) in boards.items():
        for tx_path, (tx_id, _) in boards.items():
            if tx_path == rx_path or not tx_id:
                continue
            got = [l.kv for l in run if l.tag == "RX" and l.kv.get("from") == tx_id]
            label = f"{os.path.basename(rx_path)} hears {os.path.basename(tx_path)}"
            if not got:
                check(False, f"{label}: nothing received")
                continue
            seqs = [int(k["seq"]) for k in got]
            sent = (seqs[-1] - seqs[0]) % 65536 + 1
            rssi = [float(k["rssi"]) for k in got]
            snr = [float(k["snr"]) for k in got]
            check(True, f"{label}: {len(set(seqs))} of {sent} = {100 * len(set(seqs)) / sent:.1f} %, "
                        f"RSSI {min(rssi):.0f}..{max(rssi):.0f} dBm, SNR {min(snr):.1f}..{max(snr):.1f} dB")
    if len(boards) < 2:
        check(False, "need a log from each of two boards to check that they hear each other")

    print("\nFAILED" if failed else "\nAll checks passed")
    sys.exit(failed)


if __name__ == "__main__":
    main()
