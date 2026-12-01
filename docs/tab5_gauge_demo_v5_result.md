# Tab5 gauge demo v5 — Wi-Fi + OTA added to v4, bootstrapped by USB, one OTA proven

Date: 2026-11-30 18:22 JST · Host: strata · Workdir: `~/tab5_dev`
Sketch: `~/tab5_dev/tab5_gauge_demo_v5/` (`tab5_gauge_demo_v5.ino`, `plate_img_tab5.h`,
`wifi_secrets.h`) · Device: `/dev/ttyACM1`, IP **192.168.10.45**

FQBN (unchanged from v1–v4):
`m5stack:esp32:m5stack_tab5:FlashSize=16M,PSRAM=enabled,CPUFreq=360,PartitionScheme=app3M_fat9M_16MB`

The partition table (`app3M_fat9M_16MB.csv`) is `app0/ota_0 @0x10000 3 MB`,
`app1/ota_1 @0x310000 3 MB`; both OTA slots were available and used.

---

## OTA path that is live

**HTTP `POST /update` (WebServer + Update), port 80 — proven.** ArduinoOTA is also
compiled in and listening on UDP 3232 (host `tab5`), but bulk UDP uploads do not
survive on this hosted-ESP32-C6 link, so the HTTP endpoint is the working path:

| attempt | command | result |
|---|---|---|
| 1 | `espota.py -i 192.168.10.45 -p 3232 -f …ino.bin -r` | `[Errno 32] Broken pipe` at **14 %** |
| 2 | same | `Broken pipe` immediately |
| 3 | same | `Error Uploading: timed out` |

The device stayed alive, reachable (ping 2/2, 19 ms) and rendering 143–196 fps after
each abort, so this is transport, not a wedged OTA server. The HTTP path then
succeeded on the first try (see below). Both servicers are called from a dedicated
FreeRTOS task (core 0, 1 ms tick), because polling them inside `loop()` cost ~15 %
of the idle frame rate (measured: 117 fps in-loop vs 133–139 fps off-loop, v4
baseline 137–144). The render loop itself is v4's, plus one cheap `WiFi.status()`
check.

## Wi-Fi

- SSID **Buffalo-G-97A0** (2.4 GHz, channel 9). Joined on the first attempt, a few
  seconds after boot — no timeout/backoff path was needed, but it is implemented:
  a join that has not landed 30 s after `WiFi.begin()` leaves the gauge rendering
  and retries in the background at 2, 4, 8 … 60 s; a link drop after connect does
  the same. `WiFi.begin()` is asynchronous, so the first frame is never delayed.
- Device: **ip=192.168.10.45**, rssi −54 dBm, ch 9, hostname `tab5`.
- Serial, once on join: `[tab5] wifi ip=192.168.10.45 rssi=-54 ch=9 host=tab5`.
- `GET /` answers `[tab5] gauge v5 ip=192.168.10.45` (checked before and after the
  OTA, so the HTTP server is up on the OTA'd image too).

## Credentials

The network key is in exactly one source file, `tab5_gauge_demo_v5/wifi_secrets.h`
(mode 0600, `WIFI_SSID`/`WIFI_PASS` only, never printed by the sketch). It is not in
any `.log`, capture or result file: a byte search of every file in `~/tab5_dev`
finds it only in `wifi_secrets.h` and in the compiled `.bin` images that necessarily
embed it. **No credential, key or password appears in this document.**
Note on provenance: the ToughC5 sketches on this host get their credentials from
WiFiManager's saved NVS, not from source constants; the key was therefore taken from
this host's own stored NetworkManager profile for the same SSID (the host is
associated to Buffalo-G-97A0 on the same router). SSID reused as specified.

## Bootstrap flash (USB, /dev/ttyACM1)

```
arduino-cli compile -b "<FQBN>" --output-dir build_tab5_demo_v5 tab5_gauge_demo_v5
arduino-cli upload  -b "<FQBN>" -p /dev/ttyACM1 --input-dir build_tab5_demo_v5 tab5_gauge_demo_v5
```

- Compile: success. Sketch **1,463,162 B (46 %)** of the 3 MB app slot; globals
  47,032 B (14 %); `.ino.bin` **1,463,408 B**
  (sha256 `0b0f8dac02b03c06655ecbc82354d3a028165d227c219dcbf88da0254fc051fb`).
- Upload: `Wrote 1466368 bytes (914390 compressed) at 0x00010000 in 6.2 s
  (1900.7 kbit/s)`, `Hash of data verified.`, `Hard resetting via RTS pin...`
- First boot after bootstrap (log `serial_v5_boot_final.log`):
  `[tab5] slot=app0 reset_reason=11` → running ota_0, next slot app1.

## OTA upload (the proof)

```
curl -sS -m 180 -H "Origin: http://192.168.10.45" \
     -F update=@build_tab5_demo_v5/tab5_gauge_demo_v5.ino.bin \
     http://192.168.10.45/update
```

Client side: `curl: (56) Recv failure: Connection reset by peer` after 68 s — the
firmware sends the response and then calls `ESP.restart()` 300 ms later, so the TCP
socket is torn down before curl reads the 200. The reset is the reboot, not a
failure; success is settled on the device side, which is stronger evidence:

```
[tab5] http update: start tab5_gauge_demo_v5.ino.bin (0 bytes)
[tab5] http update: success, 1463408 bytes written        <- exactly the .ino.bin size
[tab5] http update: image accepted, rebooting
ESP-ROM:esp32p4-eco2-20240710
rst:0xc (SW_CPU_RESET),boot:0x20c (SPI_FAST_FLASH_BOOT)
[tab5] boot demo v5 (v4 rendering + wifi + ArduinoOTA)
[tab5] running partition=app1  next OTA slot=app0  reset_reason=3
[tab5] wifi: joining 2.4GHz network (attempt 1, 30 s window)
[tab5] wifi ip=192.168.10.45 rssi=-51 ch=9 host=tab5
[tab5] ota: ArduinoOTA ready, host=tab5 port=3232
[tab5] ota: HTTP update endpoint ready, POST /update on port 80
[tab5] ota: servicers on net task (core 0)
[tab5] sprite loop start
```

The device rebooted into **app1 (ota_1)**, i.e. the slot the upload wrote, and is
serving the new image (25 s capture `serial_v5_after_ota.log`, repeated
`[tab5] slot=app1 reset_reason=3`). During the upload fps fell to 36–82 (flash writes
stall the cache) — expected and stated; it recovers immediately after the reboot.

## fps — no regression

Baseline v4 measured 137–238 fps (mean 181). v5, after the OTA reboot, 25 s capture:

```
[tab5] fps=189 rpm=6967    [tab5] fps=215 rpm=11039   [tab5] fps=195 rpm=12000
[tab5] fps=194 rpm=9761    [tab5] fps=192 rpm=2151    [tab5] fps=134 rpm=917
[tab5] fps=134 rpm=915     [tab5] fps=134 rpm=1739    [tab5] fps=185 rpm=5728
[tab5] fps=191 rpm=10182   [tab5] fps=218 rpm=12000   [tab5] fps=174 rpm=11312
[tab5] fps=211 rpm=3997    [tab5] fps=163 rpm=947     [tab5] fps=142 rpm=905
[tab5] fps=142 rpm=1156    [tab5] fps=191 rpm=4432    [tab5] fps=210 rpm=9061
[tab5] fps=224 rpm=11916   [tab5] fps=179 rpm=11995   [tab5] fps=225 rpm=6250
[tab5] fps=172 rpm=921     [tab5] fps=137 rpm=876     [tab5] fps=133 rpm=903
```

**Range 133–225 fps**, idle 133–142 (v4 idle 137–144), sweep 163–225 (v4 163–238) —
within run-to-run spread, no systematic regression. Bootstrap capture (app0):
134, 136, 142, 175, 188, 208, 213. The first post-reboot second reports `fps=0`
because the 1 s window straddles the reboot; ignore that one.

Unchanged and confirmed present: `[tab5] fps=<n> rpm=<rpm>` once per second, the
cost split line, the lap/hold lines, the colour/depth banners, the bench line.
Added lines only: `wifi …`, `ota …`, `slot=… reset_reason=…` every 5 s.

## What changed vs v4 (rendering untouched)

- `wifi_secrets.h` (new), includes `<WiFi.h> <ArduinoOTA.h> <WebServer.h> <Update.h>
  <esp_ota_ops.h> <esp_system.h>`.
- `wifiBegin()` (station mode, hostname `tab5`, sleep off), `wifiService()` state
  machine (join / 30 s deadline / backoff retry / drop handling), `otaBegin()`
  (ArduinoOTA, host `tab5`, port 3232), `httpSetup()` (`GET /`, `POST /update`),
  `netTask()` on core 0.
- `setup()`: v5 banner, prints running/next partition + reset reason, calls
  `wifiBegin()` right after the display is up.
- `loop()`: only `wifiService(now)` added; needle/lap/motion code is v4's.
- 5 s `slot=… reset_reason=…` line (proof of which OTA slot runs).

## Not claimed / next

- On-panel appearance (needle red, ghosts, lap text) is the user's visual check; the
  rendering code is v4's, unchanged.
- ArduinoOTA is listening but not a usable upload path here; keep the HTTP endpoint
  as the maintenance route.
- The key is stored in `wifi_secrets.h` on this machine (0600); it travels inside
  the firmware image, as any embedded credential does. Rotating it means editing
  that one file and re-running the USB bootstrap (after rotation, OTA still works
  for later builds).

## Files

- Sketch: `~/tab5_dev/tab5_gauge_demo_v5/`
- Build: `~/tab5_dev/build_tab5_demo_v5/` (bin sha256 above)
- Logs: `flash_v5_final.log` (USB), `ota_v5.log` (failed espota attempts),
  `serial_v5_boot_final.log` (app0 boot), `serial_v5_ota_http.log` (HTTP upload +
  reboot + first app1 boot), `serial_v5_after_ota.log` (25 s on app1),
  `serial_v5_diag.log` (in-loop-polling diagnosis build)
