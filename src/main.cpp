// SPDX-License-Identifier: MIT
// M5Stack StopWatch C152 as a BLE (+ optional USB) mouse with a push-to-talk
// key for Claude Code voice input. Behaviour spec: SPEC.md.

#include <Arduino.h>
#include <M5Unified.h>
#include <Preferences.h>
#include <Wire.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "HeldState.h"
#include "HidReports.h"
#include "NeonStyle.h"
#include "PointerEngine.h"
#include "Transports.h"

namespace {

constexpr char kDeviceName[] = "StopWatch Mouse";
constexpr uint8_t kVoiceKey = hid::kUsageSpace;  // keep in sync with voice:pushToTalk
constexpr uint32_t kLoopPeriodMs = 8;
constexpr uint32_t kBatteryPeriodMs = 30000;
constexpr uint32_t kDimAfterMs = 60000;
constexpr uint8_t kBrightActive = 90;
constexpr uint8_t kBrightDim = 12;
constexpr uint8_t kHapticIntensity = 150;

// Palette (neon on true black; SPEC.md「画面」). Ring colours come from NeonStyle.h.
constexpr uint16_t kBackground = 0x0000;

// ---- C152 power rails (from buddy-watch src/main.cpp, MIT) ----------------
// https://github.com/hawkymisc/buddy-watch
// M5PM1 @0x6E owns the 3.3 V rails, M5IOE1 @0x4F owns the shared L3B rail
// (AMOLED/touch/audio/motor) and the touch/panel resets. Both keep state across
// an ESP32 reset, so bring them up before M5GFX probes the CST820.
constexpr int kSda = 47;
constexpr int kScl = 48;
constexpr uint8_t kPm1Addr = 0x6E;
constexpr uint8_t kIoe1Addr = 0x4F;
constexpr uint8_t kIoeMaskRailAndResets = 0b10011101;
constexpr uint8_t kIoeOutHigh = 0b10011001;
constexpr uint8_t kIoeMaskResets = 0b00011000;
constexpr uint8_t kIoeMaskL3bRail = 0b10000000;  // physical G8
constexpr uint32_t kRailOffMs = 200;

bool i2cWrite8(uint8_t addr, uint8_t reg, uint8_t value) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

int i2cRead8(uint8_t addr, uint8_t reg) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return -1;
  if (Wire.requestFrom(addr, static_cast<uint8_t>(1)) != 1) return -1;
  return Wire.read();
}

void prepareStopWatchRails() {
  Wire.begin(kSda, kScl, 100000);
  const int pm1Cfg = i2cRead8(kPm1Addr, 0x06);
  const int ioeOut = i2cRead8(kIoe1Addr, 0x05);
  bool ok = pm1Cfg >= 0 && ioeOut >= 0;
  ok &= i2cWrite8(kPm1Addr, 0x09, 0x00);  // PM1: no I2C idle sleep
  ok &= i2cWrite8(kPm1Addr, 0x0A, 0x00);  // PM1: watchdog off
  ok &= i2cWrite8(kPm1Addr, 0x06, static_cast<uint8_t>((pm1Cfg < 0 ? 0 : pm1Cfg) | 0x17));
  ok &= i2cWrite8(kIoe1Addr, 0x23, 0x00);  // IOE1: no I2C sleep
  const int drv = i2cRead8(kIoe1Addr, 0x13);
  const int mode = i2cRead8(kIoe1Addr, 0x03);
  ok &= i2cWrite8(kIoe1Addr, 0x13,
                  static_cast<uint8_t>((drv < 0 ? 0 : drv) & ~kIoeMaskRailAndResets));
  ok &= i2cWrite8(kIoe1Addr, 0x03,
                  static_cast<uint8_t>((mode < 0 ? 0 : mode) | kIoeMaskRailAndResets));
  const uint8_t base = static_cast<uint8_t>((ioeOut < 0 ? 0 : ioeOut) | kIoeOutHigh);
  // Power-cycle L3B so the CO5300 always starts cold. After a warm reset
  // (flash, watchdog) the rail stays up and a reset pulse alone left the
  // panel showing only stripes (observed 2026-12-07, also seen on buddy-watch).
  const uint8_t railOffResetsLow =
      static_cast<uint8_t>(base & ~kIoeMaskL3bRail & ~kIoeMaskResets);
  ok &= i2cWrite8(kIoe1Addr, 0x05, railOffResetsLow);
  delay(kRailOffMs);
  // Re-enable the rail and read it back: if it stayed off, the panel and
  // touch would be dead until a power cycle, with no way to show an error.
  bool railOn = false;
  for (int attempt = 0; attempt < 3 && !railOn; ++attempt) {
    i2cWrite8(kIoe1Addr, 0x05, static_cast<uint8_t>(base & ~kIoeMaskResets));
    const int readBack = i2cRead8(kIoe1Addr, 0x05);
    railOn = readBack >= 0 && (readBack & kIoeMaskL3bRail) != 0;
    if (!railOn) Serial.printf("MOUSE L3B re-enable attempt %d failed (read 0x%02X)\n", attempt + 1, readBack);
  }
  ok &= railOn;
  delay(20);  // rail settles with the panel and touch held in reset
  ok &= i2cWrite8(kIoe1Addr, 0x05, base);
  delay(30);  // CST820 boot time before M5GFX probes it
  Wire.end();
  Serial.printf("MOUSE rails pm1=0x%02X ioe1=0x%02X ok=%d\n", pm1Cfg, ioeOut, ok ? 1 : 0);
}

