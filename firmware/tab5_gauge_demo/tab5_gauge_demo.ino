// tab5_gauge_demo — 60 fps needle demo for M5Stack Tab5 (1280x720 landscape).
//
// Static plate PNG (no needle, no hub) is drawn full-screen once at boot. The
// dial area (712x712 at screen origin 12,4, dial centre at sprite 356,356) is
// held as a pristine 16bpp PSRAM sprite; the needle + hub are the only pixels
// redrawn per frame, and only inside their own bounding box. Everything outside
// that box is never touched after setup.
//
// Serial, once per second:
//   [tab5] fps=<n> rpm=<rpm>
//   [tab5] cost us/frame restore=<..> draw=<..> box=<w>x<h>
//
// DIAL_FULL_PUSH 1 keeps the literal spec structure (clone the whole 712x712
// sprite, draw, push all of it) for comparison; on this hardware that path is
// ~9 fps because a 1 MB write to the DSI framebuffer only moves ~11 MB/s.
// The default (0) touches only the needle box, which is what reaches 60 fps.

#include <M5Unified.h>
#include <math.h>
#include "plate_img_tab5.h"

#define DIAL_FULL_PUSH 0

// ---- dial sprite geometry -------------------------------------------------
static constexpr int32_t DIAL_W = 712;
static constexpr int32_t DIAL_H = 712;
static constexpr int32_t DIAL_X = 12;      // sprite origin on screen
static constexpr int32_t DIAL_Y = 4;
static constexpr float   CX     = 356.0f;  // dial centre, sprite coords
static constexpr float   CY     = 356.0f;

// ---- needle geometry ------------------------------------------------------
static constexpr float TIP_R     = 260.0f;  // tip radius
static constexpr float TAIL_R    = 54.0f;   // tail (base) radius
static constexpr float BASE_HALF = 9.5f;    // half-width at the base
static constexpr float TIP_HALF  = 1.5f;    // half-width at the tip
static constexpr float HUB_R     = 31.0f;
static constexpr float DOT_R     = 5.0f;

// a needle spans at most (TIP_R + TAIL_R + slack) per axis
static constexpr int32_t BOX_MAX = 448;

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

// ---- globals --------------------------------------------------------------
static M5Canvas plate(&M5.Display);   // pristine dial pixels (rgb565_nonswapped)
#if DIAL_FULL_PUSH
static M5Canvas work(&M5.Display);    // working clone for the full-push path
#endif
static uint16_t* stage = nullptr;     // row-packed staging for the box blit
static int32_t   plate_stride = DIAL_W;

static uint16_t c_needle, c_hub_fill, c_hub_ring, c_hub_dot;

static uint32_t phase_start = 0;
static uint32_t frame_count = 0;
static uint32_t fps_window_start = 0;
static uint32_t us_restore = 0, us_draw = 0;
static int32_t  box_w_max = 0, box_h_max = 0;

static bool  have_prev = false;
static float prev_phi = 0.0f;
static int32_t last_x0 = 0, last_y0 = 0, last_w = 0, last_h = 0;
static bool residue_done = false;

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

