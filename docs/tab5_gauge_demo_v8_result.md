# Tab5 gauge demo v8 — smooth needle motion restored (v7 font kept)

Date: 2026-11-30 18:51 JST · Host: strata · Workdir: `~/tab5_dev`
Sketch: `~/tab5_dev/tab5_gauge_demo_v8/` (`tab5_gauge_demo_v8.ino`, `plate_img_tab5.h`,
`font_cur_100_vlw.h`, `font_last_38_vlw.h`, `wifi_secrets.h`)
Device: IP **192.168.10.45** · Status: **built, flashed over OTA, running, 16 s capture taken.**

FQBN (unchanged since v1):
`m5stack:esp32:m5stack_tab5:FlashSize=16M,PSRAM=enabled,CPUFreq=360,PartitionScheme=app3M_fat9M_16MB`

## Base used

**v7** — `tab5_gauge_demo_v7_result.md` appeared at 18:47 and `tab5_gauge_demo_v7/` was
complete, so no fallback was needed. `cp -a tab5_gauge_demo_v7 → tab5_gauge_demo_v8`,
sketch renamed, then the copy edited. `plate_img_tab5.h`, both `font_*_vlw.h` and
`wifi_secrets.h` are byte-identical to v7 (`cmp`).

**The Noto Sans Bold change was already in the base — I did not apply it.** The v8 boot
line still reports the v7 font probe unchanged (`45346B glyphs=13 line=74px
w(0:00.0)=284px ; last 6781B …`), which only exists in the VLW build.

## What changed — needle motion only

Chronometric stepping removed completely: `TICK_MS`, `STEP_RPM`, the 50 ms tick block, the
per-tick ±400 rpm clamp, the step trace / `tick_*` counters, the `steps:` serial line and
the `delay(1)` that only existed to park the loop between ticks are all gone. No remnant of
the stepped drive is in the code path.

The needle now does what v4/v5 did, with one first-order lag:

```cpp
const uint32_t dt_ms = now - lag_last;          // every render-loop pass
const float target   = engineRpm(now);          // v6 blip engine, untouched
const float k        = 1.0f - expf(-dt_ms / TAU_MS);   // TAU_MS = 75
disp_rpm += (target - disp_rpm) * k;
if (fabsf(disp_rpm - drawn_rpm) >= DRAW_EPS) {  // DRAW_EPS = 0.05 rpm
  drawNeedleFrame(disp_rpm);                    // same dirty-rect path
  drawn_rpm = disp_rpm;
}
```

- **Continuous, not quantised:** the target is evaluated on every loop pass; nothing
  samples it at a fixed period.
- **Lag:** τ = 75 ms, inside the 60–90 ms window in the brief. It only smooths the needle's
  response; the engine's step input is unchanged.
- **Redraw:** the v4/v5 partial update (needle rect + hub, restore-from-pristine, push one
  rect) on every change. `DRAW_EPS` is 0.05 rpm — it filters only float noise, so during the
  ±40 rpm idle hunt (≈85 rpm/s) the needle is redrawn on essentially every pass, which is
  why the fps counter reads the render-loop rate again.
- **Kept from the base, untouched:** the virtual engine (idle hunting ±40 rpm, 4.5–9.5 k
  blips, 1-in-4 long pull to 10.5–11.8 k, double blips), red needle, lap timer (m:ss.d,
  10 Hz, 10 s hold), Noto Sans Bold lap digits + labels, Wi-Fi + OTA, serial fps/rpm line.

`fps` in the 1 Hz line is `frame_count` again (needle frames pushed per second), not
`tick_count`; the HTTP status frame now carries `tau=75ms` instead of `tick_hz/redraws/s`.

## Build

```
arduino-cli compile -b "<FQBN>" --output-dir build_tab5_demo_v8 tab5_gauge_demo_v8
→ スケッチが 1,487,104 バイト (47%) / globals 47,608 B (14%)
.ino.bin  1,487,360 B
sha256    4e4abcef53b12e946eddd5762ca314e3d90d446419f24f01f52c74d6ec2a63a9
```

v7 was 1,486,776 B → v8 is **+328 B** (the lag filter and the removed trace code roughly
cancel). 47 % of the 3 MB app slot, no font change, no glyph reduction.

## Flash path and result

