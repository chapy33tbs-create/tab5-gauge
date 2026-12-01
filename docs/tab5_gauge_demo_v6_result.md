# Tab5 gauge demo v6 — chronometric stepped needle drive

Date: 2026-11-30 · Host: strata · Workdir: `~/tab5_dev`
Sketch: `~/tab5_dev/tab5_gauge_demo_v6/` (`tab5_gauge_demo_v6.ino`, `plate_img_tab5.h`,
`wifi_secrets.h` — the last two byte-identical to v5)
Device: `/dev/ttyACM1` (captures), IP **192.168.10.45** (flash path)

**Base used: v5** (`tab5_gauge_demo_v5/` + `tab5_gauge_demo_v5_result.md` existed, so the
v4 fallback was not needed). Copied with `cp -a`, only the `.ino` edited.

FQBN (unchanged since v1):
`m5stack:esp32:m5stack_tab5:FlashSize=16M,PSRAM=enabled,CPUFreq=360,PartitionScheme=app3M_fat9M_16MB`

---

## 1. What changed — the motion only, and the sweep is gone

The v5 loop recomputed the needle every loop pass from one long
idle → 3.5 s sweep → hold → 2 s fall cycle. **That sweep pattern is gone**: `motionRpm()`
and its `T_IDLE/T_SWEEP/T_HOLD/T_FALL/T_TOTAL` schedule are deleted from the source
(a grep for `motionRpm`, `T_SWEEP`, `T_TOTAL` in the v6 sketch returns nothing), and the
per-second `rpm=` samples never reach 12,000 any more (max seen 10,696; the old schedule
sat at exactly 12,000 for 0.8 s every 8.3 s). The two motion functions are replaced by

- `engineRpm(now)` — the virtual engine, a throttle-blip state machine (`EP_IDLE`,
  `EP_RISE`, `EP_HOLD`, `EP_FALL`) whose phase edges are all derived from `millis()`;
- the 50 ms governor tick in `loop()` — the stepped needle drive.

Diff scope v5 → v6: **12 hunks, +193 / −50 lines**, all of them (a) the header comment,
(b) the two v5/v6 banner strings (`boot demo v6`, `gauge v6`), (c) the motion constants,
(d) `engineRpm()`, (e) the tick block + `drawNeedleFrame()` (v4's dirty-rect body, moved
out of `loop()` verbatim), (f) the setup init and the serial report. Rendering, colours,
lap canvases, lap text, 10 s hold, Wi-Fi, ArduinoOTA and the HTTP OTA endpoint are
untouched; `plate_img_tab5.h` and `wifi_secrets.h` compare identical.

## 2. Parameters as implemented

Virtual engine (`engineRpm()`), all times from `millis()`:

| item | value |
|---|---|
| idle | 1.5–3.0 s at 900 rpm, hunting ±40 rpm (two detuned sines, 0.62/0.38 weights) |
| short blip | rise 300 ms to `rnd(4500, 9500)`, hold `rnd(100, 400)` ms, fall `rnd(600, 900)` ms |
| long pull (1 event in 4) | rise 500 ms to `rnd(10500, 11800)`, hold 1000 ms, fall 1000 ms |
| double blip | after a short blip, 1 in 5 chance of only `rnd(150, 250)` ms at idle, then straight back up |
| rise/fall shape | `smoothstep` between the phase endpoints (engine speed; the staircase comes from the tick, not from here) |
| randomness | `esp_random()` at each phase edge |

Stepped needle drive:

| item | value |
|---|---|
| tick | **50 ms** (`TICK_MS`), 20 ticks/s, `tick_last += TICK_MS` with the usual no-catch-up guard |
| step | `disp_rpm += clamp(target − disp_rpm, −400, +400)` (`STEP_RPM = 400`) — nothing else, no synthetic overshoot or bounce |
| repaint | only when `|disp_rpm − drawn_rpm| >= DRAW_EPS` (15 rpm ≈ 0.34° of needle travel, ≈ 1.5 px tip movement) — see the note in §6 |
| lap panel | unchanged 10 Hz `lapTick()` in the same loop, independent of the tick |
| loop tail | `delay(1)` so the CPU is released between ticks; the OTA servicers stay on the net task (core 0) |
| serial | `[tab5] fps=<n> rpm=<rpm>` once per second, `rpm` = **displayed (stepped)** rpm, `fps` = measured ticks/s |

