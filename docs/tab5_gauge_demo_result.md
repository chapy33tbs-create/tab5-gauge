# Tab5 gauge 60 fps needle demo — build, flash and on-device result

Date: 2026-11-30 17:19 JST · Host: strata · Workdir: `~/tab5_dev`
Device: `/dev/ttyACM1`, Espressif `303a:1001` USB-Serial/JTAG, ESP32-P4 rev v1.0,
MAC 30:ed:a0:e1:60:24. Status: **compiled, flashed, verified running.**

## FQBN (unchanged, copied from tab5_gauge_img_result.md)

```
m5stack:esp32:m5stack_tab5:FlashSize=16M,PSRAM=enabled,CPUFreq=360,PartitionScheme=app3M_fat9M_16MB
```

Same four options, same partition scheme (`app3M_fat9M_16MB`) as the verified
static build. Nothing was changed in the board or partition configuration.

## Sketch

`~/tab5_dev/tab5_gauge_demo/tab5_gauge_demo.ino` + `plate_img_tab5.h`
(1280x720 PNG, 258,832 bytes) copied into the sketch folder.

- `M5.begin`, rotation 1 (1280x720 landscape), brightness 200.
- Plate PNG drawn full-screen once, then the dial area is held as a pristine
  712x712 16bpp PSRAM sprite at screen origin (12,4) — dial centre at sprite
  (356,356) = canvas (368,360). The plate is decoded into it with
  `drawPng(..., -12, -4)`, i.e. the sprite origin is subtracted.
- Needle: tapered quad from base (tail, r=54, half-width 9.5 px) to tip
  (r=260, half-width 1.5 px), colour (232,52,44); hub r=31 filled (34,35,39),
  ring (96,99,105) 2 px, centre dot r=5 (150,153,158). Angle from the
  piecewise-linear rpm/1000 table (0:134.4 … 12000:385.0), interpolated as
  specified, x = cx + r·sin(phi), y = cy − r·cos(phi).
- Motion, `millis()`-based, no `delay()`: idle ~900 rpm ±30 rpm jitter 2.0 s →
  smoothstep sweep to 12000 over 3.5 s → hold 0.8 s → fall 2.0 s → repeat
  (8.3 s cycle).
- Per frame the needle + hub are redrawn **only inside their bounding box**,
  and that box is first repainted from the pristine sprite. The rest of the
  panel is never touched after setup. `DIAL_FULL_PUSH 1` in the sketch restores
  the literal spec structure (clone the whole 712x712 sprite, draw, push all of
  it) for comparison — see "Why the frame path changed" below.
- Serial, once per second:
  `[tab5] fps=<n> rpm=<rpm>` plus a diagnostic line
  `[tab5] cost us/frame restore=<..> draw=<..> box=<w>x<h>`.

## Compile

`arduino-cli compile -b "<FQBN>" --output-dir build_tab5_demo tab5_gauge_demo`

- Result: **success**, exit 0.
- Flash use: **813,002 bytes (25%) of the 3,145,728-byte app0 partition**
  (`最大3145728バイトのフラッシュメモリのうち、スケッチが813002バイト（25%）を使っています。`).
- `.ino.bin` on disk: **813,264 bytes**; `.ino.merged.bin` 16 MB.
- RAM: globals **27,784 B (8%)**, 299,896 B left for locals.
- Rebuild reproducibility: a second clean compile produced a byte-identical
  `.ino.bin` (sha256 `29cb8146…375a97`).
- PNG really is inside the app binary: signature at offset **51,572**, IHDR
  1280x720, signature→IEND span **258,832 bytes** = `PLATE_PNG_LEN`.
- Sprites/memory: plate 712x712x16bpp in PSRAM = **1,013,888 bytes**
  (stride 712 px, `rgb565_nonswapped` so the blit needs no pixel conversion);
  row-packed staging buffer 448x448x2 = 401,408 B in PSRAM. On device:
  `heap=422712 psramFree=30236464` after both allocations.

## Flash result

`bash flash_tab5.sh tab5_gauge_demo /dev/ttyACM1` (script extended, see below).

- Preflight: `chip responds` on /dev/ttyACM1 (ESP32-P4, 16 MB flash detected).
- Segments written (esptool 5.3.0 via arduino-cli, 921600 baud):
  - bootloader 21,392 B @ 0x2000 — hash verified
  - partitions 3,072 B @ 0x8000 — hash verified
  - boot_app0 8,192 B @ 0xE000 — hash verified
  - **app 815,104 B @ 0x10000** (813,264 B payload + 1,840 B 0xFF block
    padding), compressed to 574,872 B — **"Hash of data verified."**
- Independent read-back: `esptool read-flash 0x10000 815104` and compared with
  the built `.ino.bin` → first 813,264 bytes **identical**, remainder all 0xFF
  padding. The image on the device is byte-for-byte the image that was built.
- Port re-enumerated as `/dev/ttyACM1` after reset.

## Captured serial output (26 s, 2026-11-30 17:19 JST)

Boot:

```
[tab5] boot demo
[tab5] panel 1280x720 png 258832 bytes
[tab5] dial sprite ok, stage ok, heap=422712 psramFree=30236464
[tab5] sprite 712x712 1013888 bytes (stride 712 px), png offset -12,-4
[tab5] dial sprite == panel: 64/64 samples match
[tab5] sprite loop start
```

Frame-rate lines, verbatim (23 consecutive one-second windows):

