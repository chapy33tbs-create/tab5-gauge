# Tab5 gauge demo v3 — partial-update needle + live lap timer

Date: 2026-11-30 · Host: strata · Device: M5Stack Tab5 on `/dev/ttyACM1`
Workdir: `~/tab5_dev` · Sketch: `~/tab5_dev/tab5_gauge_demo_v3/tab5_gauge_demo_v3.ino`

**Result: 9 fps → median 192 fps (139–244), measured over serial on hardware.
Lap timer runs at 10 Hz with the 10 s hold, and the only display traffic per
frame is the needle union rect + the lap rect.**

## FQBN (unchanged from v1/v2)

```
m5stack:esp32:m5stack_tab5:FlashSize=16M,PSRAM=enabled,CPUFreq=360,PartitionScheme=app3M_fat9M_16MB
```

Partition scheme not touched (`app3M_fat9M_16MB`: app0 @0x10000 3 MB, app1
@0x310000, ffat @0x610000 9.88 MB).

## Compile

`arduino-cli compile -b "<FQBN>" --output-dir build_tab5_demo_v3 tab5_gauge_demo_v3` — success.

```
最大3145728バイトのフラッシュメモリのうち、スケッチが866308バイト（27%）を使っています。
最大327680バイトのRAMのうち、グローバル変数が31656バイト（9%）を使っていて、
ローカル変数で296024バイト使うことができます。
```

- App image used: **866,308 B of 3,145,728 B app partition (27 %)**.
- `.ino.bin` on disk: **866,560 bytes** (rebuilds byte-identically)
- sha256 `c0bd89db0db3b2b020a3ed4d495289e58fc34b4ff7a9e0c8ebd585f9c787b51f`
- md5 `999ce000fdbe7ea36a9ea1723fcd3283`

No new libraries; M5Unified/M5GFX 0.3.0, core `m5stack:esp32` 3.3.10 as before.

## Flash

esptool v5.3.0, chip ESP32-P4 (rev v1.0), MAC `30:ed:a0:e1:60:24`, USB-Serial/JTAG.

The image was written to `0x00010000` with `arduino-cli upload` (each segment
reports `Hash of data verified`). The authoritative check is a full read-back
of the shipped image:

```
esptool --chip esp32p4 -p /dev/ttyACM1 verify_flash 0x10000 build_tab5_demo_v3/tab5_gauge_demo_v3.ino.bin
Verifying 0xd3900 (866560) bytes at 0x00010000 in flash against '…ino.bin'...
Verification successful (digest matched).
```

So flash bytes = **866,560 at 0x00010000**, byte-identical to the file above.

While diagnosing intermittent serial stalls two temporary diagnostic builds
(loop-time instrumentation) were flashed; that instrumentation is removed and
the tree now rebuilds byte-identically to the verified image (`c0bd89db…`).

`flash_tab5.sh` now knows `tab5_gauge_demo_v3` (→ `build_tab5_demo_v3`) and its
boot-log tail is always time-bounded (`MON=8 ./flash_tab5.sh tab5_gauge_demo_v3 /dev/ttyACM1`
ran end to end).

## Measured fps (the fix)

v2 (full 712x712 clone + full 712x712 push) = 9 fps. v3 on the same panel:

```
[tab5] fps=139 rpm=914
[tab5] fps=152 rpm=3394
[tab5] fps=233 rpm=8019
[tab5] fps=212 rpm=11566
[tab5] fps=178 rpm=12000
[tab5] fps=196 rpm=8156
[tab5] fps=140 rpm=881
[tab5] fps=205 rpm=10029
[tab5] fps=244 rpm=6683
[tab5] fps=225 rpm=11862
[tab5] fps=153 rpm=874
[tab5] fps=242 rpm=11347
```

52 one-second samples over a full 55 s run: **min 139, max 244, median 192,
mean 183 fps** (the very first sample, 51, is the second that contains the
one-off push bench). The idle phase sits at ~140 fps (the union rect is a wide
wedge there because the needle bobs ±2°), the sweep at 200–245 fps.

Per-frame cost split, same run:

```
[tab5] cost us/frame rect=1445 draw=523 push=4551  rect px avg=58286 max=58608  kbytes/s=15823  lapdraws=14
[tab5] cost us/frame rect=741  draw=398 push=2733  rect px avg=34927 max=61256  kbytes/s=15888  lapdraws=34
```

- rect copy (pristine → staging) **0.74–1.45 ms**, needle draw **0.36–0.53 ms**,
  rect push **2.6–4.6 ms**.
