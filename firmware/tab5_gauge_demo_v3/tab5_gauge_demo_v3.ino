// tab5_gauge_demo_v3 — Tab5 (1280x720) needle demo with PARTIAL (dirty-rect)
// updates + a running lap timer on the plate's lap panel.
//
// v2 pushed a full 712x712 dial sprite every frame (~1.0 MB/frame) and measured
// 9 fps on hardware. v3 keeps the same pristine dial canvas but per frame:
//   1. compute the needle polygon+hub bbox for the previous angle and the
//      current angle, union them (+6 px margin), clip to the dial canvas,
//   2. copy ONLY that rect out of the pristine canvas into a staging buffer
//      (row-wise memcpy, so the staging canvas is exactly w x h),
//   3. draw needle + hub into the staging canvas (offset by -rect origin),
//   4. push ONLY that rect to the panel.
// The lap readout is redrawn the same way: one fixed lap rect, restored from a
// pristine lap canvas, pushed only when the text actually changes (10 Hz).
//
// Serial, once per second: "[tab5] fps=<n> rpm=<rpm>"

#include <M5Unified.h>
#include <math.h>
#include <esp_heap_caps.h>
#include "plate_img_tab5.h"

// ---- dial sprite geometry -------------------------------------------------
static constexpr int32_t DIAL_W = 712;
static constexpr int32_t DIAL_H = 712;
static constexpr int32_t DIAL_X = 12;   // sprite origin on screen
static constexpr int32_t DIAL_Y = 4;
static constexpr float   CX     = 356.0f;  // dial centre, sprite coords
static constexpr float   CY     = 356.0f;

// ---- needle geometry ------------------------------------------------------
static constexpr float TIP_R     = 260.0f;
static constexpr float TAIL_R    = 54.0f;
static constexpr float BASE_HALF = 9.5f;
static constexpr float TIP_HALF  = 1.5f;
static constexpr float HUB_R     = 31.0f;
static constexpr float DOT_R     = 5.0f;

// ---- rpm -> angle calibration (measured from the reference dial) ----------
// phi in degrees, clockwise from 12 o'clock.
struct CalPoint { float rpm; float phi; };
static const CalPoint CAL[] = {
  {     0.0f, 134.4f },
  {  3000.0f, 156.0f },
  {  4000.0f, 182.4f },
  {  5000.0f, 208.6f },
  {  6000.0f, 234.1f },
  {  7000.0f, 258.8f },
  {  8000.0f, 283.2f },
  {  9000.0f, 307.9f },
  { 10000.0f, 333.6f },
  { 11000.0f, 359.8f },
  { 12000.0f, 385.0f },
};
static constexpr int CAL_N = sizeof(CAL) / sizeof(CAL[0]);

// ---- motion schedule (ms) -------------------------------------------------
static constexpr uint32_t T_IDLE  = 2000;
static constexpr uint32_t T_SWEEP = 3500;
static constexpr uint32_t T_HOLD  = 800;
static constexpr uint32_t T_FALL  = 2000;
static constexpr uint32_t T_TOTAL = T_IDLE + T_SWEEP + T_HOLD + T_FALL;

static constexpr float RPM_IDLE = 900.0f;
static constexpr float RPM_MAX  = 12000.0f;

// ---- lap panel rect on the plate (satin-silver panel, lower right) --------
// Covers the big CURRENT LAP digits (plate y 362..435, x 804..1196) and the
// blank silver band under them (y 440..480) where LAST LAP is drawn. Stops
// above the BEST row (starts y 486).
static constexpr int32_t LAP_X = 796;
static constexpr int32_t LAP_Y = 350;
static constexpr int32_t LAP_W = 418;
static constexpr int32_t LAP_H = 132;

// within the lap sprite
static constexpr int32_t LAP_CUR_TOP = 8;    // top of the big-digit band
static constexpr int32_t LAP_CUR_H   = 74;   // big-digit band height
static constexpr int32_t LAP_LAST_TOP = 88;  // LAST LAP line band

