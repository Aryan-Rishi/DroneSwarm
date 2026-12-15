"""Reads node logs: lines of the form "<unix_ms> <TAG> key=value ..."."""
import re

ANSI = re.compile(r"\x1b\[[0-9;]*m")
LINE = re.compile(r"^(\d+) ([A-Z]+) (.*)$")


class Line:
    def __init__(self, t_ms, tag, text):
        self.t_ms = t_ms
        self.tag = tag
        self.kv = dict(w.split("=", 1) for w in text.split() if "=" in w)


def read(path):
    """Return the log as a list of runs, each a list of Lines.

    A new run starts at each "BOOT reason=..." line, or when the clock goes
    backwards by more than 1 s (a reset before NTP whose BOOT line was lost).
    Small steps back are normal: a line carries the time of its event, not the
    time it was printed.
    Other output, such as ESP-IDF's own messages, is ignored.
    """
    runs, newest = [], None
    with open(path, errors="replace") as f:
        for raw in f:
            m = LINE.match(ANSI.sub("", raw).strip())
            if not m:
                continue
            line = Line(int(m.group(1)), m.group(2), m.group(3))
            booted = line.tag == "BOOT" and "reason" in line.kv
            if newest is None or booted or line.t_ms < newest - 1000:
                runs.append([])
                newest = line.t_ms
            newest = max(newest, line.t_ms)
            runs[-1].append(line)
    return runs


def span_s(run):
    return (max(l.t_ms for l in run) - min(l.t_ms for l in run)) / 1000
