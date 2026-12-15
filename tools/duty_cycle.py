#!/usr/bin/env python3
"""Airtime and duty cycle from node logs (HW-08, RP-07).

Usage: python3 tools/duty_cycle.py board1.txt [board2.txt ...] [--csv out.csv]

Adapted from the Lab04 Ex3 script. For each board it compares the airtime the
node measured (start of transmission to the "packet sent" interrupt) with the
airtime calculated from the SX127x datasheet formula, per minute and overall.
"""
import argparse
import csv
import math
import sys

import nodelog

# The class-agreed settings (main/config.h)
SF = 7
BW_HZ = 250_000
CR_DENOM = 5        # 4/5
PREAMBLE = 8
LIMIT = 0.01        # 1 % of any hour (IR2030/1/16)


def time_on_air_us(payload_len):
    """LoRa time on air: explicit header, CRC on (SX127x datasheet).

    RadioLib's getTimeOnAir() gives the same value rounded UP to a whole ms.
    """
    t_sym = 2 ** SF / BW_HZ
    ldro = 1 if t_sym > 0.016 else 0
    n = math.ceil((8 * payload_len - 4 * SF + 28 + 16) / (4 * (SF - 2 * ldro)))
    n_payload = 8 + max(n * CR_DENOM, 0)
    return (PREAMBLE + 4.25 + n_payload) * t_sym * 1e6


def transmissions(run):
    """(time since the run's first line in s, measured us, calculated us) per TX line"""
    t0 = min(l.t_ms for l in run)
    return [((l.t_ms - t0) / 1000, int(l.kv["air_us"]), time_on_air_us(int(l.kv["len"])))
            for l in run if l.tag == "TX" and "air_us" in l.kv]


def worst_window_us(txs, window_s):
    """Most measured airtime in any window of this length"""
    worst = used = start = 0
    for t, air, _ in txs:
        used += air
        while txs[start][0] <= t - window_s:
            used -= txs[start][1]
            start += 1
        worst = max(worst, used)
    return worst


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--csv", help="also write the per-minute table to this file")
    args = ap.parse_args()

    rows, over = [], False
    for path in args.logs:
        for i, run in enumerate(nodelog.read(path), 1):
            span, txs = nodelog.span_s(run), transmissions(run)
            print(f"{path}, run {i}: {span:.0f} s, {len(txs)} packets")
            if not txs or span <= 0:
                continue
            measured, calc = sum(t[1] for t in txs), sum(t[2] for t in txs)
            duty = measured / 1e6 / span
            hour = worst_window_us(txs, 3600) / 1e6 / 3600
            over |= hour > LIMIT or (span >= 60 and duty > LIMIT)
            airs = [t[1] for t in txs]
            print(f"  airtime per packet : {sum(airs) / len(airs) / 1000:.2f} ms measured "
                  f"({min(airs) / 1000:.2f}..{max(airs) / 1000:.2f}), {calc / len(txs) / 1000:.2f} ms calculated")
            print(f"  total airtime      : {measured / 1e6:.3f} s measured, {calc / 1e6:.3f} s calculated")
            print(f"  duty cycle         : {100 * duty:.3f} % of the run (limit {100 * LIMIT:.0f} %)")
            if span >= 3600:
                print(f"  worst hour         : {100 * hour:.3f} %")
            print("  minute  packets  measured ms  calculated ms  duty %")
            for m in range(math.ceil(span / 60)):
                part = [t for t in txs if m * 60 <= t[0] < (m + 1) * 60]
                length = min(60, span - m * 60)   # the last minute may be short
                if length < 1:
                    continue
                ms, calc_ms = sum(t[1] for t in part) / 1000, sum(t[2] for t in part) / 1000
                pct = ms / length / 10
                note = f"   ({length:.0f} s only)" if length < 60 else ""
                print(f"  {m:6d}  {len(part):7d}  {ms:11.1f}  {calc_ms:13.1f}  {pct:6.3f}{note}")
                rows.append([path, i, m, f"{length:.1f}", len(part), f"{ms:.1f}", f"{calc_ms:.1f}", f"{pct:.3f}"])

    if args.csv:
        with open(args.csv, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["log", "run", "minute", "seconds", "packets", "measured_ms", "calculated_ms", "duty_pct"])
            w.writerows(rows)
    sys.exit(1 if over else 0)


if __name__ == "__main__":
    main()