// ---- staging (dirty rect) limits -----------------------------------------
// Widest possible needle bbox is |260*sin|+|9.5*cos| <= ~260.2 px either side
// of the centre, so the union of two angles can never exceed ~521 px + margin.
static constexpr int32_t STAGE_MAX = 560;

// ---- globals --------------------------------------------------------------
static M5Canvas dial(&M5.Display);      // pristine dial (plate pixels only)
static M5Canvas stage(&M5.Display);     // wraps stageBuf, resized per frame
static uint16_t* stageBuf = nullptr;

static M5Canvas lapP(&M5.Display);      // pristine copy of the lap rect
static M5Canvas lapW(&M5.Display);      // working copy of the lap rect

static uint16_t c_needle, c_hub_fill, c_hub_ring, c_hub_dot;
static uint16_t c_text, c_text_dim;

static uint32_t phase_start = 0;
static uint32_t frame_count = 0;
static uint32_t fps_window_start = 0;
static uint32_t us_copy = 0, us_draw = 0, us_push = 0;
static uint32_t px_pushed = 0;
static uint32_t rect_sum = 0, rect_max = 0, rect_n = 0;
static bool     bench_done = false;
static float    last_rpm = RPM_IDLE;

static bool     have_prev = false;
static float    prev_phi  = 0.0f;
static int32_t  needle_x = 0, needle_y = 0, needle_w = 0, needle_h = 0;  // last pushed rect

// lap timer state
static const lgfx::IFont* f_cur = nullptr;   // big CURRENT LAP font
static const lgfx::IFont* f_sml = nullptr;   // LAST LAP font
static uint32_t lap_start_ms   = 0;          // start of the lap being timed
static uint32_t lap_dur_ms     = 30000;      // this lap's nominal duration
static uint32_t last_lap_ms    = 0;          // last completed lap time
static bool     have_last      = false;
static uint32_t hold_until_ms  = 0;          // >now while the hold is active
static uint32_t hold_val_ms    = 0;          // value frozen during the hold
static bool     lap_shown_hold = false;      // hold state of the last draw
static uint32_t last_tick_ms   = 0;
static char     cur_drawn[16]  = {0};
static char     last_drawn[20] = {0};
static bool     lap_force      = true;
static uint32_t lap_draws      = 0;
static int      lap_index      = 0;

static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((uint16_t)(r & 0xF8) << 8) | ((uint16_t)(g & 0xFC) << 3) | (b >> 3));
}

static float rpmToPhi(float rpm) {
  if (rpm <= CAL[0].rpm) return CAL[0].phi;
  for (int i = 1; i < CAL_N; ++i) {
    if (rpm <= CAL[i].rpm) {
      const CalPoint &a = CAL[i - 1];
      const CalPoint &b = CAL[i];
      float t = (rpm - a.rpm) / (b.rpm - a.rpm);
      return a.phi + t * (b.phi - a.phi);
    }
  }
  return CAL[CAL_N - 1].phi;
}

static inline float smoothstep(float t) {
  if (t <= 0.0f) return 0.0f;
  if (t >= 1.0f) return 1.0f;
  return t * t * (3.0f - 2.0f * t);
}

// Demo motion: idle jitter -> sweep -> hold -> fall, repeat.
static float motionRpm(uint32_t now) {
  uint32_t t = (now - phase_start) % T_TOTAL;

  if (t < T_IDLE) {
    float s = sinf((float)t * 0.0051f) + 0.6f * sinf((float)t * 0.0017f + 1.3f);
    return RPM_IDLE + 30.0f * s;
  }
  t -= T_IDLE;
  if (t < T_SWEEP) {
    float k = smoothstep((float)t / (float)T_SWEEP);
    return RPM_IDLE + (RPM_MAX - RPM_IDLE) * k;
  }
  t -= T_SWEEP;
  if (t < T_HOLD) {
    return RPM_MAX;
  }
  t -= T_HOLD;
  {
    float k = smoothstep((float)t / (float)T_FALL);
    return RPM_MAX + (RPM_IDLE - RPM_MAX) * k;
  }
}

