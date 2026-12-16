#!/usr/bin/env python3
"""Runs the demonstration sequence (Lab10 Steps 2 and 3) and records it.

Usage (after activating ESP-IDF, which provides pyserial):
  python tools/rehearse.py PORT [PORT ...] --nodes 4 [--mqtt BROKER --topic TOPIC]

Close every other monitor first. It saves each board's serial output to its own file,
and with --mqtt also the messages at the broker (needs mosquitto_sub). Then:
  1. resets the boards here, and waits until every table is full;
  2. lets the swarm fly for --steady seconds;
  3. switches the leader off, and waits for the new one on every board;
  4. switches it on again while a follower reboots, and waits until both are back.

A board on this laptop is switched off by holding it in reset, over USB. For a board
on another laptop, it asks you to do it. The other laptops save their own logs: start
logging in the monitor, then reset the board, before starting this.

At the end it prints the commands that check the recording.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import threading
import time

try:
    import serial
except ImportError:
    sys.exit("No pyserial. First run: source ~/.espressif/tools/activate_idf_v6.1.sh")

LINE = re.compile(r"^(\d+) ([A-Z]+) (.*)$")


class Board(threading.Thread):
    """Saves one board's output, and remembers its last table"""
    def __init__(self, port, folder):
        super().__init__(daemon=True)
        self.port, self.id, self.active, self.leader, self.on = port, None, None, None, True
        self.error = None
        self.path = os.path.join(folder, os.path.basename(port) + ".txt")
        self.ser = serial.Serial()
        self.ser.port, self.ser.baudrate, self.ser.timeout = port, 115200, 0.2
        self.ser.dtr = self.ser.rts = False   # set before opening, so that opening does not reset it
        self.ser.open()
        self.stop = False

    def run(self):
        buf = b""
        with open(self.path, "ab", buffering=0) as f:
            while not self.stop:
                try:
                    data = self.ser.read(self.ser.in_waiting or 1)
                except (serial.SerialException, OSError) as e:
                    self.error = str(e)
                    return
                f.write(data)
                *lines, buf = (buf + data).split(b"\n")
                for raw in lines:
                    self.parse(raw.decode(errors="replace").strip())

    def parse(self, text):
        m = LINE.match(text)
        if not m or not self.on:
            return
        kv = dict(w.split("=", 1) for w in m.group(3).split() if "=" in w)
        if m.group(2) == "BOOT" and "node_id" in kv:
            self.id, self.active, self.leader = kv["node_id"], None, None
        elif m.group(2) == "SUM" and kv.get("task") == "nbr" and "active" in kv and "leader" in kv:
            self.active, self.leader = int(kv["active"]), kv["leader"]

    # RTS holds the chip in reset, as idf.py monitor does for Ctrl+T Ctrl+R
    def switch_off(self):
        self.on = False
        self.active = self.leader = None
        self.ser.rts = True

    def switch_on(self):
        self.on = True
        self.ser.rts = False

    def reset(self):
        self.switch_off()
        time.sleep(0.2)
        self.switch_on()


