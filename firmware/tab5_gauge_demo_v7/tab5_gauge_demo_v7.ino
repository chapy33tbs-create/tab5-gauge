// tab5_gauge_demo_v6 — v5 (Wi-Fi + OTA) with a chronometric needle drive.
//
// Only the needle motion changed. The reference is a Smiths CHRONOMETRIC
// tachometer: a clockwork governor advances the needle in small discrete jumps
// at a fixed tick, chasing engine speed in bursts instead of gliding. So:
//   * the virtual engine now produces throttle blips (idle -> peak -> idle), not
//     one long sweep, and
//   * the needle is driven on a 50 ms tick, moving at most 400 rpm per tick
//     toward that target -- a visible staircase, a short chase when the target
//     has already dropped, and a still needle at idle.
// Everything else (rendering, colours, lap timer + 10 s hold, Wi-Fi, OTA,
// serial fps/rpm line) is v5's and untouched.
//
// v5 history: joins the 2.4 GHz home network without ever blocking the gauge
// loop; runs ArduinoOTA (host "tab5", UDP 3232) plus the HTTP /update endpoint
// (the working OTA path) on a net task; reboots into the OTA slot on upload.

// Earlier history (kept for reference):
//   v4 true-colour sprites/lap canvases (rgb565_2Byte + rgb888_t constants),
//      strict m:ss.d lap text, 4-corner + hub needle rect with >=8 px margin.
//
// Per frame (unchanged from v3):
//   1. rectangle for previous and current needle angle, union, clip to dial,
//   2. copy that rect out of the pristine dial canvas into the staging buffer,
//   3. draw needle + hub into the staging canvas,
//   4. push only that rect.
//
// Serial, once per second: "[tab5] fps=<n> rpm=<rpm>"

#include <M5Unified.h>
#include <math.h>
#include <esp_heap_caps.h>
#include <WiFi.h>
#include <ArduinoOTA.h>
#include <WebServer.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include "plate_img_tab5.h"
#include "wifi_secrets.h"        // WIFI_SSID / WIFI_PASS (never printed)
#include "font_cur_100_vlw.h"     // Noto Sans Bold 100 px, VLW 8bpp alpha, 0-9 : . -
#include "font_last_38_vlw.h"    // Noto Sans Bold  38 px, VLW 8bpp alpha, 0-9 : . -

// ---- colour model ---------------------------------------------------------
// The Tab5 panel is a MIPI-DSI panel; M5GFX's Panel_DSI forces its write depth
// to rgb565_nonswapped. The 16 bpp format whose *memory* layout is byte swapped
// (what a pushed sprite buffer holds here) is spelled rgb565_2Byte in this
// M5GFX version -- there is no "rgb565_swapped" symbol in it.
// All sprites therefore live in rgb565_2Byte, and every colour constant is an
// rgb888_t handed to the library, which converts it with the *destination's*
// own colour converter. No hand-rolled 16-bit packing anywhere, so a constant
// can never disagree with the sprite depth.
static constexpr lgfx::color_depth_t SPRITE_DEPTH = lgfx::rgb565_2Byte;

static const lgfx::rgb888_t C_NEEDLE  (232,  52,  44);
static const lgfx::rgb888_t C_HUB_FILL( 34,  35,  39);
static const lgfx::rgb888_t C_HUB_RING( 96,  99, 105);
static const lgfx::rgb888_t C_HUB_DOT (150, 153, 158);
static const lgfx::rgb888_t C_TEXT    ( 26,  27,  30);
static const lgfx::rgb888_t C_TEXT_DIM( 96,  99, 105);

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

// ---- motion: chronometric needle drive + throttle-blip engine (v6) --------
// The needle is NOT driven continuously. It is recomputed on a fixed 50 ms tick
// and may move at most 400 rpm per tick toward the engine target; that clamp is
// the staircase of a clockwork-governed Smiths chronometric tachometer.
static constexpr uint32_t TICK_MS  = 50;      // governor tick (20 ticks/s)
static constexpr float    STEP_RPM = 400.0f;  // max needle movement per tick
// Sub-pixel repaint deadband: at idle the +-40 rpm hunting would otherwise
// request a repaint every tick for a ~0.1 px tip movement. Below ~15 rpm
// (0.34 deg of needle travel) nothing is redrawn, so idle looks still while the
// displayed value still tracks the target under the same +-400 clamp.
static constexpr float    DRAW_EPS = 15.0f;

static constexpr float RPM_IDLE = 900.0f;
static constexpr float RPM_MAX  = 12000.0f;   // dial full scale
static constexpr float RPM_HUNT = 40.0f;      // idle hunting amplitude (+- rpm)

// ---- lap panel rects on the plate (screen coords) -------------------------
// CURRENT: the band of the satin-silver lap panel that carries the big digits.
// The plate artwork bakes in a sample time ("0:47.382" at plate x 804..1196,
// y 362..435), so this rect is that whole printed value plus a margin, and its
// pristine copy has the printed value inpainted away at boot.
static constexpr int32_t CUR_X = 800;
static constexpr int32_t CUR_Y = 355;
static constexpr int32_t CUR_W = 406;
static constexpr int32_t CUR_H =  86;   // 355..440, printed digits 362..435

// LAST: free silver to the right of the plate's "CURRENT LAP" label.
static constexpr int32_t LAST_X = 1000;
static constexpr int32_t LAST_Y =  298;
static constexpr int32_t LAST_W =  208;
static constexpr int32_t LAST_H =   30;   // text band inside the silver panel

// ---- staging (dirty rect) limits -----------------------------------------
// |260*sin| + 9.5*|cos| <= ~260.3 px either side of the centre, so the union of
// two angles is at most ~521 px plus the 8 px margin either side -> 537.
static constexpr int32_t STAGE_MAX = 560;
static constexpr int32_t NEEDLE_PAD = 8;   // outward margin, px (>= 8 required)

// ---- globals --------------------------------------------------------------
static M5Canvas dial(&M5.Display);      // pristine dial (plate pixels only)
static M5Canvas stage(&M5.Display);     // wraps stageBuf, resized per frame
static uint16_t* stageBuf = nullptr;

static M5Canvas curP(&M5.Display);      // pristine CURRENT rect (digits removed)
static M5Canvas curW(&M5.Display);      // working CURRENT rect
static M5Canvas lastP(&M5.Display);     // pristine LAST rect
static M5Canvas lastW(&M5.Display);     // working LAST rect

static uint32_t phase_start = 0;          // engine clock origin (millis)
static uint32_t frame_count = 0;          // needle frames pushed this window
static uint32_t tick_count = 0;           // 50 ms ticks this window
static uint32_t fps_window_start = 0;
static uint32_t us_copy = 0, us_draw = 0, us_push = 0;
static uint32_t px_pushed = 0;
static uint32_t rect_sum = 0, rect_max = 0, rect_n = 0;
static float    last_rpm = RPM_IDLE;      // displayed (stepped) rpm

// ---- chronometric needle state ----
static float    disp_rpm  = RPM_IDLE;     // what the needle shows
static float    drawn_rpm = -1.0e9f;      // what was last painted (forces frame 1)
static uint32_t tick_last = 0;            // last governor tick (millis)
static uint32_t tick_moved = 0;           // ticks in the window where rpm changed
static float    tick_maxstep = 0.0f;      // largest |move| in the window
static int16_t  step_trace[20];           // last 20 per-tick moves, for the log
static uint8_t  step_tr_i = 0;