- pixels pushed per frame **34,927–58,452** (avg rect ≈ 200x200 … 250x250)
  vs **506,944** for the full dial = **8.7x–14.5x less**.
- One-off bench in the same firmware, for scale:
  `full 712x712 push = 89,902 µs` (that is v2's per-frame bill),
  `190x190 = 2,818 µs`, `64x64 = 255 µs`.

Nothing outside those two rects is written after setup; there is no
`memcpy` of the full sprite anywhere in `loop()`.

## How the partial update works

- `dial` — one pristine 712x712 16bpp M5Canvas in PSRAM (plate PNG drawn once at
  `(-12,-4)`), exactly as v2's sprite A. The on-screen background is still the
  full plate drawn once in `setup()`.
- `stageBuf` — one 560x560x2 PSRAM buffer (627 KB), wrapped on demand by the
  `stage` M5Canvas with `stage.setBuffer(stageBuf, w, h, 16)`. 560 is the
  proven upper bound: a single needle bbox is at most ~2*(260·|sin|+9.5·|cos|)
  ≈ 521 px, plus the 6 px margin, so the union of two angles can never exceed it.
- Per frame: `needleBBox(phi)` for the current and the previous angle (4 polygon
  corners + hub circle), union, expand 6 px, clip to the dial canvas → `(x0,y0,w,h)`.
  Then **only that rect** is copied out of `dial` with row-wise `memcpy`
  (so the staging canvas is exactly w x h and `pushSprite` sends exactly that),
  the needle + hub are drawn into it at `(-x0,-y0)`, and
  `stage.pushSprite(DIAL_X+x0, DIAL_Y+y0)` pushes it.
- This M5GFX 0.3.0 has **no** partial `pushSprite(x,y,w,h,sx,sy)`; the staging
  canvas sized to the union rect is the documented fallback, and it also avoids
  per-frame `createSprite` churn. `setBuffer` is safe to call every frame
  (the buffer is registered `Preallocated`, so it is never freed).
- Needle geometry, calibration table, colours and the motion loop (idle 900 rpm
  ±30 jitter 2 s → 3.5 s sweep to 12000 → 0.8 s hold → 2 s fall, millis-based)
  are byte-for-byte the v2 logic.

Memory after init: dial 1,013,504 B + stage buffer 627,200 B + lap pristine/work
2x110,352 B ≈ 1.86 MB PSRAM; `psramHeap=29,785,896` free at boot.

## Lap timer + 10 s hold

The plate's satin-silver lap panel (x 773–1254, y 270–692) already carries
`CURRENT LAP` + big time + `BEST / 2ND / 3RD`; it has **no secondary line**, so
LAST LAP was placed under CURRENT in smaller digits, in the ~50 px of blank
silver between the big time and the BEST row.

- Lap rect: `(796, 350, 418x132)` — covers the big digits (plate y 362–435) and
  the blank band below (to y 482), stops 4 px above the BEST row.
- `lapP` = pristine copy of that rect (from the PNG), `lapW` = working copy.
  Every update: `memcpy` pristine→working, draw text, `pushSprite(796,350)`.
  That is the only lap traffic, and it happens **only when the strings change**
  (10 Hz while running; zero during the hold).
- Timing: `lap_start_ms` + `lap_dur_ms`, where `lap_dur_ms =
  esp_random() % 801 + 29600` (29.6–30.4 s) is re-rolled per lap — a lap
  completes every ~30 s of demo time. On completion: `last_lap_ms = now - lap_start_ms`,
  `lap_start_ms += old_lap_dur` (**the next lap keeps timing underneath**),
  `hold_val_ms = finished time`, `hold_until_ms = now + 10000`.
- Display: while `now < hold_until_ms` the big readout shows the frozen finished
  time; afterwards it shows `now - lap_start_ms`, i.e. the next lap already ~10 s
  in. Format `m:ss.d` (e.g. `0:29.8`), 10 Hz tick driven by `millis()`, entirely
  independent of the needle loop. `LAST 0:29.8` (a `LAST --:--.-` placeholder
  before the first lap) updates at completion.
- Fonts: `fonts::DejaVu72` for CURRENT (h=75 px, chosen at boot as the largest
  candidate that fits the 74 px digit band and the rect width), `DejaVu24` for
  LAST. Text is drawn transparent (`setTextColor(fg)` → fore == back → no
  background fill), so the brushed silver shows through.
- Serial evidence of the rule:

```
[tab5] lap 1 done 29773 ms -> CURRENT holds 29.8s, LAST updated
[tab5] hold end (10 s) -> CURRENT resumes at 10.1s of lap 2
```

  and the per-second counter shows the panel not being pushed during the hold
  (`lapdraws` frozen at 291 for the 10 s, then +10/s again):

```
... lapdraws=291   (hold starts, 29773 ms)
... lapdraws=291   x 6 more seconds
[tab5] hold end (10 s) -> CURRENT resumes at 10.1s of lap 2
... lapdraws=296 → 306 → 316 → 326 ...
```

## Two v2 defects found while verifying pixels (both fixed, disclosed)

1. **v2 never applied `c_needle`.** `drawNeedle()` called `fillTriangle`
   without setting a colour, so the needle inherited whatever colour the canvas
   last used — for every frame after the first that is `c_hub_dot`
   (150,153,158), i.e. v2's needle rendered **grey**, not red. v3 sets
   `c.setColor(c_needle)` before the polygon, so the drawn colour is the
   design's `rgb565(232,52,44)`, verified in the dumped buffer. (How that lands
   on the panel is the visual check — a photo taken afterwards reports the
   needle looking pale blue, i.e. an R/B ordering question in the sprite→panel
   path that is outside this job's scope.) This is the only appearance change
   vs v2; revert that one line if the inherited grey was intended.
2. **Ghost digits.** The plate has `0:47.382` baked into the panel, and the
   pristine restore brings it back every tick, so the live `m:ss.d` (narrower,
   237 px vs 393 px) left the old digits sticking out. v3 erases the baked-in
   digit band in `lapP` once at boot by refilling rows 4–87 with silver rows
   sampled from the clean band below (panel texture is brushed noise, σ≈15 of
   174, so the repeat is invisible — checked).

## Pixel-level verification (not just "it compiles")

The firmware has a debug hook: send `D` / `N` over serial and it hex-dumps the
lap staging buffer / the last needle staging rect. Those dumps were decoded
(16-bit RGB565, byte-swapped as stored) and rendered:

- `~/tab5_dev/v3_lap_rect.png` — lap rect exactly as drawn: `0:06.5` on clean
  satin silver, `LAST --:--.-` under it, no ghost of the old digits, no text
  background boxes.
- `~/tab5_dev/v3_needle_rect.png` — the last pushed needle rect: red needle +
  hub (dark disc, grey ring, grey dot), fully inside the rect (ink bbox 6..321
  of 329 wide / 20..58 of 75 tall — no clipping at the edges).
- `~/tab5_dev/v3_preview_composite.png` — plate with both rects composited.
- Numeric check: every pixel of the needle rect that is not needle/hub ink is
  **byte-identical** to the plate PNG, so the rects blend seamlessly (no offset,
  scale or colour-conversion error).

## Serial capture note

`timeout 16 arduino-cli monitor -p /dev/ttyACM1 -c baudrate=115200` exits 0 with
**zero bytes** on this host (also with `-c dtr=on -c rts=on`), while the port
itself streams fine. All captures above were therefore made with a bounded
termios reader (`timeout` + `cat`, and a ~50 s python reader for the lap run) —
bounded in every case, no open-ended tail. `flash_tab5.sh` now tails with
`timeout $MON cat` for the same reason.

A second session opened the same `/dev/ttyACM1` while this job was finishing
(`fuser` showed another process holding the port). Captures taken after that
point contain occasional `fps=0` windows; temporary loop-time instrumentation
showed the cause is not rendering — during those windows the display path was
`copy ≈1.1 ms, draw ≈0.5 ms, push ≈3.5 ms` and the rest of the ~2 s iteration
was spent in `Serial` output with a competing reader on the tty. With exclusive
access every 1 s window reported 139–244 fps and loop maxima of 13–16 ms. The
instrumentation was removed afterwards and the rebuild is byte-identical to the
shipped image (sha256 `c0bd89db…`, 866,560 B).

## Not verified (needs eyes)

- On-panel smoothness / tearing: that is the user's visual check. The
  firmware-side evidence is the 139–244 fps and the 2.6–4.6 ms per-frame push.
- Whether 190–240 fps of partial pushes looks better than a 60 fps capped loop
  on this panel (v3 adds no artificial delay, as v2 did not). If the panel
  prefers 60, a `while (millis() - last_frame < 16)` gate is a one-line addition.
- Long-run lap drift over hours (one full 30 s lap cycle observed per capture
  run, across three runs; no multi-hour soak).