// ---- state ----------------------------------------------------------------
M5Canvas canvas(&M5.Display);
bool canvasOk = false;
pointer::Engine engine;  // re-created in setup() with the real panel centre
hid::Route route = hid::Route::None;
// What the host should see vs. what it last received. A failed send keeps the
// change pending, so a release is retried until it gets through.
hid::HeldState buttonState;
hid::HeldState voiceState;  // 1 = voice key held
uint32_t lastSendFailLogMs = 0;
uint32_t hapticOffAtMs = 0;
uint32_t lastActivityMs = 0;
uint32_t lastBatteryMs = 0;
int batteryPercent = -1;
bool dimmed = false;
uint32_t drawnStateKey = 0xFFFFFFFF;
// Neon UI: the glowing ring is rendered once into ringLayer and copied in
// each frame; the comet follows the last rim-scroll position.
M5Canvas ringLayer(&M5.Display);
bool ringOk = false;
bool wasAnimating = false;
uint32_t lastAnimFrameMs = 0;
bool cometActive = false;
uint32_t lastScrollMs = 0;
float lastScrollAngle = 0.0f;
int cometDir = 1;  // +1 = finger moving clockwise
bool wasRimScrolling = false;
neon::Rect lastAnimArea{0, 0, 0, 0};
uint32_t drawMaxUs = 0;     // slowest redraw during the current animation (SPEC「未知」)
uint32_t drawFrames = 0;
// Per-phase sums for one animation. 64-bit: the pairing spinner can run for
// hours, and 32-bit pixel sums overflow in about 48 minutes.
uint64_t drawSumUs = 0;
uint64_t copySumUs = 0;
uint64_t contentSumUs = 0;
uint64_t pushSumUs = 0;
uint64_t areaSumPx = 0;
bool wasAdjustingFriction = false;
int savedFrictionLevel = -1;

constexpr char kPrefsNamespace[] = "swmouse_ui";
constexpr char kPrefsFriction[] = "friction";

int loadFrictionLevel() {
  Preferences prefs;
  if (!prefs.begin(kPrefsNamespace, true)) {
    // First boot: the namespace does not exist yet, so read-only open fails.
    Serial.println("MOUSE prefs: no saved friction, using default");
    return pointer::Config{}.startFrictionLevel;
  }
  const int level = prefs.getInt(kPrefsFriction, pointer::Config{}.startFrictionLevel);
  prefs.end();
  return level;
}

void saveFrictionLevel(int level) {
  Preferences prefs;
  if (!prefs.begin(kPrefsNamespace, false)) {
    Serial.println("MOUSE prefs: open for write failed; friction not saved");
    return;
  }
  if (prefs.putInt(kPrefsFriction, level) == 0) {
    Serial.println("MOUSE prefs: friction write failed");
  }
  prefs.end();
}

bool sendMouse(uint8_t buttons, int8_t dx, int8_t dy, int8_t wheel) {
  const auto report = hid::makeMouseReport(buttons, dx, dy, wheel, 0);
  if (route == hid::Route::Usb) return usb_mouse::sendMouse(report);
  if (route == hid::Route::Ble) return ble_mouse::sendMouse(report);
  return false;
}

bool sendKey(uint8_t usage) {
  const auto report = hid::makeKeyboardReport(usage);
  if (route == hid::Route::Usb) return usb_mouse::sendKeyboard(report);
  if (route == hid::Route::Ble) return ble_mouse::sendKeyboard(report);
  return false;
}

void haptic(uint32_t ms) {
  M5.Power.setVibration(kHapticIntensity);
  hapticOffAtMs = millis() + ms;
}

void serviceHaptic(uint32_t now) {
  if (hapticOffAtMs != 0 && static_cast<int32_t>(now - hapticOffAtMs) >= 0) {
    M5.Power.setVibration(0);
    hapticOffAtMs = 0;
  }
}

// Releases anything held on the transport we are leaving, so a button or the
// voice key never stays stuck on the host.
// The new route also gets an all-released state, so a host that saw a press
// before a USB suspend does not keep it held after resume.
void switchRoute(hid::Route next) {
  if (next == route) return;
  if (route != hid::Route::None) {
    if (buttonState.mayBeHeldOnHost() && !sendMouse(0, 0, 0, 0)) {
      Serial.println("MOUSE button release lost on old route");
    }
    if (voiceState.mayBeHeldOnHost() && !sendKey(0)) {
      Serial.println("MOUSE voice key release lost on old route");
    }
  }
  Serial.printf("MOUSE route %d -> %d\n", static_cast<int>(route), static_cast<int>(next));
  route = next;
  // The new host's state is unknown: loop() resends the wanted state (an
  // all-released state at first) until it is delivered.
  buttonState.forget();
  voiceState.forget();
  // Dictation in progress is not carried to the new host; the engine still
  // reports voiceUp later, which is then a harmless release.
  voiceState.want(0);
}

// Logs a lost report at most once a second while a host link exists (with no
// link every send fails and is retried silently).
void noteSendFailure(const char* what, uint32_t now) {
  if (route == hid::Route::None || now - lastSendFailLogMs < 1000) return;
  lastSendFailLogMs = now;
  Serial.printf("MOUSE %s not delivered; will retry\n", what);
}