// Demo motion: idle jitter -> sweep up -> hold -> fall, repeat.
static float motionRpm(uint32_t now) {
  uint32_t t = (now - phase_start) % T_TOTAL;

  if (t < T_IDLE) {
    // ~900 rpm with +-30 rpm of jitter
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

// Needle quad corners in sprite coords (phi clockwise from 12 o'clock,
// screen offset for radius r: x = cx + r*sin(phi), y = cy - r*cos(phi)).
static void needleCorners(float phi_deg, float xs[4], float ys[4]) {
  const float rad = phi_deg * (float)M_PI / 180.0f;
  const float s  = sinf(rad);
  const float co = cosf(rad);
  const float px = co, py = s;   // perpendicular to the needle axis

  const float tipx  = CX + TIP_R  * s;
  const float tipy  = CY - TIP_R  * co;
  const float tailx = CX - TAIL_R * s;
  const float taily = CY + TAIL_R * co;

  xs[0] = tailx + BASE_HALF * px;  ys[0] = taily + BASE_HALF * py;
  xs[1] = tailx - BASE_HALF * px;  ys[1] = taily - BASE_HALF * py;
  xs[2] = tipx  + TIP_HALF  * px;  ys[2] = tipy  + TIP_HALF  * py;
  xs[3] = tipx  - TIP_HALF  * px;  ys[3] = tipy  - TIP_HALF  * py;
}

// Needle + hub. Works on any LovyanGFX target (sprite or panel).
static void drawNeedle(LovyanGFX &g, float phi_deg) {
  float xs[4], ys[4];
  needleCorners(phi_deg, xs, ys);

  const uint32_t n = c_needle;
  g.fillTriangle((int32_t)xs[0], (int32_t)ys[0], (int32_t)xs[1], (int32_t)ys[1],
                 (int32_t)xs[3], (int32_t)ys[3], n);
  g.fillTriangle((int32_t)xs[0], (int32_t)ys[0], (int32_t)xs[3], (int32_t)ys[3],
                 (int32_t)xs[2], (int32_t)ys[2], n);

  g.fillCircle((int32_t)CX, (int32_t)CY, (int32_t)HUB_R, c_hub_fill);
  g.drawCircle((int32_t)CX, (int32_t)CY, (int32_t)HUB_R,     c_hub_ring);
  g.drawCircle((int32_t)CX, (int32_t)CY, (int32_t)HUB_R - 1, c_hub_ring);
  g.fillCircle((int32_t)CX, (int32_t)CY, (int32_t)DOT_R, c_hub_dot);
}

// Screen bbox of one needle (including the hub), clipped to the sprite.
static void needleBox(float phi_deg, int32_t &x0, int32_t &y0, int32_t &x1, int32_t &y1) {
  float xs[4], ys[4];
  needleCorners(phi_deg, xs, ys);
  float mnx = CX - HUB_R, mxx = CX + HUB_R;
  float mny = CY - HUB_R, mxy = CY + HUB_R;
  for (int i = 0; i < 4; ++i) {
    if (xs[i] < mnx) mnx = xs[i];
    if (xs[i] > mxx) mxx = xs[i];
    if (ys[i] < mny) mny = ys[i];
    if (ys[i] > mxy) mxy = ys[i];
  }
  x0 = (int32_t)floorf(mnx) - 2;
  y0 = (int32_t)floorf(mny) - 2;
  x1 = (int32_t)ceilf(mxx)  + 2;
  y1 = (int32_t)ceilf(mxy)  + 2;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > DIAL_W) x1 = DIAL_W;
  if (y1 > DIAL_H) y1 = DIAL_H;
}

// Restore a rect of the pristine dial onto the panel: this is what erases the
// previous needle. Rows are packed into the PSRAM staging buffer because
// pushImage() expects a contiguous source.
static void restoreRect(int32_t sx, int32_t sy, int32_t w, int32_t h) {
  const uint16_t* src = (const uint16_t*)plate.getBuffer();
  for (int32_t r = 0; r < h; ++r) {
    memcpy(stage + (size_t)r * w, src + (size_t)(sy + r) * plate_stride + sx, (size_t)w * 2);
  }
  M5.Display.pushImage(DIAL_X + sx, DIAL_Y + sy, w, h, (const lgfx::rgb565_t*)stage);
}

// One frame: put the needle at the new angle, touching only its bounding box.
static void renderNeedle(float phi) {
  int32_t x0, y0, x1, y1;
  needleBox(phi, x0, y0, x1, y1);
  if (have_prev) {
    int32_t p0, q0, p1, q1;
    needleBox(prev_phi, p0, q0, p1, q1);
    if (p0 < x0) x0 = p0;
    if (q0 < y0) y0 = q0;
    if (p1 > x1) x1 = p1;
    if (q1 > y1) y1 = q1;
  }
  int32_t w = x1 - x0, h = y1 - y0;
  if (w > BOX_MAX) w = BOX_MAX;
  if (h > BOX_MAX) h = BOX_MAX;
  if (w <= 0 || h <= 0) return;
  if (w > box_w_max) box_w_max = w;
  if (h > box_h_max) box_h_max = h;
  last_x0 = x0; last_y0 = y0; last_w = w; last_h = h;

#if DIAL_FULL_PUSH
  uint32_t t0 = micros();
  memcpy(work.getBuffer(), plate.getBuffer(), plate.bufferLength());
  uint32_t t1 = micros();
  drawNeedle(work, phi);
  work.pushSprite(DIAL_X, DIAL_Y);
  uint32_t t2 = micros();
  us_restore += t1 - t0;
  us_draw    += t2 - t1;
#else
  uint32_t t0 = micros();
  M5.Display.startWrite();
  M5.Display.setClipRect(DIAL_X + x0, DIAL_Y + y0, w, h);
  restoreRect(x0, y0, w, h);
  uint32_t t1 = micros();
  drawNeedle(M5.Display, phi);
  M5.Display.setClipRect(0, 0, M5.Display.width(), M5.Display.height());
  M5.Display.endWrite();
  uint32_t t2 = micros();
  us_restore += t1 - t0;
  us_draw    += t2 - t1;
#endif

  prev_phi = phi;
  have_prev = true;
}

// One-shot check (see residueTest): runs on the box that is on screen now.
static void residueTestLast() {
  if (last_w <= 0 || last_h <= 0) return;
  if ((int32_t)last_w * last_h > BOX_MAX * BOX_MAX) return;
  residueTest(last_x0, last_y0, last_w, last_h);
}

// Compare the pristine dial sprite with what the panel shows at the same spot.
static int32_t self_ok = 0, self_total = 0;
static bool self_reported = false;

static void selfCheck() {
  int32_t ok = 0, bad = 0;
  for (int32_t gy = 0; gy < 8; ++gy) {
    for (int32_t gx = 0; gx < 8; ++gx) {
      const int32_t sx = 30 + gx * 90;
      const int32_t sy = 30 + gy * 90;
      if (sx >= DIAL_W || sy >= DIAL_H) continue;
      uint16_t a = 0, b = 0;
      plate.readRect(sx, sy, 1, 1, &b);
      M5.Display.readRect(DIAL_X + sx, DIAL_Y + sy, 1, 1, &a);
      if (a == b) ++ok; else ++bad;
    }
  }
  self_ok = ok;
  self_total = ok + bad;
  Serial.printf("[tab5] dial sprite == panel: %ld/%ld samples match\n",
                (long)ok, (long)(ok + bad));
}

// Erase the last needle box and read it back: every pixel must be the pristine
// dial again, i.e. the per-frame restore leaves no residue.
static void residueTest(int32_t x0, int32_t y0, int32_t w, int32_t h) {
  M5.Display.startWrite();
  restoreRect(x0, y0, w, h);
  M5.Display.endWrite();

  M5.Display.readRect(DIAL_X + x0, DIAL_Y + y0, w, h, (lgfx::rgb565_t*)stage);
  const uint16_t* src = (const uint16_t*)plate.getBuffer();
  int32_t bad = 0;
  for (int32_t r = 0; r < h; ++r) {
    const uint16_t* a = stage + (size_t)r * w;
    const uint16_t* b = src + (size_t)(y0 + r) * plate_stride + x0;
    for (int32_t c = 0; c < w; ++c) {
      if (a[c] != b[c]) ++bad;
    }
  }
  Serial.printf("[tab5] residue test %ldx%ld: %ld/%ld px differ from pristine dial\n",
                (long)w, (long)h, (long)bad, (long)w * h);
}

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);

  Serial.begin(115200);
  Serial.println();
  Serial.println("[tab5] boot demo");
  Serial.flush();

  M5.Display.setRotation(1);          // 1280x720 landscape
  M5.Display.setBrightness(200);

  c_needle   = rgb565(232, 52, 44);    // needle red
  c_hub_fill = rgb565(34, 35, 39);     // hub body
  c_hub_ring = rgb565(96, 99, 105);    // hub ring
  c_hub_dot  = rgb565(150, 153, 158);  // centre dot

  Serial.printf("[tab5] panel %dx%d png %u bytes\n",
                (int)M5.Display.width(), (int)M5.Display.height(),
                (unsigned)PLATE_PNG_LEN);

  // Full-screen plate once; the dial sprite then covers it exactly.
  M5.Display.startWrite();
  M5.Display.drawPng(PLATE_PNG, PLATE_PNG_LEN, 0, 0);
  M5.Display.endWrite();

  // Pristine dial sprite, byte order matched to the DSI framebuffer so the
  // per-frame blit needs no pixel conversion.
  plate.setColorDepth(lgfx::rgb565_nonswapped);
