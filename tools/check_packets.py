#!/usr/bin/env python3
"""Checks the packets in a two-board (or larger) run against the Phase C gate.

Usage: python3 tools/check_packets.py board1.txt board2.txt [...]
       python3 tools/check_packets.py board1.txt board2.txt --expect-reject TAG

Normal run: every packet sent (PKT lines) has a correct tag, and every packet
received (RX lines) was decoded to exactly the values in the bytes the other
board sent. The decoding here is tools/packet.py, not the firmware's.

With --expect-reject, the boards are meant to disagree (a different key, team_id
or version): every packet from the other board must be rejected for that reason.

The team key is read from main/secrets.h and never printed. A board whose BOOT
line says demo_key=1 is checked with the demo key. Only the last run in each log
is checked, as in check_link.py.
"""
import argparse
import collections
import os
import re
import sys

import nodelog
import packet

SECRETS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "main", "secrets.h")
# Damaged on the way, so the contents prove nothing; or refused because the
# receiver had only just booted and had no time from NTP yet
NOISE = ("CRC", "NOCRC", "RADIO", "NOTIME")
failed = False


def check(ok, text):
    global failed
    failed |= not ok
    print(f"  {'PASS' if ok else 'FAIL'}  {text}")


def team_key():
    try:
        with open(SECRETS) as f:
            text = re.sub(r"//.*", "", f.read())
    except FileNotFoundError:
        return None
    m = re.search(r"TEAM_KEY\s*\[\s*16\s*\]\s*=\s*\{([^}]*)\}", text)
    key = bytes(int(b, 16) for b in re.findall(r"0x[0-9a-fA-F]{1,2}\b", m.group(1))) if m else b""
    return key if len(key) == 16 and any(key) else None


class Board:
    def __init__(self, path):
        runs = nodelog.read(path)
        if not runs:
            sys.exit(f"{path}: no node log lines found")
        self.name, self.run = os.path.basename(path), runs[-1]
        self.boot = {k: v for l in self.run if l.tag == "BOOT" for k, v in l.kv.items()}
        self.sent = [bytes.fromhex(l.kv["hex"]) for l in self.run if l.tag == "PKT"]
        self.id = self.boot.get("node_id") or (packet.decode(self.sent[0])["node_id"] if self.sent else None)
        self.rx = [l.kv for l in self.run if l.tag == "RX"]
        self.rej = [l.kv for l in self.run if l.tag == "REJ"]


def rx_values(kv):
    """An RX line in the form packet.decode() gives"""
    ts_s, ts_ms = kv["ts"].split(".")
    x, y, z = map(int, kv["pos"].split(","))
    vx, vy, vz = map(int, kv["vel"].split(","))
    return dict(flags=int(kv["flags"]), node_id=kv["from"], seq=int(kv["seq"]), ts_s=int(ts_s), ts_ms=int(ts_ms),
                x_mm=x, y_mm=y, z_mm=z, vx_mms=vx, vy_mms=vy, vz_mms=vz, heading_cd=int(kv["hdg"]))


def check_board(b, key):
    print(f"\n{b.name}: node_id {b.id or 'unknown'}")
    if not b.id:
        check(False, "cannot tell which board this is: start logging before resetting the board")
    tests = [l.kv for l in b.run if l.tag == "TEST" and "vectors" in l.kv]
    if tests:
        check(tests[-1]["ok"] == "1", f"self-test at boot: {tests[-1].get('bit_flips')} bit flips rejected, "
                                      f"{tests[-1].get('check_us')} us to check a packet")
    else:
        print("  info  no TEST line (the log starts after boot, or older firmware)")
    if b.sent:
        demo = b.boot.get("demo_key") == "1"
        if demo or key:
            good = sum(packet.tag_ok(p, packet.DEMO_KEY if demo else key) for p in b.sent)
            check(good == len(b.sent), f"{good} of {len(b.sent)} packets sent have the correct tag "
                                       f"({'demo' if demo else 'team'} key)")
        else:
            print("  info  tags not checked: no team key in main/secrets.h")
    # Damaged packets identify no one, even if an older log shows what they claim
    why = collections.Counter((r["reason"], None if r["reason"] in NOISE else r.get("claims")) for r in b.rej)
    for (reason, claims), n in why.most_common():
        print(f"  info  rejected {n} x {reason}" + (f", claiming to be from {claims}" if claims else ""))


def check_decoding(rx, tx):
    sent = {(f["seq"], f["ts_s"], f["ts_ms"]): f for f in map(packet.decode, tx.sent)}
    got = [rx_values(kv) for kv in rx.rx if kv["from"] == tx.id]
    same = differ = unknown = 0
    for g in got:
        f = sent.get((g["seq"], g["ts_s"], g["ts_ms"]))
        if f is None:
            unknown += 1   # sent before the other log started, or decoded wrongly
        elif all(f[k] == v for k, v in g.items()):
            same += 1
        else:
            differ += 1
            print(f"  info  seq {g['seq']}: sent {f}, received {g}")
    late = f", {unknown} not in the sender's log" if unknown else ""
    # One or two can be missing at the ends of the sender's log, but not more
    check(same > 0 and differ == 0 and unknown <= 2,
          f"{rx.name} hears {tx.name}: {same} of {len(got)} decoded to exactly what was sent{late}")
    bad = [r["reason"] for r in rx.rej if r.get("claims") == tx.id and r["reason"] not in NOISE]
    check(not bad, f"{rx.name} rejects none of them" if not bad else f"{rx.name} rejected {len(bad)}: {set(bad)}")


def check_rejected(rx, tx, reason):
    why = collections.Counter(r["reason"] for r in rx.rej
                              if r.get("claims") == tx.id and r["reason"] not in NOISE)
    accepted = sum(kv["from"] == tx.id for kv in rx.rx)
    check(accepted == 0 and set(why) == {reason},
          f"{rx.name} on packets from {tx.name}: accepted {accepted}, rejected {dict(why) or 0} (want only {reason})")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--expect-reject", metavar="REASON", choices=("LEN", "VER", "TAG", "RANGE", "TEAM"))
    args = ap.parse_args()

    boards, key = [Board(p) for p in args.logs], team_key()
    for b in boards:
        check_board(b, key)
    print("\nOn air")
    if len(boards) < 2:
        check(False, "need a log from each of two boards")
    for rx in boards:
        for tx in boards:
            if rx is tx or not tx.id:
                continue
            if args.expect_reject:
                check_rejected(rx, tx, args.expect_reject)
            else:
                check_decoding(rx, tx)
    print("\nFAILED" if failed else "\nAll checks passed")
    sys.exit(failed)


if __name__ == "__main__":
    main()