uint16_t toColor(const neon::Rgb& c) { return M5.Display.color565(c.r, c.g, c.b); }

// Renders the glowing scroll band once (per-pixel glow is too slow per frame).
void buildRingLayer() {
  const int w = M5.Display.width();
  const int h = M5.Display.height();
  ringLayer.setColorDepth(16);
  ringLayer.setPsram(true);
  if (ringLayer.createSprite(w, h) == nullptr) {
    Serial.println("MOUSE ring layer allocation failed; plain background");
    return;
  }
  const uint32_t started = millis();
  ringLayer.fillScreen(kBackground);
  const float cx = w / 2.0f;
  const float cy = h / 2.0f;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const float dx = x + 0.5f - cx;
      const float dy = y + 0.5f - cy;
      const float r = std::sqrt(dx * dx + dy * dy);
      const float glow = neon::ringGlow(r);
      if (glow < 0.004f) continue;
      const float deg = std::atan2(dy, dx) * 57.29578f;
      ringLayer.drawPixel(x, y, toColor(neon::shade(neon::ringHue(deg), glow)));
    }
  }
  ringOk = true;
  Serial.printf("MOUSE ring layer built in %lu ms\n", static_cast<unsigned long>(millis() - started));
}

// A ring sector from a0 to a1 (any angles, 0 = 3 o'clock, clockwise) drawn as
// thin quads. LovyanGFX's fillArc scans the whole circle's rows per call, which
// cost ~35 ms per comet frame; quads only touch the sector's own pixels.
void arcSegment(int cx, int cy, int r0, int r1, float a0, float a1, uint16_t color) {
  if (a1 < a0) std::swap(a0, a1);
  constexpr float kStepDeg = 4.0f;  // chord error at r=228 is ~0.14 px
  const int steps = std::max(1, static_cast<int>(std::ceil((a1 - a0) / kStepDeg)));
  const float step = (a1 - a0) / steps;
  auto at = [cx, cy](float r, float deg, int32_t& x, int32_t& y) {
    const float rad = deg * 0.017453293f;
    x = static_cast<int32_t>(std::lround(cx + r * std::cos(rad)));
    y = static_cast<int32_t>(std::lround(cy + r * std::sin(rad)));
  };
  int32_t ix0, iy0, ox0, oy0;
  at(static_cast<float>(r0), a0, ix0, iy0);
  at(static_cast<float>(r1), a0, ox0, oy0);
  for (int i = 1; i <= steps; ++i) {
    int32_t ix1, iy1, ox1, oy1;
    const float t = a0 + step * i;
    at(static_cast<float>(r0), t, ix1, iy1);
    at(static_cast<float>(r1), t, ox1, oy1);
    canvas.fillTriangle(ix0, iy0, ox0, oy0, ox1, oy1, color);
    canvas.fillTriangle(ix0, iy0, ox1, oy1, ix1, iy1, color);
    ix0 = ix1;
    iy0 = iy1;
    ox0 = ox1;
    oy0 = oy1;
  }
}

// A bright head at headDeg with a tail trailing behind the motion.
void drawComet(int cx, int cy, float headDeg, int dir, float strength) {
  // Spans must match neon::cometSpanDeg, which sizes the partial redraw.
  constexpr int kSegs = 12;
  constexpr float kSegDeg = neon::kCometTailDeg / kSegs;
  const int r0 = static_cast<int>(neon::kInnerEdge) + 3;
  const int r1 = static_cast<int>(neon::kOuterEdge) - 3;
  // Soft halo around the head first, then the tail from faint to bright.
  arcSegment(cx, cy, r0 - 4, r1 + 4, headDeg - neon::kCometHaloDeg, headDeg + neon::kCometHaloDeg,
             toColor(neon::shade(neon::ringHue(headDeg), 0.35f * strength)));
  for (int i = kSegs - 1; i >= 0; --i) {
    const float k = strength * (1.0f - static_cast<float>(i) / kSegs);
    const float aNear = headDeg - dir * kSegDeg * i;
    const float aFar = headDeg - dir * kSegDeg * (i + 1);
    const float intensity = i == 0 ? 1.0f + 0.9f * strength : k * 0.9f;
    arcSegment(cx, cy, r0, r1, aFar, aNear, toColor(neon::shade(neon::ringHue(aNear), intensity)));
  }
}

void plainText(const char* text, int x, int y, const neon::Rgb& c, float intensity) {
  canvas.setTextColor(toColor(neon::shade(c, intensity)));
  canvas.drawString(text, x, y);
}

// ---- text-free glyphs (SPEC.md「画面」; artboards Quiet / Idle) ------------
// Glyphs are drawn in a 24x24 design box scaled by s and centred on (ox, oy).
struct Pt {
  float x;
  float y;
};

Pt at(int ox, int oy, float s, float x, float y) { return Pt{ox + (x - 12.0f) * s, oy + (y - 12.0f) * s}; }

void wideLine(const Pt& p, const Pt& q, float r, uint16_t color) {
  canvas.drawWideLine(static_cast<int>(std::lround(p.x)), static_cast<int>(std::lround(p.y)),
                      static_cast<int>(std::lround(q.x)), static_cast<int>(std::lround(q.y)), r, color);
}

