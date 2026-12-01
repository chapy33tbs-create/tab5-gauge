# Tab5 gauge image — firmware build result

Date: 2026-11-29 · Host: strata · Workdir: `~/tab5_dev`
Status: **compiled and flash-ready. NOT flashed, NOT seen on a panel** — no Tab5
attached (no `/dev/ttyACM*`, no `/dev/ttyUSB*`, no Espressif device on lsusb).

## Core installed

- `arduino-cli` 1.6.0 (`/home/strata/.local/bin/arduino-cli`)
- Added board manager URL
  `https://static-cdn.m5stack.com/resource/arduino/package_m5stack_index.json`
- Installed **`m5stack:esp32` 3.3.10** (>= 3.2.2 as required; full download
  succeeded, ~25 min). The Espressif `esp32:esp32` 4.0.0 core was already
  present and also exposes a `m5stack_tab5` entry — **not used**.
- Libraries: M5Unified 0.3.0, M5GFX 0.3.0 (both already installed; M5GFX has
  `board_M5Tab5` at 720x1280 native, so `setRotation(1)` = 1280x720 landscape).

No fallback to the generic ESP32P4 Dev Module was needed.

## FQBN used (dedicated M5Tab5 entry)

```
m5stack:esp32:m5stack_tab5:FlashSize=16M,PSRAM=enabled,CPUFreq=360,PartitionScheme=app3M_fat9M_16MB
```

All four options were passed explicitly; every one matched the board entry's
default, so there is no ambiguity about what was built. Confirmed in the
generated `sdkconfig`: `CONFIG_SPIRAM=y`, `CONFIG_SPIRAM_SPEED=200`,
`CONFIG_ESPTOOLPY_FLASHSIZE="16MB"`, `CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ=360`.
PSRAM is on — the framebuffer path is the enabled one.

Partition table in the build (`app3M_fat9M_16MB`):

```
nvs        0x9000    16 KB
otadata    0xE000     8 KB
app0       0x10000    3.00 MB   (OTA_0)
app1       0x310000   3.00 MB   (OTA_1)
ffat       0x610000   9.88 MB
coredump   0xFF0000   64 KB
```

## Sketch

`~/tab5_dev/tab5_gauge_img/tab5_gauge_img.ino` (+ `gauge_img_tab5.h` copied in).

- `M5.begin(M5.config())`, `M5.Display.setRotation(1)`, brightness 200.
- Draws the PNG once, full-screen: `M5.Display.drawPng(GAUGE_PNG, GAUGE_PNG_LEN, 0, 0)`
  inside `startWrite()/endWrite()`.
- `loop()`: `M5.update()`; every 5000 ms prints `[tab5] alive <millis>`.
- Boot lines for the later on-device check:
  `[tab5] boot`, `[tab5] panel 1280x720, png 269076 bytes`, `[tab5] gauge drawn`.
- No Wi-Fi, no OTA.

## Compile result

```
最大3145728バイトのフラッシュメモリのうち、スケッチが805752バイト（25%）を使っています。
最大327680バイトのRAMのうち、グローバル変数が27368バイト（8%）を使っていて、
ローカル変数で300312バイト使うことができます。
```

- Result: **success**, exit 0, ~27 s.
- Binary: **805,752 bytes used (25%) of the 3,145,728-byte app0 partition**;
  `.ino.bin` on disk is 806,016 bytes. Peak RAM globals 27,368 B (8%), leaving
  300,312 B for locals.
- Artifacts in `~/tab5_dev/build_tab5/`: `.ino.bin`, `.ino.bootloader.bin`,
  `.ino.partitions.bin`, `.ino.elf`, `.ino.merged.bin` (16 MB full-chip image).

### Image really is inside the binary

Checked the app binary directly, not just the source:

- PNG signature (`89 50 4E 47 0D 0A 1A 0A`) at offset **50,984**
- IHDR reports **1280 x 720**
- `IEND` present; signature→`IEND` span = **269,076 bytes**, exactly
  `GAUGE_PNG_LEN`

## Flashing

`~/tab5_dev/flash_tab5.sh [port]` (default `/dev/ttyACM0`, chmod +x, `bash -n`
clean). It resolves esptool, preflights the chip with
`esptool --chip esp32p4 ... flash-id`, then
`arduino-cli upload -b "$FQBN" -p "$PORT" --input-dir build_tab5 tab5_gauge_img`,
then tails the boot log. It compiles first if `build_tab5/` is missing.

Procedure at the device:

1. Connect the Tab5 USB-C (data) cable to strata.
2. **Hold Reset ~2 s until the internal green LED rapid-blinks** — that is
   download mode. Release.
3. Run `~/tab5_dev/flash_tab5.sh /dev/ttyACM0` (use the port it lists if
   different).
4. Expect repeated `[tab5] alive <ms>` lines every 5 s and the gauge filling
   the panel in landscape.

Dry run with no device gave the intended clean failure: "port /dev/ttyACM0 is
not present ... (none)".

## Unverified (no device attached)

- Nothing was uploaded; the ROM-loader handshake, PSRAM init at runtime,
  1280x720 panel orientation, brightness level and the 5 s heartbeat have all
  **not** been observed.
- The actual serial device node / USB CDC naming on Tab5 is assumed
  (`/dev/ttyACM0`); the `USBMode=hwcdc` board default means the port may
  re-enumerate after an upload, which could need the monitor to be re-run on
  the new node.
- The Reset-hold/LED download-mode sequence is per the documented procedure,
  not confirmed on hardware.
- `FlashMode` came out as `dio` in sdkconfig (board entry's choice, not set by
  me); harmless for this build but noted rather than "fixed".