static bool     have_prev = false;
static float    prev_phi  = 0.0f;
static char     g_slot[16] = "?";
static int      g_reset_reason = 0;
static int32_t  needle_x = 0, needle_y = 0, needle_w = 0, needle_h = 0;

// lap timer state
// The lap digits are the design's typeface: Noto Sans Bold, converted
// from /usr/share/fonts/truetype/noto/NotoSans-Bold.ttf to VLW by
// tools/mkvlw.py (FreeType raster -> 8 bpp alpha glyph maps). Only the
// digits, colon, point and dash are embedded -- that is every glyph the
// two readouts can produce. Labels stay in the base build's font.
static lgfx::PointerWrapper vlw_cur;        // stream over the flash array
static lgfx::PointerWrapper vlw_last;
static lgfx::VLWfont        font_cur;       // Noto Sans Bold 100 px
static lgfx::VLWfont        font_last;      // Noto Sans Bold  38 px
static const lgfx::IFont* f_cur = nullptr;   // big CURRENT LAP font (VLW)
static const lgfx::IFont* f_sml = nullptr;   // LAST LAP value font (VLW)
static const lgfx::IFont* f_lab = &lgfx::fonts::DejaVu24;  // LAST label
static uint32_t lap_start_ms   = 0;
static uint32_t lap_dur_ms     = 30000;
static uint32_t last_lap_ms    = 0;
static bool     have_last      = false;
static uint32_t hold_until_ms  = 0;
static uint32_t hold_val_ms    = 0;
static bool     lap_shown_hold = false;
static uint32_t last_tick_ms   = 0;
static char     cur_drawn[16]  = {0};
static char     last_drawn[24] = {0};
static bool     lap_force      = true;
static bool     last_force     = true;
static uint32_t lap_draws      = 0;
static uint32_t last_draws     = 0;
static int      lap_index      = 0;
// verification mirror over GET / (the USB CDC console is not attached)
static char     boot_font_status[200] = "font: not probed";
static char     live_status[160]      = "boot";

// boot-time reference colour, read back from the panel (diagnostics only)
static uint16_t ref_plate_red = 0;

// ---- helpers for raw pixel work on a 16 bpp sprite -----------------------
// Sprite buffers hold rgb565_2Byte: the uint16 in memory is the byte-swapped
// RGB565 value. Only the lap inpainting below touches pixels directly.
static inline uint8_t clamp8(int v) { return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v)); }
static inline uint16_t buf565(int r, int g, int b) { return lgfx::swap565(clamp8(r), clamp8(g), clamp8(b)); }
static inline void bufTo888(uint16_t v, int &r, int &g, int &b) {
  const uint16_t n = (uint16_t)((v >> 8) | (v << 8));   // undo the byte swap
  r = ((n >> 11) & 0x1F) * 255 / 31;
  g = ((n >>  5) & 0x3F) * 255 / 63;
  b = ( n        & 0x1F) * 255 / 31;
}
static inline int luma8(int r, int g, int b) { return (r * 3 + g * 6 + b) / 10; }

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

// ---- virtual engine: throttle-blip pattern --------------------------------
// Replaces v5's idle -> sweep -> hold -> fall loop. States and durations are all
// derived from millis(); each event picks its own random peak/durations.
//   idle   1.5-3.0 s at ~900 rpm (+-40 rpm slow hunting)
//   blip   rise 0.3 s to 4,500-9,500 rpm, hold 0.1-0.4 s, fall 0.6-0.9 s
//   1 in 4 events is a long pull: rise ~0.5 s to 10,500-11,800 rpm, 1 s hold,
//          1 s fall
//   after a short blip there is a 1-in-5 chance of a quick double blip
enum EngPhase : uint8_t { EP_IDLE, EP_RISE, EP_HOLD, EP_FALL };

struct Engine {
  EngPhase ph;
  uint32_t t0;        // phase start (millis)
  uint32_t dur;       // phase duration (ms)
  uint32_t peak;      // blip peak (rpm)
  uint32_t rise, fall, hold;
  float    r0, r1;    // ramp endpoints
  bool     longpull;
};
static Engine eng;

static inline uint32_t rnd(uint32_t lo, uint32_t hi) {  // inclusive
  return lo + (esp_random() % (hi - lo + 1u));
}

static void engineIdle(uint32_t t0, uint32_t dur) {
  eng.ph = EP_IDLE; eng.t0 = t0; eng.dur = dur;
  eng.r0 = eng.r1 = RPM_IDLE;
}

static void engineBlip(uint32_t t0, bool longpull) {
  eng.longpull = longpull;
  eng.peak = longpull ? rnd(10500, 11800) : rnd(4500, 9500);
  eng.rise = longpull ? 500u : 300u;
  eng.hold = longpull ? 1000u : rnd(100, 400);
  eng.fall = longpull ? 1000u : rnd(600, 900);
  eng.ph = EP_RISE;
  eng.t0 = t0;
  eng.dur = eng.rise;
  eng.r0 = RPM_IDLE;
  eng.r1 = (float)eng.peak;
}

// Target rpm of the virtual engine at time `now` (phase machine advanced here).
static float engineRpm(uint32_t now) {
  // walk through any phase boundaries that have passed (never a catch-up storm:
  // durations are >= 100 ms and this runs every 50 ms tick)
  uint8_t guard = 0;
  while ((uint32_t)(now - eng.t0) >= eng.dur && guard++ < 4u) {
    const uint32_t over = (uint32_t)(now - eng.t0) - eng.dur;   // ms past the edge
    const uint32_t edge = now - over;
    switch (eng.ph) {
      case EP_IDLE:
        engineBlip(edge, (esp_random() % 4u) == 0u);             // 1 in 4: long pull
        break;
      case EP_RISE:
        eng.ph = EP_HOLD; eng.t0 = edge; eng.dur = eng.hold;
        eng.r0 = eng.r1 = (float)eng.peak;
        break;
      case EP_HOLD:
        eng.ph = EP_FALL; eng.t0 = edge; eng.dur = eng.fall;
        eng.r0 = (float)eng.peak; eng.r1 = RPM_IDLE;
        break;
      case EP_FALL:
        if (!eng.longpull && (esp_random() % 5u) == 0u)
          engineIdle(edge, rnd(150, 250));                      // quick double blip
        else
          engineIdle(edge, rnd(1500, 3000));                    // normal idle gap
        break;
    }
  }

  const uint32_t t = (uint32_t)(now - eng.t0);
  switch (eng.ph) {
    case EP_IDLE: {
      // slow hunting: two detuned sines, weighted to stay inside +-40 rpm
      const float s = 0.62f * sinf((float)t * 0.0021f) +
                      0.38f * sinf((float)t * 0.00093f + 1.7f);
      return RPM_IDLE + RPM_HUNT * s;
    }
    case EP_RISE: {
      const float k = smoothstep((float)t / (float)eng.rise);
      return eng.r0 + (eng.r1 - eng.r0) * k;
    }
    case EP_HOLD:
      return (float)eng.peak;
    case EP_FALL: {
      const float k = smoothstep((float)t / (float)eng.fall);
      return eng.r0 + (eng.r1 - eng.r0) * k;
    }
  }
  return RPM_IDLE;
}