// Cubic Bezier as short wide segments (drawBezier is only 1 px wide).
void wideBezier(const Pt& p0, const Pt& p1, const Pt& p2, const Pt& p3, float r, uint16_t color) {
  constexpr int kSteps = 16;
  Pt prev = p0;
  for (int i = 1; i <= kSteps; ++i) {
    const float t = static_cast<float>(i) / kSteps;
    const float u = 1.0f - t;
    const Pt p{u * u * u * p0.x + 3 * u * u * t * p1.x + 3 * u * t * t * p2.x + t * t * t * p3.x,
               u * u * u * p0.y + 3 * u * u * t * p1.y + 3 * u * t * t * p2.y + t * t * t * p3.y};
    wideLine(prev, p, r, color);
    prev = p;
  }
}

// Feather = light friction (artboard path, 24x24 box).
void drawFeather(int ox, int oy, float s, const neon::Rgb& c) {
  const uint16_t col = toColor(neon::shade(c, 1.05f));
  const float r = 0.9f * s;
  wideBezier(at(ox, oy, s, 20, 3), at(ox, oy, s, 11, 4), at(ox, oy, s, 6, 10), at(ox, oy, s, 5, 19), r, col);
  wideBezier(at(ox, oy, s, 5, 19), at(ox, oy, s, 12, 18), at(ox, oy, s, 18, 12), at(ox, oy, s, 20, 3), r, col);
  wideLine(at(ox, oy, s, 5, 19), at(ox, oy, s, 3, 21), r, col);
  wideLine(at(ox, oy, s, 8, 15), at(ox, oy, s, 14, 9), r, col);
}

// Kettlebell = heavy friction.
void drawWeight(int ox, int oy, float s, const neon::Rgb& c) {
  const uint16_t col = toColor(neon::shade(c, 1.05f));
  const Pt handle = at(ox, oy, s, 12, 9);
  const Pt body = at(ox, oy, s, 12, 14.8f);
  const int hr = static_cast<int>(std::lround(3.5f * s));
  const int br = static_cast<int>(std::lround(5.8f * s));
  const int w = std::max(1, static_cast<int>(std::lround(0.9f * s)));
  canvas.fillArc(static_cast<int>(handle.x), static_cast<int>(handle.y), hr - w, hr + w, 180.0f, 360.0f, col);
  canvas.fillArc(static_cast<int>(body.x), static_cast<int>(body.y), br - w, br + w, 0.0f, 360.0f, col);
}

void glowRoundRect(int x, int y, int w, int h, int r, const neon::Rgb& c) {
  for (int i = -4; i <= 4; ++i) {
    const float k = i >= -1 && i <= 1 ? 1.15f : 0.12f;
    canvas.drawRoundRect(x - i, y - i, w + 2 * i, h + 2 * i, r + i, toColor(neon::shade(c, k)));
  }
}

void glowDot(int x, int y, int r, const neon::Rgb& c) {
  canvas.fillCircle(x, y, r * 2, toColor(neon::shade(c, 0.15f)));
  canvas.fillCircle(x, y, r + r / 2, toColor(neon::shade(c, 0.35f)));
  canvas.fillCircle(x, y, r, toColor(neon::shade(c, 1.4f)));
}

// Trackpad: rounded pad with a finger dot and its trail. Trackball: a ball.
void drawModeGlyph(int cx, int gy) {
  const neon::Rgb pale{200, 250, 255};
  if (engine.mode() == pointer::Mode::Trackpad) {
    glowRoundRect(cx - 56, gy - 42, 112, 84, 18, pale);
    const uint16_t trail = toColor(neon::shade(neon::kCyan, 0.5f));
    wideBezier(Pt{cx - 26.0f, gy + 16.0f}, Pt{cx - 14.0f, gy + 12.0f}, Pt{cx - 4.0f, gy + 0.0f},
               Pt{cx + 10.0f, gy - 8.0f}, 1.5f, trail);
    glowDot(cx + 16, gy - 11, 7, neon::Rgb{255, 255, 255});
  } else {
    for (int i = -4; i <= 4; ++i) {
      const float k = i >= -1 && i <= 1 ? 1.15f : 0.12f;
      canvas.drawCircle(cx, gy, 42 + i, toColor(neon::shade(pale, k)));
    }
    canvas.fillArc(cx, gy, 28, 31, 200.0f, 260.0f, toColor(neon::shade(neon::kCyan, 0.8f)));
    glowDot(cx + 12, gy - 12, 5, neon::Rgb{255, 255, 255});
  }
}

// Feather - five pips - weight; pips fill from the feather side. s scales the icons.
void drawFrictionRow(int cx, int y, int level, float s, int pipR, int gap) {
  if (s > 0.0f) {  // s = 0: pips only (the adjust screen draws big icons itself)
    const int half = 2 * gap + static_cast<int>(26 * s);
    drawFeather(cx - half, y, s, neon::kCyan);
    drawWeight(cx + half, y, s, neon::Rgb{255, 143, 221});
  }
  for (int i = 1; i <= pointer::Engine::kMaxFriction; ++i) {
    const int px = cx + (i - 3) * gap;
    const neon::Rgb c = neon::frictionPipColor(i);
    if (i <= level) {
      canvas.fillCircle(px, y, pipR + pipR / 2 + 1, toColor(neon::shade(c, 0.2f)));
      canvas.fillCircle(px, y, pipR, toColor(neon::shade(c, 1.1f)));
    } else {
      canvas.drawCircle(px, y, pipR - 1, toColor(neon::shade(c, 0.45f)));
    }
    if (i == level && pipR > 8) canvas.drawCircle(px, y, pipR + 6, toColor(neon::shade(c, 0.9f)));
  }
}

