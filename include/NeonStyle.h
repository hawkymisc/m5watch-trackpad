// SPDX-License-Identifier: MIT
// Colour and timing math for the neon UI (SPEC.md「画面」). Pure C++ (no
// Arduino) so it is tested on the host: see test/neon_style_test.cpp.
#pragma once

#include <cmath>
#include <cstdint>

namespace neon {

// A plain aggregate (no member initializers) so brace-init also works with
// the ESP32 toolchain's C++11 default.
struct Rgb {
  std::uint8_t r;
  std::uint8_t g;
  std::uint8_t b;
};

// Scroll band edges (pointer::Config::rimInnerRadius is 185; the panel edge is 234).
constexpr float kInnerEdge = 186.0f;
constexpr float kOuterEdge = 226.0f;

constexpr Rgb kCyan{0, 229, 255};
constexpr Rgb kViolet{150, 80, 255};
constexpr Rgb kMagenta{255, 40, 190};
constexpr Rgb kHotPink{255, 40, 110};
constexpr Rgb kAmber{255, 170, 40};

constexpr std::uint32_t kCometFadeMs = 400;
constexpr std::uint32_t kPulsePeriodMs = 1200;
constexpr std::uint32_t kSpinnerPeriodMs = 2000;
constexpr std::uint32_t kMinFrameMs = 16;

inline Rgb mix(const Rgb& a, const Rgb& b, float t) {
  auto lerp = [t](std::uint8_t x, std::uint8_t y) {
    return static_cast<std::uint8_t>(std::lround(x + (static_cast<float>(y) - x) * t));
  };
  return Rgb{lerp(a.r, b.r), lerp(a.g, b.g), lerp(a.b, b.b)};
}

// Colour of the ring at an angle (0 = 3 o'clock, clockwise). Cyan at
// 12 o'clock, then violet, magenta and back to cyan, with no seam.
inline Rgb ringHue(float angleDeg) {
  float t = std::fmod((angleDeg + 90.0f) / 360.0f, 1.0f);
  if (t < 0.0f) t += 1.0f;
  const float seg = t * 3.0f;
  if (seg < 1.0f) return mix(kCyan, kViolet, seg);
  if (seg < 2.0f) return mix(kViolet, kMagenta, seg - 1.0f);
  return mix(kMagenta, kCyan, seg - 2.0f);
}

inline float bump(float r, float centre, float width) {
  const float d = (r - centre) / width;
  return std::exp(-d * d);
}

// Light intensity at a radius: a bright outer line, a softer inner line,
// and a faint fill between them that marks the scroll band.
inline float ringGlow(float r) {
  if (r < 140.0f) return 0.0f;
  float i = 1.0f * bump(r, kOuterEdge, 2.5f) + 0.45f * bump(r, kOuterEdge, 10.0f) +
            0.7f * bump(r, kInnerEdge, 2.0f) + 0.3f * bump(r, kInnerEdge, 8.0f);
  if (r > kInnerEdge && r < kOuterEdge) i += 0.07f;
  return i;
}

// Scales a colour by an intensity; above 1 the core whitens like a neon tube.
inline Rgb shade(const Rgb& base, float intensity) {
  const float k = intensity < 0.0f ? 0.0f : (intensity > 1.0f ? 1.0f : intensity);
  const float white = intensity > 1.0f ? (intensity - 1.0f) * 200.0f : 0.0f;
  auto ch = [k, white](std::uint8_t c) {
    const float v = static_cast<float>(c) * k + white;
    return static_cast<std::uint8_t>(v > 255.0f ? 255.0f : v);
  };
  return Rgb{ch(base.r), ch(base.g), ch(base.b)};
}

// Comet brightness after the finger stopped scrolling: 1 -> 0 over 400 ms.
inline float cometFade(std::uint32_t msSinceScroll) {
  if (msSinceScroll >= kCometFadeMs) return 0.0f;
  return 1.0f - static_cast<float>(msSinceScroll) / static_cast<float>(kCometFadeMs);
}

// Voice pulse, 0 -> 1 -> 0 every kPulsePeriodMs.
inline float pulse(std::uint32_t nowMs) {
  const float phase = static_cast<float>(nowMs % kPulsePeriodMs) / kPulsePeriodMs;
  return 0.5f - 0.5f * std::cos(phase * 6.2831853f);
}

// Pairing spinner head: starts at 12 o'clock and turns clockwise.
inline float spinnerAngleDeg(std::uint32_t nowMs) {
  return -90.0f + 360.0f * static_cast<float>(nowMs % kSpinnerPeriodMs) / kSpinnerPeriodMs;
}

// ---- text-free UI (SPEC.md「画面」) -------------------------------------------

constexpr std::uint32_t kIdleHintAfterMs = 10000;
constexpr std::uint32_t kHintSwapMs = 3500;

enum class Hint : std::uint8_t { None, English, Japanese };

// Operation hints show only while idle and not dimmed, alternating languages.
inline Hint hintPhase(std::uint32_t nowMs, std::uint32_t lastActivityMs, bool dimmed) {
  if (dimmed) return Hint::None;
  const std::uint32_t idle = nowMs - lastActivityMs;
  if (idle < kIdleHintAfterMs) return Hint::None;
  return ((idle - kIdleHintAfterMs) / kHintSwapMs) % 2 == 0 ? Hint::English : Hint::Japanese;
}

constexpr float kBatteryArcDeg = 50.0f;

inline float batterySweepDeg(int percent) {
  if (percent <= 0) return 0.0f;
  if (percent >= 100) return kBatteryArcDeg;
  return kBatteryArcDeg * static_cast<float>(percent) / 100.0f;
}

// Battery arc turns amber at or below 15 % (unknown = -1 is not low).
inline bool batteryLow(int percent) { return percent >= 0 && percent <= 15; }

// Signed shortest turn from one angle to another, in (-180, 180].
inline float angleDelta(float fromDeg, float toDeg) {
  float d = std::fmod(toDeg - fromDeg, 360.0f);
  if (d > 180.0f) d -= 360.0f;
  if (d <= -180.0f) d += 360.0f;
  return d;
}

// Pip colour for friction level 1 (light, cyan) .. 5 (heavy, magenta).
inline Rgb frictionPipColor(int level) {
  if (level < 1) level = 1;
  if (level > 5) level = 5;
  const float t = static_cast<float>(level - 1) / 4.0f;
  return t < 0.5f ? mix(kCyan, kViolet, t * 2.0f) : mix(kViolet, kMagenta, (t - 0.5f) * 2.0f);
}

// ---- partial redraw (SPEC.md「画面」: only the changed area is sent) ---------

// Pixel rectangle, half-open: [x0, x1) x [y0, y1). A plain aggregate (C++11).
struct Rect {
  int x0;
  int y0;
  int x1;
  int y1;
};

inline bool isEmpty(const Rect& r) { return r.x1 <= r.x0 || r.y1 <= r.y0; }

inline Rect unite(const Rect& a, const Rect& b) {
  if (isEmpty(a)) return b;
  if (isEmpty(b)) return a;
  return Rect{a.x0 < b.x0 ? a.x0 : b.x0, a.y0 < b.y0 ? a.y0 : b.y0,
              a.x1 > b.x1 ? a.x1 : b.x1, a.y1 > b.y1 ? a.y1 : b.y1};
}

// Grows a rect to even coordinates (the CO5300 wants even windows) inside the screen.
inline Rect alignEven(const Rect& r, int width, int height) {
  Rect o{r.x0 & ~1, r.y0 & ~1, (r.x1 + 1) & ~1, (r.y1 + 1) & ~1};
  if (o.x0 < 0) o.x0 = 0;
  if (o.y0 < 0) o.y0 = 0;
  if (o.x1 > width) o.x1 = width;
  if (o.y1 > height) o.y1 = height;
  return o;
}

// Bounding box of the ring sector between radii rIn..rOut and angles a0..a1
// (degrees, 0 = 3 o'clock, clockwise as on screen), with a 1 px margin.
inline Rect arcBounds(int cx, int cy, int rIn, int rOut, float a0, float a1) {
  if (a1 < a0) {
    const float t = a0;
    a0 = a1;
    a1 = t;
  }
  float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
  auto add = [&](float deg, float r) {
    const float rad = deg * 0.017453293f;
    const float x = cx + r * std::cos(rad);
    const float y = cy + r * std::sin(rad);
    if (x < minX) minX = x;
    if (x > maxX) maxX = x;
    if (y < minY) minY = y;
    if (y > maxY) maxY = y;
  };
  add(a0, static_cast<float>(rIn));
  add(a0, static_cast<float>(rOut));
  add(a1, static_cast<float>(rIn));
  add(a1, static_cast<float>(rOut));
  // The outermost points of the sector lie on the axes it crosses.
  for (float axis = std::ceil(a0 / 90.0f) * 90.0f; axis <= a1; axis += 90.0f) {
    add(axis, static_cast<float>(rOut));
  }
  return Rect{static_cast<int>(std::floor(minX)) - 1, static_cast<int>(std::floor(minY)) - 1,
              static_cast<int>(std::ceil(maxX)) + 2, static_cast<int>(std::ceil(maxY)) + 2};
}

constexpr float kCometTailDeg = 42.0f;  // 12 segments x 3.5 deg
constexpr float kCometHaloDeg = 6.0f;

// Angles covered by a comet whose head is at headDeg moving in dir (+1 = clockwise).
inline void cometSpanDeg(float headDeg, int dir, float& a0, float& a1) {
  const float tailEnd = headDeg - dir * kCometTailDeg;
  const float lo = headDeg - kCometHaloDeg;
  const float hi = headDeg + kCometHaloDeg;
  a0 = tailEnd < lo ? tailEnd : lo;
  a1 = tailEnd > hi ? tailEnd : hi;
}

// True when an animation frame may be drawn (at most ~60 fps).
inline bool frameDue(std::uint32_t lastFrameMs, std::uint32_t nowMs) {
  return static_cast<std::uint32_t>(nowMs - lastFrameMs) >= kMinFrameMs;
}

}  // namespace neon
