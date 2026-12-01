# tab5-gauge

M5Stack Tab5 (ESP32-P4 + ESP32-C6) 用 1280x720 タコメーターゲージの
ファームウェアと文字盤デザインスクリプト。

A 1280x720 tachometer gauge for the M5Stack Tab5: firmware demos
(Arduino / M5Unified / M5GFX) plus the code-drawn dial design scripts.

## Layout

- `firmware/` — Arduino sketches, one folder per version
  - `tab5_gauge_img` — v1: static full-screen dial image
  - `tab5_gauge_demo` — v2: animated needle demo (partial-update sprites)
  - `tab5_gauge_demo_v3` — v3: partial updates + live lap timer
  - `tab5_gauge_demo_v4` — v4: needle colour / lap text fixes
  - `tab5_gauge_demo_v5` — v5: Wi-Fi + OTA (HTTP /update and ArduinoOTA)
  - `tab5_gauge_demo_v6` — v6: chronometric-style stepped needle (experiment)
  - `tab5_gauge_demo_v7` — v7: Noto Sans Bold lap font (embedded VLW)
  - `tab5_gauge_demo_v8` — v8: smooth needle motion restored
  - `flash_tab5.sh` — USB flash helper
- `design/` — Python scripts that draw the dial (Pillow), and the final renders
- `docs/` — per-version build/flash/verification result notes and diffs
- `tools/` — `mkvlw.py`, VLW font converter used for the v7/v8 lap font

## Build environment

- arduino-cli 1.6.0, core `m5stack:esp32` 3.3.10
- M5Unified 0.3.0 / M5GFX 0.3.0
- FQBN (do not change — OTA partition layout depends on it):
  `m5stack:esp32:m5stack_tab5:FlashSize=16M,PSRAM=enabled,CPUFreq=360,PartitionScheme=app3M_fat9M_16MB`
- Display: 1280x720 landscape (`setRotation(1)`)

## Wi-Fi credentials

Sketches v5 and later include `wifi_secrets.h`, which is **not** in this
repository. Copy `wifi_secrets.h.example` to `wifi_secrets.h` in the sketch
folder and set your own 2.4 GHz SSID/password.

## Display rules

- Lap display: when a lap completes, the CURRENT LAP readout holds the
  finished lap time for 10 seconds before switching to the next lap's
  running count (timing continues underneath).
- The dial is drawn by code (measured tick calibration), not generated art.

## Operations (shared Tab5 device)

- Firmware writes to the physical Tab5 go through the strata gateway as
  jobs (category: platformio). Do not flash the device directly.
- Only versions committed to this repository may be flashed. The FQBN and
  partition scheme must not be changed (OTA breaks otherwise).
- Cloud-backend jobs from both users run in parallel; the gateway priority
  rule applies only to contention for the local inference server.
- Jobs that involve operating a PC desktop (GUI control) are always queued
  and run one at a time.
- After a flash, leave a result note in `docs/`; the device owner confirms
  the panel visually.