// Connection mark in the band at 7-8 o'clock: Bluetooth rune, USB, or a
// pulsing amber dot while waiting for a host.
void drawRouteMark(int cx, int cy, uint32_t now) {
  const int x = cx - 146;
  const int y = cy + 146;
  if (route == hid::Route::None) {
    const float p = neon::pulse(now);
    canvas.fillCircle(x, y, 10, toColor(neon::shade(neon::kAmber, 0.1f + 0.15f * p)));
    canvas.fillCircle(x, y, 5, toColor(neon::shade(neon::kAmber, 0.6f + 0.6f * p)));
    return;
  }
  if (route == hid::Route::Ble) {
    const uint16_t c = toColor(neon::shade(neon::kCyan, 1.1f));
    const Pt pts[] = {{x - 5.0f, y - 6.0f}, {x + 5.0f, y + 5.0f}, {x + 0.0f, y + 10.0f},
                      {x + 0.0f, y - 10.0f}, {x + 5.0f, y - 5.0f}, {x - 5.0f, y + 6.0f}};
    for (int i = 0; i + 1 < 6; ++i) wideLine(pts[i], pts[i + 1], 1.0f, c);
    return;
  }
  const uint16_t c = toColor(neon::shade(neon::Rgb{60, 255, 170}, 1.1f));
  wideLine(Pt{x + 0.0f, y + 8.0f}, Pt{x + 0.0f, y - 9.0f}, 1.0f, c);
  canvas.fillTriangle(x - 4, y - 7, x + 4, y - 7, x, y - 12, c);
  wideLine(Pt{x + 0.0f, y + 3.0f}, Pt{x - 6.0f, y - 2.0f}, 1.0f, c);
  wideLine(Pt{x + 0.0f, y + 1.0f}, Pt{x + 6.0f, y - 4.0f}, 1.0f, c);
  canvas.fillCircle(x, y + 9, 3, c);
}

constexpr float kBatteryStartDeg = 25.0f;

// Battery as an arc in the band at 4-5 o'clock (LovyanGFX: 0 deg = 3 o'clock).
void drawBatteryArc(int cx, int cy) {
  if (batteryPercent < 0) return;
  constexpr float kStart = kBatteryStartDeg;
  const float sweep = neon::batterySweepDeg(batteryPercent);
  const neon::Rgb c = neon::batteryLow(batteryPercent) ? neon::kAmber : neon::Rgb{255, 194, 236};
  arcSegment(cx, cy, 203, 209, kStart, kStart + neon::kBatteryArcDeg, toColor(neon::shade(c, 0.18f)));
  if (sweep > 0.0f) arcSegment(cx, cy, 203, 209, kStart, kStart + sweep, toColor(neon::shade(c, 1.0f)));
}

void drawMicGlyph(int cx, int cy) {
  const uint16_t c = toColor(neon::Rgb{255, 227, 240});
  constexpr float s = 1.6f;
  // Artboard path in a 34x46 box centred on (cx, cy).
  auto P = [cx, cy](float x, float y) { return Pt{cx + (x - 17.0f) * s, cy + (y - 23.0f) * s}; };
  const Pt tl = P(10, 2);
  canvas.fillRoundRect(static_cast<int>(tl.x) - 2, static_cast<int>(tl.y) - 2, static_cast<int>(14 * s) + 4,
                       static_cast<int>(26 * s) + 4, static_cast<int>(7 * s) + 2, c);
  canvas.fillRoundRect(static_cast<int>(tl.x) + 2, static_cast<int>(tl.y) + 2, static_cast<int>(14 * s) - 4,
                       static_cast<int>(26 * s) - 4, static_cast<int>(7 * s) - 2,
                       toColor(neon::shade(neon::kHotPink, 0.3f)));
  const Pt arcC = P(17, 22);
  canvas.fillArc(static_cast<int>(arcC.x), static_cast<int>(arcC.y), static_cast<int>(13 * s) - 2,
                 static_cast<int>(13 * s) + 2, 0.0f, 180.0f, c);
  wideLine(P(17, 35), P(17, 43), 2.4f, c);
  wideLine(P(10, 43), P(24, 43), 2.4f, c);
}