// Needle polygon (all four corners) + hub circle for one angle, expanded by
// NEEDLE_PAD, rounded outward, clipped to the dial canvas.
static void needleRect(float phi_deg, int32_t &x0, int32_t &y0, int32_t &x1, int32_t &y1) {
  const float rad = phi_deg * (float)M_PI / 180.0f;
  const float s  = sinf(rad);
  const float co = cosf(rad);
  const float px = co, py = s;   // perpendicular unit vector

  const float tipx  = CX + TIP_R  * s;
  const float tipy  = CY - TIP_R  * co;
  const float tailx = CX - TAIL_R * s;
  const float taily = CY + TAIL_R * co;

  // four needle corners: base left/right, tip left/right
  float xs[4] = { tailx + BASE_HALF * px, tailx - BASE_HALF * px,
                  tipx  + TIP_HALF  * px, tipx  - TIP_HALF  * px };
  float ys[4] = { taily + BASE_HALF * py, taily - BASE_HALF * py,
                  tipy  + TIP_HALF  * py, tipy  - TIP_HALF  * py };

  float fx0 = xs[0], fx1 = xs[0], fy0 = ys[0], fy1 = ys[0];
  for (int i = 1; i < 4; ++i) {
    if (xs[i] < fx0) fx0 = xs[i];
    if (xs[i] > fx1) fx1 = xs[i];
    if (ys[i] < fy0) fy0 = ys[i];
    if (ys[i] > fy1) fy1 = ys[i];
  }
  // hub circle
  if (CX - HUB_R < fx0) fx0 = CX - HUB_R;
  if (CX + HUB_R > fx1) fx1 = CX + HUB_R;
  if (CY - HUB_R < fy0) fy0 = CY - HUB_R;
  if (CY + HUB_R > fy1) fy1 = CY + HUB_R;

  // round outward, then expand by the required margin
  x0 = (int32_t)floorf(fx0) - NEEDLE_PAD;
  y0 = (int32_t)floorf(fy0) - NEEDLE_PAD;
  x1 = (int32_t)ceilf (fx1) + NEEDLE_PAD;
  y1 = (int32_t)ceilf (fy1) + NEEDLE_PAD;

  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > DIAL_W - 1) x1 = DIAL_W - 1;
  if (y1 > DIAL_H - 1) y1 = DIAL_H - 1;
}

// Needle + hub into a canvas, translated by (ox, oy). Every colour is passed
// explicitly (v3 left fillTriangle on the canvas' ambient colour: the default
// raw colour of a fresh canvas is 0xFFFFFF, i.e. a white needle).
static void drawNeedle(M5Canvas &c, float phi_deg, int32_t ox, int32_t oy) {
  const float rad = phi_deg * (float)M_PI / 180.0f;
  const float s  = sinf(rad);
  const float co = cosf(rad);

  const float px = co, py = s;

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
                 (int32_t)trx + ox, (int32_t)try_ + oy, C_NEEDLE);
  c.fillTriangle((int32_t)blx + ox, (int32_t)bly + oy,
                 (int32_t)trx + ox, (int32_t)try_ + oy,
                 (int32_t)tlx + ox, (int32_t)tly + oy, C_NEEDLE);

  const int32_t cx = (int32_t)CX + ox, cy = (int32_t)CY + oy;
  c.fillCircle(cx, cy, (int32_t)HUB_R, C_HUB_FILL);
  c.drawCircle(cx, cy, (int32_t)HUB_R,     C_HUB_RING);
  c.drawCircle(cx, cy, (int32_t)HUB_R - 1, C_HUB_RING);
  c.fillCircle(cx, cy, (int32_t)DOT_R, C_HUB_DOT);
}

// ---- lap timer ------------------------------------------------------------
static inline uint32_t lapJitter() {   // 30 s +- 0.4 s
  return 29600u + (esp_random() % 801u);
}

// Strict m:ss.d -- one decimal digit, seconds always two digits.
static void fmtLap(char *out, size_t n, uint32_t ms) {
  const uint32_t tenths = ms / 100u;
  const uint32_t m = tenths / 600u;
  const uint32_t s = (tenths / 10u) % 60u;
  const uint32_t d = tenths % 10u;
  snprintf(out, n, "%u:%02u.%u", (unsigned)m, (unsigned)s, (unsigned)d);
}

// Called every 100 ms: advance the demo lap timing (millis based, independent
// of the needle loop), then repaint only the rect whose text changed.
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

  char cur[16];
  fmtLap(cur, sizeof(cur), cur_ms);

  // ---- CURRENT line: restore the whole rect from pristine, then draw ----
  if (lap_force || strcmp(cur, cur_drawn) || holding != lap_shown_hold) {
    memcpy(curW.getBuffer(), curP.getBuffer(), (size_t)CUR_W * CUR_H * 2);

    curW.setFont(f_cur);
    curW.setTextColor(C_TEXT);
    int32_t tw = curW.textWidth(cur);
    int32_t th = curW.fontHeight();
    int32_t tx = (CUR_W - tw) / 2;
    int32_t ty = (CUR_H - th) / 2;
    if (tx < 2) tx = 2;
    if (ty < 0) ty = 0;
    curW.drawString(cur, tx, ty);
    curW.pushSprite(CUR_X, CUR_Y);

    strncpy(cur_drawn, cur, sizeof(cur_drawn) - 1);
    cur_drawn[sizeof(cur_drawn) - 1] = 0;
    lap_shown_hold = holding;
    lap_force = false;
    ++lap_draws;
  }

  // ---- LAST line: its own rect, restored only when its text changes ----
  char lastval[12];
  if (have_last) fmtLap(lastval, sizeof(lastval), last_lap_ms);
  else           snprintf(lastval, sizeof(lastval), "--:--.-");

  if (last_force || strcmp(lastval, last_drawn + 5)) {
    memcpy(lastW.getBuffer(), lastP.getBuffer(), (size_t)LAST_W * LAST_H * 2);

    // label: base build's font (unchanged look); value: Noto Sans Bold VLW
    lastW.setFont(f_lab);
    int32_t hl = lastW.fontHeight();
    int32_t tyLab = (LAST_H - hl) / 2;
    if (tyLab < 0) tyLab = 0;
    int32_t wlab = lastW.textWidth("LAST ");
    lastW.setFont(f_sml);
    int32_t hv = lastW.fontHeight();
    int32_t tyVal = (LAST_H - hv) / 2;
    if (tyVal < 0) tyVal = 0;
    int32_t wval = lastW.textWidth(lastval);
    int32_t tx = LAST_W - wlab - wval - 3;
    if (tx < 2) tx = 2;

    lastW.setFont(f_lab);
    lastW.setTextColor(C_TEXT_DIM);
    lastW.drawString("LAST ", tx, tyLab);
    lastW.setFont(f_sml);
    lastW.setTextColor(C_TEXT);
    lastW.drawString(lastval, tx + wlab, tyVal);
    lastW.pushSprite(LAST_X, LAST_Y);

    snprintf(last_drawn, sizeof(last_drawn), "LAST %s", lastval);
    last_force = false;
    ++last_draws;
  }
}