```
[tab5] fps=171 rpm=874
[tab5] fps=171 rpm=900
[tab5] fps=180 rpm=3116
[tab5] fps=259 rpm=7654
[tab5] fps=251 rpm=11401
[tab5] residue test 129x302: 0/38958 px differ from pristine dial
[tab5] fps=222 rpm=12000
[tab5] fps=234 rpm=8804
[tab5] fps=239 rpm=1528
[tab5] fps=170 rpm=896
[tab5] fps=171 rpm=902
[tab5] fps=172 rpm=2112
[tab5] fps=228 rpm=6312
[tab5] fps=244 rpm=10595
[tab5] fps=258 rpm=12000
[tab5] fps=237 rpm=10709
[tab5] fps=241 rpm=3104
[tab5] fps=175 rpm=940
[tab5] fps=171 rpm=915
[tab5] fps=170 rpm=1373
[tab5] fps=229 rpm=4976
[tab5] fps=233 rpm=9562
[tab5] fps=258 rpm=11990
```

**Observed fps range: 170 – 259** (min 170, max 259, mean 213.0 over 23
windows). Every window is well above the 60 fps target. The rpm column spans
874 → 12000: the capture covers idle jitter, two full sweeps to 12000 with their
holds and falls, and a third sweep in progress.

Per-frame cost from the same capture (mean/max): box restore
3,261 / 4,204 µs, needle draw 1,524 / 1,654 µs, needle box ≤ 320x320 px.

(One separate read that was opened mid-run showed a single `fps=0` window — the
port-open DTR reset drops the chip into boot inside that window, and the host
lost the boot lines. Captures started from boot always show the sequence above:
setup lines, then steady 170–260 fps.)

## Firmware-side self-checks (serial evidence)

- `dial sprite == panel: 64/64 samples match` — the pristine dial sprite is
  pixel-identical to what the panel holds at the same coordinates (8x8 sample
  grid), so the -12,-4 plate offset and the byte order are right.
- `residue test 129x302: 0/38958 px differ from pristine dial` — the firmware
  re-erases the box that is currently on screen and reads it back through the
  panel: zero pixels differ from the pristine dial. The needle leaves no
  residue.

## Why the frame path changed from the compile-only spec

Measured on this hardware (serial-printed microsecond timings):

| operation | time |
|---|---|
| `pushSprite` 712x712 (whole dial), sprite 2byte depth | 98,500 µs |
| `pushImage` 712x712, depths matched (`rgb565_t`) | 89,494 µs |
| `pushImage` 190x190, depths matched | 2,734 µs |
| `pushImage` 64x64, depths matched | 263 µs |
| `memcpy` PSRAM→PSRAM, 1,012 KB | 15,207 µs |

The DSI framebuffer behaves like ~11 MB/s for a 1 MB write (and ~26–38 MB/s for
small writes), so the spec-literal path is bandwidth-bound at **9 fps**
(copy 15.0 ms + draw 0.9 ms + push 98.4 ms ≈ 114.3 ms per frame); no code
reordering fixes that. Redrawing only the needle box (≤ 320x320 here) brings the
frame to ~4.8 ms, hence 170–259 fps. `DIAL_FULL_PUSH 1` still builds the exact
spec structure if the literal version is wanted (verified: it compiles clean at
813,036 B / 25%, and that structure is what measured 9 fps on this panel).

## Flash tooling

`~/tab5_dev/flash_tab5.sh` now takes an optional sketch name (default
`tab5_gauge_img`) and an optional port, in either order; a `/dev/...` argument
is taken as the port, anything else as the sketch. Defaults: first present
`/dev/ttyACM*`, sketch `tab5_gauge_img`. Per-sketch build dirs are kept separate
(`build_tab5` for the image sketch, `build_tab5_demo` for the demo) and it
compiles first if that dir is missing.

```
./flash_tab5.sh                          # image sketch, auto port
./flash_tab5.sh tab5_gauge_img           # -> build_tab5
./flash_tab5.sh tab5_gauge_demo          # -> build_tab5_demo
./flash_tab5.sh tab5_gauge_demo /dev/ttyACM1
MON=20 ./flash_tab5.sh tab5_gauge_demo   # tail boot log for 20 s
```

`bash -n` clean; both sketch paths resolved correctly in testing (bogus-port dry
run rejected with the attached-device list).

## Not claimed / caveats

- On-panel smoothness is the user's visual check. I did not look at the panel;
  everything above is firmware-side serial evidence.
- The loop runs 170–259 fps while the DSI panel refreshes at roughly 57–66 Hz
  (computed from the board's DPI clock and porch values: ST7121 ≈57 Hz,
  ST7123 ≈66 Hz, ILI9881C ≈64 Hz — the fitted panel variant was not reported
  over serial), so at most ~60 distinct images per second can be displayed. The
  serial number is rendering throughput (headroom above 60), not panel refresh.
- There is no vsync synchronisation in M5GFX for this panel (`Panel_DSI` has no
  scanline/wait API), so a box update can land mid-scanout. Only the needle box
  is rewritten, never the whole screen, so tearing is limited to that box.
- `arduino-cli monitor` returned immediately with no output on this port; the
  boot log and fps lines above were captured with `stty raw 115200` +
  `cat /dev/ttyACM1`. The script's monitor step inherits that limitation.

## Files

- Sketch: `~/tab5_dev/tab5_gauge_demo/tab5_gauge_demo.ino`
- Build: `~/tab5_dev/build_tab5_demo/` (`.ino.bin`, `.elf`, `.merged.bin`, …)
- Compile log: `~/tab5_dev/demo_compile.log`
- Flash log: `~/tab5_dev/demo_flash.log`
- Serial capture: `~/tab5_dev/demo_serial.log`, `~/tab5_dev/boot_capture.log`
- Flash script: `~/tab5_dev/flash_tab5.sh`
