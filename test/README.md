# Host-side tests

Built with gcc on the laptop. Run from the project root:

```bash
gcc -Wall -Wextra -Imain test/test_airtime.c main/airtime.c -o /tmp/test_airtime && /tmp/test_airtime
```

- `test_airtime.c`: the airtime budget keeps every one-hour window within 1 %, and never blocks the normal schedule.
- Phase C: packet codec round-trip, malformed lengths, CMAC test vectors.