// The VLW blitter alloca()s one glyph map (4.2 kB for a 100 px digit) on the
// calling task's stack, so give the loop task room for it.
size_t getArduinoLoopTaskStackSize(void) { return 24 * 1024; }

// Device-side proof of what the VLW face renders: draw a sample on the
// (already pristine) CURRENT rect, measure the ink it leaves, restore.
static void probeLapFont() {
  if (!f_cur) return;
  memcpy(curW.getBuffer(), curP.getBuffer(), (size_t)CUR_W * CUR_H * 2);
  curW.setFont(f_cur);
  curW.setTextColor(C_TEXT);
  const char *probe = "0:47.3";
  int32_t tw = curW.textWidth(probe);
  int32_t th = curW.fontHeight();
  int32_t tx = (CUR_W - tw) / 2, ty = (CUR_H - th) / 2;
  if (tx < 0) tx = 0;
  if (ty < 0) ty = 0;
  curW.drawString(probe, tx, ty);

  int32_t x0 = 99999, y0 = 99999, x1 = -1, y1 = -1, ink = 0;
  const uint16_t *b = (const uint16_t *)curW.getBuffer();
  for (int32_t y = 0; y < CUR_H; ++y) {
    for (int32_t x = 0; x < CUR_W; ++x) {
      const uint16_t v = b[(size_t)y * CUR_W + x];
      // the sprite is rgb565_2Byte, so the stored word is the byte swap of the
      // RGB565 value; read it back that way (silver ~48, charcoal ink ~6)
      const uint16_t n = (uint16_t)((v >> 8) | (v << 8));
      const int l = (((n >> 11) & 0x1F) * 2 + ((n >> 5) & 0x3F) + (n & 0x1F) * 2) / 3;
      if (l < 20) {                  // charcoal ink
        if (x < x0) x0 = x;
        if (y < y0) y0 = y;
        if (x > x1) x1 = x;
        if (y > y1) y1 = y;
        ++ink;
      }
    }
  }
  Serial.printf("[tab5] font probe \"%s\": text=%dx%d at (%d,%d)  ink=%d px  "
                "bbox x %d..%d  y %d..%d  -> %dx%d in %dx%d band\n",
                probe, (int)tw, (int)th, (int)tx, (int)ty, (int)ink,
                (int)x0, (int)x1, (int)y0, (int)y1, (int)(x1 - x0 + 1),
                (int)(y1 - y0 + 1), CUR_W, CUR_H);
  snprintf(boot_font_status, sizeof(boot_font_status),
           "font: VLW cur ok=1 %uB glyphs=%u line=%upx w(0:00.0)=%dpx ; "
           "last %uB glyphs=%u line=%upx ; adv(0)=%u adv(:)=%u adv(.)=%u ; "
           "probe \"%s\" ink=%dpx bbox %dx%d in %dx%d",
           (unsigned)sizeof(font_cur_100_vlw), (unsigned)font_cur.gCount,
           (unsigned)font_cur.yAdvance, (int)curW.textWidth("0:00.0"),
           (unsigned)sizeof(font_last_38_vlw), (unsigned)font_last.gCount,
           (unsigned)font_last.yAdvance, (unsigned)font_cur.gxAdvance[2],
           (unsigned)font_cur.gxAdvance[12], (unsigned)font_cur.gxAdvance[1],
           probe, (int)ink,
           (int)(x1 - x0 + 1), (int)(y1 - y0 + 1), CUR_W, CUR_H);
  memcpy(curW.getBuffer(), curP.getBuffer(), (size_t)CUR_W * CUR_H * 2);
}

// ---- diagnostics ----------------------------------------------------------
static void printRaw(const char *tag, uint16_t v) {
  // interpretation A: the uint16 is already a plain RGB565 word
  const int r1 = ((v >> 11) & 0x1F) * 255 / 31;
  const int g1 = ((v >>  5) & 0x3F) * 255 / 63;
  const int b1 = ( v        & 0x1F) * 255 / 31;
  // interpretation B: the uint16 is a byte-swapped (swap565) word
  const uint16_t n = (uint16_t)((v >> 8) | (v << 8));
  const int r2 = ((n >> 11) & 0x1F) * 255 / 31;
  const int g2 = ((n >>  5) & 0x3F) * 255 / 63;
  const int b2 = ( n        & 0x1F) * 255 / 31;
  Serial.printf("[colour] %-22s raw=0x%04X  asRGB565=(%3d,%3d,%3d)  asSwap565=(%3d,%3d,%3d)\n",
                tag, (unsigned)v, r1, g1, b1, r2, g2, b2);
}

// Boot check: the plate's own red gear digit is drawn straight to the panel by
// drawPng, so its framebuffer value is the reference for "correct red".
static void readPlateRed() {
  const int32_t x = 848, y = 195;      // saturated red pixel of the "4", plate coords
  uint16_t v = 0;
  M5.Display.readRect(x, y, 1, 1, &v);
  ref_plate_red = v;
  printRaw("plate red '4' (848,195)", v);
  Serial.printf("[colour] needle 232,52,44 -> swap565=0x%04X rgb565=0x%04X\n",
                (unsigned)lgfx::swap565(232, 52, 44), (unsigned)lgfx::color565(232, 52, 44));
}

// Replace the plate's printed sample time inside the CURRENT band with the
// surrounding silver (per-row background mean + deterministic dither), so the
// pristine rect is a clean panel background.
static void inpaintCurBand() {
  uint16_t *buf = (uint16_t*)curP.getBuffer();
  static constexpr int32_t PIX = CUR_W * CUR_H;
  static uint8_t glyph[(CUR_W * CUR_H + 7) / 8];
  memset(glyph, 0, sizeof(glyph));
  int32_t marked = 0;
  auto isGlyph = [&](int32_t i) -> bool { return (glyph[i >> 3] >> (i & 7)) & 1; };

  for (int32_t y = 0; y < CUR_H; ++y) {
    const uint16_t *row = buf + (size_t)y * CUR_W;
    for (int32_t x = 0; x < CUR_W; ++x) {
      int r, g, b; bufTo888(row[x], r, g, b);
      if (luma8(r, g, b) < 152) {                      // plate digits are ~26 grey
        const int32_t i = y * CUR_W + x;
        glyph[i >> 3] |= (uint8_t)(1u << (i & 7));
        ++marked;
      }
    }
  }

  for (int32_t y = 0; y < CUR_H; ++y) {
    const uint16_t *row = buf + (size_t)y * CUR_W;
    uint32_t n = 0, sr = 0, sg = 0, sb = 0;
    for (int32_t x = 0; x < CUR_W; ++x) {
      if (isGlyph(y * CUR_W + x)) continue;
      int r, g, b; bufTo888(row[x], r, g, b);
      if (luma8(r, g, b) < 150) continue;
      ++n; sr += r; sg += g; sb += b;
    }
    if (!n) continue;
    const int br = sr / n, bg = sg / n, bb = sb / n;

    for (int32_t x = 0; x < CUR_W; ++x) {
      // glyph pixels, plus antialiased neighbours that are still darker than
      // the brushed silver, are rebuilt from the row background
      bool patch = isGlyph(y * CUR_W + x);
      if (!patch) {
        for (int8_t dy = -1; dy <= 1 && !patch; ++dy) {
          const int32_t yy = y + dy;
          if (yy < 0 || yy >= CUR_H) continue;
          for (int8_t dx = -1; dx <= 1; ++dx) {
            const int32_t xx = x + dx;
            if (xx < 0 || xx >= CUR_W) continue;
            if (isGlyph(yy * CUR_W + xx)) { patch = true; break; }
          }
        }
        if (patch) {
          int r, g, b; bufTo888(buf[y * CUR_W + x], r, g, b);
          if (luma8(r, g, b) > 178) patch = false;      // genuine silver: keep it
        }
      }
      if (!patch) continue;

      const uint32_t hsh = (uint32_t)x * 2654435761u + (uint32_t)y * 40503u;
      const int d = (int)((hsh >> 13) & 7) - 3;         // -3..+4
      buf[y * CUR_W + x] = buf565(br + d, bg + d, bb + d);
    }
  }

  // self-check: no dark plate pixels left in the background
  int32_t dark = 0;
  for (int32_t i = 0; i < PIX; ++i) {
    int r, g, b; bufTo888(buf[i], r, g, b);
    if (luma8(r, g, b) < 100) ++dark;
  }
  Serial.printf("[tab5] CURRENT band: %ld/%ld printed px inpainted, %ld dark px left\n",
                (long)marked, (long)PIX, (long)dark);
}

