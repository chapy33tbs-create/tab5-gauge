# Tab5 gauge demo v7 — lap readouts in the design's typeface (Noto Sans Bold)

Date: 2026-11-30 18:46 JST · Host: strata · Workdir: `~/tab5_dev`
Sketch: `~/tab5_dev/tab5_gauge_demo_v7/` (`tab5_gauge_demo_v7.ino`, `font_cur_100_vlw.h`,
`font_last_38_vlw.h`, `plate_img_tab5.h`, `wifi_secrets.h`)
Device: IP **192.168.10.45** · Status: **built, flashed over OTA, running, probed.**

FQBN (unchanged since v1):
`m5stack:esp32:m5stack_tab5:FlashSize=16M,PSRAM=enabled,CPUFreq=360,PartitionScheme=app3M_fat9M_16MB`

## Base used

**v6** — `tab5_gauge_demo_v6_result.md` appeared at 18:36, before I copied anything, so the
v5/v4 fallback was not needed. `cp -a tab5_gauge_demo_v6 → tab5_gauge_demo_v7`, sketch
renamed to match the folder, then the copy was edited. `plate_img_tab5.h` and
`wifi_secrets.h` compare byte-identical to v6 (`cmp`).

Diff v5→v6 kept intact: the chronometric 50 ms / ±400 rpm stepped needle drive, virtual
engine and serial frame are v6's, untouched (see the diff scope below).

## How the font is embedded

**Conversion route: TTF → FreeType raster → VLW → PROGMEM array → `lgfx::VLWfont`.**

1. Source TTF was already on this host, nothing fetched:
   `/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf` (515,752 B, Noto Sans Bold).
2. `tools/mkvlw.py` rasterises it with FreeType (through PIL) at the two pixel sizes and
   writes the VLW dialect **this** M5GFX parses — verified against the parser source
   (`~/Arduino/libraries/M5GFX/src/lgfx/v1/lgfx_fonts.cpp`, `VLWfont::loadFont` /
   `VLWfont::drawChar`): 24-byte header (count, version, line, 0, ascent, descent), then one
   28-byte record per glyph (unicode, height, width, xAdvance, dY, dX, pad) sorted by
   codepoint, then `width*height` **8-bit alpha** bytes per glyph (0 = transparent,
   255 = text colour). Antialiasing is therefore the real FreeType coverage, blended by
   M5GFX's alpha path over the silver plate pixels (`setTextColor(fg)` only, no background).
3. Output is a `static const uint8_t … PROGMEM` array; at boot it is wrapped by
   `lgfx::PointerWrapper` and loaded into a `lgfx::VLWfont`, which is then handed to the lap
   canvases with `setFont()` — one table in flash, no SD file, no runtime TTF.

| face | px | glyph set | bytes | line height | `w("0:00.0")` | used for |
|---|---|---|---|---|---|---|
| `font_cur_100_vlw` | **100** | 13 glyphs `- . 0-9 :` | **45,346** | 74 px (asc 73 / desc 1) | 284 px | CURRENT LAP digits |
| `font_last_38_vlw` | **38** | same 13 glyphs | **6,781** | 27 px (asc 27 / desc 0) | 110 px | LAST LAP value digits |

Glyph set is exactly what the two readouts can produce: `0-9`, `':'`, `'.'` and `'-'`
(the `--:--.-` placeholder before the first lap), in ascending codepoint order.

Sizes against the design: the design draws CURRENT LAP at **100 px** on the 1280x720 canvas,
and the plate artwork was rendered 1:1 at that size — its own printed sample `0:47.382`
occupies y 362..435 (73 px tall) and x 804..1196. A 100 px Noto Sans Bold digit measures
74 px tall here (PIL and device agree), so CURRENT is at the design size and lands 1 px from
the printed artwork's band. The design's BEST is 72 px, but the base build puts the live
LAST readout in a **208x30 px** band (the plate has no 72 px BEST slot free), so LAST is
**38 px** — the largest size whose 27 px line still fits that band without clipping; the
brief's "≈40 px" is met within 5 %. Enlarging the band would have changed the layout, which
was out of scope.

