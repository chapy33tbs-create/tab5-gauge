# Tab5 gauge demo v4 — needle colour, lap text, needle ghost margin

Date: 2026-11-30 18:06 JST · Host: strata · Workdir: `~/tab5_dev`
Sketch: `~/tab5_dev/tab5_gauge_demo_v4/tab5_gauge_demo_v4.ino` (+ `plate_img_tab5.h`)
Device: `/dev/ttyACM1` · Status: **compiled, flashed (USB), read back byte-identical, running.**

FQBN (unchanged):
`m5stack:esp32:m5stack_tab5:FlashSize=16M,PSRAM=enabled,CPUFreq=360,PartitionScheme=app3M_fat9M_16MB`

---

## Fix 1 — needle colour

**What the firmware actually did wrong.** The depth was *not* the problem. In v3
`setColorDepth(16)` already resolved to M5GFX's byte-swapped 16 bpp format
(`rgb565_2Byte`), and the display itself is `rgb565_nonswapped`; the sprite→panel
push byte-swaps by design, so a correctly-set constant lands in the framebuffer as
plain RGB565. The needle was pale because **its colour was never set at all**:

- v3 called `c.fillTriangle(x0,y0,x1,y1,x2,y2)` — the 6-argument overload that uses
  the canvas' *ambient* colour. `LGFXBase::_color` is initialised to `0xFFFFFFU`
  (`LGFXBase.hpp:1028`), so the needle went into the buffer as `0xFFFF` = white.
  `c_needle` was computed and then never used. A white needle over the silver dial
  reads exactly as the "pale blue-grey" needle in the photo; the hub stayed dark
  because `fillCircle/drawCircle` did get explicit colours.

**What changed (named explicitly).**

| item | v3 | v4 |
|---|---|---|
| sprite colour depth | `setColorDepth(16)` (== `rgb565_2Byte`) | `SPRITE_DEPTH = lgfx::rgb565_2Byte` on **every** canvas: `dial`, `stage` (per frame), `curP`, `curW`, `lastP`, `lastW` (this M5GFX has no `rgb565_swapped` symbol; `rgb565_2Byte` is the byte-swapped 16 bpp format, `rgb565_nonswapped` is `0x0110`) |
| colour constants | hand-rolled `rgb565(r,g,b)` packed `((r&0xF8)<<8)\|((g&0xFC)<<3)\|(b>>3)` | `lgfx::rgb888_t` constants — `C_NEEDLE(232,52,44)`, `C_HUB_FILL(34,35,39)`, `C_HUB_RING(96,99,105)`, `C_HUB_DOT(150,153,158)`, `C_TEXT(26,27,30)`, `C_TEXT_DIM(96,99,105)`; the library converts them with the destination's own converter, so they can never disagree with the sprite depth. No 16-bit packing is left in the sketch. |
| needle draw | ambient colour (white) | `c.fillTriangle(..., C_NEEDLE)` on both triangles; hub ring/dot/fill pass their constants explicitly |

The direct `drawPng` background path is untouched (still `M5.Display.drawPng`).

**Device evidence** (captured serial, final build):

```
[tab5] depth: dial=0x0010 cur=0x0010 last=0x0010 stage=0x0010
               display=0x0110 (rgb565_2Byte=0x0010, rgb565_nonswapped=0x0110)
[colour] plate red '4' (848,195) raw=0x64E1  asRGB565=( 98,157,  8)  asSwap565=(230, 44, 32)
[colour] needle 232,52,44 -> swap565=0xA5E9 rgb565=0xE9A5
[colour] needle px(450,473): sprite=0xA5E9 framebuffer=0xE9A5 swap565(sprite)=0xA5E9
          -> byte-swapped on push, FB holds RGB565 red
[colour] needle framebuffer     raw=0xE9A5  asRGB565=(238, 52, 41)  asSwap565=(164,190, 74)
[colour] needle sprite buf      raw=0xA5E9  asRGB565=(164,190, 74)  asSwap565=(238, 52, 41)
[colour] plate red framebuf     raw=0xE164  asRGB565=(230, 44, 32)  asSwap565=( 98,157,  8)
```

Read this as: the needle now sits in the panel framebuffer as `0xE9A5` = RGB565 of
(232,52,44) → (238,52,41) — the **same encoding** as the plate's own red gear "4"
(`0xE164` = (230,44,32)), which is drawn straight to the panel by `drawPng` and is
known to be correct on the panel. Sprite and framebuffer words differ by exactly the
byte swap the push performs, i.e. no R/B exchange is left anywhere.