// Verify that the sprite->panel push lands the needle colour in the framebuffer.
static void checkNeedleColour(float phi, int32_t x0, int32_t y0, int32_t w) {
  const float rad = phi * (float)M_PI / 180.0f;
  const int32_t sx = (int32_t)lroundf(CX + 150.0f * sinf(rad));
  const int32_t sy = (int32_t)lroundf(CY - 150.0f * cosf(rad));
  uint16_t got = 0;
  M5.Display.readRect(DIAL_X + sx, DIAL_Y + sy, 1, 1, &got);   // uint16_t -> swap565
  const uint16_t bufv = stageBuf[(size_t)(sy - y0) * w + (sx - x0)];
  const uint16_t fb = (uint16_t)((got >> 8) | (got << 8));    // word as stored in the FB
  Serial.printf("[colour] needle px(%ld,%ld): sprite=0x%04X framebuffer=0x%04X "
                "swap565(sprite)=0x%04X -> %s\n",
                (long)sx, (long)sy, (unsigned)bufv, (unsigned)fb,
                (unsigned)lgfx::swap565(232, 52, 44),
                fb == (uint16_t)lgfx::color565(232, 52, 44)
                  ? "byte-swapped on push, FB holds RGB565 red" : "NOT what was drawn");
  printRaw("needle framebuffer", fb);
  printRaw("needle sprite buf", bufv);
  if (ref_plate_red) printRaw("plate red framebuf", (uint16_t)((ref_plate_red >> 8) | (ref_plate_red << 8)));
}

// Prove that the CURRENT rect on the panel is exactly the canvas that was drawn:
// i.e. the plate's printed sample time is gone and only the live text is there.
static void checkLapCanvas() {
  uint16_t *tmp = (uint16_t*)heap_caps_malloc((size_t)CUR_W * CUR_H * 2, MALLOC_CAP_SPIRAM);
  if (!tmp) { Serial.println("[tab5] lap check: alloc failed"); return; }
  M5.Display.readRect(CUR_X, CUR_Y, CUR_W, CUR_H, (uint16_t*)tmp);   // uint16_t -> swap565
  const uint16_t *src = (const uint16_t*)curW.getBuffer();
  int32_t bad = 0;
  for (int32_t i = 0; i < CUR_W * CUR_H; ++i) if (tmp[i] != src[i]) ++bad;
  Serial.printf("[tab5] CURRENT rect panel == canvas: %ld/%ld px differ\n",
                (long)bad, (long)(CUR_W * CUR_H));
  heap_caps_free(tmp);
}

// Coarse ASCII view of the CURRENT canvas (1 cell = 4x8 px) so the log itself
// shows what the panel area holds.
static void asciiLap() {
  const uint16_t *src = (const uint16_t*)curW.getBuffer();
  Serial.printf("[tab5] CURRENT canvas %dx%d (1 cell = 4x8 px):\n", CUR_W, CUR_H);
  char line[CUR_W / 4 + 2];
  for (int32_t y = 0; y < CUR_H; y += 8) {
    int32_t n = 0;
    for (int32_t x = 0; x < CUR_W; x += 4) {
      int32_t dark = 0;
      for (int32_t yy = y; yy < y + 8 && yy < CUR_H; ++yy) {
        for (int32_t xx = x; xx < x + 4 && xx < CUR_W; ++xx) {
          int r, g, b; bufTo888(src[(size_t)yy * CUR_W + xx], r, g, b);
          if (luma8(r, g, b) < 110) ++dark;
        }
      }
      line[n++] = dark >= 4 ? '#' : (dark ? '+' : '.');
    }
    line[n] = 0;
    Serial.printf("  |%s|\n", line);
  }
}

// Measure how much slack the pushed rect has around the painted needle pixels
static void needleSlackCheck(int32_t x0, int32_t y0, int32_t w, int32_t h) {
  const uint16_t *pr = (const uint16_t*)dial.getBuffer();
  int32_t px0 = w, py0 = h, px1 = -1, py1 = -1;
  for (int32_t r = 0; r < h; ++r) {
    const uint16_t *a = stageBuf + (size_t)r * w;
    const uint16_t *b = pr + (size_t)(y0 + r) * DIAL_W + x0;
    for (int32_t c = 0; c < w; ++c) {
      if (a[c] == b[c]) continue;
      if (c < px0) px0 = c;
      if (c > px1) px1 = c;
      if (r < py0) py0 = r;
      if (r > py1) py1 = r;
    }
  }
  if (px1 < 0) { Serial.println("[tab5] slack check: no needle pixels painted"); return; }
  Serial.printf("[tab5] needle slack: left=%ld top=%ld right=%ld bottom=%ld px "
                "(painted %ldx%ld in pushed %ldx%ld)\n",
                (long)px0, (long)py0, (long)(w - 1 - px1), (long)(h - 1 - py1),
                (long)(px1 - px0 + 1), (long)(py1 - py0 + 1), (long)w, (long)h);
}

static void benchPush() {
  uint32_t t;
  M5Canvas sb(&M5.Display);
  sb.setColorDepth(SPRITE_DEPTH);
  if (!sb.createSprite(712, 712)) { Serial.println("[bench] alloc failed"); return; }
  sb.fillScreen(C_HUB_FILL);

  t = micros(); M5.Display.pushImage(12, 4, 712, 712, (const lgfx::swap565_t*)sb.getBuffer());
  t = micros() - t;
  Serial.printf("[bench] full 712x712 push (v2 per frame) %lu us\n", (unsigned long)t);

  t = micros(); M5.Display.pushImage(300, 300, 190, 190, (const lgfx::swap565_t*)sb.getBuffer());
  t = micros() - t;
  Serial.printf("[bench] 190x190 push                  %lu us\n", (unsigned long)t);

  t = micros(); M5.Display.pushImage(300, 300, 64, 64, (const lgfx::swap565_t*)sb.getBuffer());
  t = micros() - t;
  Serial.printf("[bench] 64x64 push                    %lu us\n", (unsigned long)t);

  sb.deleteSprite();
  M5.Display.fillRect(0, 0, 1280, 720, TFT_BLACK);
  M5.Display.startWrite();
  M5.Display.drawPng(PLATE_PNG, PLATE_PNG_LEN, 0, 0);
  M5.Display.endWrite();
  have_prev = false;      // full needle next frame
  lap_force = true;       // repaint the lap rects
  last_force = true;
}

