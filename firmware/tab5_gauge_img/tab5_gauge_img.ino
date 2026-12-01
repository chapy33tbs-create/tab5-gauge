// tab5_gauge_img — provisional display build for M5Stack Tab5 (1280x720 landscape).
//
// Draws the finalised gauge design (embedded PNG, 269 KB) full-screen once at
// boot, then emits a serial heartbeat every 5 s so a later check can confirm
// the firmware runs on real hardware.
//
// No Wi-Fi, no OTA: this is the flash-and-look build.

#include <M5Unified.h>
#include "gauge_img_tab5.h"

static constexpr uint32_t HEARTBEAT_MS = 5000;

static uint32_t last_beat = 0;

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);

  Serial.begin(115200);
  Serial.println();
  Serial.println("[tab5] boot");

  M5.Display.setRotation(1);  // landscape: 1280x720
  M5.Display.setBrightness(200);

  Serial.printf("[tab5] panel %dx%d, png %u bytes\n",
                (int)M5.Display.width(), (int)M5.Display.height(),
                (unsigned)GAUGE_PNG_LEN);

  M5.Display.startWrite();
  M5.Display.drawPng(GAUGE_PNG, GAUGE_PNG_LEN, 0, 0);
  M5.Display.endWrite();

  Serial.println("[tab5] gauge drawn");

  last_beat = millis();
}

void loop() {
  M5.update();

  uint32_t now = millis();
  if (now - last_beat >= HEARTBEAT_MS) {
    last_beat = now;
    Serial.printf("[tab5] alive %lu\n", (unsigned long)now);
  }

  delay(10);
}