## Fix 2 — CURRENT LAP overlap

**Root cause found in the artwork.** The plate PNG bakes a sample time into the lap
panel: charcoal `0:47.382` at plate x 804..1196, y 362..435 (14,155 dark pixels). v3
correctly restored its rect from a pristine copy of *that region* — which put the
printed sample digits back every time — and then drew the live time over them. The
"0:47.3382 with ghost digits" in the photo is the plate's own printed value plus the
live string. v3's own text was also `%u:%04.1f`, which never produced more than one
decimal, so the extra digits were the artwork, not the formatter.

**What changed.**

- Two dedicated rect canvases, each with its own pristine copy, exactly like the dial:
  `curP`/`curW` = 406x86 at screen (800,355) — covers the printed digits 804..1196 /
  362..435 plus margin; `lastP`/`lastW` = 208x30 at screen (1000,298) — free silver to
  the right of the plate's `CURRENT LAP` label (the band under the big digits is only
  16 px tall before the plate's divider at y 452 and `BEST` at y 470, too tight for a
  readable secondary line).
- `curP` is the plate rect with the printed sample time **inpainted away** at boot
  (`inpaintCurBand()`): per-row silver mean + deterministic dither over the glyph
  pixels and their antialiased neighbours, keeping genuine brushed-silver pixels.
  Log: `CURRENT band: 14155/34916 printed px inpainted, 0 dark px left`.
- Every update: full `memcpy` of the rect from its pristine canvas → draw → push only
  that rect. CURRENT is pushed when its text or the hold state changes, LAST only when
  its value changes. Nothing is ever drawn on the live display.
- Format is strictly **m:ss.d** (`fmtLap()` from tenths: `%u:%02u.%u`), one decimal
  digit, e.g. `0:30.3`, `1:21.5`.
- 10-second hold and LAST behaviour are unchanged from v3 (hold the finished lap for
  10 s, next lap times underneath, LAST updates at completion).

**Device evidence.**

```
[tab5] CURRENT rect panel == canvas: 0/34916 px differ
[tab5] CURRENT canvas 406x86 (1 cell = 4x8 px):
  |......................................................................................................|
  |.......................+######...........+######.....+#####+..........######..........................|
  |......................+###.+###.........+###.+###...####.####.........######..........................|
  |......................###....##+..###...###....##+..##.....##............###..........................|
  |......................##.....###..+##...##.....###..##.....##............###..........................|
  |......................##+....###........##+....###..##.....##............###..........................|
  |......................###+..###...+##...###+..###...###...###...##+......###..........................|
  |.......................#######+...###....#######+....#######....###...#########.......................|
  |......................................................................................................|
```

One generation of glyphs on blank silver: the panel rect is pixel-identical to the
canvas that was drawn (0 of 34,916 pixels differ), so the printed `0:47.382` is gone
and no earlier text survives. Lap/hold trace from a 45 s capture:

```
[tab5] lap 1 done 30301 ms -> CURRENT holds 30.3s, LAST updated
[tab5] hold end (10 s) -> CURRENT resumes at 10.0s of lap 2
```

(the CURRENT draw counter stopped advancing during the hold — 300 → 303 draws across
that second instead of 10/s — and `lastdraws` went 1 → 2, i.e. only the LAST rect was
repainted.)

## Fix 3 — needle ghost margin

`needleRect(phi)` now returns the bbox of **all four needle corners** (base left/right
at r=54, half-width 9.5; tip left/right at r=260, half-width 1.5) united with the hub
circle (r=31), rounded outward (`floorf` on the minima, `ceilf` on the maxima),
expanded by `NEEDLE_PAD = 8` px on every side, then clipped to the 712x712 dial. Per
frame the previous and current rects are unioned and that whole rect is restored by a
straight row-wise `memcpy` from the pristine dial canvas before the needle is drawn.

Device check (painted-pixel bbox measured inside the pushed rect):

```
[tab5] needle slack: left=8 top=8 right=9 bottom=9 px (painted 208x251 in pushed 225x268)
```

≥ 8 px on every side at the widest angular step of the run.

---

## Compile

`arduino-cli compile -b "<FQBN>" --output-dir build_tab5_demo_v4 tab5_gauge_demo_v4`

- Result: **success**, exit 0.
- Flash use: **869,336 bytes (27%)** of the 3,145,728-byte app partition.
- `.ino.bin` on disk: **869,600 bytes**
  (sha256 `e178c9e23d87631036e36624b696206ac85ee12e43704ed503c06d3279c189fa`).