class Rehearsal:
    def __init__(self, boards, nodes, folder):
        self.boards, self.nodes = boards, nodes
        self.events = open(os.path.join(folder, "events.txt"), "w", buffering=1)

    def event(self, text):
        print(f"\n[{time.strftime('%H:%M:%S')}] {text}")
        self.events.write(f"{int(time.time() * 1000)} STEP {text}\n")

    def status(self, note):
        table = "  ".join(f"{b.id or os.path.basename(b.port)}:" + (
            "off" if not b.on else "-" if b.active is None else f"{b.active} nbrs, leader ..{b.leader[-4:]}") for b in self.boards)
        print(f"\r\033[K  {note}  {table}", end="", flush=True)

    def healthy(self):
        for b in self.boards:
            if b.error:
                sys.exit(f"\n{b.port}: {b.error}")

    def wait(self, active, leader, limit_s):
        """Until every board here has this many neighbours and the same leader (if given, this one)"""
        t0 = time.time()
        while time.time() - t0 < limit_s:
            self.healthy()
            on = [b for b in self.boards if b.on]
            self.status(f"{time.time() - t0:4.0f} s")
            leaders = {b.leader for b in on}
            if all(b.active == active for b in on) and len(leaders) == 1 and (leader is None or leaders == {leader}):
                print()
                return leaders.pop()
            time.sleep(0.5)
        print()
        self.event(f"gave up after {limit_s:.0f} s: wanted {active} neighbours" + (f" and leader {leader}" if leader else ""))
        return None

    def fly(self, seconds):
        end = time.time() + seconds
        while time.time() < end:
            self.healthy()
            self.status(f"{end - time.time():4.0f} s left")
            time.sleep(0.5)
        print()

    def here(self, node_id):
        return next((b for b in self.boards if b.id == node_id), None)

    def run(self, steady_s, timeout_s):
        for b in self.boards:
            b.reset()
        self.event("reset the boards here; waiting for full tables")
        leader = self.wait(self.nodes - 1, None, timeout_s)
        if not leader:
            return False
        self.event(f"tables full, leader {leader}; flying for {steady_s:.0f} s")
        self.fly(steady_s)

        board = self.here(leader)
        if len(self.boards) == 1 and board:
            self.event("only the leader is on this laptop: nothing here could see it go")
            return False
        if board:
            board.switch_off()
        else:
            input(f"\n>>> Switch the leader {leader} OFF, then press Enter ")
        self.event(f"leader {leader} off")
        new = self.wait(self.nodes - 2, None, timeout_s)
        if not new:
            if board:
                board.switch_on()
            return False
        self.event(f"new leader {new}; flying for 90 s")
        self.fly(90)

        follower = next((b for b in self.boards if b.id not in (leader, new)), None)
        if not board or not follower:
            todo = ([] if board else [f"switch {leader} ON"]) + ([] if follower else ["reset one follower"])
            input(f"\n>>> Now {' and '.join(todo)}, and press Enter at the same moment ")
        if follower:
            follower.reset()
        if board:
            board.switch_on()
        self.event(f"old leader {leader} on" + (f", follower {follower.id} rebooted" if follower else ", a follower rebooted"))
        if not self.wait(self.nodes - 1, leader, timeout_s):
            return False
        self.event(f"full again, leader {leader}; flying for 90 s")
        self.fly(90)
        self.event("done")
        return True


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("ports", nargs="+", metavar="PORT")
    ap.add_argument("--nodes", type=int, metavar="N", help="nodes in the swarm, also on other laptops (default: the ports)")
    ap.add_argument("--steady", type=float, default=150, metavar="S", help="flight before the leader goes off (default 150)")
    ap.add_argument("--timeout", type=float, default=120, metavar="S", help="longest wait for each step (default 120)")
    ap.add_argument("--mqtt", metavar="BROKER", help="record the messages at this broker (host name or address)")
    ap.add_argument("--topic", default="COMP0221/test/#")
    ap.add_argument("--out", help="folder for the recording (default: logs/raw/<date>_rehearsal)")
    args = ap.parse_args()
    nodes = args.nodes or len(args.ports)
    if nodes < 3:
        sys.exit("the sequence needs 3 nodes or more: give --nodes if some are on other laptops")
    if args.mqtt and not shutil.which("mosquitto_sub"):
        sys.exit("no mosquitto_sub: sudo apt install mosquitto-clients")

    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
    folder = args.out or os.path.join(root, "logs", "raw", time.strftime("%Y-%m-%d_%H%M_rehearsal"))
    os.makedirs(folder)   # an error if it exists: never mix two recordings
    recorder = messages = None
    boards, ok = [], False
    try:
        for port in args.ports:
            boards.append(Board(port, folder))
        if args.mqtt:
            messages = open(os.path.join(folder, "messages.txt"), "wb")
            recorder = subprocess.Popen(["mosquitto_sub", "-h", args.mqtt, "-t", args.topic, "-F", "%U %t %p"], stdout=messages)
        for b in boards:
            b.start()
        ok = Rehearsal(boards, nodes, folder).run(args.steady, args.timeout)
    except KeyboardInterrupt:
        print("\nstopped")
    finally:
        for b in boards:
            if not b.on:
                b.switch_on()   # never leave a board held in reset
            b.stop = True
        for b in boards:
            if b.is_alive():
                b.join(1)
            b.ser.close()
        if recorder:
            if recorder.poll() is not None:
                print(f"\nWARNING: mosquitto_sub stopped early (code {recorder.returncode}): the messages are not complete")
            recorder.terminate()
            messages.close()

    logs = []
    for b in boards:
        if b.id:
            path = os.path.join(folder, b.id + ".txt")
            os.rename(b.path, path)
            logs.append(os.path.relpath(path))
    mqtt = f" --mqtt {os.path.relpath(os.path.join(folder, 'messages.txt'))}" if args.mqtt else ""
    print(f"\n{'The sequence is complete' if ok else 'NOT complete'}. Saved in {os.path.relpath(folder)}. "
          "Add the logs from the other laptops, then check it:")
    print(f"  python3 tools/check_demo.py {' '.join(logs)} --nodes {nodes}{mqtt}")
    print(f"  python3 tools/check_swarm.py {' '.join(logs)}{mqtt}")
    sys.exit(not ok)


if __name__ == "__main__":
    main()