void drawHints(int cx, int cy, neon::Hint hint) {
  if (hint == neon::Hint::English) {
    canvas.setFont(&fonts::FreeSans9pt7b);
    plainText("TRACE THE RING : SCROLL", cx, cy - 196, neon::kCyan, 1.0f);
    canvas.setFont(&fonts::FreeSansBold9pt7b);
    plainText("HOLD CENTRE : VOICE", cx, cy - 118, neon::Rgb{223, 252, 255}, 1.0f);
    canvas.setFont(&fonts::FreeSans9pt7b);
    plainText("HOLD RING : MODE / FRICTION", cx, cy + 196, neon::Rgb{255, 143, 221}, 1.0f);
  } else if (hint == neon::Hint::Japanese) {
    canvas.setFont(&fonts::lgfxJapanGothicP_16);
    plainText("縁をなぞって スクロール", cx, cy - 196, neon::kCyan, 1.0f);
    canvas.setFont(&fonts::lgfxJapanGothicP_20);
    plainText("中央を長押しで 音声入力", cx, cy - 118, neon::Rgb{223, 252, 255}, 1.0f);
    canvas.setFont(&fonts::lgfxJapanGothicP_16);
    plainText("縁を長押しで モード／摩擦", cx, cy + 196, neon::Rgb{255, 143, 221}, 1.0f);
  }
}

// Everything drawn over the ring layer; callers set the clip rect.
bool overlaps(const neon::Rect& a, const neon::Rect& b) {
  return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1;
}

// Everything drawn over the ring layer, skipping parts outside `paint`
// (the caller also clips to it).
void drawContent(int cx, int cy, uint32_t now, bool voice, bool adjusting, neon::Hint hint,
                 bool spinning, float comet, const neon::Rect& paint) {
  canvas.setTextDatum(middle_center);
  if (cometActive && !dimmed) drawComet(cx, cy, lastScrollAngle, cometDir, comet);
  if (spinning && !dimmed) drawComet(cx, cy, neon::spinnerAngleDeg(now), 1, 0.55f);

  if (voice) {
    const float p = dimmed ? 0.5f : neon::pulse(now);
    const int r = 118 + static_cast<int>(16.0f * p);
    for (int i = 5; i >= 1; --i) {
      canvas.fillCircle(cx, cy, r + i * 7,
                        toColor(neon::shade(neon::kHotPink, (0.05f + 0.03f * p) * (6 - i))));
    }
    canvas.fillCircle(cx, cy, r, toColor(neon::shade(neon::kHotPink, 0.28f + 0.12f * p)));
    canvas.drawCircle(cx, cy, r, toColor(neon::shade(neon::kHotPink, 1.4f)));
    canvas.drawCircle(cx, cy, r - 1, toColor(neon::shade(neon::kHotPink, 1.1f)));
    drawMicGlyph(cx, cy);
  } else if (adjusting) {
    // Up = lighter (feather on top), down = heavier (weight below).
    drawFeather(cx, cy - 100, 2.6f, neon::kCyan);
    drawFrictionRow(cx, cy, engine.frictionLevel(), 0.0f, 12, 40);
    drawWeight(cx, cy + 100, 2.6f, neon::Rgb{255, 143, 221});
  } else {
    // Generous boxes around each part; only parts the paint area reaches are drawn.
    if (overlaps(paint, neon::Rect{cx - 80, cy - 28 - 64, cx + 81, cy - 28 + 65})) drawModeGlyph(cx, cy - 28);
    if (overlaps(paint, neon::Rect{cx - 110, cy + 63 - 24, cx + 111, cy + 63 + 25})) {
      drawFrictionRow(cx, cy + 63, engine.frictionLevel(), 0.92f, 5, 18);
    }
    if (overlaps(paint, neon::Rect{cx - 146 - 16, cy + 146 - 16, cx - 146 + 17, cy + 146 + 17})) {
      drawRouteMark(cx, cy, now);
    }
    if (overlaps(paint, neon::arcBounds(cx, cy, 202, 210, kBatteryStartDeg,
                                        kBatteryStartDeg + neon::kBatteryArcDeg))) {
      drawBatteryArc(cx, cy);
    }
    if (hint != neon::Hint::None) drawHints(cx, cy, hint);
  }
}

// Screen area the animations cover in this frame (empty when nothing moves).
neon::Rect animatedArea(int cx, int cy, bool voice, bool spinning, uint32_t now) {
  constexpr int kIn = static_cast<int>(neon::kInnerEdge) - 1;   // comet halo r0 - 4
  constexpr int kOut = static_cast<int>(neon::kOuterEdge) + 1;  // comet halo r1 + 4
  neon::Rect area{0, 0, 0, 0};
  float a0 = 0.0f;
  float a1 = 0.0f;
  if (cometActive && !dimmed) {
    neon::cometSpanDeg(lastScrollAngle, cometDir, a0, a1);
    area = neon::unite(area, neon::arcBounds(cx, cy, kIn, kOut, a0, a1));
  }
  if (spinning && !dimmed) {
    neon::cometSpanDeg(neon::spinnerAngleDeg(now), 1, a0, a1);
    area = neon::unite(area, neon::arcBounds(cx, cy, kIn, kOut, a0, a1));
    // The amber pairing dot also pulses (drawRouteMark).
    area = neon::unite(area, neon::Rect{cx - 146 - 12, cy + 146 - 12, cx - 146 + 13, cy + 146 + 13});
  }
  if (voice) {
    constexpr int kR = 118 + 16 + 5 * 7 + 2;  // largest pulse halo
    area = neon::unite(area, neon::Rect{cx - kR, cy - kR, cx + kR + 1, cy + kR + 1});
  }
  return area;
}