// Needle polygon + hub bounding box for one angle, dial coords, no margin.
static void needleBBox(float phi_deg, int32_t &bx0, int32_t &by0, int32_t &bx1, int32_t &by1) {
  const float rad = phi_deg * (float)M_PI / 180.0f;
  const float s  = sinf(rad);
  const float co = cosf(rad);
  const float px = co, py = s;   // perpendicular unit vector

  const float tipx  = CX + TIP_R  * s;
  const float tipy  = CY - TIP_R  * co;
  const float tailx = CX - TAIL_R * s;
  const float taily = CY + TAIL_R * co;

  float xs[4] = { tailx + BASE_HALF * px, tailx - BASE_HALF * px,
                  tipx  + TIP_HALF  * px, tipx  - TIP_HALF  * px };
  float ys[4] = { taily + BASE_HALF * py, taily - BASE_HALF * py,
                  tipy  + TIP_HALF  * py, tipy  - TIP_HALF  * py };

  float x0 = xs[0], x1 = xs[0], y0 = ys[0], y1 = ys[0];
  for (int i = 1; i < 4; ++i) {
    if (xs[i] < x0) x0 = xs[i];
    if (xs[i] > x1) x1 = xs[i];
    if (ys[i] < y0) y0 = ys[i];
    if (ys[i] > y1) y1 = ys[i];
  }
  // hub circle
  if (CX - HUB_R < x0) x0 = CX - HUB_R;
  if (CX + HUB_R > x1) x1 = CX + HUB_R;
  if (CY - HUB_R < y0) y0 = CY - HUB_R;
  if (CY + HUB_R > y1) y1 = CY + HUB_R;

  bx0 = (int32_t)floorf(x0); by0 = (int32_t)floorf(y0);
  bx1 = (int32_t)ceilf(x1);  by1 = (int32_t)ceilf(y1);
}

// Needle + hub into a canvas, translated by (ox, oy).
static void drawNeedle(M5Canvas &c, float phi_deg, int32_t ox, int32_t oy) {
  const float rad = phi_deg * (float)M_PI / 180.0f;
  const float s  = sinf(rad);
  const float co = cosf(rad);

  const float px = co, py = s;

  c.setColor(c_needle);   // v2 relied on the inherited colour (= hub dot grey)

  const float tipx  = CX + TIP_R  * s;
  const float tipy  = CY - TIP_R  * co;
  const float tailx = CX - TAIL_R * s;
  const float taily = CY + TAIL_R * co;

  const float blx = tailx + BASE_HALF * px, bly = taily + BASE_HALF * py;
  const float brx = tailx - BASE_HALF * px, bry = taily - BASE_HALF * py;
  const float tlx = tipx  + TIP_HALF  * px, tly = tipy  + TIP_HALF  * py;
  const float trx = tipx  - TIP_HALF  * px, try_ = tipy - TIP_HALF  * py;

  c.fillTriangle((int32_t)blx + ox, (int32_t)bly + oy,
                 (int32_t)brx + ox, (int32_t)bry + oy,
                 (int32_t)trx + ox, (int32_t)try_ + oy);
  c.fillTriangle((int32_t)blx + ox, (int32_t)bly + oy,
                 (int32_t)trx + ox, (int32_t)try_ + oy,
                 (int32_t)tlx + ox, (int32_t)tly + oy);

  const int32_t cx = (int32_t)CX + ox, cy = (int32_t)CY + oy;
  c.fillCircle(cx, cy, (int32_t)HUB_R, c_hub_fill);
  c.drawCircle(cx, cy, (int32_t)HUB_R,     c_hub_ring);
  c.drawCircle(cx, cy, (int32_t)HUB_R - 1, c_hub_ring);
  c.fillCircle(cx, cy, (int32_t)DOT_R, c_hub_dot);
}