**Only the typeface changed.** CURRENT/LAST rects, colours (`C_TEXT` charcoal), strict
`m:ss.d` format, 10 Hz lap tick, restore-pristine-rect-before-draw and the 10 s hold are the
base build's code, unchanged. Labels stay in the base build's font: `CURRENT LAP` is plate
artwork (untouched), and the `LAST ` label is still `fonts::DejaVu24` as in v6 — only the
digits after it use the new face (`f_lab` / `f_sml` are two separate fonts now).

Two supporting changes, both labelled in the source:

- `size_t getArduinoLoopTaskStackSize(void) { return 24 * 1024; }` — the VLW blitter
  `alloca()`s one glyph map per char (4.2 kB for a 100 px digit), which the default 8 kB
  loop stack cannot carry on top of the M5GFX call chain. No rendering change.
- The `GET /` handler on the OTA server now also returns the boot font probe and the last
  1 Hz status frame (`live_status`), because the board's USB CDC console is gone (§flash
  below). Verification plumbing only; nothing in the render/lap/motion path.

## Binary size

| | v6 (base) | v7 | delta |
|---|---|---|---|
| sketch / app image | 1,464,092 B (46 %) | **1,486,776 B (47 %)** | +22,684 |
| `.ino.bin` on disk | 1,464,336 B | **1,487,024 B** | +22,688 |
| `.flash.rodata` | 569,916 B | 586,520 B | +16,604 |
| `.flash.text` | 737,136 B | 742,860 B | +5,724 |
| globals (RAM) | 47,128 B (14 %) | 47,656 B (14 %) | +528 |
| app partition | 3,145,728 B | 3,145,728 B | — |

The fonts add **52,127 B** of rodata but the image grew only 22,684 B, because the base
build's "biggest DejaVu that still fits" picker referenced `DejaVu72`/`DejaVu56`; with the
picker gone, `--gc-sections` drops them: `DejaVu72Bitmaps` 18,939 + `DejaVu72Glyphs` 1,140
+ `DejaVu56Bitmaps` 11,682 + `DejaVu56Glyphs` 1,140 = **32,901 B** (v6 map shows them at
0x4012…, v7 map shows the same symbols at 0x00000000). Net +22,684 B, 47 % of the 3 MB app
slot — **no glyph reduction and no font dropped**. The glyph set is already the minimum
(13 glyphs); shrinking it further would break the readout.

## Flash path and result

The base build's proved path is **OTA over Wi-Fi (HTTP `POST /update`)**; USB is not
available — see below. Used exactly that:

```
curl -sS -m 200 -H "Origin: http://192.168.10.45" \
     -F update=@build_tab5_demo_v7/tab5_gauge_demo_v7.ino.bin \
     http://192.168.10.45/update
→ OK rebooting            (18:42:23, .bin 1,487,024 B,
                           sha256 36958c71a72893083aac5754d6759300056dd5d1b1a4a8420269899aa9a52774)
```

Device came back ~20 s later (log `ota_v7_final.log`, `boot_v7.log`):

```
[tab5] gauge v7 ip=192.168.10.45
up=24s  slot=app0  reset_reason=3
font: VLW cur ok=1 45346B glyphs=13 line=74px w(0:00.0)=284px ; last 6781B glyphs=13 line=27px ; adv(0)=57 adv(:)=28 adv(.)=28 ; probe "0:47.3" ink=8272px bbox 276x74 in 406x86
fps=20 rpm=892 tick_hz=20 redraws/s=1 lap="0:18.0" last="LAST --:--.-" lapdraws=180 lastdraws=1 t=23s
```

`reset_reason=3` is the software reset at the end of the OTA upload; `slot=app0` is the slot
the uploader wrote. (Earlier in the session the same command wrote app1 — the two 3 MB slots
alternate as designed.) The identity of the running image is not just the banner: the
`45346B/6781B glyphs=13 line=74/27 adv(0)=57` figures and the `probe … bbox 276x74` line
exist only in this build.

**No USB flash was possible.** `/dev/ttyACM1` does not exist on this host: the board's native
USB CDC detached at 18:27 during v6 (`USB disconnect`), and it did not re-attach after any
of the three reboots since — `lsusb` shows no Espressif device and `/dev/serial/by-id` does
not exist, so there is nothing to open, monitor or `esptool` against. v6's result documents
the same thing and attributes it to a physical link that needs a re-plug. Consequently there
is **no read-back verification this round**; the OTA uploader's own success (`OK rebooting`,
the device reboots into the just-written slot) plus the v7-only boot/probe lines are the
evidence.