void draw(uint32_t now) {
  if (!canvasOk) return;
  const bool voice = engine.voiceActive();
  const bool adjusting = engine.adjustingFriction();
  const neon::Hint hint = (voice || adjusting) ? neon::Hint::None
                                               : neon::hintPhase(now, lastActivityMs, dimmed);
  const uint32_t key = (static_cast<uint32_t>(route) << 0) |
                       (static_cast<uint32_t>(engine.mode()) << 4) | (voice ? 1u << 8 : 0) |
                       (static_cast<uint32_t>(batteryPercent & 0x7F) << 9) |
                       (adjusting ? 1u << 16 : 0) |
                       (static_cast<uint32_t>(engine.frictionLevel()) << 17) |
                       (static_cast<uint32_t>(hint) << 22);
  const float comet = cometActive ? neon::cometFade(now - lastScrollMs) : 0.0f;
  if (cometActive && comet <= 0.0f) cometActive = false;
  const bool spinning = route == hid::Route::None;
  const bool animating = !dimmed && (voice || cometActive || spinning);
  if (wasAnimating && !animating && drawFrames > 0) {
    const uint64_t n = drawFrames;
    Serial.printf("MOUSE anim frames=%lu max_draw_us=%lu avg_us=%lu copy=%lu content=%lu push=%lu avg_px=%lu\n",
                  static_cast<unsigned long>(n), static_cast<unsigned long>(drawMaxUs),
                  static_cast<unsigned long>(drawSumUs / n), static_cast<unsigned long>(copySumUs / n),
                  static_cast<unsigned long>(contentSumUs / n), static_cast<unsigned long>(pushSumUs / n),
                  static_cast<unsigned long>(areaSumPx / n));
    drawFrames = 0;
    drawMaxUs = 0;
    drawSumUs = copySumUs = contentSumUs = pushSumUs = areaSumPx = 0;
  }
  if (key == drawnStateKey) {
    // Same state: redraw only for an animation frame, or once more when an
    // animation has just ended so its last frame is cleared.
    if (animating) {
      if (!neon::frameDue(lastAnimFrameMs, now)) return;
    } else if (!wasAnimating) {
      return;
    }
  }
  const bool full = key != drawnStateKey;
  drawnStateKey = key;
  wasAnimating = animating;
  lastAnimFrameMs = now;
  const uint32_t drawStartUs = micros();

  const int w = M5.Display.width();
  const int h = M5.Display.height();
  const int cx = w / 2;
  const int cy = h / 2;
  const neon::Rect anim = animatedArea(cx, cy, voice, spinning, now);
  // A state change repaints everything; an animation frame repaints only the
  // area it touches now plus the area it touched last frame (to erase it).
  // Sending the whole 468x468 frame took 80-150 ms and stalled the wheel.
  const neon::Rect dirty = full ? neon::Rect{0, 0, w, h}
                                : neon::alignEven(neon::unite(lastAnimArea, anim), w, h);
  lastAnimArea = anim;
  if (neon::isEmpty(dirty)) return;
  const int dw = dirty.x1 - dirty.x0;
  const int dh = dirty.y1 - dirty.y0;

  canvas.setClipRect(dirty.x0, dirty.y0, dw, dh);
  if (ringOk && ringLayer.bufferLength() == canvas.bufferLength()) {
    auto* dst = static_cast<uint8_t*>(canvas.getBuffer());
    const auto* src = static_cast<const uint8_t*>(ringLayer.getBuffer());
    const size_t stride = canvas.bufferLength() / static_cast<size_t>(h);
    const size_t bytesPerPixel = stride / static_cast<size_t>(w);
    for (int y = dirty.y0; y < dirty.y1; ++y) {
      const size_t off = static_cast<size_t>(y) * stride + static_cast<size_t>(dirty.x0) * bytesPerPixel;
      std::memcpy(dst + off, src + off, static_cast<size_t>(dw) * bytesPerPixel);
    }
  } else {
    canvas.fillRect(dirty.x0, dirty.y0, dw, dh, kBackground);
  }
  const uint32_t copiedUs = micros();
  drawContent(cx, cy, now, voice, adjusting, hint, spinning, comet, dirty);
  canvas.clearClipRect();
  const uint32_t drawnUs = micros();

  M5.Display.setClipRect(dirty.x0, dirty.y0, dw, dh);
  canvas.pushSprite(0, 0);
  M5.Display.clearClipRect();
  if (animating) {
    const uint32_t endUs = micros();
    const uint32_t us = endUs - drawStartUs;
    if (us > drawMaxUs) drawMaxUs = us;
    drawSumUs += us;
    copySumUs += copiedUs - drawStartUs;
    contentSumUs += drawnUs - copiedUs;
    pushSumUs += endUs - drawnUs;
    areaSumPx += static_cast<uint32_t>(dw) * static_cast<uint32_t>(dh);
    ++drawFrames;
  }
}