// ---- lap timer ------------------------------------------------------------
static inline uint32_t lapJitter() {   // 30 s +- 0.4 s
  return 29600u + (esp_random() % 801u);
}

static void fmtLap(char *out, size_t n, uint32_t ms) {
  uint32_t m = ms / 60000u;
  uint32_t r = ms % 60000u;
  snprintf(out, n, "%u:%04.1f", (unsigned)m, (double)(r / 1000.0));
}

// Called every 100 ms: advance the demo lap timing (millis based, independent
// of the needle loop) and repaint the lap rect only if its text changed.
static void lapTick(uint32_t now) {
  if ((uint32_t)(now - lap_start_ms) >= lap_dur_ms) {
    uint32_t done = now - lap_start_ms;
    last_lap_ms = done;
    have_last = true;
    lap_start_ms += lap_dur_ms;        // next lap has been running underneath
    lap_dur_ms = lapJitter();
    hold_val_ms = done;
    hold_until_ms = now + 10000u;      // 10 s hold rule
    ++lap_index;
    Serial.printf("[tab5] lap %d done %u ms -> CURRENT holds %.1fs, LAST updated\n",
                  lap_index, (unsigned)done, (double)(done / 1000.0));
  }

  bool holding = (int32_t)(hold_until_ms - now) > 0;
  if (lap_shown_hold && !holding) {
    Serial.printf("[tab5] hold end (10 s) -> CURRENT resumes at %.1fs of lap %d\n",
                  (double)((now - lap_start_ms) / 1000.0), lap_index + 1);
  }
  uint32_t cur_ms = holding ? hold_val_ms : (now - lap_start_ms);

  char cur[16], last[20];
  fmtLap(cur, sizeof(cur), cur_ms);
  if (have_last) {
    char t[12];
    fmtLap(t, sizeof(t), last_lap_ms);
    snprintf(last, sizeof(last), "LAST %s", t);
  } else {
    snprintf(last, sizeof(last), "LAST --:--.-");
  }

  if (!lap_force && !strcmp(cur, cur_drawn) && !strcmp(last, last_drawn)
      && holding == lap_shown_hold) {
    return;                            // content unchanged: no traffic
  }

  // restore the rect from the pristine plate pixels, then draw the text
  memcpy(lapW.getBuffer(), lapP.getBuffer(), (size_t)LAP_W * LAP_H * 2);

  lapW.setFont(f_cur);
  lapW.setTextColor(c_text);
  int32_t h = lapW.fontHeight();
  int32_t ytop = LAP_CUR_TOP + (LAP_CUR_H - h) / 2;
  if (ytop < LAP_CUR_TOP) ytop = LAP_CUR_TOP;
  if (ytop + h > LAP_LAST_TOP - 2) ytop = LAP_LAST_TOP - 2 - h;   // keep LAST clear
  lapW.drawString(cur, 8, ytop);

  lapW.setFont(f_sml);
  int32_t lx = 8;
  lapW.setTextColor(c_text_dim);
  lapW.drawString("LAST", lx, LAP_LAST_TOP);
  lx += lapW.textWidth("LAST ");
  lapW.setTextColor(c_text);
  lapW.drawString(last + 5, lx, LAP_LAST_TOP);   // skip "LAST "

  lapW.pushSprite(LAP_X, LAP_Y);

  strncpy(cur_drawn, cur, sizeof(cur_drawn) - 1);
  strncpy(last_drawn, last, sizeof(last_drawn) - 1);
  lap_shown_hold = holding;
  lap_force = false;
  ++lap_draws;
}

