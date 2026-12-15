# Analysis scripts

Python 3, no extra packages. They read saved serial logs.

| Script | Use |
|---|---|
| `duty_cycle.py LOG...` | Airtime per minute, measured against calculated, and duty cycle (RP-07). `--csv FILE` saves the table. |
| `check_link.py LOG LOG...` | Pass/fail check of a multi-board radio run: duty cycle, missed physics deadlines, lateness against the Phase A baseline, delivery in each direction. |
| `nodelog.py` | Shared log reader. |
