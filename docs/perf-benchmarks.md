# Vulkan performance benchmarks (Android)

Same test every time so the numbers can be compared:

- Device: Xiaomi 2407FPN8EG (rothko, Mali GPU), plugged in, same brightness.
- Render surface: 1920x864 (Android cap).
- Demo: `qw/demos/bench.mvd` (miro vs pietro, aerowalk, 1.2 MB MVD).
- Command: `timedemo bench` (demo at `qw/bench.mvd`), run twice, from a fresh app start.
  Automated over adb: append `timedemo bench` to `qw/autoexec.cfg` (backup first, restore after) and read the
  `nq-timedemo` logcat line.
- Config: user's normal config, unchanged between runs.

| Date | Build | Change | Run 1 fps | Run 2 fps | Notes |
|------|-------|--------|-----------|-----------|-------|
| 2026-12-07 | v0.2.0 (`8e915214`) | baseline | 286.2 | 307.6 | 18030 frames; avg 3.49 / 3.25 ms, std dev 1.37 / 1.35 ms; worst 999 ms both runs (demo load hitch) |