// ---- debug: dump a 16bpp buffer as hex over serial (verify what is drawn) --
// Send 'D' over serial for the lap rect, 'N' for the last needle rect.
static void dumpBuf(const char *tag, const uint16_t *buf,
                    int32_t w, int32_t h, int32_t ox, int32_t oy) {
  static char line[2400];
  Serial.printf("@%s %ld %ld %ld %ld\n", tag, (long)w, (long)h, (long)ox, (long)oy);
  for (int32_t r = 0; r < h; ++r) {
    const uint16_t *p = buf + (size_t)r * w;
    int32_t n = 0;
    for (int32_t c = 0; c < w; ++c, ++p) {
      static const char hx[] = "0123456789abcdef";
      uint16_t v = *p;
      line[n++] = hx[(v >> 12) & 0xF];
      line[n++] = hx[(v >> 8) & 0xF];
      line[n++] = hx[(v >> 4) & 0xF];
      line[n++] = hx[v & 0xF];
    }
    line[n++] = '\n';
    Serial.write((const uint8_t*)line, n);
  }
  Serial.printf("@end %s\n", tag);
}

static void serialCmds() {
  while (Serial.available()) {
    int ch = Serial.read();
    if (ch == 'D') {
      lap_force = true;
      lapTick(millis());
      dumpBuf("lap", (const uint16_t*)lapW.getBuffer(), LAP_W, LAP_H, LAP_X, LAP_Y);
    } else if (ch == 'N') {
      stage.setBuffer(stageBuf, needle_w, needle_h, 16);
      dumpBuf("needle", stageBuf, needle_w, needle_h, needle_x, needle_y);
    }
  }
}