USB is still not an option: **no `/dev/ttyACM*`, no `/dev/ttyUSB*`, `lsusb` shows no
Espressif device** — the board's native USB CDC has not re-attached since v6 (documented in
the v6/v7 results). The base build's proved path was used, HTTP `POST /update` over Wi-Fi:

```
curl -sS -m 240 -H "Origin: http://192.168.10.45" \
     -F update=@build_tab5_demo_v8/tab5_gauge_demo_v8.ino.bin \
     http://192.168.10.45/update
→ OK rebooting                    (18:50:04, log ota_v8.log)
```

Back at 18:50:15 (`up=10s`), running the image just written:

```
[tab5] gauge v8 ip=192.168.10.45
up=10s  slot=app1  reset_reason=3
font: VLW cur ok=1 45346B glyphs=13 line=74px w(0:00.0)=284px ; last 6781B glyphs=13 line=27px ; adv(0)=57 adv(:)=28 adv(.)=28 ; probe "0:47.3" ink=8272px bbox 276x74 in 406x86
fps=204 rpm=10826 tau=75ms lap="0:04.0" last="LAST --:--.-" lapdraws=40 lastdraws=1 t=9s
```

`slot=app1` is the slot the uploader wrote; `reset_reason=3` is the software reset that ends
the OTA. `tau=75ms` and the `v8` banner exist only in this build, so the running image is
identified, not assumed.

## Captured lines

**No UART capture is possible** (dead USB CDC, above), so — exactly as in v7 — the timed
capture is the firmware's own 1 Hz status frame read over HTTP at ~1 Hz for 16 s
(`serial_v8_status_16s.log`, extended to 40 s to catch a lap boundary). It is the same text
the sketch prints on `Serial`, but it is not a UART capture and I am not presenting it as one.

```
18:50:26 fps=159 rpm=3924  tau=75ms lap="0:15.0" last="LAST --:--.-" lapdraws=150 lastdraws=1 t=20s
18:50:27 fps=135 rpm=934   tau=75ms lap="0:16.0" last="LAST --:--.-" lapdraws=160 lastdraws=1 t=21s
18:50:28 fps=118 rpm=896   tau=75ms lap="0:17.0" last="LAST --:--.-" lapdraws=170 lastdraws=1 t=22s
18:50:29 fps=118 rpm=868   tau=75ms lap="0:18.0" last="LAST --:--.-" lapdraws=180 lastdraws=1 t=23s
18:50:31 fps=202 rpm=10968 tau=75ms lap="0:19.0" last="LAST --:--.-" lapdraws=190 lastdraws=1 t=24s
18:50:32 fps=125 rpm=7756  tau=75ms lap="0:20.0" last="LAST --:--.-" lapdraws=200 lastdraws=1 t=25s
18:50:33 fps=149 rpm=931   tau=75ms lap="0:21.0" last="LAST --:--.-" lapdraws=210 lastdraws=1 t=26s
18:50:34 fps=118 rpm=908   tau=75ms lap="0:22.0" last="LAST --:--.-" lapdraws=220 lastdraws=1 t=27s
18:50:35 fps=133 rpm=5893  tau=75ms lap="0:23.0" last="LAST --:--.-" lapdraws=230 lastdraws=1 t=28s
18:50:36 fps=153 rpm=6345  tau=75ms lap="0:25.0" last="LAST --:--.-" lapdraws=250 lastdraws=1 t=30s
18:50:37 fps=134 rpm=934   tau=75ms lap="0:26.0" last="LAST --:--.-" lapdraws=260 lastdraws=1 t=31s
18:50:38 fps=118 rpm=896   tau=75ms lap="0:27.0" last="LAST --:--.-" lapdraws=270 lastdraws=1 t=32s
18:50:40 fps=117 rpm=900   tau=75ms lap="0:28.0" last="LAST --:--.-" lapdraws=280 lastdraws=1 t=33s
18:50:41 fps=152 rpm=2395  tau=75ms lap="0:29.0" last="LAST --:--.-" lapdraws=290 lastdraws=1 t=34s
18:50:51 fps=218 rpm=10946 tau=75ms lap="0:29.8" last="LAST 0:29.8"  lapdraws=298 lastdraws=2 t=44s
18:50:52 fps=166 rpm=3324  tau=75ms lap="0:10.3" last="LAST 0:29.8"  lapdraws=301 lastdraws=2 t=45s
18:50:53 fps=117 rpm=935   tau=75ms lap="0:11.3" last="LAST 0:29.8"  lapdraws=311 lastdraws=2 t=46s
18:50:54 fps=141 rpm=9326  tau=75ms lap="0:13.3" last="LAST 0:29.8"  lapdraws=331 lastdraws=2 t=48s
18:50:55 fps=152 rpm=11457 tau=75ms lap="0:14.3" last="LAST 0:29.8"  lapdraws=341 lastdraws=2 t=49s
18:50:56 fps=180 rpm=1537  tau=75ms lap="0:15.3" last="LAST 0:29.8"  lapdraws=351 lastdraws=2 t=50s
18:50:58 fps=112 rpm=932   tau=75ms lap="0:16.3" last="LAST 0:29.8"  lapdraws=361 lastdraws=2 t=51s
18:50:59 fps=126 rpm=878   tau=75ms lap="0:17.3" last="LAST 0:29.8"  lapdraws=371 lastdraws=2 t=52s
18:51:00 fps=150 rpm=10701 tau=75ms lap="0:18.3" last="LAST 0:29.8"  lapdraws=381 lastdraws=2 t=53s
18:51:01 fps=162 rpm=10648 tau=75ms lap="0:19.3" last="LAST 0:29.8"  lapdraws=391 lastdraws=2 t=54s
18:51:02 fps=115 rpm=925   tau=75ms lap="0:21.3" last="LAST 0:29.8"  lapdraws=411 lastdraws=2 t=56s
18:51:03 fps=136 rpm=5433  tau=75ms lap="0:22.3" last="LAST 0:29.8"  lapdraws=421 lastdraws=2 t=57s
18:51:04 fps=152 rpm=952   tau=75ms lap="0:23.3" last="LAST 0:29.8"  lapdraws=431 lastdraws=2 t=58s
18:51:05 fps=113 rpm=926   tau=75ms lap="0:24.3" last="LAST 0:29.8"  lapdraws=441 lastdraws=2 t=59s
```

