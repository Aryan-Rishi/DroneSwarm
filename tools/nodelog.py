"""Reads node logs: lines of the form "<unix_ms> <TAG> key=value ..."."""
import re

ANSI = re.compile(r"\x1b\[[0-9;]*m")
LINE = re.compile(r"^(\d+) ([A-Z]+) (.*)$")
SYNCED_MS = 10 ** 12   # Unix time after 2001; a clock not yet set by NTP is near 0 (1970)


class Line:
    def __init__(self, t_ms, tag, text):
        self.t_ms = t_ms
        self.tag = tag
        self.presync = False
        self.kv = dict(w.split("=", 1) for w in text.split() if "=" in w)


def read(path):
    """Return the log as a list of runs, each a list of Lines.

    A new run starts at each "BOOT ... node_id=..." line, or when the clock goes
    backwards by more than 1 s (a reset before NTP whose BOOT line was lost).
    Small steps back are normal: a line carries the time of its event, not the
    time it was printed.
    Other output, such as ESP-IDF's own messages, is ignored.

    The clock jumps from 1970 to the real time at the first NTP sync. Lines from
    before it are moved onto the real timeline, so a run has no gap in it. They
    get presync=True.
    """
    runs, newest = [], None
    with open(path, errors="replace") as f:
        for raw in f:
            m = LINE.match(ANSI.sub("", raw).strip())
            if not m:
                continue
            line = Line(int(m.group(1)), m.group(2), m.group(3))
            booted = line.tag == "BOOT" and "node_id" in line.kv
            if newest is None or booted or line.t_ms < newest - 1000:
                runs.append([])
                newest = line.t_ms
            newest = max(newest, line.t_ms)
            runs[-1].append(line)
    for run in runs:
        join_timeline(run)
    return runs


def join_timeline(run):
    before = [l for l in run if l.t_ms < SYNCED_MS]
    after = [l for l in run if l.t_ms >= SYNCED_MS]
    if not before or not after:
        return   # never synced, or already synced when the log started
    steps = [int(l.kv["step_us"]) // 1000 for l in after if l.tag == "TIME" and "step_us" in l.kv]
    # Without a TIME line, assume that no time passed between the two parts
    step = steps[0] if steps else min(l.t_ms for l in after) - max(l.t_ms for l in before)
    for l in before:
        l.t_ms += step
        l.presync = True


def span_s(run):
    return (max(l.t_ms for l in run) - min(l.t_ms for l in run)) / 1000