static void benchPush() {
  uint32_t t;
  static M5Canvas sb(&M5.Display);
  sb.setColorDepth(lgfx::rgb565_nonswapped);
  if (!sb.createSprite(712, 712)) { Serial.println("[bench] alloc failed"); return; }
  sb.fillScreen(TFT_RED);

  t = micros(); M5.Display.pushImage(12, 4, 712, 712, (const lgfx::rgb565_t*)sb.getBuffer());
  t = micros() - t;
  Serial.printf("[bench] full 712x712 push (v2 per frame) %lu us\n", (unsigned long)t);

  t = micros(); M5.Display.pushImage(300, 300, 190, 190, (const lgfx::rgb565_t*)sb.getBuffer());
  t = micros() - t;
  Serial.printf("[bench] 190x190 push                  %lu us\n", (unsigned long)t);

  t = micros(); M5.Display.pushImage(300, 300, 64, 64, (const lgfx::rgb565_t*)sb.getBuffer());
  t = micros() - t;
  Serial.printf("[bench] 64x64 push                    %lu us\n", (unsigned long)t);

  sb.deleteSprite();
  M5.Display.fillRect(0, 0, 1280, 720, TFT_BLACK);
  M5.Display.startWrite();
  M5.Display.drawPng(PLATE_PNG, PLATE_PNG_LEN, 0, 0);
  M5.Display.endWrite();
  have_prev = false;      // full needle next frame
  lap_force = true;       // repaint the lap rect
}

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);

  Serial.begin(115200);
  Serial.println();
  Serial.println("[tab5] boot demo v3 (partial update + lap timer)");
  Serial.flush();

  M5.Display.setRotation(1);          // 1280x720 landscape
  M5.Display.setBrightness(200);

  c_needle   = rgb565(232, 52, 44);
  c_hub_fill = rgb565(34, 35, 39);
  c_hub_ring = rgb565(96, 99, 105);
  c_hub_dot  = rgb565(150, 153, 158);
  c_text     = rgb565(26, 27, 30);    // charcoal, matches the plate digits
  c_text_dim = rgb565(96, 99, 105);   // label grey from the plate

  Serial.printf("[tab5] panel %dx%d png %u bytes\n",
                (int)M5.Display.width(), (int)M5.Display.height(),
                (unsigned)PLATE_PNG_LEN);

  M5.Display.startWrite();
  M5.Display.drawPng(PLATE_PNG, PLATE_PNG_LEN, 0, 0);
  M5.Display.endWrite();

  dial.setColorDepth(16);
  bool okD = dial.createSprite(DIAL_W, DIAL_H);
  stageBuf = (uint16_t*)heap_caps_malloc((size_t)STAGE_MAX * STAGE_MAX * 2, MALLOC_CAP_SPIRAM);

  lapP.setColorDepth(16);
  lapW.setColorDepth(16);
  bool okP = lapP.createSprite(LAP_W, LAP_H);
  bool okW = lapW.createSprite(LAP_W, LAP_H);

  Serial.printf("[tab5] dial sprite %s, stage buf %s (%d x %d), lap sprites %s\n",
                okD ? "ok" : "FAILED", stageBuf ? "ok" : "FAILED", STAGE_MAX, STAGE_MAX,
                (okP && okW) ? "ok" : "FAILED");
  Serial.printf("[tab5] heap=%u psramHeap=%u\n",
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
  if (!okD || !stageBuf || !okP || !okW) {
    Serial.println("[tab5] aborting: allocation failed");
    for (;;) { delay(1000); }
  }

  dial.fillSprite(TFT_BLACK);
  dial.drawPng(PLATE_PNG, PLATE_PNG_LEN, -DIAL_X, -DIAL_Y);

  lapP.fillSprite(TFT_BLACK);
  lapP.drawPng(PLATE_PNG, PLATE_PNG_LEN, -LAP_X, -LAP_Y);

  // Erase the plate's static "0:47.382" digits: refill the big-digit band with
  // silver taken from the clean rows below it. The panel texture is brushed
  // noise (per-pixel sigma ~15 of 174), so a row-repeat is indistinguishable at
  // panel distance, and the running time replaces it exactly where it was.
  {
    uint16_t *buf = (uint16_t*)lapP.getBuffer();
    const int32_t src_rows = LAP_H - LAP_LAST_TOP;
    for (int32_t y = LAP_CUR_TOP - 4; y < LAP_LAST_TOP; ++y) {
      int32_t sy = LAP_LAST_TOP + ((y - (LAP_CUR_TOP - 4)) % src_rows);
      memcpy(buf + (size_t)y * LAP_W, buf + (size_t)sy * LAP_W, (size_t)LAP_W * 2);
    }
  }
  memcpy(lapW.getBuffer(), lapP.getBuffer(), (size_t)LAP_W * LAP_H * 2);

  // pick the biggest digit font that still fits the big-digit band
  const lgfx::IFont* cands[] = { &fonts::DejaVu72, &fonts::DejaVu56,
                                 &fonts::DejaVu40, &fonts::Font8 };
  for (auto *f : cands) {
    lapW.setFont(f);
    Serial.printf("[tab5] font h=%d w(\"0:00.0\")=%d\n",
                  (int)lapW.fontHeight(), (int)lapW.textWidth("0:00.0"));
    if (!f_cur && lapW.fontHeight() <= LAP_CUR_H + 2 &&
        lapW.textWidth("0:00.0") <= LAP_W - 24) {
      f_cur = f;
    }
  }
  if (!f_cur) f_cur = &fonts::DejaVu40;
  f_sml = &fonts::DejaVu24;
  lapW.setFont(f_cur);
  int32_t hCur = lapW.fontHeight();
  lapW.setFont(f_sml);
  int32_t hSml = lapW.fontHeight();
  Serial.printf("[tab5] lap fonts: current h=%d last h=%d\n", (int)hCur, (int)hSml);

  phase_start = millis();
  fps_window_start = millis();
  frame_count = 0;
  lap_start_ms = millis();
  lap_dur_ms = lapJitter();
  last_tick_ms = millis();

  Serial.println("[tab5] sprite loop start");
}