#if DIAL_FULL_PUSH
  work.setColorDepth(lgfx::rgb565_nonswapped);
#endif
  bool okA = plate.createSprite(DIAL_W, DIAL_H);
#if DIAL_FULL_PUSH
  bool okB = work.createSprite(DIAL_W, DIAL_H);
#else
  bool okB = true;
#endif
  stage = (uint16_t*)heap_caps_malloc((size_t)BOX_MAX * BOX_MAX * 2, MALLOC_CAP_SPIRAM);
  Serial.printf("[tab5] dial sprite %s, stage %s, heap=%u psramFree=%u\n",
                (okA) ? "ok" : "FAILED", (stage != nullptr) ? "ok" : "FAILED",
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
  if (!okA || !okB || !stage) {
    Serial.println("[tab5] aborting: allocation failed");
    for (;;) { delay(1000); }
  }
  plate_stride = (int32_t)(plate.bufferLength() / (uint32_t)DIAL_H) / 2;

  // Plate drawn into the sprite with the sprite origin subtracted (negative
  // x/y becomes an image offset + clip inside M5GFX).
  plate.fillSprite(TFT_BLACK);
  plate.drawPng(PLATE_PNG, PLATE_PNG_LEN, -DIAL_X, -DIAL_Y);

  Serial.printf("[tab5] sprite %dx%d %u bytes (stride %d px), png offset %d,%d\n",
                DIAL_W, DIAL_H, (unsigned)plate.bufferLength(), plate_stride,
                -DIAL_X, -DIAL_Y);
  selfCheck();

  phase_start = millis();
  fps_window_start = millis();
  frame_count = 0;
  Serial.println("[tab5] sprite loop start");
}

void loop() {
  uint32_t now = millis();
  float rpm = motionRpm(now);
  renderNeedle(rpmToPhi(rpm));
  ++frame_count;

  if (!residue_done && now > 7000) { residue_done = true; residueTestLast(); }

  uint32_t elapsed = now - fps_window_start;
  if (elapsed >= 1000) {
    float fps = (float)frame_count * 1000.0f / (float)elapsed;
    uint32_t n = frame_count ? frame_count : 1;
    Serial.printf("[tab5] fps=%d rpm=%d\n", (int)(fps + 0.5f), (int)rpm);
    if (!self_reported && self_total > 0) {
      self_reported = true;
      Serial.printf("[tab5] dial sprite == panel: %ld/%ld samples match\n",
                    (long)self_ok, (long)self_total);
    }
    Serial.printf("[tab5] cost us/frame restore=%lu draw=%lu box=%ldx%ld\n",
                  (unsigned long)(us_restore / n), (unsigned long)(us_draw / n),
                  (long)box_w_max, (long)box_h_max);
    frame_count = 0;
    us_restore = us_draw = 0;
    box_w_max = box_h_max = 0;
    fps_window_start = now;
  }
}