// ---- Wi-Fi + OTA ----------------------------------------------------------
// The gauge loop must never wait on the network: WiFi.begin() is asynchronous,
// and the join is watched here with a 30 s deadline. If it misses, the demo
// keeps rendering and retries in the background (2 s, 4 s, ... 60 s).
static constexpr uint32_t WIFI_JOIN_TIMEOUT_MS = 30000;
static constexpr uint32_t WIFI_RETRY_MIN_MS    = 2000;
static constexpr uint32_t WIFI_RETRY_MAX_MS    = 60000;

static bool     wifi_joining    = false;   // WiFi.begin() called, not settled
static bool     wifi_online     = false;
static bool     ota_ready       = false;
static uint32_t wifi_attempt_ms = 0;
static uint32_t wifi_retry_at   = 0;
static uint32_t wifi_backoff_ms = WIFI_RETRY_MIN_MS;
static uint32_t wifi_joins      = 0;

static void wifiStartAttempt(uint32_t now) {
  ++wifi_joins;
  wifi_joining    = true;
  wifi_attempt_ms = now;
  Serial.printf("[tab5] wifi: joining 2.4GHz network (attempt %u, 30 s window)\n",
                (unsigned)wifi_joins);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
}

static void otaBegin() {
  ArduinoOTA.setHostname("tab5");
  ArduinoOTA.setPort(3232);
  ArduinoOTA.onStart([]() {
    Serial.println("[tab5] ota: start (uploading, gauge may pause)");
  });
  ArduinoOTA.onEnd([]() {
    Serial.println("[tab5] ota: end (100%), rebooting into the new build");
  });
  ArduinoOTA.onError([](ota_error_t e) {
    Serial.printf("[tab5] ota: error %u\n", (unsigned)e);
  });
  ArduinoOTA.begin();
  ota_ready = true;
  Serial.println("[tab5] ota: ArduinoOTA ready, host=tab5 port=3232");
}

// ---- HTTP OTA fallback: POST /update (multipart field "update") -----------
// espota/UDP bulk uploads of this ~1.4 MB image abort on the Tab5's hosted-C6
// link ("Broken pipe" / "timed out"), so the same image is also accepted over
// TCP. Both paths write the inactive OTA slot; whichever completes reboots.
static WebServer httpServer(80);
static bool      http_ready = false;

static void httpSetup() {
  httpServer.on("/", HTTP_GET, []() {
    String r = String("[tab5] gauge v7 ip=") + WiFi.localIP().toString() + "\n";
    r += String("up=") + String(millis() / 1000) + "s  slot=" +
         esp_ota_get_running_partition()->label + "  reset_reason=" +
         String((int)esp_reset_reason()) + "\n";
    r += String(boot_font_status) + "\n";
    r += String(live_status) + "\n";
    httpServer.send(200, "text/plain", r);
  });
  httpServer.on("/update", HTTP_POST,
    []() {                              // upload finished
      bool ok = !Update.hasError();
      httpServer.sendHeader("Connection", "close");
      httpServer.send(ok ? 200 : 500, "text/plain", ok ? "OK rebooting\n" : "UPDATE FAILED\n");
      if (ok) {
        Serial.println("[tab5] http update: image accepted, rebooting");
        Serial.flush();
        delay(300);
        ESP.restart();
      }
    },
    []() {                              // upload data
      HTTPUpload &u = httpServer.upload();
      if (u.status == UPLOAD_FILE_START) {
        Serial.printf("[tab5] http update: start %s (%u bytes)\n",
                      u.filename.c_str(), (unsigned)u.totalSize);
        if (!Update.begin(UPDATE_SIZE_UNKNOWN)) Update.printError(Serial);
      } else if (u.status == UPLOAD_FILE_WRITE) {
        if (Update.write(u.buf, u.currentSize) != u.currentSize) Update.printError(Serial);
      } else if (u.status == UPLOAD_FILE_END) {
        if (Update.end(true)) {
          Serial.printf("[tab5] http update: success, %u bytes written\n",
                        (unsigned)u.totalSize);
        } else {
          Update.printError(Serial);
        }
      }
    });
  httpServer.begin();
  http_ready = true;
  Serial.println("[tab5] ota: HTTP update endpoint ready, POST /update on port 80");
}

// Both OTA servicers live on their own task so the render loop makes no
// network calls at all: per-frame UDP/HTTP polling on this hosted-Wi-Fi link
// cost ~15% of the idle frame rate when it ran inside loop().
static void netTask(void *arg) {
  (void)arg;
  for (;;) {
    if (ota_ready)  ArduinoOTA.handle();
    if (http_ready) httpServer.handleClient();
    vTaskDelay(pdMS_TO_TICKS(1));
  }
}

// Called once before the gauge loop starts.
static void wifiBegin() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("tab5");
  WiFi.setSleep(false);              // OTA throughput > power saving
  wifiStartAttempt(millis());
}