void noteActivity(uint32_t now) {
  lastActivityMs = now;
  if (dimmed) {
    dimmed = false;
    M5.Display.setBrightness(kBrightActive);
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println("MOUSE boot");

  auto config = M5.config();
  config.clear_display = true;
  config.internal_mic = false;
  config.internal_spk = false;
  prepareStopWatchRails();
  M5.begin(config);
  M5.Display.setRotation(0);
  M5.Display.setBrightness(kBrightActive);

  canvas.setColorDepth(16);
  canvas.setPsram(true);
  canvasOk = canvas.createSprite(M5.Display.width(), M5.Display.height()) != nullptr;
  if (!canvasOk) Serial.println("MOUSE canvas allocation failed; running without UI");
  if (canvasOk) buildRingLayer();

  {
    pointer::Config pc;
    pc.centerX = M5.Display.width() / 2;  // C152 reports 468x468
    pc.centerY = M5.Display.height() / 2;
    engine = pointer::Engine(pc);
  }
  engine.setFrictionLevel(loadFrictionLevel());
  savedFrictionLevel = engine.frictionLevel();
  usb_mouse::begin();
  ble_mouse::begin(kDeviceName);

  batteryPercent = M5.Power.getBatteryLevel();
  if (batteryPercent >= 0) ble_mouse::setBattery(static_cast<uint8_t>(batteryPercent));
  lastActivityMs = lastBatteryMs = millis();
  draw(millis());
  Serial.printf("STOPWATCH_MOUSE_READY usb_build=%d display=%dx%d\n",
#if defined(STOPWATCH_MOUSE_USB)
                1,
#else
                0,
#endif
                M5.Display.width(), M5.Display.height());
}

void loop() {
  const uint32_t frameStart = millis();
  M5.update();
  const uint32_t now = millis();

  switchRoute(hid::chooseRoute(usb_mouse::ready(), ble_mouse::connected()));

  bool touching = false;
  int tx = 0;
  int ty = 0;
  if (M5.Touch.getCount() > 0) {
    const auto& detail = M5.Touch.getDetail(0);
    touching = detail.isPressed();
    tx = detail.x;
    ty = detail.y;
  }
  const pointer::Output out = engine.update(touching, tx, ty, now);
  const bool rimScrolling = engine.rimScrolling();
  if (rimScrolling) {
    const float a = engine.touchAngleDeg();
    // A new stroke only records where it starts: the angle left over from the
    // previous stroke says nothing about which way this finger is moving.
    if (wasRimScrolling) {
      const float d = neon::angleDelta(lastScrollAngle, a);
      if (d > 0.5f) cometDir = 1;
      if (d < -0.5f) cometDir = -1;
    }
    lastScrollAngle = a;
    lastScrollMs = now;
    cometActive = true;
  }
  wasRimScrolling = rimScrolling;

  uint8_t buttons = 0;
  if (M5.BtnA.isPressed()) buttons |= hid::kButtonLeft;
  if (M5.BtnB.isPressed()) buttons |= hid::kButtonRight;
  if (touching || buttons != 0 || engine.gliding()) noteActivity(now);
  if (M5.BtnA.wasPressed() || M5.BtnB.wasPressed()) haptic(18);

  buttonState.want(buttons);
  if (out.click) {
    const uint8_t pressed = buttons | hid::kButtonLeft;
    if (sendMouse(pressed, 0, 0, 0)) {
      buttonState.markDelivered(pressed);
    } else {
      noteSendFailure("tap press", now);
    }
    haptic(15);
  }
  // Also resends a release (or a tap's release) that failed earlier.
  if (out.dx != 0 || out.dy != 0 || out.wheel != 0 || buttonState.pending()) {
    if (sendMouse(buttonState.wanted(), out.dx, out.dy, out.wheel)) {
      buttonState.markDelivered(buttonState.wanted());
    } else {
      noteSendFailure("mouse report", now);
    }
  }
  if (out.voiceDown) {
    voiceState.want(1);
    haptic(60);
    Serial.println("MOUSE voice key down");
  }
  if (out.voiceUp) {
    voiceState.want(0);
    haptic(25);
    Serial.println("MOUSE voice key up");
  }
  if (voiceState.pending()) {
    const uint8_t want = voiceState.wanted();
    if (sendKey(want != 0 ? kVoiceKey : 0)) {
      voiceState.markDelivered(want);
    } else {
      noteSendFailure(want != 0 ? "voice key down" : "voice key up", now);
    }
  }
  if (out.rimHold) haptic(40);
  if (out.frictionChanged) {
    haptic(12);
    Serial.printf("MOUSE friction=%d\n", engine.frictionLevel());
  }
  // Persist once per adjustment (at release), not on every step.
  const bool adjusting = engine.adjustingFriction();
  if (wasAdjustingFriction && !adjusting && engine.frictionLevel() != savedFrictionLevel) {
    saveFrictionLevel(engine.frictionLevel());
    savedFrictionLevel = engine.frictionLevel();
  }
  wasAdjustingFriction = adjusting;
  if (out.modeToggled) {
    haptic(80);
    Serial.printf("MOUSE mode=%s\n",
                  engine.mode() == pointer::Mode::Trackball ? "trackball" : "trackpad");
  }

  if (now - lastBatteryMs >= kBatteryPeriodMs) {
    lastBatteryMs = now;
    const int level = M5.Power.getBatteryLevel();
    if (level >= 0 && level != batteryPercent) {
      batteryPercent = level;
      ble_mouse::setBattery(static_cast<uint8_t>(level));
    }
  }
  if (!dimmed && now - lastActivityMs >= kDimAfterMs) {
    dimmed = true;
    M5.Display.setBrightness(kBrightDim);
  }

  serviceHaptic(now);
  draw(now);

  const uint32_t spent = millis() - frameStart;
  if (spent < kLoopPeriodMs) delay(kLoopPeriodMs - spent);
}
