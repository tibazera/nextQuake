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
| 2026-12-07 | perf/render-scale | Vulkan honours `vid_framebuffer_scale` (3D at 1/scale, HUD/menu at full res) - scale 1 | 314.5 | | regression check, same as baseline within noise |
| 2026-12-07 | perf/render-scale | same, `vid_framebuffer_scale 2` (3D at 960x432) | 330.5 | 327.1 | about +5% for 1/4 of the pixels |
| 2026-12-07 | perf/render-scale | clear stale per-image fences when the frame slot fence completes (scale 1, cooled < 48 C) | 323.4 | 325.0 | vs 306.8 cooled control; std dev 1.39 -> 1.23 ms |

## Profile (vk_profile 1, profiling build), aerowalk demo

| Setting | fps | CPU | GPU | present | image wait |
|---------|-----|-----|-----|---------|------------|
| scale 1 | ~290 | 1.2-1.5 ms | ~1.9 ms | ~1.4 ms | ~0.4 ms |
| scale 2 | ~325 | 1.2-1.5 ms | ~1.7 ms | ~1.2 ms | ~0.3 ms |

Reading: on this phone the frame is limited by CPU work plus `vkQueuePresentKHR`
(about 1.4 ms on the Mali driver, swapchain minImageCount 5-6), not by pixels.
Lowering the 3D resolution barely moves GPU time. Render scale and bandwidth
work help weaker GPUs; on this device the next gains are on the CPU side.

## Experiments that did not help (2026-12-07, reverted)

| Experiment | Result |
|------------|--------|
| IMMEDIATE present mode first | not offered by this device; stays MAILBOX |
| Present on a worker thread (queue mutex) | 291 / 301 fps, same as baseline: present cost moves to the next acquire/submit |
| Android performance hint (ADPF, 1 ms target) | erratic: 288 once, ~160 in 2 of 3 runs |
| Merge adjacent world draws (static indices) | almost never merges: 339 surfaces -> 337 draws |
| Sort chains by lightmap + dynamic indices + merge | 340 -> 60 draws, but 226 / 222 fps vs 322 / 311 static: CPU index building costs more than the draws saved |
| simpleperf CPU sampling | blocked by this kernel (sampling events not available to shell) |

Benchmark hygiene: after long sessions the SoC reaches 65-90 C and throttles
(runs drop to ~160 fps). Cool below 48 C (dumpsys thermalservice, "Current
temperatures from HAL") before each run and alternate A/B.