// Called every loop iteration; cheap when already settled.
static void wifiService(uint32_t now) {
  if (WiFi.status() == WL_CONNECTED) {
    if (!wifi_online) {
      wifi_online     = true;
      wifi_joining    = false;
      wifi_backoff_ms = WIFI_RETRY_MIN_MS;
      Serial.printf("[tab5] wifi ip=%s rssi=%d ch=%d host=tab5\n",
                    WiFi.localIP().toString().c_str(), (int)WiFi.RSSI(),
                    (int)WiFi.channel());
      if (!ota_ready) {
        otaBegin();
        httpSetup();
        static bool net_task_started = false;
        if (!net_task_started) {
          net_task_started = true;
          xTaskCreatePinnedToCore(netTask, "net", 8192, nullptr, 2, nullptr, 0);
          Serial.println("[tab5] ota: servicers on net task (core 0)");
        }
      }
    }
    return;
  }

  if (wifi_online) {                 // dropped after having been up
    wifi_online     = false;
    wifi_backoff_ms = WIFI_RETRY_MIN_MS;
    wifi_retry_at   = now + 1000;
    Serial.println("[tab5] wifi: link lost, retrying in background");
    return;
  }

  if (wifi_joining) {
    if ((uint32_t)(now - wifi_attempt_ms) >= WIFI_JOIN_TIMEOUT_MS) {
      wifi_joining = false;
      WiFi.disconnect(false, false);
      Serial.printf("[tab5] wifi: no join within 30 s (status=%d) -- gauge runs "
                    "without Wi-Fi, retry in %us\n",
                    (int)WiFi.status(), (unsigned)(wifi_backoff_ms / 1000));
      wifi_retry_at = now + wifi_backoff_ms;
      uint32_t next = wifi_backoff_ms * 2;
      wifi_backoff_ms = (next > WIFI_RETRY_MAX_MS) ? WIFI_RETRY_MAX_MS : next;
    }
    return;
  }

  if ((int32_t)(now - wifi_retry_at) >= 0) wifiStartAttempt(now);
}

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);

  Serial.begin(115200);
  Serial.println();
  Serial.println("[tab5] boot demo v7 (v6 motion + Noto Sans Bold lap digits)");
  const esp_partition_t *run_part = esp_ota_get_running_partition();
  const esp_partition_t *nxt_part = esp_ota_get_next_update_partition(nullptr);
  Serial.printf("[tab5] running partition=%s  next OTA slot=%s  reset_reason=%d\n",
                run_part ? run_part->label : "?", nxt_part ? nxt_part->label : "none",
                (int)esp_reset_reason());
  if (run_part) { strncpy(g_slot, run_part->label, sizeof(g_slot) - 1); g_slot[sizeof(g_slot)-1] = 0; }
  g_reset_reason = (int)esp_reset_reason();
  Serial.flush();

  M5.Display.setRotation(1);          // 1280x720 landscape
  M5.Display.setBrightness(200);

  wifiBegin();                       // async: never delays the first frame

  Serial.printf("[tab5] panel %dx%d png %u bytes\n",
                (int)M5.Display.width(), (int)M5.Display.height(),
                (unsigned)PLATE_PNG_LEN);

  M5.Display.startWrite();
  M5.Display.drawPng(PLATE_PNG, PLATE_PNG_LEN, 0, 0);
  M5.Display.endWrite();

  dial.setColorDepth(SPRITE_DEPTH);
  bool okD = dial.createSprite(DIAL_W, DIAL_H);
  stageBuf = (uint16_t*)heap_caps_malloc((size_t)STAGE_MAX * STAGE_MAX * 2, MALLOC_CAP_SPIRAM);

  curP.setColorDepth(SPRITE_DEPTH);
  curW.setColorDepth(SPRITE_DEPTH);
  lastP.setColorDepth(SPRITE_DEPTH);
  lastW.setColorDepth(SPRITE_DEPTH);
  bool okC1 = curP.createSprite(CUR_W, CUR_H);
  bool okC2 = curW.createSprite(CUR_W, CUR_H);
  bool okL1 = lastP.createSprite(LAST_W, LAST_H);
  bool okL2 = lastW.createSprite(LAST_W, LAST_H);

  Serial.printf("[tab5] dial sprite %s, stage buf %s (%d x %d), lap sprites %s\n",
                okD ? "ok" : "FAILED", stageBuf ? "ok" : "FAILED", STAGE_MAX, STAGE_MAX,
                (okC1 && okC2 && okL1 && okL2) ? "ok" : "FAILED");
  Serial.printf("[tab5] heap=%u psramHeap=%u\n",
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
  if (!okD || !stageBuf || !okC1 || !okC2 || !okL1 || !okL2) {
    Serial.println("[tab5] aborting: allocation failed");
    for (;;) { delay(1000); }
  }

  Serial.printf("[tab5] depth: dial=0x%04X cur=0x%04X last=0x%04X stage=0x%04X "
                "display=0x%04X (rgb565_2Byte=0x%04X, rgb565_nonswapped=0x%04X)\n",
                (unsigned)dial.getColorDepth(), (unsigned)curP.getColorDepth(),
                (unsigned)lastP.getColorDepth(), (unsigned)SPRITE_DEPTH,
                (unsigned)M5.Display.getColorDepth(),
                (unsigned)lgfx::rgb565_2Byte, (unsigned)lgfx::rgb565_nonswapped);

  dial.fillSprite(TFT_BLACK);
  dial.drawPng(PLATE_PNG, PLATE_PNG_LEN, -DIAL_X, -DIAL_Y);

  // pristine lap rects: the plate pixels of each rect
  curP.fillSprite(TFT_BLACK);
  curP.drawPng(PLATE_PNG, PLATE_PNG_LEN, -CUR_X, -CUR_Y);
  inpaintCurBand();
  memcpy(curW.getBuffer(), curP.getBuffer(), (size_t)CUR_W * CUR_H * 2);

  lastP.fillSprite(TFT_BLACK);
  lastP.drawPng(PLATE_PNG, PLATE_PNG_LEN, -LAST_X, -LAST_Y);
  memcpy(lastW.getBuffer(), lastP.getBuffer(), (size_t)LAST_W * LAST_H * 2);

  // ---- embedded Noto Sans Bold (VLW) for the lap readouts ----------------
  vlw_cur .set(font_cur_100_vlw,  sizeof(font_cur_100_vlw));
  vlw_last.set(font_last_38_vlw, sizeof(font_last_38_vlw));
  bool okVc = font_cur .loadFont(&vlw_cur);
  bool okVl = font_last.loadFont(&vlw_last);
  if (okVc) f_cur = &font_cur;
  if (okVl) f_sml = &font_last;
  if (!okVc) f_cur = &lgfx::fonts::DejaVu40;     // never reached in practice
  if (!okVl) f_sml = f_lab;

  curW .setFont(f_cur);
  lastW.setFont(f_sml);
  Serial.printf("[tab5] VLW cur  %s: %u B  glyphs=%u  ascent=%u descent=%u  line=%u  "
                "w(\"0:00.0\")=%d px  (rect %dx%d)\n",
                okVc ? "ok" : "FAIL", (unsigned)sizeof(font_cur_100_vlw),
                (unsigned)font_cur.gCount, (unsigned)font_cur.maxAscent,
                (unsigned)font_cur.maxDescent, (unsigned)font_cur.yAdvance,
                (int)curW.textWidth("0:00.0"), CUR_W, CUR_H);
  Serial.printf("[tab5] VLW last %s: %u B  glyphs=%u  ascent=%u descent=%u  line=%u  "
                "w(\"0:00.0\")=%d px  (rect %dx%d)\n",
                okVl ? "ok" : "FAIL", (unsigned)sizeof(font_last_38_vlw),
                (unsigned)font_last.gCount, (unsigned)font_last.maxAscent,
                (unsigned)font_last.maxDescent, (unsigned)font_last.yAdvance,
                (int)lastW.textWidth("0:00.0"), LAST_W, LAST_H);

  probeLapFont();       // what the face actually inks, measured on the sprite

  readPlateRed();       // reference colour, straight from the panel
  benchPush();          // timing baseline, then the plate is redrawn

  phase_start = millis();
  fps_window_start = millis();
  frame_count = 0;
  tick_count = 0;
  lap_start_ms = millis();
  lap_dur_ms = lapJitter();
  last_tick_ms = millis();

  // ---- chronometric drive: engine starts idling, needle at idle ----
  engineIdle(phase_start, rnd(1500, 3000));
  disp_rpm  = RPM_IDLE;
  drawn_rpm = -1.0e9f;          // forces the first tick to paint the needle
  tick_last = phase_start;
  Serial.printf("[tab5] chronometric drive: tick=%ums max_step=%drpm idle_hunt=+-%drpm\n",
                (unsigned)TICK_MS, (int)STEP_RPM, (int)RPM_HUNT);

  Serial.println("[tab5] sprite loop start");
}