## 3. Compile

`arduino-cli compile -b "<FQBN>" --output-dir build_tab5_demo_v6 tab5_gauge_demo_v6`
→ success, exit 0. Sketch **1,464,092 B (46 %)** of the 3,145,728 B app slot; globals
**47,128 B (14 %)**; `.ino.bin` **1,464,336 B**, sha256
`7937823647ac79aef4be1a7f30d3696b50f2a5f9e6c801c866e8625847ebfbb4`.

## 4. Flash path — OTA (the path v5 proved), not USB

v5's result says the HTTP endpoint is the live OTA route, so v6 went out that way:

```
curl -sS -m 180 -H "Origin: http://192.168.10.45" \
     -F update=@build_tab5_demo_v6/tab5_gauge_demo_v6.ino.bin \
     http://192.168.10.45/update
```

- 18:24:34 → 18:24:59, `curl: (56) Recv failure: Connection reset by peer` — v5 documented
  this as the reboot, not a failure (the firmware answers and restarts 300 ms later).
- Device came back on Wi-Fi and served `[tab5] gauge v6 ip=192.168.10.45`
  (`GET /`), i.e. the running image is v6.
- Re-flashed the **same** `.ino.bin` at 18:34:05 (to try to recover the serial console);
  this time the server answered `OK rebooting` before the reset, and `GET /` again
  returned `[tab5] gauge v6 ip=192.168.10.45`. The image on the device is byte-identical
  to the one that produced the captures below (same file, same sha256).

## 5. Captured serial — the staircase

Timed raw-termios captures (16 s and 30 s, `timeout`-bounded, no monitor left running):
`serial_v6_run1.log`, `serial_v6_run2.log`. Verbatim, run2, around one full blip — rise,
hold, fall, then the chase:

```
[tab5] fps=20 rpm=9884
[tab5] tick=50ms tick_hz=20 redraws/s=20 moved=20 max_step=400 | steps: +400 +400 +400 +400 +400 +400 +400 +400 +400 +400 +400 +400 +400 +400 +400 +400 +400 +400 +400 +400
[tab5] cost us/frame rect=1616 draw=505 push=4630  rect px avg=53170 max=71010  kbytes/s=2076  lapdraws=528 lastdraws=3
[tab5] fps=20 rpm=6525
[tab5] tick=50ms tick_hz=20 redraws/s=16 moved=16 max_step=400 | steps: +400 +400 +383 +0 +0 +0 +0 -48 -185 -310 -400 -400 -400 -400 -400 -400 -400 -400 -400 -400
[tab5] cost us/frame rect=1399 draw=477 push=3859  rect px avg=46350 max=70308  kbytes/s=1448  lapdraws=538 lastdraws=3
[tab5] fps=20 rpm=935
[tab5] tick=50ms tick_hz=20 redraws/s=14 moved=19 max_step=400 | steps: -400 -400 -400 -400 -400 -400 -400 -400 -400 -400 -400 -400 -396 +2 +1 +1 +1 +1 +0
[tab5] cost us/frame rect=1664 draw=558 push=4752  rect px avg=55038 max=70400  kbytes/s=1504  lapdraws=548 lastdraws=3
[tab5] fps=20 rpm=891
[tab5] tick=50ms tick_hz=20 redraws/s=2 moved=18 max_step=3 | steps: +0 +0 -1 -1 -1 -1 -2 -2 -2 -2 -3 -3 -3 -3 -3 -3 -3 -3 -3 -3
```

Read it as: 20 consecutive `+400` ticks up the dial, the target holding, then the fall —
and because the engine falls faster than 400 rpm/tick the needle is still climbing down
at `-400` for ~13 ticks after the target is already at idle (the chase), ending in `-396`
then the idle wiggle. The `steps:` field is the last 20 governor ticks, oldest first, in
rpm per tick; `tick_hz` is the measured tick rate; `max_step` is the largest movement in
that window.

Measured over both captures (46 s, 980 ticks):