**Serial capture.** With no tty on the host, the timed capture was taken from the firmware's
own 1 Hz status frame over HTTP at ~1 Hz for 16 s (`serial_v7_status_16s.log`) — the same
string the sketch prints to `Serial`, plus the boot-time font probe. It is not a UART
capture, and I am not presenting it as one.

## Captured lines (16 s, verbatim)

```
up=32s  slot=app0  reset_reason=3
fps=20 rpm=2447 tick_hz=20 redraws/s=7 lap="0:27.0" last="LAST --:--.-" lapdraws=270 lastdraws=1 t=32s
up=34s  slot=app0  reset_reason=3
fps=20 rpm=5819 tick_hz=20 redraws/s=16 lap="0:29.0" last="LAST --:--.-" lapdraws=290 lastdraws=1 t=34s
up=35s  slot=app0  reset_reason=3
fps=20 rpm=935 tick_hz=20 redraws/s=13 lap="0:29.7" last="LAST 0:29.7" lapdraws=297 lastdraws=2 t=35s
up=36s  slot=app0  reset_reason=3
fps=20 rpm=887 tick_hz=20 redraws/s=2 lap="0:29.7" last="LAST 0:29.7" lapdraws=297 lastdraws=2 t=36s
up=37s  slot=app0  reset_reason=3
fps=20 rpm=5710 tick_hz=20 redraws/s=15 lap="0:29.7" last="LAST 0:29.7" lapdraws=297 lastdraws=2 t=37s
up=38s  slot=app0  reset_reason=3
fps=20 rpm=934 tick_hz=20 redraws/s=12 lap="0:29.7" last="LAST 0:29.7" lapdraws=297 lastdraws=2 t=38s
up=39s  slot=app0  reset_reason=3
fps=20 rpm=897 tick_hz=20 redraws/s=1 lap="0:29.7" last="LAST 0:29.7" lapdraws=297 lastdraws=2 t=39s
up=40s  slot=app0  reset_reason=3
fps=20 rpm=867 tick_hz=20 redraws/s=2 lap="0:29.7" last="LAST 0:29.7" lapdraws=297 lastdraws=2 t=40s
up=42s  slot=app0  reset_reason=3
fps=20 rpm=5855 tick_hz=20 redraws/s=15 lap="0:29.7" last="LAST 0:29.7" lapdraws=297 lastdraws=2 t=41s
up=43s  slot=app0  reset_reason=3
fps=20 rpm=4284 tick_hz=20 redraws/s=20 lap="0:29.7" last="LAST 0:29.7" lapdraws=297 lastdraws=2 t=42s
up=44s  slot=app0  reset_reason=3
fps=20 rpm=11579 tick_hz=20 redraws/s=19 lap="0:29.7" last="LAST 0:29.7" lapdraws=297 lastdraws=2 t=43s
up=45s  slot=app0  reset_reason=3
fps=20 rpm=4617 tick_hz=20 redraws/s=19 lap="0:29.7" last="LAST 0:29.7" lapdraws=297 lastdraws=2 t=44s
up=46s  slot=app0  reset_reason=3
fps=20 rpm=931 tick_hz=20 redraws/s=10 lap="0:10.3" last="LAST 0:29.7" lapdraws=301 lastdraws=2 t=45s
up=47s  slot=app0  reset_reason=3
fps=20 rpm=874 tick_hz=20 redraws/s=3 lap="0:11.3" last="LAST 0:29.7" lapdraws=311 lastdraws=2 t=46s
up=48s  slot=app0  reset_reason=3
fps=20 rpm=4005 tick_hz=20 redraws/s=9 lap="0:12.3" last="LAST 0:29.7" lapdraws=321 lastdraws=2 t=47s
up=49s  slot=app0  reset_reason=3
fps=20 rpm=1863 tick_hz=20 redraws/s=20 lap="0:13.3" last="LAST 0:29.7" lapdraws=331 lastdraws=2 t=48s
```

What this shows, all of it base-build behaviour preserved:

- **10 Hz CURRENT updates and the 10 s hold**: `lapdraws` climbs exactly 10/s (270 → 290 →
  297 at the lap's end), then **freezes at 297 from t=35 to t=44** — the finished lap
  `0:29.7` is held for 10 s — and resumes at t=45 with the running lap (`0:10.3`, i.e. lap 2
  had been running underneath) at 10/s again (301 → 311 → 321 → 331).
- **LAST updates only at lap completion**: `lastdraws` 1 → 2 with `last="LAST 0:29.7"`, then
  back to the placeholder only on the next boot.
- **v6 motion intact**: `fps=20 tick_hz=20`, `redraws/s` 0–20 (still needle at idle),
  `rpm` 867 … 11,579 with ±400 steps — no sweep, no 12,000 plateau.
- Liveness: 6/6 `GET /` probes over 50 s, three further lap completions (`lastdraws` 3 → 5,
  LAST `0:30.2`, `0:30.1`, `0:29.8`) with the hold pattern repeating.

## Font rendering, measured on the device

`probeLapFont()` draws `0:47.3` into the CURRENT sprite at boot, measures the charcoal ink,
then restores the rect:

```
probe "0:47.3" ink=8272px bbox 276x74 in 406x86
```

74 px tall, 276 px wide, centred in the 406x86 band — i.e. the same 74 px cap height as
PIL's render of the same string at 100 px (`bbox (0,34,286,108)`), and 2 px narrower only
because the ink test ignores the faintest AA edge pixels. The offline mirror of the same
glyph data (Python re-implementation of `VLWfont::drawChar`, `tools/mkvlw.py --simdir`)
gives `ink bbox x 64..341 (278 px) y 6..79` — the device agrees.

A gallery-free visual check of the two faces as they will appear (rendered through the same
glyph data): `/home/strata/.hermes/cache/scratch/vlw/font_cur_100_sim.png` and
`font_last_38_sim.png`.

## One bug found on the way (worth knowing)

The first build (18:39) booted and reported `w("0:00.0")=126px` — wrong (6 chars × the VLW
space fallback). Cause: my glyph table was written in the order `0123456789:.-`, but
`VLWfont::getUnicodeIndex()` does `std::lower_bound` over the table, so out-of-order records
make **every** lookup miss and drawing silently falls back to blank space glyphs. Fixed by
emitting ascending codepoints (`-.0123456789:`), verified in the parser mirror and then on
the device (`adv(0)=57 adv(:)=28 adv(.)=28`, `w("0:00.0")=284px`). The screen was blank in
that intermediate build; the running image is the fixed one (sha256 above).

## Diff scope v6 → v7

9 hunks, **+127 / −29** lines in `v7.diff` (129/31 including the `+++`/`---` headers): (1) two `#include`s, (2) the font globals + two status buffers,
(3) the LAST-line label/value font split, (4) `getArduinoLoopTaskStackSize`, (5)
`probeLapFont()`, (6) the VLW load + metrics report replacing the DejaVu picker, (7) the
boot banner, (8) the `GET /` handler, (9) the 1 Hz `live_status` snapshot. No lap, motion,
colour, rect, restore or hold logic was touched.

## Not claimed

- **On-panel appearance is the user's visual check.** Everything above is framebuffer /
  firmware-side measurement. I cannot see the panel, and the host has no camera path to it.
- No UART serial capture exists this round (dead USB CDC); the timings above come from the
  firmware's own 1 Hz status frame read back over HTTP.
- LAST is 38 px, not 40, for the 30 px band reason given above; if you want the design's
  72 px BEST, the LAST rect has to move/enlarge — one constant pair plus a bigger pristine
  copy, a layout change I did not make.
- The plate still bakes in its own printed sample time (`0:47.382`) outside the CURRENT band,
  and BEST/2ND/3RD stay printed artwork, exactly as in v6.

## Files

- Sketch: `~/tab5_dev/tab5_gauge_demo_v7/` (+ `font_cur_100_vlw.h` 235,490 B source,
  `font_last_38_vlw.h` 35,429 B source)
- Converter: `~/tab5_dev/tools/mkvlw.py`; patcher: `~/tab5_dev/tools/patch_v7.py`
- Build: `~/tab5_dev/build_tab5_demo_v7/`
- Diff: `~/tab5_dev/v7.diff`
- OTA logs: `ota_v7.log` (first, buggy build), `ota_v7_2.log`, `ota_v7_final.log`
- Captures: `boot_v7.log` (boot + probe), `serial_v7_status_16s.log` (16 s, 1 Hz),
  `probe_v7.log`, `probe_v7_2.log`