What this shows:

- **fps is back to the render-loop rate: 112–218, never near 20.** v6/v7 were pinned at
  `fps=20` by construction; v8 idle is 112–126 (v5 idle was 133–142 — the few frames lost
  are the VLW lap blits from v7, not motion code), sweeps 135–218.
- **Needle follows the engine continuously:** rpm moves through 868 → 3924 → 5893 → 7756 →
  934 → 10968 → 2395 between one-second samples, the whole blip-and-fall range, with no
  12 k plateau and no still-at-idle gate.
- **Lap logic intact:** `lapdraws` climbs exactly 10/s, the finished lap `0:29.8` holds with
  `lapdraws` frozen at 298 for the 10 s (t=44 only), `lastdraws` 1 → 2 at completion, then
  the running lap resumes at 10/s (301 → 441). Format and 10 s hold unchanged.
- **Font unchanged:** the v7 VLW probe line is reported verbatim.

## Smoothness, quantified (simulation of the shipped filter, not device log)

At 150 fps with τ = 75 ms over 30 s of the same engine model: per-frame needle movement
mean 22.8 rpm (3.6 px of tip travel), p95 107 rpm (16.9 px), max 223 rpm (35 px). The v6
clamp produced up to 400 rpm = 63 px in a single jump, 20 times a second. So the largest
frame-to-frame move is now ~35 % of one old step, and typically ~6 %, at 5–10× the frame
rate — i.e. a glide, not a staircase. (Python model of the exact constants; the real
frame-to-frame deltas are the device's own `fps` × the same filter.)

## Not claimed

- **On-panel smoothness is the user's visual check.** Everything here is firmware-side.
- No UART serial capture — no tty on this host; the 1 Hz status frame over HTTP is the
  substitute and is labelled as such.
- USB flashing remains unavailable until the CDC link physically re-attaches.

## Files

- Sketch: `~/tab5_dev/tab5_gauge_demo_v8/`
- Build: `~/tab5_dev/build_tab5_demo_v8/` (sha256 above)
- Diff v7→v8: `~/tab5_dev/v8.diff`
- OTA: `ota_v8.log`, `ota_v8_sha.txt`
- Capture: `serial_v8_status_16s.log`