// One needle frame: restore the union of the previous and the current needle
// rect from the pristine dial canvas, draw the needle there, push only that
// rect. (v4's body, now called from the 50 ms governor tick instead of every
// loop pass.)
static void drawNeedleFrame(float rpm) {
  const float phi = rpmToPhi(rpm);

  int32_t x0, y0, x1, y1, px0, py0, px1, py1;
  needleRect(phi, x0, y0, x1, y1);
  if (have_prev) {
    needleRect(prev_phi, px0, py0, px1, py1);
    if (px0 < x0) x0 = px0;
    if (py0 < y0) y0 = py0;
    if (px1 > x1) x1 = px1;
    if (py1 > y1) y1 = py1;
  }

  int32_t w = x1 - x0 + 1;
  int32_t h = y1 - y0 + 1;
  if (w > STAGE_MAX) w = STAGE_MAX;
  if (h > STAGE_MAX) h = STAGE_MAX;

  uint32_t t0 = micros();
  // restore the whole expanded rect: straight pixel copy from the pristine canvas
  {
    const uint16_t *src = (const uint16_t*)dial.getBuffer();
    uint16_t *dst = stageBuf;
    const size_t bytes = (size_t)w * 2;
    for (int32_t r = 0; r < h; ++r) {
      memcpy(dst + (size_t)r * w, src + (size_t)(y0 + r) * DIAL_W + x0, bytes);
    }
  }
  stage.setBuffer(stageBuf, w, h, SPRITE_DEPTH);
  uint32_t t1 = micros();

  drawNeedle(stage, phi, -x0, -y0);
  uint32_t t2 = micros();

  stage.pushSprite(DIAL_X + x0, DIAL_Y + y0);
  uint32_t t3 = micros();

  static bool col_checked = false, slack_done = false;
  uint32_t now = millis();
  if (!col_checked) { col_checked = true; checkNeedleColour(phi, x0, y0, w); }
  if (!slack_done && now > 4500) { slack_done = true; needleSlackCheck(x0, y0, w, h); }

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
}

void loop() {
  uint32_t now = millis();

  // ---- network service: status only; the OTA servicers run on the net task ---
  wifiService(now);

  // ---- chronometric governor: ONE needle update per 50 ms tick --------------
  // The needle chases the engine target in discrete jumps of at most STEP_RPM.
  // Nothing is drawn unless the displayed rpm actually moved, so frame pacing is
  // even by construction (no free-running judder).
  if ((uint32_t)(now - tick_last) >= TICK_MS) {
    tick_last += TICK_MS;
    if ((uint32_t)(now - tick_last) >= TICK_MS) tick_last = now;  // no catch-up storm
    ++tick_count;

    const float target = engineRpm(now);
    const float prev   = disp_rpm;
    float d = target - disp_rpm;                   // clamp(target - displayed, -400, +400)
    if (d >  STEP_RPM) d =  STEP_RPM;
    if (d < -STEP_RPM) d = -STEP_RPM;
    disp_rpm = prev + d;

    const float mv = fabsf(disp_rpm - prev);
    last_rpm = disp_rpm;
    step_trace[step_tr_i] = (int16_t)lroundf(disp_rpm - prev);
    step_tr_i = (uint8_t)((step_tr_i + 1) % (sizeof(step_trace) / sizeof(step_trace[0])));
    if (mv > tick_maxstep) tick_maxstep = mv;
    if (mv > 0.5f) ++tick_moved;

    // repaint only when the needle really moved by more than the deadband
    if (fabsf(disp_rpm - drawn_rpm) >= DRAW_EPS) {
      drawNeedleFrame(disp_rpm);
      drawn_rpm = disp_rpm;
    }
  }

  // ---- lap timer: 10 Hz, independent of the needle tick ----
  if ((uint32_t)(now - last_tick_ms) >= 100u) {
    last_tick_ms += 100u;
    if ((uint32_t)(now - last_tick_ms) >= 100u) last_tick_ms = now;  // no catch-up storm
    lapTick(now);
  }

  // ---- one-shot: prove the CURRENT rect on the panel is what we drew ----
  static bool lap_checked = false;
  if (!lap_checked && !lap_force && now > 3000) {   // after the first CURRENT push
    lap_checked = true;
    checkLapCanvas();
    asciiLap();
  }

  // ---- once per second: fps + rpm, plus tick/step trace and cost split ------
  uint32_t elapsed = now - fps_window_start;
  if (elapsed >= 1000) {
    // fps here is the tick-paced update rate, measured: ticks handled per second
    float fps = (float)tick_count * 1000.0f / (float)elapsed;
    Serial.printf("[tab5] fps=%d rpm=%d\n", (int)(fps + 0.5f), (int)last_rpm);
    snprintf(live_status, sizeof(live_status),
             "fps=%d rpm=%d tick_hz=%d redraws/s=%d lap=\"%s\" last=\"%s\" "
             "lapdraws=%lu lastdraws=%lu t=%lus",
             (int)(fps + 0.5f), (int)last_rpm, (int)(fps + 0.5f),
             (int)((float)frame_count * 1000.0f / (float)elapsed),
             cur_drawn, last_drawn,
             (unsigned long)lap_draws, (unsigned long)last_draws,
             (unsigned long)(millis() / 1000));

    // what the staircase actually did: last 20 governor ticks, in rpm per tick
    const uint8_t N = sizeof(step_trace) / sizeof(step_trace[0]);
    char buf[16 * 20];
    size_t o = 0;
    for (uint8_t k = 0; k < N; ++k) {
      const int16_t v = step_trace[(step_tr_i + k) % N];   // oldest -> newest
      o += (size_t)snprintf(buf + o, sizeof(buf) - o, "%+d ", (int)v);
    }
    buf[o] = 0;
    float rps = (float)frame_count * 1000.0f / (float)elapsed;
    Serial.printf("[tab5] tick=%ums tick_hz=%d redraws/s=%d moved=%lu max_step=%d | steps: %s\n",
                  (unsigned)TICK_MS, (int)(fps + 0.5f), (int)(rps + 0.5f),
                  (unsigned long)tick_moved, (int)(tick_maxstep + 0.5f), buf);

    uint32_t n = frame_count ? frame_count : 1;
    Serial.printf("[tab5] cost us/frame rect=%lu draw=%lu push=%lu  rect px avg=%lu max=%lu  "
                  "kbytes/s=%lu  lapdraws=%lu lastdraws=%lu\n",
                  (unsigned long)(us_copy / n), (unsigned long)(us_draw / n),
                  (unsigned long)(us_push / n),
                  (unsigned long)(rect_sum / n), (unsigned long)rect_max,
                  (unsigned long)((uint64_t)px_pushed * 2 * 1000 / elapsed / 1024),
                  (unsigned long)lap_draws, (unsigned long)last_draws);

    frame_count = 0;
    tick_count = 0;
    tick_moved = 0;
    tick_maxstep = 0.0f;
    us_copy = us_draw = us_push = 0;
    px_pushed = rect_sum = 0;
    rect_max = 0;
    fps_window_start = now;
    static uint32_t sec_count = 0;
    if (++sec_count % 5u == 0u) {      // which OTA slot is running, every 5 s
      Serial.printf("[tab5] slot=%s reset_reason=%d\n", g_slot, g_reset_reason);
    }
  }

  delay(1);   // let the idle task run between ticks; ticks are 50 ms apart
}