- RAM: globals **33,952 B (10%)**, 293,728 B left for locals.
- On device: `heap=416536 psramHeap=29838624` after dial (1,013,888 B) + stage buffer
  (627,200 B) + the four lap rect canvases (69,832 + 2,496 B × 2).

## Flash

`arduino-cli upload -b "<FQBN>" -p /dev/ttyACM1 --input-dir build_tab5_demo_v4 tab5_gauge_demo_v4`

- bootloader @0x2000, partitions @0x8000, boot_app0 @0xE000 — verified
- app @0x10000 — **hash verified** by the uploader, then `Hard resetting via RTS pin`
- Independent read-back: `esptool --chip esp32p4 -b 921600 read_flash 0x10000 869600`
  → sha256 **identical** to the built `.ino.bin`, so the image on the device is
  byte-for-byte the image that was built.
- Port was occasionally held by another session's serial capture; uploads and captures
  retried until the port was free (no stale `arduino-cli monitor` was involved —
  `arduino-cli monitor` returns immediately with no output on this port, so the
  captures used a raw termios reader with a hard timeout: 18 / 45 / 22 s).

## Captured fps lines

45 s capture, verbatim, all 41 one-second windows (column-major, i.e. read down the
first column, then the second, then the third):

```
[tab5] fps=137 rpm=874    [tab5] fps=197 rpm=10641  [tab5] fps=224 rpm=8391
[tab5] fps=138 rpm=900    [tab5] fps=202 rpm=3016   [tab5] fps=209 rpm=11716
[tab5] fps=144 rpm=3151   [tab5] fps=141 rpm=939    [tab5] fps=183 rpm=12000
[tab5] fps=222 rpm=7691   [tab5] fps=138 rpm=916    [tab5] fps=216 rpm=7542
[tab5] fps=213 rpm=11417  [tab5] fps=138 rpm=1396   [tab5] fps=199 rpm=1038
[tab5] fps=182 rpm=12000  [tab5] fps=192 rpm=5032   [tab5] fps=147 rpm=877
[tab5] fps=194 rpm=8735   [tab5] fps=194 rpm=9614   [tab5] fps=148 rpm=878
[tab5] fps=199 rpm=1487   [tab5] fps=220 rpm=11994  [tab5] fps=150 rpm=2630
[tab5] fps=137 rpm=894    [tab5] fps=172 rpm=11810  [tab5] fps=209 rpm=7043
[tab5] fps=138 rpm=901    [tab5] fps=210 rpm=5145   [tab5] fps=238 rpm=11070
[tab5] fps=139 rpm=2144   [tab5] fps=167 rpm=940    [tab5] fps=213 rpm=12000
[tab5] fps=189 rpm=6350   [tab5] fps=137 rpm=887    [tab5] fps=214 rpm=9734
[tab5] fps=207 rpm=10627  [tab5] fps=138 rpm=972    [tab5] fps=199 rpm=2135
[tab5] fps=218 rpm=12000  [tab5] fps=161 rpm=3774
```

**Measured range 137 – 238 fps, mean 181** over that capture (18-window verification
capture after the final reflash: 137 – 222, mean 174) — level with v3 (140 – 237).
Per-frame cost split (idle, largest rects): restore 1,527 µs, needle draw 511 µs,
push 4,745 µs, rect avg ~60,300 px; `kbytes/s ≈ 16,200`.
The rect is ~2,000 px larger than v3 because of the 8 px margin (v3 used 6 px).

## Not claimed

- On-panel needle red, ghost-free dial and lap-panel appearance are the user's visual
  check. Everything above is firmware-side / framebuffer evidence.
- The layout of LAST was chosen by me (right of the `CURRENT LAP` label) because the
  plate has no secondary line under the big digits; if you want it elsewhere it is one
  constant pair (`LAST_X/LAST_Y`).
- The plate artwork's baked-in sample time and BEST/2ND/3RD values are still printed
  as-is; only the CURRENT band and the LAST line are live.

## Files

- Sketch: `~/tab5_dev/tab5_gauge_demo_v4/tab5_gauge_demo_v4.ino`
- Build: `~/tab5_dev/build_tab5_demo_v4/`
- Captures: `~/tab5_dev/serial_v4_lap.log` (45 s, lap + hold), `serial_v4_verify.log`
  (22 s after final flash), `serial_v4_run.log`, `serial_v4_final.log`
- Flash log: `~/tab5_dev/flash_v4.log`