void loop() {
  uint32_t now = millis();

  if (!bench_done && now > 2500) { bench_done = true; benchPush(); return; }

  // ---- needle: dirty-rect update ----
  last_rpm = motionRpm(now);
  float phi = rpmToPhi(last_rpm);

  int32_t x0, y0, x1, y1, px0, py0, px1, py1;
  needleBBox(phi, x0, y0, x1, y1);
  if (have_prev) {
    needleBBox(prev_phi, px0, py0, px1, py1);
    if (px0 < x0) x0 = px0;
    if (py0 < y0) y0 = py0;
    if (px1 > x1) x1 = px1;
    if (py1 > y1) y1 = py1;
  }

  const int32_t MARGIN = 6;
  x0 -= MARGIN; y0 -= MARGIN; x1 += MARGIN; y1 += MARGIN;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > DIAL_W - 1) x1 = DIAL_W - 1;
  if (y1 > DIAL_H - 1) y1 = DIAL_H - 1;

  int32_t w = x1 - x0 + 1;
  int32_t h = y1 - y0 + 1;
  if (w > STAGE_MAX) w = STAGE_MAX;
  if (h > STAGE_MAX) h = STAGE_MAX;

  uint32_t t0 = micros();
  // restore only this rect from the pristine canvas
  {
    const uint16_t *src = (const uint16_t*)dial.getBuffer();
    uint16_t *dst = stageBuf;
    const size_t bytes = (size_t)w * 2;
    for (int32_t r = 0; r < h; ++r) {
      memcpy(dst + (size_t)r * w, src + (size_t)(y0 + r) * DIAL_W + x0, bytes);
    }
  }
  stage.setBuffer(stageBuf, w, h, 16);
  uint32_t t1 = micros();

  drawNeedle(stage, phi, -x0, -y0);
  uint32_t t2 = micros();

  stage.pushSprite(DIAL_X + x0, DIAL_Y + y0);
  uint32_t t3 = micros();

  needle_x = x0; needle_y = y0; needle_w = w; needle_h = h;
  prev_phi = phi;
  have_prev = true;

  us_copy += t1 - t0;
  us_draw += t2 - t1;
  us_push += t3 - t2;
  px_pushed += (uint32_t)w * h;
  rect_sum += (uint32_t)w * h;
  if ((uint32_t)w * h > rect_max) rect_max = (uint32_t)w * h;
  ++rect_n;
  ++frame_count;

  // ---- lap timer: 10 Hz, independent of the needle rate ----
  if ((uint32_t)(now - last_tick_ms) >= 100u) {
    last_tick_ms += 100u;
    if ((uint32_t)(now - last_tick_ms) >= 100u) last_tick_ms = now;  // no catch-up storm
    lapTick(now);
  }

  serialCmds();

  // ---- once per second: fps + rpm, plus cost split ----
  uint32_t elapsed = now - fps_window_start;
  if (elapsed >= 1000) {
    float fps = (float)frame_count * 1000.0f / (float)elapsed;
    Serial.printf("[tab5] fps=%d rpm=%d\n", (int)(fps + 0.5f), (int)last_rpm);
    uint32_t n = frame_count ? frame_count : 1;
    Serial.printf("[tab5] cost us/frame rect=%lu draw=%lu push=%lu  rect px avg=%lu max=%lu  kbytes/s=%lu  lapdraws=%lu\n",
                  (unsigned long)(us_copy / n), (unsigned long)(us_draw / n),
                  (unsigned long)(us_push / n),
                  (unsigned long)(rect_sum / n), (unsigned long)rect_max,
                  (unsigned long)((uint64_t)px_pushed * 2 * 1000 / elapsed / 1024),
                  (unsigned long)lap_draws);
    frame_count = 0;
    us_copy = us_draw = us_push = 0;
    px_pushed = rect_sum = 0;
    rect_max = 0;
    fps_window_start = now;
  }
}