| check | measured |
|---|---|
| tick rate | 20 ticks per reported 1 s window (`tick_hz=20`), 640 ticks / 32 windows in run2 |
| largest single step | **400 rpm** — 0 of 980 steps exceeded 400; 400 exactly on every moving tick during rise/fall |
| staircase | 397 steps of exactly ±400, 71 partial steps (<400, e.g. `+383`, `-396`, `-48`), 438 steps of 1–15 rpm, 74 steps of 0 (total 980) |
| long rise | runs of up to 24 consecutive `+400` ticks in the concatenated 20-tick traces ⇒ ~27 ticks (1.35 s) for a 10.5–11.8 k long pull |
| rpm samples | 867 … 10,696 (run1: max 10,696; run2: max 10,630) — never 12,000, no sweep |
| fps | 20 while ticking; `redraws/s` 1–4 at idle (still needle), 14–20 during blips |
| idle | 867–942 rpm, steps of 0–3 rpm, 1–4 redraws/s: the needle is still, not hunting visibly |
| lap timer | still intact, same capture: `[tab5] lap 2 done 29980 ms -> CURRENT holds 30.0s, LAST updated` / `[tab5] hold end (10 s) -> CURRENT resumes at 11.9s of lap 3` |

Cost per pushed frame: rect ≈ 1.4–2.0 ms, draw ≈ 0.5 ms, push ≈ 4–5 ms — the same code
path as v4/v5, now executed at most 20×/s instead of ~180×/s; panel traffic dropped from
v5's ~16,200 kB/s to 235–2,176 kB/s, as expected with a still needle most of the time.

## 6. Two things to know

**(a) `DRAW_EPS = 15 rpm`.** The ±400 clamp alone would repaint on every tick at idle,
because the ±40 rpm hunting moves the displayed value ~2 rpm per tick; that is a
sub-pixel (~0.1 px at the tip) repaint 20×/s, and the brief asks for a still idle needle.
The deadband suppresses only repaints whose needle movement is below ~0.34° (1.5 px);
it does not change the displayed value, the ±400 rule or the staircase (the smallest
blip step that is not idle noise is orders of magnitude larger). The serial `rpm=` value
is still the exact displayed value, hunting included (867–942 at idle).

**(b) The USB CDC console dropped out after the captures.** At 18:27:10 the kernel logged
`usb 1-5: USB disconnect, device number 8` and `/dev/ttyACM1` has not come back — not even
after the OTA reboot at 18:34:05. The board itself did not stop: it kept answering
(`GET /` = `gauge v6`, `tab5.local` resolves, **36/36 HTTP probes over 3 min with zero
failures**, ping 18–59 ms), so this is the USB link, not a firmware fault or a crash loop.
Most likely mechanism (inference, not proven): this firmware's `Serial.printf` output
blocks when the host tty is closed and not draining the CDC FIFO; the capture script's
close at hand-off left the loop stalled, and a long stall reset the chip through the
watchdog, after which the native-USB PHY does not re-attach without a VBUS cycle. One
window in run2 shows exactly that stall shape once (`tick_hz=0`, `moved=1`) right where
the previous capture had ended and the new one was opening; every other window is 20 Hz.
A 3-minute watcher on `/dev/ttyACM0-1` saw no CDC node re-appear after the 18:34 OTA
reboot either (`[watcher] no CDC port appeared`).
**A physical USB re-plug restores `/dev/ttyACM1`; until then, OTA over Wi-Fi is the
working update route and the demo keeps running on the panel.**

## 7. Not claimed

- The on-panel look of the staircase (how "clockwork" it feels at 20 steps/s) is the
  user's visual check. Everything above is firmware-side / captured-serial evidence.
- The boot banner lines of v6 were not captured verbatim: both captures start after boot
  (the console was opened mid-stream), and the console died before the 18:34 reflash.
  The running image is identified instead by `GET /` → `gauge v6` plus the identical
  `.ino.bin` sha256.
- 1 Hz `rpm=` sampling cannot show every peak; the long-pull peaks (10,500–11,800) are
  guaranteed by the generator and appear as the longest `+400` runs in the trace, not as
  1 Hz samples.

## Files

- Sketch: `~/tab5_dev/tab5_gauge_demo_v6/` (`tab5_gauge_demo_v6.ino`)
- Build: `~/tab5_dev/build_tab5_demo_v6/`
- Diff v5→v6: `~/tab5_dev/v6.diff`
- Captures: `serial_v6_run1.log` (16 s), `serial_v6_run2.log` (30 s)
- OTA logs: `ota_v6.log`, `ota_v6_reflash.log`
